#include "app.h"
#include "i18n.h"
#include "update.h"
#include <shlobj.h>
#include <knownfolders.h>
#include <shlwapi.h>
#include <cstdio>
#include <cstdarg>
#include <map>

Config g_cfg;
bool g_restartRequested = false;

static std::wstring g_iniPath;
static bool g_portable = false;          // nastavení leží vedle exe
static bool g_iniFromInternet = false;

std::wstring FormatW(const wchar_t* fmt, ...) {
    wchar_t buf[1024];
    va_list ap;
    va_start(ap, fmt);
    _vsnwprintf_s(buf, _countof(buf), _TRUNCATE, fmt, ap);
    va_end(ap);
    return buf;
}

std::wstring ModulePath() {
    std::wstring p(MAX_PATH, L'\0');
    for (;;) {
        DWORD n = GetModuleFileNameW(nullptr, p.data(), (DWORD)p.size());
        if (n == 0) return L"";
        if (n < p.size()) { p.resize(n); return p; }
        if (p.size() >= 32768) return L"";
        p.resize(p.size() * 2);
    }
}

static std::wstring ExeDir() {
    std::wstring s = ModulePath();
    size_t k = s.find_last_of(L'\\');
    return k == std::wstring::npos ? s : s.substr(0, k);
}

bool DirWritable(const std::wstring& dir) {
    // Nový soubor s náhodným názvem, nikdy přes cizí soubor ani přes symbolický odkaz.
    static LONG counter = 0;
    std::wstring probe = dir + FormatW(L"\\.oksnap-write-test-%lx-%lx-%lx", GetCurrentProcessId(), GetTickCount(),
                                       (unsigned long)InterlockedIncrement(&counter));
    HANDLE h = CreateFileW(probe.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW,
                           FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    CloseHandle(h);
    return true;
}

// Složka nastavení v profilu uživatele (%APPDATA%\OKSnap), prázdná = nejde zjistit.
static std::wstring ProfileDir() {
#ifdef OKSNAP_TESTHOOKS
    wchar_t test[MAX_PATH]{};   // testy nesmí sahat na skutečné nastavení uživatele
    if (GetEnvironmentVariableW(L"OKSNAP_PROFILE", test, MAX_PATH)) return test;
#endif
    PWSTR app = nullptr;
    if (FAILED(SHGetKnownFolderPath(FOLDERID_RoamingAppData, 0, nullptr, &app))) return L"";
    std::wstring dir = std::wstring(app) + L"\\OKSnap";
    CoTaskMemFree(app);
    return dir;
}

// Soubor stažený z internetu (značka Windows Zone.Identifier, zóna 3 a vyšší). Značka bez čísla = z internetu.
static bool FromInternet(const std::wstring& file) {
    HANDLE h = CreateFileW((file + L":Zone.Identifier").c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                           nullptr, OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;   // bez značky, nebo disk značky neumí (USB, NAS)
    char buf[1024]{};
    DWORD n = 0;
    BOOL ok = ReadFile(h, buf, sizeof buf - 1, &n, nullptr);
    CloseHandle(h);
    const char* z = ok ? StrStrIA(buf, "ZoneId=") : nullptr;
    return !z || z[7] < '0' || z[7] > '2';
}

bool ConfigIniFromInternet() { return g_iniFromInternet; }

std::wstring ConfigPath() {
    if (!g_iniPath.empty()) return g_iniPath;
    // Přenosný režim jen tehdy, když vedle exe už leží obyčejný soubor oksnap.ini a složka je
    // zapisovatelná. Jinak %APPDATA%\OKSnap: exe v Program Files nebo ve Stažených nic nezakládá.
    std::wstring dir = ExeDir();
    DWORD a = GetFileAttributesW((dir + L"\\oksnap.ini").c_str());
    bool portable = a != INVALID_FILE_ATTRIBUTES && !(a & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) && DirWritable(dir);
    if (portable && FromInternet(dir + L"\\oksnap.ini")) {
        portable = false;
        g_iniFromInternet = true;
    }
    g_portable = portable;
    if (!portable) {
        std::wstring profile = ProfileDir();
        if (!profile.empty()) {
            dir = profile;
            CreateDirectoryW(dir.c_str(), nullptr);
        }
    }
    g_iniPath = dir + L"\\oksnap.ini";
    return g_iniPath;
}

static void EnsureUnicodeIni(const std::wstring& path) {
    // INI v UTF-16 LE s BOM, aby Get/WritePrivateProfileString uměly diakritiku v cestách.
    if (GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES) return;
    HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return;
    const WORD bom = 0xFEFF;
    DWORD w = 0;
    WriteFile(h, &bom, sizeof bom, &w, nullptr);
    CloseHandle(h);
}

static int GetInt(const wchar_t* sec, const wchar_t* key, int def) {
    return (int)GetPrivateProfileIntW(sec, key, def, ConfigPath().c_str());
}
static std::wstring GetStr(const wchar_t* sec, const wchar_t* key, const std::wstring& def) {
    wchar_t buf[1024];
    GetPrivateProfileStringW(sec, key, def.c_str(), buf, _countof(buf), ConfigPath().c_str());
    return buf;
}

// Přenosné ini mohl vedle exe podstrčit někdo cizí. Cesta mimo místní disk (\\server\..., \\?\...) z něj platí,
// jen když ji uživatel sám nastavil nebo potvrdil: je v jeho profilu, kam ji zapisuje ConfigSave (Trust).
// Do té doby se s cestou nesmí pracovat, už pouhý dotaz na ni posílá na server přihlášení do Windows.
static bool LocalPath(const std::wstring& p) {
    return p.size() > 2 && ((p[0] | 32) >= L'a' && (p[0] | 32) <= L'z') && p[1] == L':' && (p[2] == L'\\' || p[2] == L'/');
}
static bool Trusted(const wchar_t* sec, const std::wstring& key, const std::wstring& path) {
    if (!g_portable || path.empty() || LocalPath(path)) return true;
    std::wstring profile = ProfileDir();
    if (profile.empty()) return false;
    profile += L"\\oksnap.ini";
    for (const wchar_t* s : { sec, L"Trusted" }) {
        wchar_t buf[1024];
        GetPrivateProfileStringW(s, key.c_str(), L"", buf, _countof(buf), profile.c_str());
        if (CompareStringOrdinal(buf, -1, path.c_str(), -1, TRUE) == CSTR_EQUAL) return true;
    }
    return false;
}
static void Trust(const wchar_t* sec, const std::wstring& key, const std::wstring& path) {
    if (Trusted(sec, key, path)) return;
    std::wstring profile = ProfileDir();
    if (profile.empty()) return;
    CreateDirectoryW(profile.c_str(), nullptr);
    profile += L"\\oksnap.ini";
    EnsureUnicodeIni(profile);
    WritePrivateProfileStringW(L"Trusted", key.c_str(), path.c_str(), profile.c_str());
}

// ConfigSave skládá sekce v paměti a každou zapíše jedním voláním, jen když se změnila.
// Jednotlivé WritePrivateProfileStringW soubor pokaždé otevřou a přepíšou (81 klíčů = 0,6 s).
static std::map<std::wstring, std::wstring>* g_batch = nullptr;
static std::map<std::wstring, std::wstring> g_written;

static void PutStr(const wchar_t* sec, const wchar_t* key, const std::wstring& v) {
    if (g_batch) {
        std::wstring& s = (*g_batch)[sec];
        s += key;
        s += L'=';
        s += v;
        s += L'\0';
        return;
    }
    WritePrivateProfileStringW(sec, key, v.c_str(), ConfigPath().c_str());
}
static void PutInt(const wchar_t* sec, const wchar_t* key, int v) {
    PutStr(sec, key, std::to_wstring(v));
}

static const wchar_t* kHkNames[kModeCount] = { L"Fixed", L"Area", L"Window", L"Desktop", L"Last" };
static const wchar_t kHkDefault[kModeCount] = { L'F', L'A', L'W', L'D', L'L' };
static const wchar_t* kToolNames[kToolCount] = { L"Ruler", L"Loupe", L"Picker", L"WinInfo" };
static const wchar_t kToolDefault[kToolCount] = { L'R', L'Z', L'C', L'I' };
static const wchar_t* kSoundNames[kSoundCount] = { L"Copy", L"Paste", L"Save", L"Error" };

void ConfigLoad() {
    std::wstring path = ConfigPath();
    // Výchozí složka a název snímku podle jazyka rozhraní (jazyk se nastavuje až po načtení).
    int langMode = std::clamp(GetInt(L"General", L"Language", 0), 0, 2);
    bool en = langMode == 2 || (langMode == 0 && LangSystem() == Lang::En);
    PWSTR pics = nullptr;
    std::wstring defDir;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Pictures, 0, nullptr, &pics))) {
        defDir = std::wstring(pics) + (en ? L"\\Screenshots" : L"\\Snímky");
        CoTaskMemFree(pics);
    }
    Config& c = g_cfg;
    c.fixedW = std::clamp(GetInt(L"Capture", L"FixedWidth", 640), 1, 30000);
    c.fixedH = std::clamp(GetInt(L"Capture", L"FixedHeight", 420), 1, 30000);
    c.hideBefore = GetInt(L"Capture", L"HideBefore", 1) != 0;
    c.restoreAfter = GetInt(L"Capture", L"RestoreAfter", 1) != 0;
    c.autoCopy = GetInt(L"Capture", L"AutoCopy", 1) != 0;
    c.delayMs = std::clamp(GetInt(L"Capture", L"DelayMs", 200), 0, 10000);
    c.lastMode = (Mode)std::clamp(GetInt(L"Capture", L"LastMode", 1), 0, kModeCount - 1);
    c.lastRect.left = GetInt(L"Capture", L"LastLeft", 0);
    c.lastRect.top = GetInt(L"Capture", L"LastTop", 0);
    c.lastRect.right = GetInt(L"Capture", L"LastRight", 0);
    c.lastRect.bottom = GetInt(L"Capture", L"LastBottom", 0);
    c.firstRunDone = GetInt(L"General", L"FirstRunDone", 0) != 0;
    // Do dokončení prvního spuštění se automaticky neukládá (nastavení z verze 0.1.0 se nepřebírá).
    c.autoSave = c.firstRunDone && GetInt(L"Save", L"AutoSave", 0) != 0;
    c.saveDir = GetStr(L"Save", L"Folder", defDir);
    if (PathIsRelativeW(c.saveDir.c_str())) c.saveDir = defDir;   // relativní by se vztahovala k náhodné pracovní složce
    if (c.saveDir != defDir && !Trusted(L"Save", L"Folder", c.saveDir)) {
        if (c.firstRunDone) {   // jinak se na složku ptá první spuštění
            c.askDir = c.saveDir;
            c.askAutoSave = c.autoSave;
        }
        c.saveDir = defDir;
        c.autoSave = false;
    }
    c.format = GetStr(L"Save", L"Format", L"png");
    c.jpegQuality = std::clamp(GetInt(L"Save", L"JpegQuality", 90), 1, 100);
    c.namePattern = GetStr(L"Save", L"NamePattern", en ? L"screenshot-{date}-{time}" : L"snimek-{datum}-{cas}");
    c.startHidden = GetInt(L"General", L"StartHidden", 0) != 0;
    for (int i = 0; i < kModeCount; ++i) {
        std::wstring k = kHkNames[i];
        c.hk[i].mods = (UINT)GetInt(L"Hotkeys", (k + L"Mods").c_str(), MOD_CONTROL | MOD_SHIFT);
        c.hk[i].vk = (UINT)GetInt(L"Hotkeys", (k + L"Key").c_str(), kHkDefault[i]);
        c.hk[i].active = GetInt(L"Hotkeys", (k + L"Active").c_str(), 1) != 0;
    }
    c.themeMode = std::clamp(GetInt(L"General", L"Theme", 0), 0, 2);
    c.langMode = std::clamp(GetInt(L"General", L"Language", 0), 0, 2);
    c.railMode = (Mode)std::clamp(GetInt(L"Capture", L"RailMode", 1), 0, kModeCount - 1);
    c.captureDelaySec = std::clamp(GetInt(L"Capture", L"DelaySec", 0), 0, 60);
    c.fixedSizes = GetStr(L"Capture", L"FixedSizes", c.fixedSizes);
    c.undoDepth = std::clamp(GetInt(L"General", L"UndoDepth", 10), 0, 100);
    c.winRect = { GetInt(L"Window", L"Left", 0), GetInt(L"Window", L"Top", 0), GetInt(L"Window", L"Right", 0), GetInt(L"Window", L"Bottom", 0) };
    c.winMax = GetInt(L"Window", L"Maximized", 0) != 0;
    c.zoomFit = GetInt(L"Window", L"ZoomFit", 1) != 0;
    c.zoom = std::clamp(GetInt(L"Window", L"Zoom", 100), 10, 2000);
    c.showToolbar = GetInt(L"View", L"Toolbar", 1) != 0;
    c.showPill = GetInt(L"View", L"ImageBar", 1) != 0;
    c.showRail = GetInt(L"View", L"CapturePanel", 1) != 0;
    c.showStatus = GetInt(L"View", L"StatusBar", 1) != 0;
    c.selLoupe = GetInt(L"Capture", L"SelLoupe", 1) != 0;
    c.selLoupePx = std::clamp(GetInt(L"Capture", L"SelLoupePx", 11) | 1, 5, 41);
    c.markCursor = GetInt(L"Capture", L"MarkCursor", 0) != 0;
    for (int i = 0; i < kToolCount; ++i) {
        std::wstring k = kToolNames[i];
        c.toolHk[i].mods = (UINT)GetInt(L"Hotkeys", (k + L"Mods").c_str(), MOD_CONTROL | MOD_ALT);
        c.toolHk[i].vk = (UINT)GetInt(L"Hotkeys", (k + L"Key").c_str(), kToolDefault[i]);
        c.toolHk[i].active = GetInt(L"Hotkeys", (k + L"Active").c_str(), 1) != 0;
    }
    const Config def;
    int depth = GetInt(L"Save", L"ColorDepth", def.colorDepth);
    c.colorDepth = (depth == 1 || depth == 4 || depth == 8 || depth == 15 || depth == 16 || depth == 32) ? depth : 24;
    c.transparentPick = std::clamp(GetInt(L"Save", L"Transparent", 0), 0, 5);
    c.confirmOverwrite = GetInt(L"Save", L"ConfirmOverwrite", 1) != 0;
    c.autoPrint = GetInt(L"Save", L"AutoPrint", 0) != 0;
    c.askName = GetInt(L"Save", L"AskName", 0) != 0;
    c.numbered = GetInt(L"Save", L"Numbered", 0) != 0;
    c.numFrom = std::clamp(GetInt(L"Save", L"NumFrom", def.numFrom), 0, 999999);
    c.numTo = std::clamp(GetInt(L"Save", L"NumTo", def.numTo), c.numFrom, 999999);
    c.dateSuffix = GetInt(L"Save", L"DateSuffix", 0) != 0;
    c.dateFormat = GetStr(L"Save", L"DateFormat", def.dateFormat);
    c.trayAlways = GetInt(L"General", L"TrayAlways", 1) != 0;
    c.minToTray = GetInt(L"General", L"MinimizeToTray", 0) != 0;
    c.closeToTray = GetInt(L"General", L"CloseToTray", 1) != 0;
    c.warnHkConflict = GetInt(L"Hotkeys", L"WarnConflicts", 1) != 0;
    c.updateCheck = GetInt(L"Update", L"Check", 0) != 0;
    c.updateAsked = GetInt(L"Update", L"Asked", 0) != 0;
    c.updateLastCheck = _wtoi64(GetStr(L"Update", L"LastCheck", L"0").c_str());
    // Ručně upravené hodnoty se nepoužijí: jen platná verze, jinak prázdné.
    int v[3];
    c.updateLatest = GetStr(L"Update", L"Latest", L"");
    if (!UpdateParseVersion(c.updateLatest, v)) c.updateLatest.clear();
    c.updateNotified = GetStr(L"Update", L"Notified", L"");
    if (!UpdateParseVersion(c.updateNotified, v)) c.updateNotified.clear();
    c.canvasColor = (COLORREF)GetInt(L"General", L"CanvasColor", 0) & 0x00FFFFFF;
    c.soundsOn = GetInt(L"Sounds", L"Enabled", 1) != 0;
    for (int i = 0; i < kSoundCount; ++i) {
        std::wstring k = kSoundNames[i];
        c.soundMode[i] = std::clamp(GetInt(L"Sounds", (k + L"Mode").c_str(), 1), 0, 2);
        c.soundFile[i] = GetStr(L"Sounds", (k + L"File").c_str(), L"");
        if (!c.soundFile[i].empty() && PathIsRelativeW(c.soundFile[i].c_str())) c.soundFile[i].clear();
        if (!Trusted(L"Sounds", k + L"File", c.soundFile[i])) {   // zůstane systémový zvuk
            c.soundFile[i].clear();
            c.soundMode[i] = std::min(c.soundMode[i], 1);
        }
    }
}

static void ConfigSaveKeys() {
    const Config& c = g_cfg;
    PutInt(L"Capture", L"FixedWidth", c.fixedW);
    PutInt(L"Capture", L"FixedHeight", c.fixedH);
    PutInt(L"Capture", L"HideBefore", c.hideBefore);
    PutInt(L"Capture", L"RestoreAfter", c.restoreAfter);
    PutInt(L"Capture", L"AutoCopy", c.autoCopy);
    PutInt(L"Capture", L"DelayMs", c.delayMs);
    PutInt(L"Capture", L"LastMode", (int)c.lastMode);
    PutInt(L"Capture", L"LastLeft", c.lastRect.left);
    PutInt(L"Capture", L"LastTop", c.lastRect.top);
    PutInt(L"Capture", L"LastRight", c.lastRect.right);
    PutInt(L"Capture", L"LastBottom", c.lastRect.bottom);
    const bool ask = !c.askDir.empty();   // dotaz ještě čeká na odpověď: v souboru zůstává původní nastavení
    PutInt(L"Save", L"AutoSave", ask ? c.askAutoSave : c.autoSave);
    PutStr(L"Save", L"Folder", ask ? c.askDir : c.saveDir);
    PutStr(L"Save", L"Format", c.format);
    PutInt(L"Save", L"JpegQuality", c.jpegQuality);
    PutStr(L"Save", L"NamePattern", c.namePattern);
    PutInt(L"General", L"StartHidden", c.startHidden);
    PutInt(L"General", L"FirstRunDone", c.firstRunDone);
    for (int i = 0; i < kModeCount; ++i) {
        std::wstring k = kHkNames[i];
        PutInt(L"Hotkeys", (k + L"Mods").c_str(), (int)c.hk[i].mods);
        PutInt(L"Hotkeys", (k + L"Key").c_str(), (int)c.hk[i].vk);
        PutInt(L"Hotkeys", (k + L"Active").c_str(), c.hk[i].active);
    }
    PutInt(L"General", L"Theme", c.themeMode);
    PutInt(L"General", L"Language", c.langMode);
    PutInt(L"Capture", L"RailMode", (int)c.railMode);
    PutInt(L"Capture", L"DelaySec", c.captureDelaySec);
    PutStr(L"Capture", L"FixedSizes", c.fixedSizes);
    PutInt(L"General", L"UndoDepth", c.undoDepth);
    if (!IsRectEmpty(&c.winRect)) {
        PutInt(L"Window", L"Left", c.winRect.left);
        PutInt(L"Window", L"Top", c.winRect.top);
        PutInt(L"Window", L"Right", c.winRect.right);
        PutInt(L"Window", L"Bottom", c.winRect.bottom);
        PutInt(L"Window", L"Maximized", c.winMax);
    }
    PutInt(L"Window", L"ZoomFit", c.zoomFit);
    PutInt(L"Window", L"Zoom", c.zoom);
    PutInt(L"View", L"Toolbar", c.showToolbar);
    PutInt(L"View", L"ImageBar", c.showPill);
    PutInt(L"View", L"CapturePanel", c.showRail);
    PutInt(L"View", L"StatusBar", c.showStatus);
    PutInt(L"Capture", L"SelLoupe", c.selLoupe);
    PutInt(L"Capture", L"SelLoupePx", c.selLoupePx);
    PutInt(L"Capture", L"MarkCursor", c.markCursor);
    for (int i = 0; i < kToolCount; ++i) {
        std::wstring k = kToolNames[i];
        PutInt(L"Hotkeys", (k + L"Mods").c_str(), (int)c.toolHk[i].mods);
        PutInt(L"Hotkeys", (k + L"Key").c_str(), (int)c.toolHk[i].vk);
        PutInt(L"Hotkeys", (k + L"Active").c_str(), c.toolHk[i].active);
    }
    PutInt(L"Save", L"ColorDepth", c.colorDepth);
    PutInt(L"Save", L"Transparent", c.transparentPick);
    PutInt(L"Save", L"ConfirmOverwrite", c.confirmOverwrite);
    PutInt(L"Save", L"AutoPrint", c.autoPrint);
    PutInt(L"Save", L"AskName", c.askName);
    PutInt(L"Save", L"Numbered", c.numbered);
    PutInt(L"Save", L"NumFrom", c.numFrom);
    PutInt(L"Save", L"NumTo", c.numTo);
    PutInt(L"Save", L"DateSuffix", c.dateSuffix);
    PutStr(L"Save", L"DateFormat", c.dateFormat);
    PutInt(L"General", L"TrayAlways", c.trayAlways);
    PutInt(L"General", L"MinimizeToTray", c.minToTray);
    PutInt(L"General", L"CloseToTray", c.closeToTray);
    PutInt(L"Hotkeys", L"WarnConflicts", c.warnHkConflict);
    PutInt(L"Update", L"Check", c.updateCheck);
    PutInt(L"Update", L"Asked", c.updateAsked);
    PutStr(L"Update", L"LastCheck", std::to_wstring(c.updateLastCheck));
    PutStr(L"Update", L"Latest", c.updateLatest);
    PutStr(L"Update", L"Notified", c.updateNotified);
    PutInt(L"General", L"CanvasColor", (int)(c.canvasColor & 0x00FFFFFF));
    PutInt(L"Sounds", L"Enabled", c.soundsOn);
    for (int i = 0; i < kSoundCount; ++i) {
        std::wstring k = kSoundNames[i];
        PutInt(L"Sounds", (k + L"Mode").c_str(), c.soundMode[i]);
        PutStr(L"Sounds", (k + L"File").c_str(), c.soundFile[i]);
    }
}

void ConfigSave() {
    std::wstring path = ConfigPath();
    EnsureUnicodeIni(path);
    std::map<std::wstring, std::wstring> batch;
    g_batch = &batch;
    ConfigSaveKeys();
    g_batch = nullptr;
    // Cesty v g_cfg uživatel vybral, nebo už byly důvěryhodné.
    Trust(L"Save", L"Folder", g_cfg.saveDir);
    for (int i = 0; i < kSoundCount; ++i) Trust(L"Sounds", std::wstring(kSoundNames[i]) + L"File", g_cfg.soundFile[i]);
    for (auto& [sec, body] : batch) {
        auto it = g_written.find(sec);
        if (it != g_written.end() && it->second == body) continue;   // beze změny: soubor se nepřepisuje
        std::wstring z = body + L'\0';
        if (WritePrivateProfileSectionW(sec.c_str(), z.c_str(), path.c_str())) g_written[sec] = body;
    }
}
