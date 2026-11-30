// OKSnap: kontrola nové verze (viz update.h).
//
// Soubor OKSnap.update u každého vydání (ASCII, konce řádků LF, nic dalšího):
//   oksnap-update 1
//   version 0.1.3
//   file OKSnap.exe
//   size 655360
//   sha256 <64 malých hex znaků>
//   sig <id klíče> <128 malých hex znaků: podpis ECDSA P-256 r||s nad SHA-256 předchozích pěti řádků>
// Podpis se ověřuje dřív, než se z obsahu cokoli použije. Jiný formát v budoucnu dostane jiný název souboru,
// tento klient ho nikdy neuvidí. Pole file se nikdy nepoužije ke skládání cesty ani adresy.
#include "app.h"
#include "update.h"
#include "i18n.h"
#include <bcrypt.h>
#include <winhttp.h>
#include <shellapi.h>
#include <ctime>

#ifndef WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_3
#define WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_3 0x00002000
#endif

namespace {

struct PubKey { int id; BYTE xy[64]; };
const PubKey kKeys[] = {
#include "update_key.inc"
};

constexpr wchar_t kManifestUrl[] = L"https://github.com/ffscz/oksnap/releases/latest/download/OKSnap.update";
constexpr wchar_t kReleaseTag[] = L"https://github.com/ffscz/oksnap/releases/tag/v";
constexpr wchar_t kReleaseLatest[] = L"https://github.com/ffscz/oksnap/releases/latest";
constexpr size_t kMaxManifest = 1024;
constexpr unsigned long long kMaxExe = 8ull << 20;
constexpr long long kWeek = 7LL * 24 * 3600;
constexpr ULONGLONG kRetryMs = 24ULL * 3600 * 1000;   // po neúspěšném pokusu další nejdřív za den
constexpr ULONGLONG kDeadlineMs = 60 * 1000;          // od začátku dotazu; hlídá se po hlavičkách a při čtení

// Stav sdílený s vláknem kontroly. Vlákno nesahá na g_cfg ani na soubor nastavení.
// g_result a g_notify se záměrně nikdy neuvolní: při ukončení během kontroly do nich vlákno
// ještě může zapisovat a statické destruktory by běžely souběžně s ním.
SRWLOCK g_lock = SRWLOCK_INIT;
UpdResult& g_result = *new UpdResult;
bool g_running = false;
unsigned g_seq = 0;
std::vector<HWND>& g_notify = *new std::vector<HWND>;
// Jen hlavní vlákno.
unsigned g_applied = 0;
bool g_attempted = false;
ULONGLONG g_lastAttempt = 0;

// ---------------------------------------------------------------- verze a hex

template <class Ch>
bool ParseVer(const Ch* s, size_t n, int v[3]) {
    size_t i = 0;
    for (int part = 0; part < 3; ++part) {
        size_t start = i;
        int x = 0;
        while (i < n && s[i] >= '0' && s[i] <= '9' && i - start < 4) x = x * 10 + (s[i++] - '0');
        size_t len = i - start;
        if (len == 0 || (len > 1 && s[start] == '0')) return false;
        v[part] = x;
        if (part < 2) {
            if (i >= n || s[i] != '.') return false;
            ++i;
        }
    }
    return i == n;
}

int Compare(const int a[3], const int b[3]) {
    for (int i = 0; i < 3; ++i)
        if (a[i] != b[i]) return a[i] < b[i] ? -1 : 1;
    return 0;
}

int HexVal(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return -1;   // velká písmena a cokoli jiného odmítnout
}

bool ParseHex(const std::string& s, size_t pos, size_t bytes, BYTE* out) {
    if (s.size() != pos + bytes * 2) return false;
    for (size_t i = 0; i < bytes; ++i) {
        int hi = HexVal(s[pos + 2 * i]), lo = HexVal(s[pos + 2 * i + 1]);
        if (hi < 0 || lo < 0) return false;
        out[i] = (BYTE)(hi * 16 + lo);
    }
    return true;
}

// ---------------------------------------------------------------- CNG

bool Sha256(const void* data, size_t n, BYTE out[32]) {
    if (n > 0xFFFFFFFFu) return false;
    return BCryptHash(BCRYPT_SHA256_ALG_HANDLE, nullptr, 0, (PUCHAR)data, (ULONG)n, out, 32) == 0;
}

bool VerifyP256(const BYTE xy[64], const std::string& msg, const BYTE sig[64]) {
    BYTE hash[32];
    if (!Sha256(msg.data(), msg.size(), hash)) return false;
    BYTE blob[sizeof(BCRYPT_ECCKEY_BLOB) + 64];
    BCRYPT_ECCKEY_BLOB hdr{ BCRYPT_ECDSA_PUBLIC_P256_MAGIC, 32 };
    memcpy(blob, &hdr, sizeof hdr);
    memcpy(blob + sizeof hdr, xy, 64);
    BCRYPT_KEY_HANDLE key = nullptr;
    if (BCryptImportKeyPair(BCRYPT_ECDSA_P256_ALG_HANDLE, nullptr, BCRYPT_ECCPUBLIC_BLOB, &key, blob, (ULONG)sizeof blob, 0) != 0)
        return false;
    NTSTATUS st = BCryptVerifySignature(key, nullptr, hash, 32, (PUCHAR)sig, 64, 0);
    BCryptDestroyKey(key);
    return st == 0;   // jen STATUS_SUCCESS
}

// ---------------------------------------------------------------- WinHTTP (načtený až při kontrole)

struct WinHttpApi {
    bool ok = false;
    decltype(&::WinHttpOpen) Open = nullptr;
    decltype(&::WinHttpConnect) Connect = nullptr;
    decltype(&::WinHttpOpenRequest) OpenRequest = nullptr;
    decltype(&::WinHttpSetOption) SetOption = nullptr;
    decltype(&::WinHttpSetTimeouts) SetTimeouts = nullptr;
    decltype(&::WinHttpSendRequest) SendRequest = nullptr;
    decltype(&::WinHttpReceiveResponse) ReceiveResponse = nullptr;
    decltype(&::WinHttpQueryHeaders) QueryHeaders = nullptr;
    decltype(&::WinHttpQueryDataAvailable) QueryDataAvailable = nullptr;
    decltype(&::WinHttpReadData) ReadData = nullptr;
    decltype(&::WinHttpCrackUrl) CrackUrl = nullptr;
    decltype(&::WinHttpCloseHandle) CloseHandle = nullptr;
};

// winhttp.dll se už neuvolní: knihovna si drží vlastní vlákna (automatická proxy).
const WinHttpApi& WinHttp() {
    static WinHttpApi a;
    static INIT_ONCE once = INIT_ONCE_STATIC_INIT;
    InitOnceExecuteOnce(&once, [](PINIT_ONCE, PVOID, PVOID*) -> BOOL {
        HMODULE m = LoadLibraryExW(L"winhttp.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (!m) return TRUE;
        auto get = [m](auto& fn, const char* name) {
            fn = reinterpret_cast<std::remove_reference_t<decltype(fn)>>(GetProcAddress(m, name));
            return fn != nullptr;
        };
        a.ok = get(a.Open, "WinHttpOpen") && get(a.Connect, "WinHttpConnect") && get(a.OpenRequest, "WinHttpOpenRequest") &&
               get(a.SetOption, "WinHttpSetOption") && get(a.SetTimeouts, "WinHttpSetTimeouts") &&
               get(a.SendRequest, "WinHttpSendRequest") && get(a.ReceiveResponse, "WinHttpReceiveResponse") &&
               get(a.QueryHeaders, "WinHttpQueryHeaders") && get(a.QueryDataAvailable, "WinHttpQueryDataAvailable") &&
               get(a.ReadData, "WinHttpReadData") && get(a.CrackUrl, "WinHttpCrackUrl") && get(a.CloseHandle, "WinHttpCloseHandle");
        return TRUE;
    }, nullptr, nullptr);
    return a;
}

struct HInet {
    HINTERNET h = nullptr;
    explicit HInet(HINTERNET x) : h(x) {}
    ~HInet() { if (h) WinHttp().CloseHandle(h); }
    HInet(const HInet&) = delete;
    HInet& operator=(const HInet&) = delete;
};

// GET bez cookies, bez přihlašování, jen HTTPS (testovací build dovolí i HTTP na místní server),
// přesměrování nanejvýš 5 a nikdy z HTTPS na HTTP. Jen stav 200 a nanejvýš maxBytes.
bool HttpGet(const std::wstring& url, size_t maxBytes, std::string& out) {
    const WinHttpApi& w = WinHttp();
    if (!w.ok) return false;
    const ULONGLONG start = GetTickCount64();
    wchar_t host[256], path[1024], extra[1024];
    URL_COMPONENTS uc{ sizeof uc };
    uc.lpszHostName = host;
    uc.dwHostNameLength = _countof(host);
    uc.lpszUrlPath = path;
    uc.dwUrlPathLength = _countof(path);
    uc.lpszExtraInfo = extra;
    uc.dwExtraInfoLength = _countof(extra);
    if (!w.CrackUrl(url.c_str(), 0, 0, &uc)) return false;
    const bool https = uc.nScheme == INTERNET_SCHEME_HTTPS;
#ifndef OKSNAP_TESTHOOKS
    if (!https) return false;
#else
    if (!https && uc.nScheme != INTERNET_SCHEME_HTTP) return false;
#endif
    HInet s(w.Open(L"OKSnap", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0));
    if (!s.h) return false;
    DWORD proto = WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2 | WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_3;
    if (!w.SetOption(s.h, WINHTTP_OPTION_SECURE_PROTOCOLS, &proto, sizeof proto)) {   // starší Windows 10 bez TLS 1.3
        proto = WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2;
        if (!w.SetOption(s.h, WINHTTP_OPTION_SECURE_PROTOCOLS, &proto, sizeof proto)) return false;
    }
    DWORD redirects = 5;
    w.SetOption(s.h, WINHTTP_OPTION_MAX_HTTP_AUTOMATIC_REDIRECTS, &redirects, sizeof redirects);
    w.SetTimeouts(s.h, 10000, 10000, 10000, 10000);
    HInet c(w.Connect(s.h, host, uc.nPort, 0));
    if (!c.h) return false;
    std::wstring object = std::wstring(path) + extra;
    HInet r(w.OpenRequest(c.h, L"GET", object.c_str(), nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
                          https ? WINHTTP_FLAG_SECURE : 0));
    if (!r.h) return false;
    DWORD off = WINHTTP_DISABLE_COOKIES | WINHTTP_DISABLE_AUTHENTICATION;
    if (!w.SetOption(r.h, WINHTTP_OPTION_DISABLE_FEATURE, &off, sizeof off)) return false;
    DWORD logon = WINHTTP_AUTOLOGON_SECURITY_LEVEL_HIGH;
    w.SetOption(r.h, WINHTTP_OPTION_AUTOLOGON_POLICY, &logon, sizeof logon);
    DWORD policy = WINHTTP_OPTION_REDIRECT_POLICY_DISALLOW_HTTPS_TO_HTTP;
    if (!w.SetOption(r.h, WINHTTP_OPTION_REDIRECT_POLICY, &policy, sizeof policy)) return false;
    if (!w.SendRequest(r.h, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0)) return false;
    if (!w.ReceiveResponse(r.h, nullptr) || GetTickCount64() - start > kDeadlineMs) return false;
    DWORD status = 0, sz = sizeof status;
    if (!w.QueryHeaders(r.h, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &status, &sz,
                        WINHTTP_NO_HEADER_INDEX) || status != 200)
        return false;
    DWORD len = 0;
    sz = sizeof len;
    if (w.QueryHeaders(r.h, WINHTTP_QUERY_CONTENT_LENGTH | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &len, &sz,
                       WINHTTP_NO_HEADER_INDEX) && len > maxBytes)
        return false;
    out.clear();
    char buf[4096];
    for (;;) {
        if (GetTickCount64() - start > kDeadlineMs) return false;
        DWORD avail = 0;
        if (!w.QueryDataAvailable(r.h, &avail)) return false;
        if (avail == 0) break;
        DWORD got = 0;
        if (!w.ReadData(r.h, buf, std::min<DWORD>(avail, sizeof buf), &got)) return false;
        if (got == 0) break;
        if (out.size() + got > maxBytes) return false;   // počítají se skutečné bajty, ne Content-Length
        out.append(buf, got);
    }
    return true;
}

std::wstring ManifestUrl() {
#ifdef OKSNAP_TESTHOOKS
    wchar_t buf[512];
    DWORD n = GetEnvironmentVariableW(L"OKSNAP_UPDATE_URL", buf, _countof(buf));
    if (n > 0 && n < _countof(buf)) return buf;
#endif
    return kManifestUrl;
}

DWORD WINAPI Worker(void*) {
    UpdResult r;
    r.state = UpdState::NetFailed;
    try {
        std::string body;
        if (HttpGet(ManifestUrl(), kMaxManifest, body)) {
            UpdManifest m;
            if (!UpdateVerifyManifest(body, m)) r.state = UpdState::Invalid;
            else if (UpdateIsNewer(m.version)) { r.state = UpdState::Available; r.version = m.version; }
            else r.state = UpdState::UpToDate;
        }
    } catch (...) {
        r = UpdResult{ UpdState::NetFailed, L"" };
    }
    std::vector<HWND> targets;
    AcquireSRWLockExclusive(&g_lock);
    g_result = r;
    ++g_seq;
    g_running = false;
    targets.swap(g_notify);
    ReleaseSRWLockExclusive(&g_lock);
    for (HWND h : targets) PostMessageW(h, WM_APP_UPDATE, 0, 0);
    return 0;
}

// ---------------------------------------------------------------- --verify-update

bool ReadSmall(const std::wstring& path, unsigned long long max, std::string& out) {
    HANDLE f = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER size{};
    bool ok = GetFileSizeEx(f, &size) && size.QuadPart >= 0 && (unsigned long long)size.QuadPart <= max;
    if (ok) {
        out.resize((size_t)size.QuadPart);
        DWORD got = 0;
        ok = out.empty() || (ReadFile(f, out.data(), (DWORD)out.size(), &got, nullptr) && got == out.size());
    }
    CloseHandle(f);
    return ok;
}

// Výstup do konzole nebo přesměrovaného výstupu; bez obojího (spuštění z Průzkumníku) okno se zprávou.
struct CliOut {
    std::wstring text;
    ~CliOut() {
        HANDLE h = GetStdHandle(STD_OUTPUT_HANDLE);
        bool own = false;
        if ((!h || h == INVALID_HANDLE_VALUE) && AttachConsole(ATTACH_PARENT_PROCESS)) {
            h = CreateFileW(L"CONOUT$", GENERIC_WRITE, FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
            own = h != INVALID_HANDLE_VALUE;
        }
        DWORD mode = 0, n = 0;
        if (h && h != INVALID_HANDLE_VALUE && GetConsoleMode(h, &mode)) {
            WriteConsoleW(h, text.c_str(), (DWORD)text.size(), &n, nullptr);
        } else if (h && h != INVALID_HANDLE_VALUE) {
            // Přesměrovaný výstup: PowerShell i cmd ho čtou v kódové stránce konzole, ze které běží.
            UINT cp = CP_UTF8;
            if (AttachConsole(ATTACH_PARENT_PROCESS)) {
                if (UINT c = GetConsoleOutputCP()) cp = c;
                FreeConsole();
            }
            int len = WideCharToMultiByte(cp, 0, text.c_str(), (int)text.size(), nullptr, 0, nullptr, nullptr);
            std::string u((size_t)std::max(len, 0), '\0');
            WideCharToMultiByte(cp, 0, text.c_str(), (int)text.size(), u.data(), len, nullptr, nullptr);
            WriteFile(h, u.data(), (DWORD)u.size(), &n, nullptr);
        } else {
            MessageBoxW(nullptr, text.c_str(), APP_NAME, MB_OK);
        }
        if (own) CloseHandle(h);
    }
    void Line(const std::wstring& s) { text += s + L"\r\n"; }
};

}  // namespace

// ---------------------------------------------------------------- veřejné funkce

bool UpdateParseVersion(const std::wstring& s, int v[3]) { return ParseVer(s.c_str(), s.size(), v); }

bool UpdateIsNewer(const std::wstring& version) {
    int cur[3], v[3];
    const std::wstring app = APP_VERSION;
    return UpdateParseVersion(app, cur) && UpdateParseVersion(version, v) && Compare(v, cur) > 0;
}

bool UpdateVerifyManifest(const std::string& b, UpdManifest& m) {
    if (b.size() < 2 || b.size() > kMaxManifest || b.back() != '\n') return false;
    for (unsigned char ch : b)
        if (ch != '\n' && (ch < 0x20 || ch > 0x7e)) return false;   // žádné CR, BOM, NUL ani ne-ASCII
    const size_t last = b.rfind('\n', b.size() - 2);
    if (last == std::string::npos) return false;
    const std::string body = b.substr(0, last + 1);
    const std::string sig = b.substr(last + 1, b.size() - last - 2);
    // "sig N <128 hex>"
    if (sig.size() != 6 + 128 || sig.compare(0, 4, "sig ") != 0 || sig[4] < '1' || sig[4] > '9' || sig[5] != ' ') return false;
    BYTE raw[64];
    if (!ParseHex(sig, 6, 64, raw)) return false;
    const int id = sig[4] - '0';
    const PubKey* key = nullptr;
    for (const PubKey& k : kKeys)
        if (k.id == id) key = &k;
    if (!key || !VerifyP256(key->xy, body, raw)) return false;

    // Teprve teď obsah: přesně pět řádků v pevném pořadí.
    std::vector<std::string> L;
    for (size_t p = 0; p < body.size();) {
        size_t e = body.find('\n', p);
        L.push_back(body.substr(p, e - p));
        p = e + 1;
    }
    if (L.size() != 5 || L[0] != "oksnap-update 1" || L[2] != "file OKSnap.exe") return false;
    int v[3];
    if (L[1].compare(0, 8, "version ") != 0 || !ParseVer(L[1].c_str() + 8, L[1].size() - 8, v)) return false;
    const std::string& sz = L[3];
    if (sz.compare(0, 5, "size ") != 0 || sz.size() < 6 || sz.size() > 5 + 8 || sz[5] == '0') return false;
    unsigned long long size = 0;
    for (size_t i = 5; i < sz.size(); ++i) {
        if (sz[i] < '0' || sz[i] > '9') return false;
        size = size * 10 + (unsigned)(sz[i] - '0');
    }
    if (size == 0 || size > kMaxExe) return false;
    if (L[4].compare(0, 7, "sha256 ") != 0 || !ParseHex(L[4], 7, 32, m.sha256)) return false;
    m.version = std::wstring(L[1].begin() + 8, L[1].end());
    m.size = size;
    m.keyId = id;
    return true;
}

void UpdateCheckAsync(HWND notify, HWND also) {
    g_attempted = true;
    g_lastAttempt = GetTickCount64();
    AcquireSRWLockExclusive(&g_lock);
    for (HWND h : { notify, also })
        if (h && std::find(g_notify.begin(), g_notify.end(), h) == g_notify.end()) g_notify.push_back(h);
    const bool start = !g_running;
    if (start) {
        g_running = true;
        g_result = UpdResult{ UpdState::Checking, L"" };
    }
    ReleaseSRWLockExclusive(&g_lock);
    if (!start) return;
    if (HANDLE th = CreateThread(nullptr, 0, Worker, nullptr, 0, nullptr)) {
        CloseHandle(th);
        return;
    }
    std::vector<HWND> targets;
    AcquireSRWLockExclusive(&g_lock);
    g_result = UpdResult{ UpdState::NetFailed, L"" };
    ++g_seq;
    g_running = false;
    targets.swap(g_notify);
    ReleaseSRWLockExclusive(&g_lock);
    for (HWND h : targets) PostMessageW(h, WM_APP_UPDATE, 0, 0);
}

UpdResult UpdateLast() {
    AcquireSRWLockShared(&g_lock);
    UpdResult r = g_result;
    ReleaseSRWLockShared(&g_lock);
    return r;
}

UpdResult UpdateSubscribe(HWND notify) {
    AcquireSRWLockExclusive(&g_lock);
    if (g_running && notify && std::find(g_notify.begin(), g_notify.end(), notify) == g_notify.end()) g_notify.push_back(notify);
    UpdResult r = g_result;
    ReleaseSRWLockExclusive(&g_lock);
    return r;
}

UpdResult UpdateApplyResult() {
    AcquireSRWLockShared(&g_lock);
    UpdResult r = g_result;
    unsigned seq = g_seq;
    ReleaseSRWLockShared(&g_lock);
    if (seq != g_applied) {
        g_applied = seq;
        if (r.state == UpdState::UpToDate || r.state == UpdState::Available) {
            g_cfg.updateLastCheck = _time64(nullptr);
            g_cfg.updateLatest = r.state == UpdState::Available ? r.version : L"";
            ConfigSave();
        }
    }
    return r;
}

bool UpdateDue() {
    if (!g_cfg.updateCheck) return false;
    if (g_attempted && GetTickCount64() - g_lastAttempt < kRetryMs) return false;
    const long long now = _time64(nullptr), last = g_cfg.updateLastCheck;
    return last <= 0 || last > now + 24 * 3600 || now - last >= kWeek;   // čas v budoucnosti (posun hodin) = prošlý
}

void UpdateOpenRelease(HWND owner, const std::wstring& version) {
    int v[3];
    std::wstring url = UpdateParseVersion(version, v) ? kReleaseTag + version : std::wstring(kReleaseLatest);
    ShellExecuteW(owner, L"open", url.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}

int UpdateVerifyCli(const std::wstring& dirIn) {
    CliOut out;
    std::wstring dir = dirIn;
    while (dir.size() > 3 && (dir.back() == L'\\' || dir.back() == L'/')) dir.pop_back();
    std::string man;
    if (!ReadSmall(dir + L"\\OKSnap.update", kMaxManifest, man)) {
        out.Line(FormatW(T(L"Soubor %s nejde přečíst."), (dir + L"\\OKSnap.update").c_str()));
        return 1;
    }
    UpdManifest m;
    if (!UpdateVerifyManifest(man, m)) {
        out.Line(T(L"OKSnap.update: neplatný podpis nebo formát, soubor nejde ověřit."));
        return 2;
    }
    out.Line(FormatW(T(L"OKSnap.update: platný podpis (klíč %d), verze %s."), m.keyId, m.version.c_str()));
    const std::wstring exe = dir + L"\\OKSnap.exe";
    if (GetFileAttributesW(exe.c_str()) == INVALID_FILE_ATTRIBUTES) {
        out.Line(T(L"OKSnap.exe ve složce není, ověřen jen podpis. Stažený soubor přejmenujte na OKSnap.exe."));
        return 4;
    }
    std::string data;
    if (!ReadSmall(exe, kMaxExe + 1, data)) {
        out.Line(FormatW(T(L"Soubor %s nejde přečíst."), exe.c_str()));
        return 1;
    }
    BYTE h[32];
    if (data.size() != m.size || !Sha256(data.data(), data.size(), h) || memcmp(h, m.sha256, 32) != 0) {
        out.Line(T(L"OKSnap.exe NEODPOVÍDÁ podepsanému souboru. Nespouštějte ho."));
        return 3;
    }
    out.Line(T(L"OKSnap.exe odpovídá podepsanému souboru (velikost a SHA-256)."));
    return 0;
}
