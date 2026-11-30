// Okno Nastavení podle návrhu navrh-ui\Nastaveni.dc.html: karty vlevo, volby v kartičkách vpravo,
// dole OK, Zrušit a Použít. Úpravy se dělají v kopii nastavení a do g_cfg se zapíšou až po OK nebo Použít.
#include "settings.h"
#include "i18n.h"
#include "ui.h"
#include "sounds.h"
#include <shlobj.h>
#include <shobjidl.h>
#include <commdlg.h>
#include <map>
#include <set>

namespace {

constexpr wchar_t kTopClass[] = L"OKSnapSettings";
constexpr wchar_t kPaneClass[] = L"OKSnapSettingsPane";
constexpr wchar_t kRunKey[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";

enum Page { PGeneral, PCapture, PSave, PSizes, PKeys, PLook, PSound, PCount };
const wchar_t* kPageNames[PCount] = { L"Obecné", L"Zachycení", L"Ukládání a tisk", L"Pevné velikosti",
                                      L"Klávesové zkratky", L"Vzhled", L"Zvuky" };
const wchar_t* kIcoKeys = L"r:2 5 16 10 1.5|p:M5 8h1M8 8h1M11 8h1M14 8h1M6 12h8";
const wchar_t* kIcoLook = L"p:M10 3a7 7 0 1 0 0 14V3z|c:10 10 7";
const wchar_t* kIcoSound = L"p:M3 8v4h3l4 3V5L6 8z|p:M13 7.5a3.5 3.5 0 0 1 0 5M15 5a7 7 0 0 1 0 10";

constexpr int kHkCount = kModeCount + kToolCount;
const wchar_t* kHkNames[kHkCount] = { L"Pevný obdélník", L"Libovolná oblast", L"Okno nebo nabídka", L"Celá plocha",
                                      L"Opakovat poslední", L"Pravítko", L"Lupa", L"Kapátko", L"Informace o okně" };
const wchar_t* kSoundNames[kSoundCount] = { L"Kopírování do schránky", L"Vložení ze schránky", L"Uložení", L"Chyba" };

enum : UINT {
    ID_OK = 1, ID_CANCEL = 2, ID_APPLY = 3,
    ID_NAV = 10,   // + Page
    ID_STARTUP = 100, ID_STARTHIDDEN, ID_TRAYALWAYS, ID_MINTRAY, ID_CLOSETRAY, ID_CONFIRMOW, ID_UNDO,
    ID_HIDEBEFORE, ID_RESTORE, ID_DELAY, ID_AUTOCOPY, ID_SELLOUPE, ID_MARKCURSOR,
    ID_AUTOSAVE, ID_BROWSE, ID_ASKNAME, ID_NUMBERED, ID_DATESUF, ID_FORMAT, ID_DEPTH, ID_TRANSP, ID_AUTOPRINT,
    ID_SIZE_ADD, ID_SIZE_RESET, ID_WARNHK, ID_LANG, ID_THEME, ID_CANVAS, ID_CANVAS_PICK, ID_SOUNDS, ID_UPDATES,
    ID_SIZE_UP = 300, ID_SIZE_DEL = 400,   // + index
    ID_HK_CHANGE = 500, ID_HK_TOGGLE = 520,
    ID_SND_MODE = 600, ID_SND_PLAY = 620,
    ED_NAME = 700, ED_NUMFROM, ED_NUMTO, ED_DATEFMT, ED_QUALITY, ED_W, ED_H,
};
constexpr int kMaxSizes = 99;

struct Card { RECT rc; std::wstring label, desc; bool dis, warn; int textRight; };
struct TextItem { RECT rc; std::wstring t; int px, weight; COLORREF c; UINT fl; };
struct Outline { RECT rc; std::wstring t; bool dis; };
struct EditFrame { RECT rc; UINT id; };
struct Chip { RECT rc; std::wstring t; bool live, dis; };
struct FocusItem { HWND owner; UINT id; HWND edit; };

struct State {
    HWND owner = nullptr, top = nullptr, pane = nullptr, probe = nullptr;
    void (*onApply)() = nullptr;
    Config d;
    int page = 0;
    bool done = false;
    bool startup = false, startupOrig = false;
    Widgets tw, pw;
    std::vector<Outline> topOutlines;
    std::vector<Card> cards;
    std::vector<TextItem> texts;
    std::vector<Outline> outlines;
    std::vector<EditFrame> frames;
    std::vector<Chip> chips;
    RECT slider{}, swatch{};
    bool sliderDis = false, sliderDrag = false;
    std::map<UINT, HWND> edits;
    std::set<UINT> usedEdits;
    int editDpi = 0;
    bool settingText = false;
    int scrollY = 0, contentH = 0;
    int building = 0;
    bool again = false;
    int capture = -1;
    std::wstring captureMsg;
    std::wstring conflict[kHkCount];
    std::vector<std::pair<int, int>> sizes;
    std::wstring addW, addH;
    std::map<std::wstring, bool> dirOk;   // výsledek skutečné zkoušky zápisu
    std::vector<FocusItem> navFocus, paneFocus, footFocus;
    size_t cardFocusStart = 0;
    FocusItem focusKey{};
    bool kbFocus = false;
    HBRUSH fieldBrush = nullptr;
    COLORREF fieldColor = CLR_INVALID;
};
State* g = nullptr;

// --- Pomocné funkce ---------------------------------------------------------------

HotKey& Slot(Config& c, int i) { return i < kModeCount ? c.hk[i] : c.toolHk[i - kModeCount]; }
bool SameKey(const HotKey& a, const HotKey& b) { return (a.mods & 0xF) == (b.mods & 0xF) && a.vk == b.vk; }

std::wstring HkText(const HotKey& k) {
    if (!k.vk) return T(L"Nenastaveno");
    std::wstring s;
    if (k.mods & MOD_CONTROL) s += L"Ctrl+";
    if (k.mods & MOD_ALT) s += L"Alt+";
    if (k.mods & MOD_SHIFT) s += L"Shift+";
    if (k.vk >= VK_F1 && k.vk <= VK_F24) s += FormatW(L"F%u", k.vk - VK_F1 + 1);
    else if (k.vk == VK_SNAPSHOT) s += L"PrtScn";
    else s += (wchar_t)k.vk;
    return s;
}

std::wstring ExePath() { return ModulePath(); }

bool StartupGet() {
    wchar_t buf[2048];
    DWORD sz = sizeof buf;
    return RegGetValueW(HKEY_CURRENT_USER, kRunKey, APP_NAME, RRF_RT_REG_SZ, nullptr, buf, &sz) == ERROR_SUCCESS && buf[0];
}

void StartupSet(bool on) {
    if (on) {
        std::wstring v = L"\"" + ExePath() + L"\" --hidden";
        RegSetKeyValueW(HKEY_CURRENT_USER, kRunKey, APP_NAME, REG_SZ, v.c_str(), (DWORD)((v.size() + 1) * sizeof(wchar_t)));
    } else {
        RegDeleteKeyValueW(HKEY_CURRENT_USER, kRunKey, APP_NAME);
    }
}

bool Exists(const std::wstring& p) { return GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES; }

// Skutečná zkouška: složku vytvořit a zapsat do ní (ochrana složek ve Windows zápis zakáže i s právy).
bool UsableDirReal(const std::wstring& dir) {
    if (dir.empty()) return false;
    auto it = g->dirOk.find(dir);
    if (it != g->dirOk.end() && it->second) return true;
    SHCreateDirectoryExW(nullptr, dir.c_str(), nullptr);
    bool ok = Exists(dir) && DirWritable(dir);
    g->dirOk[dir] = ok;
    return ok;
}

// Odhad pro popisek bez vytváření složky: zkouší zápis do nejbližší existující nadřazené složky.
bool DirLooksUsable(const std::wstring& dir) {
    if (dir.empty()) return false;
    auto it = g->dirOk.find(dir);
    if (it != g->dirOk.end()) return it->second;
    std::wstring p = dir;
    while (!p.empty() && !Exists(p)) {
        size_t k = p.find_last_of(L'\\');
        if (k == std::wstring::npos || k < 2) return false;
        p.resize(k);
    }
    auto it2 = g->dirOk.find(p);
    bool ok = it2 != g->dirOk.end() ? it2->second : DirWritable(p);
    g->dirOk[p] = ok;
    if (p == dir) g->dirOk[dir] = ok;
    return ok;
}

std::wstring PickFolder(HWND owner, const std::wstring& start, const wchar_t* title) {
    std::wstring out;
    IFileOpenDialog* dlg = nullptr;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dlg)))) return out;
    DWORD opt = 0;
    dlg->GetOptions(&opt);
    dlg->SetOptions(opt | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM);
    dlg->SetTitle(title);
    dlg->SetOkButtonLabel(T(L"Ukládat sem"));
    IShellItem* cur = nullptr;
    if (!start.empty() && Exists(start) && SUCCEEDED(SHCreateItemFromParsingName(start.c_str(), nullptr, IID_PPV_ARGS(&cur)))) {
        dlg->SetFolder(cur);
        cur->Release();
    }
    if (SUCCEEDED(dlg->Show(owner))) {
        IShellItem* it = nullptr;
        if (SUCCEEDED(dlg->GetResult(&it))) {
            PWSTR p = nullptr;
            if (SUCCEEDED(it->GetDisplayName(SIGDN_FILESYSPATH, &p))) {
                out = p;
                CoTaskMemFree(p);
            }
            it->Release();
        }
    }
    dlg->Release();
    return out;
}

std::wstring PickWav(HWND owner, const std::wstring& start) {
    std::wstring out;
    IFileOpenDialog* dlg = nullptr;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dlg)))) return out;
    COMDLG_FILTERSPEC types[] = { { T(L"Zvuky WAV"), L"*.wav" } };
    dlg->SetFileTypes(1, types);
    dlg->SetTitle(T(L"Vyberte zvuk .wav"));
    DWORD opt = 0;
    dlg->GetOptions(&opt);
    dlg->SetOptions(opt | FOS_FORCEFILESYSTEM | FOS_FILEMUSTEXIST);
    if (!start.empty()) {
        size_t k = start.find_last_of(L'\\');
        IShellItem* cur = nullptr;
        if (k != std::wstring::npos &&
            SUCCEEDED(SHCreateItemFromParsingName(start.substr(0, k).c_str(), nullptr, IID_PPV_ARGS(&cur)))) {
            dlg->SetFolder(cur);
            cur->Release();
        }
    }
    if (SUCCEEDED(dlg->Show(owner))) {
        IShellItem* it = nullptr;
        if (SUCCEEDED(dlg->GetResult(&it))) {
            PWSTR p = nullptr;
            if (SUCCEEDED(it->GetDisplayName(SIGDN_FILESYSPATH, &p))) {
                out = p;
                CoTaskMemFree(p);
            }
            it->Release();
        }
    }
    dlg->Release();
    return out;
}

std::vector<std::pair<int, int>> ParseSizes(const std::wstring& s) {
    std::vector<std::pair<int, int>> v;
    size_t i = 0;
    while (i < s.size()) {
        size_t e = s.find(L',', i);
        if (e == std::wstring::npos) e = s.size();
        std::wstring t = s.substr(i, e - i);
        int w = 0, h = 0;
        if (ParseWxH(t.c_str(), w, h) && w > 0 && h > 0 && w <= 30000 && h <= 30000 &&
            (int)v.size() < kMaxSizes)
            v.push_back({ w, h });
        i = e + 1;
    }
    return v;
}

std::wstring SerializeSizes(const std::vector<std::pair<int, int>>& v) {
    std::wstring s;
    for (auto& p : v) s += (s.empty() ? L"" : L",") + FormatW(L"%dx%d", p.first, p.second);
    return s;
}

std::wstring UndoText(int n) {
    if (n <= 0) return T(L"Vypnuto");
    if (n == 1) return T(L"1 krok");
    if (n <= 4) return FormatW(T(L"%d kroky"), n);
    return FormatW(T(L"%d kroků"), n);
}

struct FmtItem { const wchar_t* key; const wchar_t* label; };
const FmtItem kFormats[] = { { L"png", L"PNG" }, { L"jpg", L"JPEG" }, { L"bmp", L"BMP" }, { L"gif", L"GIF" }, { L"tif", L"TIFF" } };
struct DepthItem { int depth; const wchar_t* label; };
const DepthItem kDepths[] = {
    { 1, L"1 bit (černobíle)" }, { 4, L"4 bit (16 barev)" }, { 8, L"8 bit (256 barev)" },
    { 15, L"15 bit (32 768 barev)" }, { 16, L"16 bit (65 536 barev)" }, { 24, L"24 bit" },
    { 32, L"32 bit s alfa kanálem" } };
const wchar_t* kTransp[] = { L"Žádná", L"Pixel vlevo nahoře", L"Pixel vpravo nahoře", L"Pixel vlevo dole",
                             L"Pixel vpravo dole", L"Pixel uprostřed" };
// Názvy jazyků se nepřekládají (každý ve svém jazyce), jen volba „podle Windows“.
std::wstring LangText(int m) { return m == 1 ? L"Čeština" : m == 2 ? L"English" : T(L"Podle Windows"); }
const wchar_t* kThemes[] = { L"Podle Windows", L"Světlý", L"Tmavý" };
const int kSoundOrder[] = { 1, 2, 0 };   // pořadí v nabídce: vestavěný, vlastní, žádný
const wchar_t* SoundModeText(int m) { return m == 0 ? T(L"Žádný") : m == 2 ? T(L"Vlastní soubor .wav") : T(L"Vestavěný"); }

std::wstring FormatLabel(const std::wstring& f) {
    std::wstring e = ExtForFormat(f);
    for (auto& it : kFormats) if (e == it.key) return it.label;
    return L"PNG";
}
std::wstring DepthLabel(int dpt) {
    for (auto& it : kDepths) if (it.depth == dpt) return T(it.label);
    return L"24 bit";
}
bool TranspAllowed(const std::wstring& f) { std::wstring e = ExtForFormat(f); return e == L"png" || e == L"gif"; }

std::wstring FileNameOf(const std::wstring& p) {
    size_t k = p.find_last_of(L'\\');
    return k == std::wstring::npos ? p : p.substr(k + 1);
}

HBRUSH FieldBrush() {
    COLORREF c = Pal().field;
    if (!g->fieldBrush || g->fieldColor != c) {
        if (g->fieldBrush) DeleteObject(g->fieldBrush);
        g->fieldBrush = CreateSolidBrush(c);
        g->fieldColor = c;
    }
    return g->fieldBrush;
}

// --- Zkratky ----------------------------------------------------------------------

bool IsOwnHotkey(const HotKey& k) {
    // Zkratky uložené v g_cfg má zaregistrované hlavní okno, ty se berou jako volné.
    for (int i = 0; i < kHkCount; ++i) {
        const HotKey& o = Slot(g_cfg, i);
        if (o.active && SameKey(o, k)) return true;
    }
    return false;
}

void CheckConflicts() {
    for (int i = 0; i < kHkCount; ++i) {
        g->conflict[i].clear();
        const HotKey& k = Slot(g->d, i);
        if (!k.active || !k.vk) continue;
        for (int j = 0; j < kHkCount; ++j) {
            if (j != i && Slot(g->d, j).active && SameKey(Slot(g->d, j), k)) {
                g->conflict[i] = std::wstring(T(L"Stejnou zkratku má také: ")) + T(kHkNames[j]);
                break;
            }
        }
        if (!g->conflict[i].empty() || IsOwnHotkey(k) || !g->probe) continue;
        int id = 0xB000 + i;
        if (RegisterHotKey(g->probe, id, (k.mods & 0xF) | MOD_NOREPEAT, k.vk)) UnregisterHotKey(g->probe, id);
        else g->conflict[i] = T(L"Zkratku už používá jiná aplikace");
    }
}

// --- Rozvržení obsahu -------------------------------------------------------------

struct Lay { int dpi = 96, x0 = 0, x1 = 0, y = 0, rx = 0, cy = 0; };
Lay L;
int S(int v) { return Sx(v, L.dpi); }

void AddFocus(UINT id) { g->paneFocus.push_back({ g->pane, id, nullptr }); }

void EndCard() {
    if (g->cards.empty()) return;
    g->cards.back().textRight = L.rx;
    // Ovládací prvky karty se přidávají zprava doleva, Tab má jít zleva doprava.
    std::reverse(g->paneFocus.begin() + (std::ptrdiff_t)g->cardFocusStart, g->paneFocus.end());
}

void Heading(const std::wstring& t) {
    g->texts.push_back({ { L.x0 + S(4), L.y, L.x1, L.y + S(36) }, t, 20, FW_SEMIBOLD, Pal().text, DT_LEFT | DT_VCENTER | DT_SINGLELINE });
    L.y += S(36) + S(4);
}

void Intro(const std::wstring& t) {
    g->texts.push_back({ { L.x0 + S(4), L.y, L.x1, L.y + S(20) }, t, 13, FW_NORMAL, Pal().muted, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS });
    L.y += S(20) + S(10);
}

void CardRow(const std::wstring& label, const std::wstring& desc, bool dis = false, bool warn = false) {
    EndCard();
    int h = S(desc.empty() ? 56 : 64);
    RECT rc{ L.x0, L.y, L.x1, L.y + h };
    g->cards.push_back({ rc, label, desc, dis, warn, rc.right });
    g->cardFocusStart = g->paneFocus.size();
    L.y += h + S(6);
    L.rx = rc.right - S(16);
    L.cy = (rc.top + rc.bottom) / 2;
}

RECT Take(int w, int h) {
    RECT r{ L.rx - w, L.cy - h / 2, L.rx, L.cy - h / 2 + h };
    L.rx -= w + S(12);
    return r;
}

void Toggle(UINT id, bool on, bool dis = false) {
    // Přepínač se kreslí od levého okraje + 10 px a je 32 px široký.
    RECT r{ L.rx - S(42), L.cy - S(16), L.rx + S(10), L.cy + S(16) };
    L.rx -= S(42) + S(12);
    Btn b;
    b.id = id;
    b.kind = BtnKind::Toggle;
    b.on = on;
    b.disabled = dis;
    b.rc = r;
    g->pw.Add(b);
    if (!dis) AddFocus(id);
}

void Drop(UINT id, const std::wstring& value, int w, bool dis = false) {
    Btn b;
    b.id = id;
    b.kind = BtnKind::Dropdown;
    b.hint = value;
    b.textPx = 14;
    b.disabled = dis;
    b.rc = Take(w, S(32));
    g->pw.Add(b);
    if (!dis) AddFocus(id);
}

void Button(UINT id, const std::wstring& text, bool dis = false) {
    HDC dc = GetDC(g->pane);
    int tw = MeasureText(dc, UiFont(13, FW_NORMAL, L.dpi), text).cx;
    ReleaseDC(g->pane, dc);
    Btn b;
    b.id = id;
    b.kind = BtnKind::Tool;
    b.disabled = dis;
    b.rc = Take(std::max(S(72), tw + S(24)), S(32));
    g->pw.Add(b);
    g->outlines.push_back({ b.rc, text, dis });
    if (!dis) AddFocus(id);
}

void PrimaryButton(UINT id, const std::wstring& text, const wchar_t* icon) {
    HDC dc = GetDC(g->pane);
    int tw = MeasureText(dc, UiFont(14, FW_SEMIBOLD, L.dpi), text).cx;
    ReleaseDC(g->pane, dc);
    Btn b;
    b.id = id;
    b.kind = BtnKind::Primary;
    b.icon = icon;
    b.text = text;
    b.rc = Take(tw + S(18 + 8 + 28), S(32));
    g->pw.Add(b);
    AddFocus(id);
}

void InlineText(const std::wstring& t, bool dis) {
    HDC dc = GetDC(g->pane);
    int tw = MeasureText(dc, UiFont(14, FW_NORMAL, L.dpi), t).cx;
    ReleaseDC(g->pane, dc);
    RECT r = Take(tw, S(20));
    L.rx += S(4);   // popisek patří k poli vpravo
    g->texts.push_back({ r, t, 14, FW_NORMAL, dis ? Pal().disabled : Pal().muted, DT_LEFT | DT_VCENTER | DT_SINGLELINE });
}

void ChipBox(const std::wstring& t, bool live, bool dis) {
    HDC dc = GetDC(g->pane);
    int tw = MeasureText(dc, UiFont(13, FW_SEMIBOLD, L.dpi), t).cx;
    ReleaseDC(g->pane, dc);
    g->chips.push_back({ Take(std::max(S(120), tw + S(20)), S(28)), t, live, dis });
}

void EditBox(UINT id, const std::wstring& text, int w, bool number, bool dis = false) {
    RECT fr = Take(w, S(32));
    g->frames.push_back({ fr, id });
    int eh = S(20);
    RECT in{ fr.left + S(10), fr.top + (S(32) - eh) / 2, fr.right - S(10), fr.top + (S(32) - eh) / 2 + eh };
    HWND e;
    auto it = g->edits.find(id);
    if (it == g->edits.end()) {
        g->settingText = true;
        e = CreateWindowExW(0, L"EDIT", text.c_str(), WS_CHILD | WS_TABSTOP | ES_AUTOHSCROLL | (number ? ES_NUMBER : 0),
                            in.left, in.top, in.right - in.left, in.bottom - in.top, g->pane, (HMENU)(UINT_PTR)id,
                            GetModuleHandleW(nullptr), nullptr);
        g->settingText = false;
        if (!e) return;
        SendMessageW(e, WM_SETFONT, (WPARAM)UiFont(14, FW_NORMAL, L.dpi), FALSE);
        SendMessageW(e, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN, 0);
        SendMessageW(e, EM_SETLIMITTEXT, number ? 6 : 200, 0);
        UiThemeControl(e);
        g->edits[id] = e;
    } else {
        e = it->second;
    }
    SetWindowPos(e, nullptr, in.left, in.top, in.right - in.left, in.bottom - in.top, SWP_NOZORDER | SWP_NOACTIVATE | SWP_SHOWWINDOW);
    if ((IsWindowEnabled(e) != FALSE) == dis) EnableWindow(e, !dis);
    g->usedEdits.insert(id);
    if (!dis) g->paneFocus.push_back({ g->pane, id, e });
}

void SliderBox(int w, bool dis) {
    g->slider = Take(w, S(32));
    g->sliderDis = dis;
}

void SwatchBox(UINT id) {
    Btn b;
    b.id = id;
    b.kind = BtnKind::Tool;
    b.tip = T(L"Vybrat barvu");
    b.rc = Take(S(32), S(32));
    g->pw.Add(b);
    g->swatch = b.rc;
    AddFocus(id);
}

void SetEditText(UINT id, const std::wstring& t) {
    auto it = g->edits.find(id);
    if (it == g->edits.end()) return;
    g->settingText = true;
    SetWindowTextW(it->second, t.c_str());
    g->settingText = false;
}

std::wstring EditText(HWND e) {
    int n = GetWindowTextLengthW(e);
    std::wstring s((size_t)n + 1, L'\0');
    GetWindowTextW(e, s.data(), n + 1);
    s.resize((size_t)n);
    return s;
}

// --- Obsah karet ------------------------------------------------------------------

void BuildGeneral() {
    Config& d = g->d;
    Heading(T(kPageNames[PGeneral]));
    CardRow(T(L"Jazyk (Language)"), T(L"Změna se projeví po restartu aplikace"));
    Drop(ID_LANG, LangText(d.langMode), S(180));
    CardRow(T(L"Spouštět s Windows"), L"");
    Toggle(ID_STARTUP, g->startup);
    CardRow(T(L"Spustit minimalizovaně"), T(L"Po spuštění jen ikona v oznamovací oblasti"));
    Toggle(ID_STARTHIDDEN, d.startHidden);
    CardRow(T(L"Vždy zobrazit ikonu v oznamovací oblasti"), L"");
    Toggle(ID_TRAYALWAYS, d.trayAlways);
    CardRow(T(L"Minimalizovat do oznamovací oblasti"), T(L"Tlačítko minimalizace schová okno k ikoně"));
    Toggle(ID_MINTRAY, d.minToTray);
    CardRow(T(L"Zavřít křížkem do oznamovací oblasti"), T(L"Jinak křížek aplikaci ukončí"));
    Toggle(ID_CLOSETRAY, d.closeToTray);
    CardRow(T(L"Upozorňovat na nové verze"), T(L"Jednou týdně dotaz na GitHub, nic dalšího se\u00A0neodesílá"));
    Toggle(ID_UPDATES, d.updateCheck);
    CardRow(T(L"Potvrdit přepsání souboru"), T(L"Když soubor s daným názvem už existuje"));
    Toggle(ID_CONFIRMOW, d.confirmOverwrite);
    CardRow(T(L"Počet kroků Zpět"), L"");
    Drop(ID_UNDO, UndoText(d.undoDepth), S(180));
}

void BuildCapture() {
    Config& d = g->d;
    Heading(T(kPageNames[PCapture]));
    CardRow(T(L"Skrýt OKSnap před zachycením"), L"");
    Toggle(ID_HIDEBEFORE, d.hideBefore);
    CardRow(T(L"Obnovit OKSnap po zachycení"), L"");
    Toggle(ID_RESTORE, d.restoreAfter);
    CardRow(T(L"Prodleva před zachycením"), T(L"Na pomalejších počítačích nastavte víc"));
    Drop(ID_DELAY, FormatW(L"%d ms", d.delayMs), S(180));
    CardRow(T(L"Automaticky kopírovat do schránky"), L"");
    Toggle(ID_AUTOCOPY, d.autoCopy);
    CardRow(T(L"Lupa u kurzoru při výběru"), T(L"Během výběru ji přepíná F6, zvětšení mění plus a minus"));
    Toggle(ID_SELLOUPE, d.selLoupe);
    CardRow(T(L"Ukázat polohu kurzoru v náhledu snímku"), T(L"Značka tam, kde byl kurzor při zachycení"));
    Toggle(ID_MARKCURSOR, d.markCursor);
}

void BuildSave() {
    Config& d = g->d;
    Heading(T(kPageNames[PSave]));
    CardRow(T(L"Automatické ukládání"), T(L"Každý snímek se uloží bez dotazu"));
    Toggle(ID_AUTOSAVE, d.autoSave);
    bool usable = DirLooksUsable(d.saveDir);
    std::wstring folderDesc = d.saveDir.empty() ? T(L"Složka není vybraná")
                              : usable ? d.saveDir : T(L"Sem Windows nedovolí ukládat: ") + d.saveDir;
    CardRow(T(L"Složka"), folderDesc, false, !usable && !d.saveDir.empty());
    Button(ID_BROWSE, T(L"Procházet"));
    CardRow(T(L"Ptát se na název u každého snímku"), T(L"Jen při automatickém ukládání"), !d.autoSave);
    Toggle(ID_ASKNAME, d.askName, !d.autoSave);
    CardRow(T(L"Název souboru"), T(L"Například ") + AutoNamePreview(d) + T(L", {datum} a {cas} se doplní"));
    EditBox(ED_NAME, d.namePattern, S(240), false);
    CardRow(T(L"Číslovat soubory"), T(L"Číslo za názvem, obsazená čísla se přeskočí"));
    Toggle(ID_NUMBERED, d.numbered);
    EditBox(ED_NUMTO, std::to_wstring(d.numTo), S(80), true, !d.numbered);
    InlineText(T(L"do"), !d.numbered);
    EditBox(ED_NUMFROM, std::to_wstring(d.numFrom), S(80), true, !d.numbered);
    InlineText(T(L"od"), !d.numbered);
    CardRow(T(L"Přidat datum a čas"), T(L"yyyy rok, mm měsíc, dd den, hh hodina, nn minuta, ss sekunda"));
    Toggle(ID_DATESUF, d.dateSuffix);
    EditBox(ED_DATEFMT, d.dateFormat, S(200), false, !d.dateSuffix);
    CardRow(T(L"Formát"), L"");
    Drop(ID_FORMAT, FormatLabel(d.format), S(180));
    CardRow(T(L"Kvalita JPEG"), T(L"Vyšší kvalita znamená větší soubor"));
    EditBox(ED_QUALITY, std::to_wstring(d.jpegQuality), S(64), true);
    SliderBox(S(180), false);
    CardRow(T(L"Barevná hloubka"), T(L"Co zvolený formát neumí, nejde vybrat"));
    Drop(ID_DEPTH, DepthLabel(d.colorDepth), S(220));
    bool tr = TranspAllowed(d.format);
    CardRow(T(L"Průhledná barva"), T(L"Barva vybraného pixelu bude průhledná, jen PNG a GIF"), !tr);
    Drop(ID_TRANSP, T(kTransp[std::clamp(d.transparentPick, 0, 5)]), S(220), !tr);
    CardRow(T(L"Automaticky tisknout"), T(L"Každý nový snímek se pošle na výchozí tiskárnu"));
    Toggle(ID_AUTOPRINT, d.autoPrint);
}

void BuildSizes() {
    Heading(T(kPageNames[PSizes]));
    Intro(T(L"Velikosti pro režim Pevný obdélník v pořadí, jak se nabízejí."));
    for (size_t i = 0; i < g->sizes.size(); ++i) {
        CardRow(FormatW(L"%d × %d", g->sizes[i].first, g->sizes[i].second), L"");
        Button(ID_SIZE_DEL + (UINT)i, T(L"Smazat"));
        Button(ID_SIZE_UP + (UINT)i, T(L"Nahoru"), i == 0);
    }
    CardRow(T(L"Nová velikost"), T(L"Šířka a výška v pixelech"));
    PrimaryButton(ID_SIZE_ADD, T(L"Přidat"), Ico::Plus);
    EditBox(ED_H, g->addH, S(80), true);
    InlineText(L"×", false);
    EditBox(ED_W, g->addW, S(80), true);
    CardRow(T(L"Výchozí seznam"), L"");
    Button(ID_SIZE_RESET, T(L"Obnovit výchozí"));
}

void BuildKeys() {
    Heading(T(kPageNames[PKeys]));
    Intro(T(L"Platí v celém systému, i když je okno OKSnap skryté."));
    for (int i = 0; i < kHkCount; ++i) {
        const HotKey& k = Slot(g->d, i);
        bool live = g->capture == i;
        std::wstring desc = live ? (g->captureMsg.empty() ? T(L"Stiskněte novou zkratku, Esc zruší") : g->captureMsg) : g->conflict[i];
        bool warn = live ? !g->captureMsg.empty() : !g->conflict[i].empty();
        CardRow(T(kHkNames[i]), desc, false, warn);
        Toggle(ID_HK_TOGGLE + (UINT)i, k.active);
        Button(ID_HK_CHANGE + (UINT)i, live ? T(L"Zrušit") : T(L"Změnit"));
        ChipBox(live ? T(L"Stiskněte zkratku") : HkText(k), live, !k.active);
    }
    L.y += S(6);
    CardRow(T(L"Při spuštění upozornit na kolize zkratek"), L"");
    Toggle(ID_WARNHK, g->d.warnHkConflict);
}

void BuildLook() {
    Config& d = g->d;
    Heading(T(kPageNames[PLook]));
    CardRow(T(L"Motiv"), L"");
    Drop(ID_THEME, T(kThemes[std::clamp(d.themeMode, 0, 2)]), S(180));
    bool custom = d.canvasColor != 0;
    CardRow(T(L"Pozadí plátna"), custom ? FormatW(L"RGB %d, %d, %d", GetRValue(d.canvasColor), GetGValue(d.canvasColor), GetBValue(d.canvasColor)) : L"");
    Drop(ID_CANVAS, custom ? T(L"Vlastní barva") : T(L"Podle motivu"), S(180));
    if (custom) SwatchBox(ID_CANVAS_PICK);
}

void BuildSound() {
    Config& d = g->d;
    Heading(T(kPageNames[PSound]));
    CardRow(T(L"Přehrávat zvuky"), L"");
    Toggle(ID_SOUNDS, d.soundsOn);
    for (int i = 0; i < kSoundCount; ++i) {
        bool dis = !d.soundsOn;
        std::wstring desc = d.soundMode[i] == 2 ? T(L"Soubor: ") + FileNameOf(d.soundFile[i]) : L"";
        CardRow(T(kSoundNames[i]), desc, dis);
        Button(ID_SND_PLAY + (UINT)i, T(L"Přehrát"), dis || d.soundMode[i] == 0);
        Drop(ID_SND_MODE + (UINT)i, SoundModeText(d.soundMode[i]), S(200), dis);
    }
}

void BuildOnce() {
    RECT cr;
    GetClientRect(g->pane, &cr);
    L = Lay{};
    L.dpi = (int)GetDpiForWindow(g->pane);
    L.x0 = S(12);
    L.x1 = std::max(L.x0 + S(200), (int)cr.right - S(20));
    L.y = S(8) - g->scrollY;
    g->pw.Clear();
    g->cards.clear();
    g->texts.clear();
    g->outlines.clear();
    g->frames.clear();
    g->chips.clear();
    g->paneFocus.clear();
    g->cardFocusStart = 0;
    g->slider = g->swatch = RECT{};
    g->usedEdits.clear();
    if (g->editDpi != L.dpi) {
        for (auto& e : g->edits) SendMessageW(e.second, WM_SETFONT, (WPARAM)UiFont(14, FW_NORMAL, L.dpi), FALSE);
        g->editDpi = L.dpi;
    }
    switch (g->page) {
    case PGeneral: BuildGeneral(); break;
    case PCapture: BuildCapture(); break;
    case PSave: BuildSave(); break;
    case PSizes: BuildSizes(); break;
    case PKeys: BuildKeys(); break;
    case PLook: BuildLook(); break;
    default: BuildSound(); break;
    }
    EndCard();
    g->contentH = L.y + g->scrollY + S(24);
    for (auto it = g->edits.begin(); it != g->edits.end();) {
        if (g->usedEdits.count(it->first)) { ++it; continue; }
        if (GetFocus() == it->second) SetFocus(g->pane);
        DestroyWindow(it->second);
        it = g->edits.erase(it);
    }
    int maxY = std::max(0, g->contentH - (int)cr.bottom);
    if (g->scrollY > maxY) {
        g->scrollY = maxY;
        g->again = true;
    }
    SCROLLINFO si{ sizeof si, SIF_RANGE | SIF_PAGE | SIF_POS, 0, std::max(0, g->contentH - 1), (UINT)std::max(0L, cr.bottom), g->scrollY, 0 };
    SetScrollInfo(g->pane, SB_VERT, &si, TRUE);
    g->pw.SyncTooltips();
    InvalidateRect(g->pane, nullptr, FALSE);
}

void Build() {
    if (!g || !g->pane) return;
    if (g->building) { g->again = true; return; }
    g->building = 1;
    int n = 0;
    do {
        g->again = false;
        BuildOnce();
    } while (g->again && ++n < 3);
    g->building = 0;
}

void BuildTop() {
    RECT cr;
    GetClientRect(g->top, &cr);
    int dpi = (int)GetDpiForWindow(g->top);
    auto T = [dpi](int v) { return Sx(v, dpi); };
    g->tw.Clear();
    g->topOutlines.clear();
    g->navFocus.clear();
    g->footFocus.clear();
    const wchar_t* icons[PCount] = { Ico::Settings, Ico::App, Ico::Save, Ico::Fixed, kIcoKeys, kIcoLook, kIcoSound };
    int navW = T(240), footH = T(64);
    for (int p = 0; p < PCount; ++p) {
        Btn b;
        b.id = ID_NAV + p;
        b.kind = BtnKind::Mode;
        b.icon = icons[p];
        b.text = ::T(kPageNames[p]);
        b.selected = p == g->page;
        b.rc = { T(12), T(8) + p * T(42), navW - T(12), T(8) + p * T(42) + T(40) };
        g->tw.Add(b);
        g->navFocus.push_back({ g->top, b.id, nullptr });
    }
    int bw = T(104), bh = T(32), by = cr.bottom - footH + (footH - bh) / 2;
    int x = cr.right - T(24);
    RECT rApply{ x - bw, by, x, by + bh };
    x -= bw + T(8);
    RECT rCancel{ x - bw, by, x, by + bh };
    x -= bw + T(8);
    RECT rOk{ x - bw, by, x, by + bh };
    Btn ok;
    ok.id = ID_OK;
    ok.kind = BtnKind::Primary;
    ok.icon = Ico::Check;
    ok.text = L"OK";
    ok.rc = rOk;
    g->tw.Add(ok);
    Btn c;
    c.id = ID_CANCEL;
    c.kind = BtnKind::Tool;
    c.rc = rCancel;
    g->tw.Add(c);
    Btn a = c;
    a.id = ID_APPLY;
    a.rc = rApply;
    g->tw.Add(a);
    g->topOutlines.push_back({ rCancel, ::T(L"Zrušit"), false });
    g->topOutlines.push_back({ rApply, ::T(L"Použít"), false });
    g->footFocus = { { g->top, ID_OK, nullptr }, { g->top, ID_CANCEL, nullptr }, { g->top, ID_APPLY, nullptr } };
    g->tw.SyncTooltips();
    if (g->pane) MoveWindow(g->pane, navW, 0, std::max(0L, cr.right - navW), std::max(0L, cr.bottom - footH), TRUE);
    InvalidateRect(g->top, nullptr, FALSE);
}

// --- Kreslení ---------------------------------------------------------------------

void PaintFocusRing(HDC dc, Widgets& w, HWND owner, int dpi) {
    if (!g->kbFocus || g->focusKey.owner != owner || GetFocus() != owner) return;
    Btn* b = w.Find(g->focusKey.id);
    if (!b) return;
    RECT r = b->rc;
    InflateRect(&r, Sx(2, dpi), Sx(2, dpi));
    StrokeRound(dc, r, (float)Sx(7, dpi), Pal().text, (float)Sx(2, dpi));
}

void PaintOutlines(HDC dc, const std::vector<Outline>& v, int dpi, bool fill) {
    const Palette& P = Pal();
    for (auto& o : v) {
        if (fill) {
            FillRound(dc, o.rc, (float)Sx(4, dpi), P.field);
        } else {
            StrokeRound(dc, o.rc, (float)Sx(4, dpi), P.fieldLine, (float)Sx(1, dpi));
            DrawTextIn(dc, UiFont(13, FW_NORMAL, dpi), o.dis ? P.disabled : P.text, o.t, o.rc, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        }
    }
}

void PaintPane(HDC dc, const RECT& rc) {
    const Palette& P = Pal();
    int dpi = (int)GetDpiForWindow(g->pane);
    auto T = [dpi](int v) { return Sx(v, dpi); };
    FillRect2(dc, rc, P.bg);
    for (auto& c : g->cards) {
        FillRound(dc, c.rc, (float)T(6), P.surface);
        StrokeRound(dc, c.rc, (float)T(6), P.line, (float)T(1));
        int cy = (c.rc.top + c.rc.bottom) / 2;
        COLORREF lc = c.dis ? P.disabled : P.text;
        if (c.desc.empty()) {
            RECT lr{ c.rc.left + T(16), c.rc.top, c.textRight, c.rc.bottom };
            DrawTextIn(dc, UiFont(14, FW_NORMAL, dpi), lc, c.label, lr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        } else {
            RECT lr{ c.rc.left + T(16), cy - T(20), c.textRight, cy };
            DrawTextIn(dc, UiFont(14, FW_NORMAL, dpi), lc, c.label, lr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
            RECT dr{ c.rc.left + T(16), cy + T(1), c.textRight, cy + T(18) };
            COLORREF dcl = c.warn ? P.warn : (c.dis ? P.disabled : P.muted);
            DrawTextIn(dc, UiFont(12, FW_NORMAL, dpi), dcl, c.desc, dr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_PATH_ELLIPSIS);
        }
    }
    for (auto& t : g->texts) DrawTextIn(dc, UiFont(t.px, t.weight, dpi), t.c, t.t, t.rc, t.fl);
    HWND foc = GetFocus();
    for (auto& f : g->frames) {
        auto it = g->edits.find(f.id);
        HWND e = it == g->edits.end() ? nullptr : it->second;
        bool focused = e && foc == e;
        FillRound(dc, f.rc, (float)T(4), P.field);
        StrokeRound(dc, f.rc, (float)T(4), P.fieldLine, (float)T(1));
        int lh = focused ? T(2) : T(1);
        RECT b{ f.rc.left + T(3), f.rc.bottom - lh, f.rc.right - T(3), f.rc.bottom };
        if (!e || IsWindowEnabled(e)) FillRect2(dc, b, focused ? P.accent : P.fieldBottom);
    }
    for (auto& ch : g->chips) {
        FillRound(dc, ch.rc, (float)T(4), P.bg);
        StrokeRound(dc, ch.rc, (float)T(4), ch.live ? P.accent : P.fieldLine, (float)T(ch.live ? 2 : 1));
        DrawTextIn(dc, UiFont(13, FW_SEMIBOLD, dpi), ch.dis ? P.disabled : (ch.live ? P.accentText : P.text), ch.t, ch.rc,
                   DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    }
    if (!IsRectEmpty(&g->slider)) {
        RECT s = g->slider;
        int l = s.left + T(10), r = s.right - T(10), cy = (s.top + s.bottom) / 2;
        int pos = l + (int)((double)(std::clamp(g->d.jpegQuality, 1, 100) - 1) / 99.0 * (r - l) + 0.5);
        RECT track{ l, cy - T(2), r, cy + T(2) };
        FillRound(dc, track, (float)T(2), P.fieldBottom);
        RECT done{ l, cy - T(2), pos, cy + T(2) };
        if (pos > l) FillRound(dc, done, (float)T(2), g->sliderDis ? P.disabled : P.accent);
        RECT knob{ pos - T(10), cy - T(10), pos + T(10), cy + T(10) };
        FillRound(dc, knob, (float)T(10), P.surface);
        StrokeRound(dc, knob, (float)T(10), P.fieldLine, (float)T(1));
        RECT inner{ pos - T(6), cy - T(6), pos + T(6), cy + T(6) };
        FillRound(dc, inner, (float)T(6), g->sliderDis ? P.disabled : P.accent);
    }
    PaintOutlines(dc, g->outlines, dpi, true);
    g->pw.Paint(dc, dpi, rc);
    PaintOutlines(dc, g->outlines, dpi, false);
    if (!IsRectEmpty(&g->swatch)) {
        FillRound(dc, g->swatch, (float)T(4), g->d.canvasColor ? g->d.canvasColor : P.canvas);
        StrokeRound(dc, g->swatch, (float)T(4), P.muted, (float)T(1));
    }
    PaintFocusRing(dc, g->pw, g->pane, dpi);
}

void PaintTop(HDC dc, const RECT& rc) {
    const Palette& P = Pal();
    int dpi = (int)GetDpiForWindow(g->top);
    FillRect2(dc, rc, P.bg);
    RECT line{ 0, rc.bottom - Sx(64, dpi), rc.right, rc.bottom - Sx(64, dpi) + 1 };
    FillRect2(dc, line, P.line);
    PaintOutlines(dc, g->topOutlines, dpi, true);
    g->tw.Paint(dc, dpi, rc);
    PaintOutlines(dc, g->topOutlines, dpi, false);
    PaintFocusRing(dc, g->tw, g->top, dpi);
}

template <class F>
void DoubleBuffered(HWND h, F paint) {
    PAINTSTRUCT ps;
    HDC dc = BeginPaint(h, &ps);
    RECT rc;
    GetClientRect(h, &rc);
    HDC mem = CreateCompatibleDC(dc);
    HBITMAP bb = CreateCompatibleBitmap(dc, std::max(1L, rc.right), std::max(1L, rc.bottom));
    HGDIOBJ ob = SelectObject(mem, bb);
    paint(mem, rc);
    BitBlt(dc, 0, 0, rc.right, rc.bottom, mem, 0, 0, SRCCOPY);
    SelectObject(mem, ob);
    DeleteObject(bb);
    DeleteDC(mem);
    EndPaint(h, &ps);
}

// --- Akce -------------------------------------------------------------------------

int PopupChoice(UINT btnId, const std::vector<std::wstring>& items, int checked, const std::vector<bool>& grayed = {}) {
    Btn* b = g->pw.Find(btnId);
    if (!b) return -1;
    POINT pt{ b->rc.left, b->rc.bottom + Sx(2, (int)GetDpiForWindow(g->pane)) };
    ClientToScreen(g->pane, &pt);
    HMENU m = CreatePopupMenu();
    for (size_t i = 0; i < items.size(); ++i) {
        UINT fl = MF_STRING | ((int)i == checked ? MF_CHECKED : 0) | (i < grayed.size() && grayed[i] ? MF_GRAYED : 0);
        AppendMenuW(m, fl, i + 1, items[i].c_str());
    }
    int r = (int)TrackPopupMenu(m, TPM_RETURNCMD | TPM_LEFTALIGN | TPM_TOPALIGN | TPM_NONOTIFY, pt.x, pt.y, 0, g->pane, nullptr);
    DestroyMenu(m);
    return r - 1;
}

bool Browse() {
    std::wstring start = g->d.saveDir;
    const wchar_t* title = T(L"Kam ukládat snímky");
    for (;;) {
        std::wstring dir = PickFolder(g->top, start, title);
        if (dir.empty()) return false;
        if (UsableDirReal(dir)) {
            g->d.saveDir = dir;
            return true;
        }
        std::wstring msg = T(L"Do složky\n") + dir + T(L"\nWindows nedovolí ukládat (chrání ji například ochrana složek).\n\nVyberte prosím jinou\u00A0složku.");
        MessageBoxW(g->top, msg.c_str(), T(L"Nastavení"), MB_OK | MB_ICONWARNING);
        start = dir;
        title = T(L"Do této složky Windows nedovolí ukládat, vyberte prosím jinou");
    }
}

bool PickColor() {
    static COLORREF custom[16] = {};
    CHOOSECOLORW cc{ sizeof cc };
    cc.hwndOwner = g->top;
    cc.rgbResult = g->d.canvasColor ? g->d.canvasColor : Pal().canvas;
    cc.lpCustColors = custom;
    cc.Flags = CC_FULLOPEN | CC_RGBINIT;
    if (!ChooseColorW(&cc)) return false;
    g->d.canvasColor = cc.rgbResult ? cc.rgbResult : RGB(1, 1, 1);
    return true;
}

void SetCaptured(UINT mods, UINT vk) {
    if (g->capture < 0) return;
    HotKey& k = Slot(g->d, g->capture);
    k.mods = mods & 0xF;
    k.vk = vk;
    k.active = true;
    g->capture = -1;
    g->captureMsg.clear();
    CheckConflicts();
    Build();
}

void CancelCapture() {
    if (g->capture < 0) return;
    g->capture = -1;
    g->captureMsg.clear();
    Build();
}

void OnCaptureKey(UINT vk) {
    switch (vk) {
    case VK_SHIFT: case VK_CONTROL: case VK_MENU: case VK_LSHIFT: case VK_RSHIFT: case VK_LCONTROL:
    case VK_RCONTROL: case VK_LMENU: case VK_RMENU: case VK_LWIN: case VK_RWIN: return;
    default: break;
    }
    UINT mods = 0;
    if (GetKeyState(VK_CONTROL) & 0x8000) mods |= MOD_CONTROL;
    if (GetKeyState(VK_MENU) & 0x8000) mods |= MOD_ALT;
    if (GetKeyState(VK_SHIFT) & 0x8000) mods |= MOD_SHIFT;
    if (vk == VK_ESCAPE && !mods) { CancelCapture(); return; }
    bool fkey = vk >= VK_F1 && vk <= VK_F24;
    bool okKey = (vk >= 'A' && vk <= 'Z') || (vk >= '0' && vk <= '9') || fkey || vk == VK_SNAPSHOT;
    if (!okKey || (!mods && !fkey && vk != VK_SNAPSHOT)) {
        g->captureMsg = T(L"Použijte Ctrl, Alt nebo Shift s písmenem či číslicí, nebo F1 až F24");
        Build();
        return;
    }
    SetCaptured(mods, vk);
}

void Retheme() {
    UiApplyWindowTheme(g->top);
    UiThemeControl(g->pane);
    for (auto& e : g->edits) UiThemeControl(e.second);
    g->tw.SyncTooltips();
    g->pw.SyncTooltips();
    RedrawWindow(g->top, nullptr, nullptr, RDW_INVALIDATE | RDW_FRAME | RDW_ALLCHILDREN);
}

void SwitchPage(int p) {
    p = std::clamp(p, 0, PCount - 1);
    if (p == g->page) return;
    g->capture = -1;
    g->captureMsg.clear();
    SetFocus(g->pane);
    for (auto& e : g->edits) DestroyWindow(e.second);
    g->edits.clear();
    g->page = p;
    g->scrollY = 0;
    g->focusKey = {};
    if (p == PKeys) CheckConflicts();
    BuildTop();
    Build();
}

bool Apply() {
    Config& d = g->d;
    d.jpegQuality = std::clamp(d.jpegQuality, 1, 100);
    d.numFrom = std::clamp(d.numFrom, 0, 999999);
    d.numTo = std::clamp(d.numTo, d.numFrom, 999999);
    SetEditText(ED_QUALITY, std::to_wstring(d.jpegQuality));
    SetEditText(ED_NUMFROM, std::to_wstring(d.numFrom));
    SetEditText(ED_NUMTO, std::to_wstring(d.numTo));
    if (d.dateFormat.empty()) d.dateFormat = Config{}.dateFormat;
    if (d.autoSave && !UsableDirReal(d.saveDir)) {
        std::wstring msg = d.saveDir.empty()
            ? std::wstring(T(L"Automatické ukládání potřebuje složku. Vyberte ji v kartě Ukládání a tisk, nebo automatické ukládání\u00A0vypněte."))
            : T(L"Do složky\n") + d.saveDir + T(L"\nWindows nedovolí ukládat.\n\nVyberte v kartě Ukládání a tisk jinou složku, nebo automatické ukládání\u00A0vypněte.");
        MessageBoxW(g->top, msg.c_str(), T(L"Nastavení"), MB_OK | MB_ICONWARNING);
        SwitchPage(PSave);
        return false;
    }
    d.fixedSizes = g->sizes.empty() ? Config{}.fixedSizes : SerializeSizes(g->sizes);
    if (g->sizes.empty()) g->sizes = ParseSizes(d.fixedSizes);
    // Hodnoty, které mezitím mohlo změnit hlavní okno (zachycení běží i při otevřeném Nastavení).
    Config n = d;
    n.lastRect = g_cfg.lastRect;
    n.lastMode = g_cfg.lastMode;
    n.railMode = g_cfg.railMode;
    n.captureDelaySec = g_cfg.captureDelaySec;
    n.fixedW = g_cfg.fixedW;
    n.fixedH = g_cfg.fixedH;
    n.firstRunDone = g_cfg.firstRunDone;
    // Kontrola nové verze běží na pozadí a mezitím mohla tyto hodnoty změnit.
    n.updateAsked = g_cfg.updateAsked || n.updateCheck != g_cfg.updateCheck;
    n.updateLastCheck = g_cfg.updateLastCheck;
    n.updateLatest = g_cfg.updateLatest;
    n.updateNotified = g_cfg.updateNotified;
    bool langChanged = n.langMode != g_cfg.langMode;
    g_cfg = n;
    ConfigSave();
    if (g->startup || g->startup != g->startupOrig) StartupSet(g->startup);
    g->startupOrig = g->startup;
    UiSetThemeMode(g_cfg.themeMode);
    if (g->onApply) g->onApply();
    if (langChanged) {
        // Text v cílovém jazyce: uživatel si právě vybral jazyk, kterému rozumí.
        Lang to = g_cfg.langMode == 1 ? Lang::Cs : g_cfg.langMode == 2 ? Lang::En : LangSystem();
        bool en = to == Lang::En;
        g_restartRequested = MessageBoxW(g->top,
            en ? L"The language changes after the app restarts. Restart now?" : L"Jazyk se změní po restartu aplikace. Restartovat teď?",
            APP_NAME, MB_YESNO | MB_ICONQUESTION) == IDYES;
        if (g_restartRequested) PostMessageW(g->top, WM_CLOSE, 0, 0);
    }
    Retheme();
    CheckConflicts();
    BuildTop();
    Build();
    return true;
}

void OnCmd(UINT id) {
    Config& d = g->d;
    if (id >= ID_NAV && id < ID_NAV + (UINT)PCount) { SwitchPage((int)(id - ID_NAV)); return; }
    switch (id) {
    case 0: return;
    case ID_OK: if (Apply()) g->done = true; return;
    case ID_CANCEL: g->done = true; return;
    case ID_APPLY: Apply(); return;
    case ID_STARTUP: g->startup = !g->startup; break;
    case ID_STARTHIDDEN: d.startHidden = !d.startHidden; break;
    case ID_TRAYALWAYS: d.trayAlways = !d.trayAlways; break;
    case ID_MINTRAY: d.minToTray = !d.minToTray; break;
    case ID_CLOSETRAY: d.closeToTray = !d.closeToTray; break;
    case ID_UPDATES: d.updateCheck = !d.updateCheck; break;
    case ID_CONFIRMOW: d.confirmOverwrite = !d.confirmOverwrite; break;
    case ID_UNDO: {
        std::vector<int> v = { 5, 10, 20, 50, 100 };
        if (std::find(v.begin(), v.end(), d.undoDepth) == v.end()) { v.push_back(d.undoDepth); std::sort(v.begin(), v.end()); }
        std::vector<std::wstring> t;
        int cur = -1;
        for (size_t i = 0; i < v.size(); ++i) { t.push_back(UndoText(v[i])); if (v[i] == d.undoDepth) cur = (int)i; }
        int r = PopupChoice(id, t, cur);
        if (r >= 0) d.undoDepth = v[(size_t)r];
        break;
    }
    case ID_HIDEBEFORE: d.hideBefore = !d.hideBefore; break;
    case ID_RESTORE: d.restoreAfter = !d.restoreAfter; break;
    case ID_DELAY: {
        std::vector<int> v = { 0, 100, 200, 300, 500, 1000, 2000 };
        if (std::find(v.begin(), v.end(), d.delayMs) == v.end()) { v.push_back(d.delayMs); std::sort(v.begin(), v.end()); }
        std::vector<std::wstring> t;
        int cur = -1;
        for (size_t i = 0; i < v.size(); ++i) { t.push_back(FormatW(L"%d ms", v[i])); if (v[i] == d.delayMs) cur = (int)i; }
        int r = PopupChoice(id, t, cur);
        if (r >= 0) d.delayMs = v[(size_t)r];
        break;
    }
    case ID_AUTOCOPY: d.autoCopy = !d.autoCopy; break;
    case ID_SELLOUPE: d.selLoupe = !d.selLoupe; break;
    case ID_MARKCURSOR: d.markCursor = !d.markCursor; break;
    case ID_AUTOSAVE:
        if (d.autoSave) d.autoSave = false;
        else if (DirLooksUsable(d.saveDir) || Browse()) d.autoSave = true;
        break;
    case ID_BROWSE: Browse(); break;
    case ID_ASKNAME: d.askName = !d.askName; break;
    case ID_NUMBERED: d.numbered = !d.numbered; break;
    case ID_DATESUF: d.dateSuffix = !d.dateSuffix; break;
    case ID_FORMAT: {
        std::vector<std::wstring> t;
        int cur = 0;
        for (size_t i = 0; i < _countof(kFormats); ++i) { t.push_back(kFormats[i].label); if (ExtForFormat(d.format) == kFormats[i].key) cur = (int)i; }
        int r = PopupChoice(id, t, cur);
        if (r >= 0) {
            d.format = kFormats[r].key;
            if (!FormatSupportsDepth(d.format, d.colorDepth)) d.colorDepth = d.format == L"gif" ? 8 : 24;
        }
        break;
    }
    case ID_DEPTH: {
        std::vector<std::wstring> t;
        std::vector<bool> gray;
        int cur = -1;
        for (size_t i = 0; i < _countof(kDepths); ++i) {
            t.push_back(T(kDepths[i].label));
            gray.push_back(!FormatSupportsDepth(d.format, kDepths[i].depth));
            if (kDepths[i].depth == d.colorDepth) cur = (int)i;
        }
        int r = PopupChoice(id, t, cur, gray);
        if (r >= 0 && !gray[(size_t)r]) d.colorDepth = kDepths[r].depth;
        break;
    }
    case ID_TRANSP: {
        std::vector<std::wstring> t;
        for (const wchar_t* s : kTransp) t.push_back(T(s));
        int r = PopupChoice(id, t, d.transparentPick);
        if (r >= 0) d.transparentPick = r;
        break;
    }
    case ID_AUTOPRINT: d.autoPrint = !d.autoPrint; break;
    case ID_SIZE_ADD: {
        int w = _wtoi(g->addW.c_str()), h = _wtoi(g->addH.c_str());
        if (w < 1 || h < 1 || w > 30000 || h > 30000) {
            MessageBoxW(g->top, T(L"Zadejte šířku i výšku od 1 do 30 000 pixelů."), T(L"Nastavení"), MB_OK | MB_ICONINFORMATION);
            auto it = g->edits.find(w < 1 || w > 30000 ? ED_W : ED_H);
            if (it != g->edits.end()) SetFocus(it->second);
            return;
        }
        std::pair<int, int> p{ w, h };
        if (std::find(g->sizes.begin(), g->sizes.end(), p) == g->sizes.end() && (int)g->sizes.size() < kMaxSizes) g->sizes.push_back(p);
        g->addW.clear();
        g->addH.clear();
        SetEditText(ED_W, L"");
        SetEditText(ED_H, L"");
        break;
    }
    case ID_SIZE_RESET: g->sizes = ParseSizes(Config{}.fixedSizes); break;
    case ID_WARNHK: d.warnHkConflict = !d.warnHkConflict; break;
    case ID_LANG: {
        int r = PopupChoice(id, { LangText(0), LangText(1), LangText(2) }, d.langMode);
        if (r >= 0) d.langMode = r;
        break;
    }
    case ID_THEME: {
        std::vector<std::wstring> t;
        for (const wchar_t* s : kThemes) t.push_back(T(s));
        int r = PopupChoice(id, t, d.themeMode);
        if (r >= 0) d.themeMode = r;
        break;
    }
    case ID_CANVAS: {
        int r = PopupChoice(id, { T(L"Podle motivu"), T(L"Vlastní barva…") }, d.canvasColor ? 1 : 0);
        if (r == 0) d.canvasColor = 0;
        else if (r == 1) PickColor();
        break;
    }
    case ID_CANVAS_PICK: PickColor(); break;
    case ID_SOUNDS: d.soundsOn = !d.soundsOn; break;
    default:
        if (id >= ID_SIZE_UP && id < ID_SIZE_UP + kMaxSizes) {
            size_t i = id - ID_SIZE_UP;
            if (i > 0 && i < g->sizes.size()) std::swap(g->sizes[i], g->sizes[i - 1]);
        } else if (id >= ID_SIZE_DEL && id < ID_SIZE_DEL + kMaxSizes) {
            size_t i = id - ID_SIZE_DEL;
            if (i < g->sizes.size()) g->sizes.erase(g->sizes.begin() + (std::ptrdiff_t)i);
            g->focusKey = {};
        } else if (id >= ID_HK_CHANGE && id < ID_HK_CHANGE + kHkCount) {
            int i = (int)(id - ID_HK_CHANGE);
            g->captureMsg.clear();
            g->capture = g->capture == i ? -1 : i;
            SetFocus(g->pane);
        } else if (id >= ID_HK_TOGGLE && id < ID_HK_TOGGLE + kHkCount) {
            int i = (int)(id - ID_HK_TOGGLE);
            if (g->capture == i) g->capture = -1;
            HotKey& k = Slot(d, i);
            k.active = !k.active;
            CheckConflicts();
        } else if (id >= ID_SND_MODE && id < ID_SND_MODE + kSoundCount) {
            int i = (int)(id - ID_SND_MODE);
            std::vector<std::wstring> t;
            int cur = 0;
            for (int k = 0; k < 3; ++k) { t.push_back(SoundModeText(kSoundOrder[k])); if (kSoundOrder[k] == d.soundMode[i]) cur = k; }
            int r = PopupChoice(id, t, cur);
            if (r < 0) break;
            int mode = kSoundOrder[r];
            if (mode == 2) {
                std::wstring f = PickWav(g->top, d.soundFile[i]);
                if (f.empty()) break;
                d.soundFile[i] = f;
            }
            d.soundMode[i] = mode;
        } else if (id >= ID_SND_PLAY && id < ID_SND_PLAY + kSoundCount) {
            int i = (int)(id - ID_SND_PLAY);
            PreviewUiSound((UiSound)i, d.soundMode[i], d.soundFile[i]);
            return;
        }
        break;
    }
    Build();
}

// --- Klávesnice -------------------------------------------------------------------

std::vector<FocusItem> FocusList() {
    std::vector<FocusItem> v = g->navFocus;
    v.insert(v.end(), g->paneFocus.begin(), g->paneFocus.end());
    v.insert(v.end(), g->footFocus.begin(), g->footFocus.end());
    return v;
}

void ScrollIntoView(const RECT& r) {
    RECT cr;
    GetClientRect(g->pane, &cr);
    int pad = Sx(8, (int)GetDpiForWindow(g->pane));
    int y = g->scrollY;
    if (r.top < cr.top) y += r.top - pad;
    else if (r.bottom > cr.bottom) y += r.bottom - cr.bottom + pad;
    y = std::clamp(y, 0, std::max(0, g->contentH - (int)cr.bottom));
    if (y != g->scrollY) {
        g->scrollY = y;
        Build();
    }
}

void MoveFocus(int dir) {
    std::vector<FocusItem> v = FocusList();
    if (v.empty()) return;
    int n = (int)v.size(), cur = -1;
    HWND f = GetFocus();
    for (int i = 0; i < n; ++i) {
        if (v[i].edit ? v[i].edit == f : (g->focusKey.owner == v[i].owner && g->focusKey.id == v[i].id && f == v[i].owner)) { cur = i; break; }
    }
    int next = cur < 0 ? (dir > 0 ? 0 : n - 1) : (cur + dir + n) % n;
    FocusItem it = v[(size_t)next];
    g->kbFocus = true;
    if (it.edit) {
        g->focusKey = {};
        SetFocus(it.edit);
        SendMessageW(it.edit, EM_SETSEL, 0, -1);
        RECT r;
        GetWindowRect(it.edit, &r);
        MapWindowPoints(nullptr, g->pane, reinterpret_cast<POINT*>(&r), 2);
        InflateRect(&r, 0, Sx(6, (int)GetDpiForWindow(g->pane)));
        ScrollIntoView(r);
    } else {
        g->focusKey = it;
        SetFocus(it.owner);
        if (it.owner == g->pane) {
            if (Btn* b = g->pw.Find(it.id)) ScrollIntoView(b->rc);
        }
    }
    InvalidateRect(g->top, nullptr, FALSE);
    InvalidateRect(g->pane, nullptr, FALSE);
}

bool PreTranslate(MSG& m) {
    if (m.message == WM_HOTKEY) {
        // Během Nastavení se nezachytává; při čekání na novou zkratku se obsazená kombinace převezme.
        if (g->capture >= 0) SetCaptured(LOWORD(m.lParam), HIWORD(m.lParam));
        return true;
    }
    if (m.hwnd != g->top && !IsChild(g->top, m.hwnd)) return false;
    if (m.message != WM_KEYDOWN && m.message != WM_SYSKEYDOWN) return false;
    if (g->capture >= 0) {
        if (m.hwnd != g->pane) {
            SetFocus(g->pane);
            SendMessageW(g->pane, m.message, m.wParam, m.lParam);
            return true;
        }
        return false;
    }
    bool ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0, shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
    switch (m.wParam) {
    case VK_RETURN: OnCmd(ID_OK); return true;
    case VK_ESCAPE: OnCmd(ID_CANCEL); return true;
    case VK_TAB:
        if (ctrl) SwitchPage((g->page + (shift ? PCount - 1 : 1)) % PCount);
        else MoveFocus(shift ? -1 : 1);
        return true;
    case VK_NEXT:
    case VK_PRIOR:
        if (!ctrl) return false;
        SwitchPage((g->page + (m.wParam == VK_PRIOR ? PCount - 1 : 1)) % PCount);
        return true;
    case VK_SPACE: {
        HWND f = GetFocus();
        if (g->kbFocus && g->focusKey.id && f == g->focusKey.owner) {
            OnCmd(g->focusKey.id);
            return true;
        }
        return false;
    }
    default: return false;
    }
}

// --- Okna -------------------------------------------------------------------------

void SetQualityFromX(int x) {
    int dpi = (int)GetDpiForWindow(g->pane);
    int l = g->slider.left + Sx(10, dpi), r = g->slider.right - Sx(10, dpi);
    if (r <= l) return;
    int v = 1 + (int)((double)(std::clamp(x, l, r) - l) / (r - l) * 99.0 + 0.5);
    if (v == g->d.jpegQuality) return;
    g->d.jpegQuality = v;
    SetEditText(ED_QUALITY, std::to_wstring(v));
    RECT inv = g->slider;
    InflateRect(&inv, Sx(4, dpi), Sx(4, dpi));
    InvalidateRect(g->pane, &inv, FALSE);
}

void OnEditCommand(UINT id, UINT code, HWND e) {
    if (code == EN_SETFOCUS || code == EN_KILLFOCUS) {
        if (code == EN_KILLFOCUS && id == ED_QUALITY) SetEditText(ED_QUALITY, std::to_wstring(std::clamp(g->d.jpegQuality, 1, 100)));
        if (code == EN_SETFOCUS) { g->focusKey = {}; InvalidateRect(g->top, nullptr, FALSE); }
        InvalidateRect(g->pane, nullptr, FALSE);
        return;
    }
    if (code != EN_CHANGE || g->settingText) return;
    std::wstring t = EditText(e);
    Config& d = g->d;
    switch (id) {
    case ED_NAME: d.namePattern = t; break;
    case ED_NUMFROM: d.numFrom = std::clamp(_wtoi(t.c_str()), 0, 999999); break;
    case ED_NUMTO: d.numTo = std::clamp(_wtoi(t.c_str()), 0, 999999); break;
    case ED_DATEFMT: d.dateFormat = t; break;
    case ED_QUALITY:
        if (!t.empty()) d.jpegQuality = std::clamp(_wtoi(t.c_str()), 1, 100);
        InvalidateRect(g->pane, &g->slider, FALSE);
        return;
    case ED_W: g->addW = t; return;
    case ED_H: g->addH = t; return;
    default: return;
    }
    Build();   // popisek s ukázkou názvu
}

void ScrollBy(int dy) {
    RECT cr;
    GetClientRect(g->pane, &cr);
    int y = std::clamp(g->scrollY + dy, 0, std::max(0, g->contentH - (int)cr.bottom));
    if (y == g->scrollY) return;
    g->scrollY = y;
    Build();
}

LRESULT PaneProcImpl(HWND h, UINT m, WPARAM wp, LPARAM lp);
LRESULT CALLBACK PaneProc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
    try {
        return PaneProcImpl(h, m, wp, lp);
    } catch (const std::bad_alloc&) {   // výjimka nesmí projít přes systémový kód
        ReportNoMemory(nullptr);
        return 0;
    }
}

LRESULT PaneProcImpl(HWND h, UINT m, WPARAM wp, LPARAM lp) {
    if (!g) return DefWindowProcW(h, m, wp, lp);
    switch (m) {
    case WM_PAINT: DoubleBuffered(h, PaintPane); return 0;
    case WM_ERASEBKGND: return 1;
    case WM_SIZE: Build(); return 0;
    case WM_CTLCOLOREDIT:
    case WM_CTLCOLORSTATIC: {
        HDC dc = (HDC)wp;
        SetTextColor(dc, m == WM_CTLCOLOREDIT ? Pal().text : Pal().disabled);
        SetBkColor(dc, Pal().field);
        return (LRESULT)FieldBrush();
    }
    case WM_COMMAND:
        if (lp) OnEditCommand(LOWORD(wp), HIWORD(wp), (HWND)lp);
        return 0;
    case WM_MOUSEMOVE: {
        int x = (short)LOWORD(lp), y = (short)HIWORD(lp);
        if (g->sliderDrag) SetQualityFromX(x);
        else g->pw.OnMouseMove(x, y);
        return 0;
    }
    case WM_MOUSELEAVE: g->pw.OnMouseLeave(); return 0;
    case WM_LBUTTONDOWN: {
        int x = (short)LOWORD(lp), y = (short)HIWORD(lp);
        g->kbFocus = false;
        SetFocus(h);
        if (g->capture >= 0) {
            int hit = g->pw.HitTest(x, y);
            if (hit < 0 || g->pw.items[(size_t)hit].id != ID_HK_CHANGE + (UINT)g->capture) CancelCapture();
        }
        POINT pt{ x, y };
        RECT hitSlider = g->slider;
        InflateRect(&hitSlider, 0, Sx(4, (int)GetDpiForWindow(h)));
        if (!IsRectEmpty(&g->slider) && !g->sliderDis && PtInRect(&hitSlider, pt)) {
            g->sliderDrag = true;
            SetCapture(h);
            SetQualityFromX(x);
            return 0;
        }
        g->pw.OnLButtonDown(x, y);
        return 0;
    }
    case WM_LBUTTONUP: {
        if (g->sliderDrag) {
            g->sliderDrag = false;
            ReleaseCapture();
            return 0;
        }
        UINT id = g->pw.OnLButtonUp((short)LOWORD(lp), (short)HIWORD(lp));
        if (id) OnCmd(id);
        return 0;
    }
    case WM_CAPTURECHANGED: g->sliderDrag = false; return 0;
    case WM_MOUSEWHEEL: {
        int dpi = (int)GetDpiForWindow(h);
        ScrollBy(-GET_WHEEL_DELTA_WPARAM(wp) * Sx(48, dpi) / WHEEL_DELTA);
        return 0;
    }
    case WM_VSCROLL: {
        RECT cr;
        GetClientRect(h, &cr);
        int dpi = (int)GetDpiForWindow(h);
        switch (LOWORD(wp)) {
        case SB_LINEUP: ScrollBy(-Sx(40, dpi)); break;
        case SB_LINEDOWN: ScrollBy(Sx(40, dpi)); break;
        case SB_PAGEUP: ScrollBy(-(int)cr.bottom); break;
        case SB_PAGEDOWN: ScrollBy((int)cr.bottom); break;
        case SB_TOP: ScrollBy(-g->scrollY); break;
        case SB_BOTTOM: ScrollBy(g->contentH); break;
        case SB_THUMBTRACK:
        case SB_THUMBPOSITION: {
            SCROLLINFO si{ sizeof si, SIF_TRACKPOS };
            GetScrollInfo(h, SB_VERT, &si);
            ScrollBy(si.nTrackPos - g->scrollY);
            break;
        }
        default: break;
        }
        return 0;
    }
    case WM_KEYDOWN:
    case WM_SYSKEYDOWN:
        if (g->capture >= 0) { OnCaptureKey((UINT)wp); return 0; }
        break;
    case WM_KEYUP:
    case WM_SYSKEYUP:
        if (g->capture >= 0) {
            if (wp == VK_SNAPSHOT) OnCaptureKey(VK_SNAPSHOT);
            return 0;
        }
        break;
    case WM_CHAR:
    case WM_SYSCHAR:
        if (g->capture >= 0) return 0;
        break;
    case WM_SETFOCUS:
        InvalidateRect(h, nullptr, FALSE);
        return 0;
    case WM_KILLFOCUS:
        if (g->capture >= 0) CancelCapture();
        InvalidateRect(h, nullptr, FALSE);
        return 0;
    }
    return DefWindowProcW(h, m, wp, lp);
}

LRESULT TopProcImpl(HWND h, UINT m, WPARAM wp, LPARAM lp);
LRESULT CALLBACK TopProc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
    try {
        return TopProcImpl(h, m, wp, lp);
    } catch (const std::bad_alloc&) {   // výjimka nesmí projít přes systémový kód
        ReportNoMemory(nullptr);
        return 0;
    }
}

LRESULT TopProcImpl(HWND h, UINT m, WPARAM wp, LPARAM lp) {
    if (!g) return DefWindowProcW(h, m, wp, lp);
    switch (m) {
    case WM_PAINT: DoubleBuffered(h, PaintTop); return 0;
    case WM_ERASEBKGND: return 1;
    case WM_SIZE: if (g->top) BuildTop(); return 0;
    case WM_GETMINMAXINFO: {
        int dpi = (int)GetDpiForWindow(h);
        auto* mm = reinterpret_cast<MINMAXINFO*>(lp);
        mm->ptMinTrackSize = { Sx(760, dpi), Sx(480, dpi) };
        return 0;
    }
    case WM_DPICHANGED: {
        const RECT* r = reinterpret_cast<const RECT*>(lp);
        SetWindowPos(h, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top, SWP_NOZORDER | SWP_NOACTIVATE);
        BuildTop();
        Build();
        return 0;
    }
    case WM_SETTINGCHANGE:
        if (lp && lstrcmpiW(reinterpret_cast<LPCWSTR>(lp), L"ImmersiveColorSet") == 0) {
            UiSetThemeMode(g_cfg.themeMode);
            Retheme();
            Build();
        }
        return 0;
    case WM_MOUSEMOVE: g->tw.OnMouseMove((short)LOWORD(lp), (short)HIWORD(lp)); return 0;
    case WM_MOUSELEAVE: g->tw.OnMouseLeave(); return 0;
    case WM_LBUTTONDOWN:
        g->kbFocus = false;
        SetFocus(h);
        g->tw.OnLButtonDown((short)LOWORD(lp), (short)HIWORD(lp));
        return 0;
    case WM_LBUTTONUP: {
        UINT id = g->tw.OnLButtonUp((short)LOWORD(lp), (short)HIWORD(lp));
        if (id) OnCmd(id);
        return 0;
    }
    case WM_MOUSEWHEEL:
        SendMessageW(g->pane, m, wp, lp);
        return 0;
    case WM_SETFOCUS:
    case WM_KILLFOCUS:
        InvalidateRect(h, nullptr, FALSE);
        return 0;
    case WM_ACTIVATE:
        if (LOWORD(wp) != WA_INACTIVE && GetFocus() != h && !IsChild(h, GetFocus())) SetFocus(g->pane);
        return 0;
    case WM_CLOSE:
        g->done = true;
        return 0;
    }
    return DefWindowProcW(h, m, wp, lp);
}

void RegisterClasses(HINSTANCE inst) {
    static bool done = false;
    if (done) return;
    WNDCLASSEXW wc{ sizeof wc };
    wc.lpfnWndProc = TopProc;
    wc.hInstance = inst;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hIcon = LoadIconW(inst, MAKEINTRESOURCEW(1));
    wc.lpszClassName = kTopClass;
    RegisterClassExW(&wc);
    WNDCLASSEXW pc{ sizeof pc };
    pc.lpfnWndProc = PaneProc;
    pc.hInstance = inst;
    pc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    pc.lpszClassName = kPaneClass;
    RegisterClassExW(&pc);
    done = true;
}

}  // namespace

void ShowSettings(HWND owner, int page, void (*onApply)()) {
    if (g) {
        if (g->top) SetForegroundWindow(g->top);
        return;
    }
    HINSTANCE inst = GetModuleHandleW(nullptr);
    RegisterClasses(inst);
    State st;
    g = &st;
    st.owner = owner;
    st.onApply = onApply;
    st.d = g_cfg;
    st.page = std::clamp(page, 0, PCount - 1);
    st.startup = st.startupOrig = StartupGet();
    st.sizes = ParseSizes(g_cfg.fixedSizes);
    UiSetThemeMode(g_cfg.themeMode);
    st.probe = CreateWindowExW(0, L"STATIC", nullptr, 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, inst, nullptr);
    CheckConflicts();

    // Velikost a poloha: nad hlavním oknem, nebo uprostřed monitoru s kurzorem, když je hlavní okno skryté.
    bool ownerShown = owner && IsWindowVisible(owner) && !IsIconic(owner);
    HMONITOR mon = nullptr;
    if (ownerShown) {
        mon = MonitorFromWindow(owner, MONITOR_DEFAULTTONEAREST);
    } else {
        POINT cur;
        GetCursorPos(&cur);
        mon = MonitorFromPoint(cur, MONITOR_DEFAULTTONEAREST);
    }
    MONITORINFO mi{ sizeof mi };
    GetMonitorInfoW(mon, &mi);
    UINT dpi = ownerShown ? GetDpiForWindow(owner) : GetDpiForSystem();
    DWORD style = WS_OVERLAPPEDWINDOW & ~WS_MAXIMIZEBOX & ~WS_MINIMIZEBOX;
    style |= WS_CLIPCHILDREN;
    DWORD ex = WS_EX_APPWINDOW | WS_EX_CONTROLPARENT;
    RECT wr{ 0, 0, Sx(960, (int)dpi), Sx(680, (int)dpi) };
    AdjustWindowRectExForDpi(&wr, style, FALSE, ex, dpi);
    int ww = std::min((int)(wr.right - wr.left), (int)(mi.rcWork.right - mi.rcWork.left));
    int wh = std::min((int)(wr.bottom - wr.top), (int)(mi.rcWork.bottom - mi.rcWork.top));
    RECT base = mi.rcWork;
    if (ownerShown) GetWindowRect(owner, &base);
    int x = (base.left + base.right - ww) / 2, y = (base.top + base.bottom - wh) / 2;
    x = std::clamp(x, (int)mi.rcWork.left, std::max((int)mi.rcWork.left, (int)mi.rcWork.right - ww));
    y = std::clamp(y, (int)mi.rcWork.top, std::max((int)mi.rcWork.top, (int)mi.rcWork.bottom - wh));

    if (owner) EnableWindow(owner, FALSE);
    st.top = CreateWindowExW(ex, kTopClass, T(L"Nastavení"), style, x, y, ww, wh, owner, nullptr, inst, nullptr);
    if (!st.top) {
        if (owner) EnableWindow(owner, TRUE);
        if (st.probe) DestroyWindow(st.probe);
        g = nullptr;
        return;
    }
    UiApplyWindowTheme(st.top);
    st.tw.Attach(st.top);
    st.pane = CreateWindowExW(WS_EX_CONTROLPARENT, kPaneClass, nullptr, WS_CHILD | WS_VISIBLE | WS_VSCROLL | WS_CLIPCHILDREN,
                              0, 0, 0, 0, st.top, nullptr, inst, nullptr);
    UiThemeControl(st.pane);
    st.pw.Attach(st.pane);
    BuildTop();
    Build();
    ShowWindow(st.top, SW_SHOW);
    SetForegroundWindow(st.top);
    SetFocus(st.pane);

    MSG msg;
    bool quit = false;
    WPARAM quitCode = 0;
    while (!st.done) {
        BOOL r = GetMessageW(&msg, nullptr, 0, 0);
        if (r == 0) { quit = true; quitCode = msg.wParam; break; }
        if (r < 0) break;
        bool handled = false;
        try {
            handled = PreTranslate(msg);
        } catch (const std::bad_alloc&) {
            ReportNoMemory(nullptr);
            handled = true;
        }
        if (handled) continue;
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    if (owner) EnableWindow(owner, TRUE);
    if (ownerShown) SetActiveWindow(owner);
    for (auto& e : st.edits) DestroyWindow(e.second);
    st.edits.clear();
    DestroyWindow(st.top);
    if (st.probe) DestroyWindow(st.probe);
    if (st.fieldBrush) DeleteObject(st.fieldBrush);
    g = nullptr;
    if (quit) PostQuitMessage((int)quitCode);
}
