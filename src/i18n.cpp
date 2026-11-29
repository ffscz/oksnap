#include "app.h"
#include "i18n.h"
#include <set>
#include <string_view>
#include <unordered_map>

namespace {

Lang g_lang = Lang::Cs;

struct Pair { const wchar_t* cs; const wchar_t* en; };
const Pair kEn[] = {
#include "i18n_en.inc"
};

const std::unordered_map<std::wstring_view, const wchar_t*>& EnMap() {
    static const std::unordered_map<std::wstring_view, const wchar_t*> m = [] {
        std::unordered_map<std::wstring_view, const wchar_t*> r;
        r.reserve(_countof(kEn));
        for (const Pair& p : kEn) r.emplace(p.cs, p.en);
        return r;
    }();
    return m;
}

#ifdef OKSNAP_TESTHOOKS
// Kontrola úplnosti překladu, jen testovací build: OKSNAP_I18NCHECK=cesta k logu, každý chybějící text jednou.
void LogMissing(const wchar_t* cs) {
    static std::wstring path = [] {
        wchar_t buf[MAX_PATH]{};
        return GetEnvironmentVariableW(L"OKSNAP_I18NCHECK", buf, MAX_PATH) ? std::wstring(buf) : std::wstring();
    }();
    if (path.empty()) return;
    static std::set<std::wstring> seen;
    if (!seen.insert(cs).second) return;
    HANDLE h = CreateFileW(path.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return;
    std::wstring line = std::wstring(cs) + L"\n";
    int n = WideCharToMultiByte(CP_UTF8, 0, line.c_str(), (int)line.size(), nullptr, 0, nullptr, nullptr);
    std::string u((size_t)n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, line.c_str(), (int)line.size(), u.data(), n, nullptr, nullptr);
    DWORD w = 0;
    WriteFile(h, u.data(), (DWORD)u.size(), &w, nullptr);
    CloseHandle(h);
}
#endif

}  // namespace

void LangSet(Lang l) { g_lang = l; }
Lang LangGet() { return g_lang; }

Lang LangSystem() {
    WORD prim = PRIMARYLANGID(GetUserDefaultUILanguage());
    return prim == LANG_CZECH || prim == LANG_SLOVAK ? Lang::Cs : Lang::En;
}

const wchar_t* T(const wchar_t* cs) {
    if (g_lang == Lang::Cs || !cs || !*cs) return cs;
    const auto& m = EnMap();
    auto it = m.find(cs);
    if (it != m.end()) return it->second;
#ifdef OKSNAP_TESTHOOKS
    LogMissing(cs);
#endif
    return cs;
}
