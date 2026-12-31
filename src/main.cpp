// OKSnap: hlavní okno (lišta, panel Zachytit, plátno, stavový řádek), tray, globální zkratky, zachycení.
#include "app.h"
#include "i18n.h"
#include "ui.h"
#include "tools.h"
#include "settings.h"
#include "sounds.h"
#include "imageops.h"
#include "update.h"
#include <shellapi.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <shobjidl.h>
#include <commctrl.h>
#include <dwmapi.h>
#include <windowsx.h>
#include <cmath>

namespace {

constexpr UINT WM_APP_TRAY = WM_APP + 1;
constexpr UINT WM_APP_SHOW = WM_APP + 2;
constexpr UINT WM_APP_CAPTURE = WM_APP + 3;
constexpr UINT WM_APP_FITRAIL = WM_APP + 4;   // okno je nižší, než panel režimu potřebuje
constexpr UINT WM_APP_ASKUPD = WM_APP + 5;    // zeptat se na upozorňování na nové verze
constexpr UINT kTrayId = 1;
constexpr UINT kTimerDelay = 1;
constexpr UINT kTimerUpdate = 2;   // kontrola nové verze: první za 30 s, pak jednou za hodinu (UpdateDue)
constexpr wchar_t kMainClass[] = L"OKSnapMain";
constexpr wchar_t kCanvasClass[] = L"OKSnapCanvas";

enum : UINT {
    ID_CAPTURE_BASE = 100,   // + Mode: zachytit hned
    ID_MODE_BASE = 120,      // + Mode: vybrat režim v panelu
    ID_TOOL_BASE = 140,      // + Tool
    ID_OPEN = 200, ID_SAVEAS, ID_OPENDIR, ID_EXIT, ID_COPY, ID_PASTE, ID_PRINT, ID_UNDO, ID_REDO,
    ID_AUTOSAVE, ID_AUTOCOPY, ID_HIDEBEFORE, ID_EDITINI, ID_SHOW, ID_ABOUT, ID_PICKDIR, ID_SETTINGS, ID_MORE,
    ID_THEME, ID_THEME_SYS, ID_THEME_LIGHT, ID_THEME_DARK, ID_MIN, ID_MAX, ID_CLOSE,
    ID_CAPTURE_GO, ID_SIZES, ID_SAVESIZE, ID_DELAY,
    ID_FLIPH, ID_FLIPV, ID_ROTL, ID_ROTR, ID_FRAME, ID_CURSOR,
    ID_ZOOMOUT, ID_ZOOMIN, ID_ZOOMMENU, ID_ZOOMFIT, ID_ZOOM100,
    ID_VIEW_TOOLBAR, ID_VIEW_PILL, ID_VIEW_RAIL, ID_VIEW_STATUS, ID_VIEW_ALL, ID_VIEW_NONE,
    ID_FILE_VIEW, ID_FILE_RENAME, ID_FILE_DELETE, ID_HELP,
    ID_EDIT_W = 290, ID_EDIT_H,
    ID_SIZE_ITEM = 300,      // + index
    ID_DELAY_ITEM = 400,
    ID_ZOOM_ITEM = 500,
};

HINSTANCE g_inst = nullptr;
HWND g_main = nullptr, g_canvas = nullptr, g_editW = nullptr, g_editH = nullptr;
Shot g_shot;
std::vector<Shot> g_undo, g_redo;
std::wstring g_status;
std::wstring g_lastSaved;
POINT g_shotCursor{ -1, -1 };   // kde byl kurzor při zachycení (souřadnice snímku), -1 = neznámo
int g_dpi = 96;
int g_minClientH = 0;   // nejmenší výška klientské oblasti, aby se panel vlevo vešel celý
UINT g_taskbarCreated = 0;
bool g_busy = false, g_renderOnly = false, g_syncingEdits = false;
bool g_hkOk[kModeCount] = {};
bool g_updPending = false;   // nová verze čeká na oznámení (právě běží zachycení nebo dialog)
Widgets g_w;        // lišta, panel, stavový řádek
Widgets g_cw;       // plovoucí lišta úprav na plátně
HBRUSH g_fieldBrush = nullptr;

// Přiblížení
const int kZoomLevels[] = { 10, 25, 50, 75, 100, 150, 200, 300, 500, 750, 1000, 2000 };
int g_scrollX = 0, g_scrollY = 0;
bool g_panning = false;
POINT g_panFrom{};
int g_panSX = 0, g_panSY = 0;

// Zpožděné zachycení
Mode g_pendingMode = Mode::Area;
int g_countdown = 0;
bool g_pendingWasVisible = false;

// Rozvržení (spočítané v Layout)
struct Label { RECT rc; std::wstring text; int px; bool bold; bool wrap; };
std::vector<Label> g_labels;
RECT g_title{}, g_toolbar{}, g_rail{}, g_statusRc{}, g_canvasRc{}, g_fieldW{}, g_fieldH{}, g_times{}, g_divider{};
int g_statusTextRight = 0;
bool g_active = true;
bool g_placementReady = false;   // do obnovení uložené polohy se nic neukládá

const wchar_t* kModeNames[kModeCount] = { L"Pevný obdélník", L"Libovolná oblast", L"Okno nebo nabídka", L"Celá plocha", L"Opakovat poslední" };
const wchar_t* kModeHints[kModeCount] = {
    L"",
    L"Táhněte myší. Šipky posouvají o 1 px, se Shiftem o 10 px. Enter potvrdí, Esc zruší.",
    L"Najeďte na okno, ovládací prvek nebo otevřenou nabídku a klikněte. S klávesou Ctrl se vybere nejmenší prvek.",
    L"Zachytí celou plochu všech monitorů.",
    L"Zopakuje poslední zachycení se stejným místem a rozměry.",
};
const int kDelays[] = { 0, 3, 5, 10 };

int S(int v) { return Sx(v, g_dpi); }

std::wstring HotKeyText(const HotKey& k) {
    std::wstring s;
    if (k.mods & MOD_CONTROL) s += L"Ctrl+";
    if (k.mods & MOD_ALT) s += L"Alt+";
    if (k.mods & MOD_SHIFT) s += L"Shift+";
    if (k.vk >= VK_F1 && k.vk <= VK_F24) s += FormatW(L"F%u", k.vk - VK_F1 + 1);
    else if (k.vk == VK_SNAPSHOT) s += L"PrtScn";
    else s += (wchar_t)k.vk;
    return s;
}

std::wstring DelayText(int sec) {
    if (sec <= 0) return T(L"Bez zpoždění");
    if (sec < 5) return FormatW(T(L"%d sekundy"), sec);
    return FormatW(T(L"%d sekund"), sec);
}

void SetStatus(const std::wstring& s) {
    g_status = s;
    if (g_main) InvalidateRect(g_main, &g_statusRc, FALSE);
}

void Layout();
HMENU ViewMenu();
void ShowHelp();
void InvalidateAll() {
    if (!g_main) return;
    InvalidateRect(g_main, nullptr, FALSE);
    if (g_canvas) InvalidateRect(g_canvas, nullptr, FALSE);
}

void UpdateTitle() {
    std::wstring t = APP_NAME;
    if (!g_lastSaved.empty()) {
        size_t k = g_lastSaved.find_last_of(L'\\');
        t += L" (" + (k == std::wstring::npos ? g_lastSaved : g_lastSaved.substr(k + 1)) + L")";
    } else if (!g_shot.empty()) {
        t += T(L" (neuloženo)");
    }
    SetWindowTextW(g_main, t.c_str());
    {
        size_t k = g_lastSaved.find_last_of(L'\\');
        SetPrintFileName(k == std::wstring::npos ? g_lastSaved : g_lastSaved.substr(k + 1));
    }
    InvalidateRect(g_main, &g_title, FALSE);
}

// --- Obrázek, zpět a znovu ------------------------------------------------------

void UpdateCanvas();
void ShowMain();

// Běží modální dialog (Uložit jako, Nastavení, Rámeček...) nebo zachycení? Pak nic nového nespouštět.
bool Blocked() {
    if (!g_busy && IsWindowEnabled(g_main)) return false;
    HWND pop = GetLastActivePopup(g_main);
    if (pop && pop != g_main) SetForegroundWindow(pop);
    MessageBeep(MB_OK);
    return true;
}

// Totéž bez pípnutí a přepnutí okna, pro věci na pozadí (oznámení nové verze).
bool IsBusy() { return g_busy || !IsWindowEnabled(g_main); }

// Historie Zpět nejvýš 1 GB (vždy aspoň jeden krok), jinak by ji pár úprav velkého obrázku nafouklo na mnoho GB.
constexpr size_t kUndoBytes = (size_t)1 << 30;

// Uloží stav pro Zpět; vrací true, když se uložil (na konec g_undo).
bool PushUndo() {
    if (g_shot.empty() || g_cfg.undoDepth <= 0) return false;
    try {
        g_undo.push_back(g_shot);
    } catch (const std::bad_alloc&) {   // velký obrázek: radši přijít o historii Zpět než o snímek
        g_undo.clear();
        return false;
    }
    size_t bytes = 0;
    for (const Shot& s : g_undo) bytes += s.px.size();
    while ((int)g_undo.size() > g_cfg.undoDepth || (g_undo.size() > 1 && bytes > kUndoBytes)) {
        bytes -= g_undo.front().px.size();
        g_undo.erase(g_undo.begin());
    }
    return true;
}

void SetImage(Shot&& s, bool keepUndo) {
    g_shotCursor = { -1, -1 };
    if (keepUndo) PushUndo();
    else g_undo.clear();
    g_redo.clear();
    g_shot = std::move(s);
    g_scrollX = g_scrollY = 0;
    Layout();
    UpdateCanvas();
}

void Undo() {
    if (g_undo.empty()) return;
    g_redo.push_back(std::move(g_shot));
    g_shot = std::move(g_undo.back());
    g_undo.pop_back();
    g_lastSaved.clear();
    Layout();
    UpdateCanvas();
    UpdateTitle();
    SetStatus(T(L"Vráceno zpět."));
}

void Redo() {
    if (g_redo.empty()) return;
    g_undo.push_back(std::move(g_shot));
    g_shot = std::move(g_redo.back());
    g_redo.pop_back();
    g_lastSaved.clear();
    Layout();
    UpdateCanvas();
    UpdateTitle();
    SetStatus(T(L"Znovu provedeno."));
}

void EditImage(void (*op)(Shot&), const wchar_t* done) {
    if (g_shot.empty()) return;
    bool pushed = PushUndo();
    try {
        op(g_shot);
    } catch (...) {   // úprava se nepovedla: obrázek je beze změny, Zpět bez duplikátu
        if (pushed) g_undo.pop_back();
        throw;
    }
    g_redo.clear();
    g_shotCursor = { -1, -1 };   // po otočení nebo rámečku by značka ukazovala jinam
    g_lastSaved.clear();
    Layout();
    UpdateCanvas();
    UpdateTitle();
    SetStatus(done);
}

// --- Ikona v oznamovací oblasti -------------------------------------------------

void TrayAdd() {
    NOTIFYICONDATAW nid{ sizeof nid };
    nid.hWnd = g_main;
    nid.uID = kTrayId;
    nid.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP | NIF_SHOWTIP;
    nid.uCallbackMessage = WM_APP_TRAY;
    LoadIconMetric(g_inst, MAKEINTRESOURCEW(1), LIM_SMALL, &nid.hIcon);
    wcscpy_s(nid.szTip, APP_NAME);
    Shell_NotifyIconW(NIM_ADD, &nid);
    nid.uVersion = NOTIFYICON_VERSION_4;
    Shell_NotifyIconW(NIM_SETVERSION, &nid);
    if (nid.hIcon) DestroyIcon(nid.hIcon);
}

void TrayTip(const std::wstring& tip) {
    NOTIFYICONDATAW nid{ sizeof nid };
    nid.hWnd = g_main;
    nid.uID = kTrayId;
    nid.uFlags = NIF_TIP | NIF_SHOWTIP;
    wcsncpy_s(nid.szTip, tip.c_str(), _TRUNCATE);
    Shell_NotifyIconW(NIM_MODIFY, &nid);
}

// Bublina u ikony (oznámení nové verze). Klik na ni přijde jako NIN_BALLOONUSERCLICK.
void TrayBalloon(const std::wstring& title, const std::wstring& text) {
    NOTIFYICONDATAW nid{ sizeof nid };
    nid.hWnd = g_main;
    nid.uID = kTrayId;
    nid.uFlags = NIF_INFO;
    nid.dwInfoFlags = NIIF_USER;
    wcsncpy_s(nid.szInfoTitle, title.c_str(), _TRUNCATE);
    wcsncpy_s(nid.szInfo, text.c_str(), _TRUNCATE);
    Shell_NotifyIconW(NIM_MODIFY, &nid);
}

void TrayRemove() {
    NOTIFYICONDATAW nid{ sizeof nid };
    nid.hWnd = g_main;
    nid.uID = kTrayId;
    Shell_NotifyIconW(NIM_DELETE, &nid);
}

void ShowTrayMenu(POINT pt) {
    HMENU m = CreatePopupMenu();
    for (int i = 0; i < kModeCount; ++i) {
        std::wstring t = T(kModeNames[i]);
        if (g_cfg.hk[i].active) t += L"\t" + HotKeyText(g_cfg.hk[i]);
        AppendMenuW(m, MF_STRING, ID_CAPTURE_BASE + i, t.c_str());
    }
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    const wchar_t* toolNames[kToolCount] = { T(L"Pravítko"), T(L"Lupa"), T(L"Kapátko barev"), T(L"Informace o okně") };
    for (int i = 0; i < kToolCount; ++i) {
        std::wstring t = toolNames[i];
        if (g_cfg.toolHk[i].active) t += L"\t" + HotKeyText(g_cfg.toolHk[i]);
        AppendMenuW(m, MF_STRING, ID_TOOL_BASE + i, t.c_str());
    }
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING | (g_cfg.autoSave ? MF_CHECKED : 0), ID_AUTOSAVE, T(L"Automatické ukládání"));
    AppendMenuW(m, MF_STRING, ID_OPENDIR, T(L"Otevřít složku snímků"));
    AppendMenuW(m, MF_STRING, ID_SETTINGS, T(L"Nastavení..."));
    AppendMenuW(m, MF_POPUP, (UINT_PTR)ViewMenu(), T(L"Zobrazit"));
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING, ID_SHOW, T(L"Otevřít OKSnap"));
    AppendMenuW(m, MF_STRING, ID_EXIT, T(L"Ukončit"));
    SetMenuDefaultItem(m, ID_SHOW, FALSE);
    SetForegroundWindow(g_main);
    TrackPopupMenuEx(m, TPM_RIGHTBUTTON | TPM_BOTTOMALIGN | TPM_RIGHTALIGN, pt.x, pt.y, g_main, nullptr);
    PostMessageW(g_main, WM_NULL, 0, 0);
    DestroyMenu(m);
}

// --- Globální zkratky ----------------------------------------------------------

void RegisterHotkeys() {
    std::wstring failed;
    for (int i = 0; i < kModeCount + kToolCount; ++i) {
        UnregisterHotKey(g_main, 1 + i);
        const HotKey& k = i < kModeCount ? g_cfg.hk[i] : g_cfg.toolHk[i - kModeCount];
        bool ok = false;
        if (k.active && k.vk) {
            ok = RegisterHotKey(g_main, 1 + i, k.mods | MOD_NOREPEAT, k.vk) != FALSE;
            if (!ok) failed += (failed.empty() ? L"" : L", ") + HotKeyText(k);
        }
        if (i < kModeCount) g_hkOk[i] = ok;
    }
    if (!failed.empty() && g_cfg.warnHkConflict)
        SetStatus(T(L"Zkratky ") + failed + T(L" už používá jiná aplikace (například běžící MWSnap 3)."));
}

// --- Ukládání ---------------------------------------------------------------

bool IsAccessDenied(HRESULT hr) {
    return hr == E_ACCESSDENIED || hr == HRESULT_FROM_WIN32(ERROR_ACCESS_DENIED) ||
           hr == HRESULT_FROM_WIN32(ERROR_PATH_NOT_FOUND) || hr == HRESULT_FROM_WIN32(ERROR_WRITE_PROTECT);
}

// Složka je použitelná, když jde vytvořit a zapsat do ní. Windows (např. ochrana složek) to může zakázat
// i tam, kde má uživatel práva: proto se zkouší skutečný zápis.
bool UsableDir(const std::wstring& dir) {
    if (dir.empty()) return false;
    SHCreateDirectoryExW(nullptr, dir.c_str(), nullptr);
    return GetFileAttributesW(dir.c_str()) != INVALID_FILE_ATTRIBUTES && DirWritable(dir);
}

std::wstring PickFolder(const std::wstring& title) {
    std::wstring out;
    IFileOpenDialog* dlg = nullptr;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dlg)))) return out;
    DWORD opt = 0;
    dlg->GetOptions(&opt);
    dlg->SetOptions(opt | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM);
    dlg->SetTitle(title.c_str());
    dlg->SetOkButtonLabel(T(L"Ukládat sem"));
    IShellItem* cur = nullptr;
    if (!g_cfg.saveDir.empty() && SUCCEEDED(SHCreateItemFromParsingName(g_cfg.saveDir.c_str(), nullptr, IID_PPV_ARGS(&cur)))) {
        dlg->SetFolder(cur);
        cur->Release();
    }
    if (SUCCEEDED(dlg->Show(g_main))) {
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

// Vybrat složku pro automatické ukládání; nepoužitelnou složku odmítne a nabídne výběr znovu.
bool ChooseSaveDir(const wchar_t* intro) {
    std::wstring title = intro ? intro : T(L"Kam ukládat snímky");
    for (;;) {
        std::wstring dir = PickFolder(title);
        if (dir.empty()) return false;
        if (UsableDir(dir)) {
            g_cfg.saveDir = dir;
            ConfigSave();
            return true;
        }
        title = T(L"Do této složky Windows nedovolí ukládat, vyberte prosím jinou");
    }
}

// Přenosné nastavení ukazuje do síťové složky, kterou tenhle uživatel ještě nepotvrdil.
void AskNetworkDir() {
    std::wstring dir = g_cfg.askDir;
    int answer = MessageBoxW(g_main, (T(L"Ukládat snímky do síťové složky?\n\n") + dir +
                                    T(L"\n\nSložku určuje soubor oksnap.ini vedle programu. Pokud ji neznáte, zvolte\u00A0Ne.")).c_str(),
                           APP_NAME, MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2 | MB_SETFOREGROUND);
    if (answer != IDYES && answer != IDNO) return;   // program se zavírá bez odpovědi: nastavení nechat být
    const bool yes = answer == IDYES;
    g_cfg.askDir.clear();
    if (yes) {
        g_cfg.saveDir = dir;
        g_cfg.autoSave = g_cfg.askAutoSave;
    }
    ConfigSave();
    SetStatus(g_cfg.autoSave ? T(L"Snímky se budou ukládat do ") + g_cfg.saveDir
              : yes          ? std::wstring()
                             : T(L"Síťová složka se nepoužije, automatické ukládání je vypnuté."));
    Layout();
    InvalidateAll();
}

void FirstRun() {
    TASKDIALOG_BUTTON buttons[] = {
        { 1001, T(L"Vybrat složku pro automatické ukládání\nKaždý snímek se uloží sám, bez ptaní.") },
        { 1002, T(L"Neukládat automaticky\nSnímek zůstane v okně a ve schránce, uložíte ho přes\u00A0Ctrl+S.") },
    };
    TASKDIALOGCONFIG tc{ sizeof tc };
    tc.hwndParent = g_main;
    tc.hInstance = g_inst;
    tc.dwFlags = TDF_USE_COMMAND_LINKS | TDF_POSITION_RELATIVE_TO_WINDOW;
    tc.pszWindowTitle = APP_NAME;
    tc.pszMainIcon = MAKEINTRESOURCEW(1);
    tc.pszMainInstruction = T(L"Kam ukládat snímky?");
    tc.pszContent = T(L"Změnit to jde kdykoli přepínačem Automatické ukládání nebo v\u00A0Nastavení.");
    tc.cButtons = _countof(buttons);
    tc.pButtons = buttons;
    tc.nDefaultButton = 1002;
    // Upozorňování na nové verze: výchozí nezaškrtnuto, bez souhlasu se nic po síti neposílá.
    tc.pszVerificationText = T(L"Upozorňovat na nové verze (jednou týdně dotaz na GitHub, nic dalšího se\u00A0neodesílá)");
    int pressed = 1002;
    BOOL updates = FALSE;
    TaskDialogIndirect(&tc, &pressed, nullptr, &updates);
    g_cfg.autoSave = pressed == 1001 && ChooseSaveDir(nullptr);
    g_cfg.firstRunDone = true;
    g_cfg.updateCheck = updates != FALSE;
    g_cfg.updateAsked = true;
    if (g_cfg.updateCheck) SetTimer(g_main, kTimerUpdate, 30 * 1000, nullptr);
    ConfigSave();
    SetStatus(g_cfg.autoSave ? T(L"Snímky se budou ukládat do ") + g_cfg.saveDir
                             : T(L"Snímky zůstanou v okně a ve schránce. Uložíte je přes Ctrl+S."));
    Layout();
    InvalidateAll();
}

// --- Nové verze --------------------------------------------------------------------

// Jednorázová otázka pro ty, kdo přešli ze starší verze (první spuštění se ptá zaškrtávátkem).
void AskUpdates() {
    if (g_cfg.updateAsked || IsBusy()) return;
    TASKDIALOG_BUTTON buttons[] = {
        { 1001, T(L"Ano, upozorňovat\nJednou týdně se OKSnap zeptá GitHubu a\u00A0ověří podpis\u00A0vydání.") },
        { 1002, T(L"Ne\nOKSnap nebude komunikovat po síti. Ručně to jde v\u00A0okně O\u00A0aplikaci.") },
    };
    TASKDIALOGCONFIG tc{ sizeof tc };
    tc.hwndParent = g_main;
    tc.hInstance = g_inst;
    tc.dwFlags = TDF_USE_COMMAND_LINKS | TDF_POSITION_RELATIVE_TO_WINDOW;
    tc.pszWindowTitle = APP_NAME;
    tc.pszMainIcon = MAKEINTRESOURCEW(1);
    tc.pszMainInstruction = T(L"Upozorňovat na nové verze OKSnap?");
    tc.pszContent = T(L"Nic dalšího se neodesílá a\u00A0nic se samo neinstaluje. Změnit to jde kdykoli v\u00A0Nastavení.");
    tc.cButtons = _countof(buttons);
    tc.pButtons = buttons;
    tc.nDefaultButton = 1002;
    int pressed = 1002;
    if (FAILED(TaskDialogIndirect(&tc, &pressed, nullptr, nullptr))) return;
    g_cfg.updateAsked = true;
    g_cfg.updateCheck = pressed == 1001;
    ConfigSave();
    if (g_cfg.updateCheck) SetTimer(g_main, kTimerUpdate, 30 * 1000, nullptr);
}

// Oznámí novou verzi bublinou u ikony a ve stavovém řádku, každou verzi jen jednou.
// Za oznámenou se verze bere jen tehdy, když ji uživatel mohl vidět: bublina u ikony (a systém
// oznámení přijímá), nebo stavový řádek okna, které je v popředí. Jinak se zkouší znovu za minutu,
// stejně jako během zachycení nebo dialogu (bublina nemá být na snímku).
void TryNotifyUpdate() {
    if (!g_updPending) return;
    const std::wstring v = g_cfg.updateLatest;
    if (!g_cfg.updateCheck || v.empty() || !UpdateIsNewer(v) || v == g_cfg.updateNotified) {
        g_updPending = false;
        return;
    }
    QUERY_USER_NOTIFICATION_STATE qs = QUNS_ACCEPTS_NOTIFICATIONS;
    if (FAILED(SHQueryUserNotificationState(&qs))) qs = QUNS_ACCEPTS_NOTIFICATIONS;
    const bool trayIcon = g_cfg.trayAlways || !IsWindowVisible(g_main);   // skryté okno = ikona v oznamovací oblasti
    const bool balloon = trayIcon && qs == QUNS_ACCEPTS_NOTIFICATIONS;
    const bool inFront = IsWindowVisible(g_main) && !IsIconic(g_main) && GetForegroundWindow() == g_main;
    if (IsBusy() || (!balloon && !inFront)) {
        SetTimer(g_main, kTimerUpdate, 60 * 1000, nullptr);
        return;
    }
    g_updPending = false;
    std::wstring exe = ModulePath();
    CharLowerBuffW(exe.data(), (DWORD)exe.size());
    const bool winget = exe.find(L"\\winget\\") != std::wstring::npos;
    if (balloon)
        TrayBalloon(FormatW(T(L"Je k dispozici OKSnap %s"), v.c_str()),
                    winget ? T(L"Klikněte pro stránku vydání. Aktualizujete příkazem winget upgrade ffscz.OKSnap.")
                           : T(L"Klikněte pro stránku vydání na GitHubu."));
    SetStatus(FormatW(T(L"Je k dispozici OKSnap %s. Stránku vydání najdete v okně O aplikaci."), v.c_str()));
    g_cfg.updateNotified = v;
    ConfigSave();
}

void OnUpdateResult() {
    UpdResult r = UpdateApplyResult();
    // Ruční kontrola při vypnuté automatické se ukáže jen v okně O aplikaci.
    if (g_cfg.updateCheck && r.state == UpdState::Available && r.version != g_cfg.updateNotified) {
        g_updPending = true;
        TryNotifyUpdate();
    }
}

void UpdateTick() {
    TryNotifyUpdate();
    if (UpdateDue()) UpdateCheckAsync(g_main);
    SetTimer(g_main, kTimerUpdate, g_updPending ? 60 * 1000 : 3600 * 1000, nullptr);
}

void AfterNewImage(bool autoActions) {
    g_lastSaved.clear();
    std::wstring st = FormatW(T(L"Zachyceno %d × %d px."), g_shot.w, g_shot.h);
    if (autoActions && g_cfg.autoCopy && CopyToClipboard(g_main, g_shot)) st += T(L" Zkopírováno do schránky.");
    if (autoActions && g_cfg.autoSave) {
        bool saved = false;
        for (int attempt = 0; attempt < 3 && !saved; ++attempt) {
            if (!UsableDir(g_cfg.saveDir)) {
                if (!ChooseSaveDir(T(L"Do nastavené složky Windows nedovolí ukládat, vyberte jinou"))) break;
                continue;
            }
            std::wstring err, why;
            std::wstring path = MakeAutoName(g_cfg.saveDir, &why);
            if (path.empty()) { if (!why.empty()) st += L" " + why; break; }   // zrušené jméno nebo vyčerpaná čísla
            HRESULT hr = S_OK;
            // Bez dotazu na jméno nepřepisovat: soubor mohl mezitím vzniknout (jiná instance ve stejné sekundě).
            if (SaveImage(g_shot, path, err, &hr, g_cfg.askName)) {
                g_lastSaved = path;
                st += T(L" Uloženo.");
                saved = true;
                PlayUiSound(UiSound::Save);
            } else if (hr == HRESULT_FROM_WIN32(ERROR_ALREADY_EXISTS) || hr == HRESULT_FROM_WIN32(ERROR_FILE_EXISTS)) {
                continue;   // další pokus s novým volným názvem
            } else if (!IsAccessDenied(hr)) {
                st += L" " + err;
                PlayUiSound(UiSound::Error);
                break;
            } else if (!ChooseSaveDir(T(L"Do této složky Windows nedovolí ukládat, vyberte jinou"))) {
                break;
            }
        }
        if (!saved) st += T(L" Neuloženo, snímek je v okně. Uložíte ho přes Ctrl+S.");
    }
    if (autoActions && g_cfg.autoPrint) PrintShot(g_main, g_shot, false);
    SetStatus(st);
    UpdateTitle();
}

void ToggleAutoSave() {
    if (g_cfg.autoSave) {
        g_cfg.autoSave = false;
        SetStatus(T(L"Automatické ukládání vypnuto. Snímky zůstanou v okně a ve schránce."));
    } else if (UsableDir(g_cfg.saveDir) || ChooseSaveDir(T(L"Kam automaticky ukládat snímky"))) {
        g_cfg.autoSave = true;
        SetStatus(T(L"Snímky se budou ukládat do ") + g_cfg.saveDir);
    }
    ConfigSave();
    Layout();   // přepočítá přepínač i jeho tooltip
    InvalidateAll();
}

// --- Zachycení ---------------------------------------------------------------

void CaptureNowImpl(Mode mode, bool wasVisible);
void CaptureWindowNowImpl(HWND w);

// Bez paměti na snímek: aplikace musí zůstat ovladatelná (g_busy zpět, okno vidět).
void CaptureFailedNoMemory() {
    g_busy = false;
    ShowMain();
    ReportNoMemory(g_main);
}

void CaptureNow(Mode mode, bool wasVisible) {
    try {
        CaptureNowImpl(mode, wasVisible);
    } catch (const std::bad_alloc&) {
        CaptureFailedNoMemory();
    }
}

void CaptureWindowNow(HWND w) {
    try {
        CaptureWindowNowImpl(w);
    } catch (const std::bad_alloc&) {
        CaptureFailedNoMemory();
    }
}

void CaptureNowImpl(Mode mode, bool wasVisible) {
    RECT virt = VirtualScreen();
    POINT cursorAt{};
    GetCursorPos(&cursorAt);   // poloha kurzoru v okamžiku zachycení (značka v náhledu)
    Shot result;
    RECT r{};
    bool ok = false;
    if (mode == Mode::Last && IsRectEmpty(&g_cfg.lastRect)) mode = Mode::Area;
    if (mode == Mode::Desktop) {
        r = virt;
        ok = GrabScreen(r, result);
    } else if (mode == Mode::Last) {
        r = g_cfg.lastRect;
        IntersectRect(&r, &r, &virt);
        ok = !IsRectEmpty(&r) && GrabScreen(r, result);
    } else {
        Shot frozen;
        if (GrabScreen(virt, frozen)) {
            RECT sel;
            if (RunSelection(g_inst, mode, frozen, virt, sel)) {
                result = Crop(frozen, sel);
                r = sel;
                OffsetRect(&r, virt.left, virt.top);
                ok = !result.empty();
            }
        }
    }
    if (ok) {
        SetImage(std::move(result), true);
        if (PtInRect(&r, cursorAt)) g_shotCursor = { cursorAt.x - r.left, cursorAt.y - r.top };
        g_cfg.lastRect = r;
        if (mode != Mode::Last) g_cfg.lastMode = mode;
        ConfigSave();
        if (g_cfg.restoreAfter || wasVisible) ShowMain();
        AfterNewImage(true);
    } else if (wasVisible) {
        ShowMain();
    }
    InvalidateAll();
    TrayTip(APP_NAME);
    g_busy = false;
}

// Informace o okně: zachytit nalezené okno (u hlavního okna jeho viditelné okraje bez stínu).
void CaptureWindowNowImpl(HWND w) {
    if (Blocked() || !IsWindow(w)) return;
    g_busy = true;
    bool wasVisible = IsWindowVisible(g_main) && !IsIconic(g_main);
    bool hideMain = g_cfg.hideBefore && wasVisible && GetAncestor(w, GA_ROOT) != g_main;
    if (hideMain) ShowWindow(g_main, SW_HIDE);
    Sleep(hideMain ? 200 : 120);   // DWM musí stihnout skrýt okno nástroje (a hlavní okno)
    RECT r{};
    if (GetAncestor(w, GA_ROOT) != w ||
        FAILED(DwmGetWindowAttribute(w, DWMWA_EXTENDED_FRAME_BOUNDS, &r, sizeof r)) || IsRectEmpty(&r))
        GetWindowRect(w, &r);
    RECT virt = VirtualScreen();
    IntersectRect(&r, &r, &virt);
    Shot result;
    if (!IsRectEmpty(&r) && GrabScreen(r, result)) {
        SetImage(std::move(result), true);
        g_cfg.lastRect = r;
        ConfigSave();
        ShowMain();
        AfterNewImage(true);
    } else {
        if (hideMain) ShowMain();
        SetStatus(T(L"Okno nejde zachytit, je mimo obrazovku nebo už neexistuje."));
    }
    InvalidateAll();
    g_busy = false;
}

void DoCapture(Mode mode) {
    if (Blocked()) return;
    g_busy = true;
    bool wasVisible = IsWindowVisible(g_main) && !IsIconic(g_main);
    if (g_cfg.hideBefore && wasVisible) ShowWindow(g_main, SW_HIDE);
    if (g_cfg.captureDelaySec > 0) {
        g_pendingMode = mode;
        g_pendingWasVisible = wasVisible;
        g_countdown = g_cfg.captureDelaySec;
        TrayTip(FormatW(T(L"Zachycení za %d s"), g_countdown));
        SetStatus(FormatW(T(L"Zachycení za %d s"), g_countdown));
        SetTimer(g_main, kTimerDelay, 1000, nullptr);
        return;
    }
    int wait = g_cfg.delayMs;
    if (g_cfg.hideBefore && wasVisible) wait = std::max(wait, 150);  // dát DWM čas okno skrýt
    if (wait > 0) Sleep(wait);
    CaptureNow(mode, wasVisible);
}

void OnDelayTimer() {
    if (!IsWindowEnabled(g_main)) return;   // modální dialog: počkat, až se zavře
    if (--g_countdown > 0) {
        TrayTip(FormatW(T(L"Zachycení za %d s"), g_countdown));
        SetStatus(FormatW(T(L"Zachycení za %d s"), g_countdown));
        return;
    }
    KillTimer(g_main, kTimerDelay);
    if (g_cfg.delayMs > 0) Sleep(g_cfg.delayMs);
    CaptureNow(g_pendingMode, g_pendingWasVisible);
}

// --- Dialogy -------------------------------------------------------------------

const COMDLG_FILTERSPEC kSaveTypes[] = {
    { L"PNG", L"*.png" }, { L"JPEG", L"*.jpg;*.jpeg" }, { L"BMP", L"*.bmp" }, { L"GIF", L"*.gif" }, { L"TIFF", L"*.tif;*.tiff" },
};
const wchar_t* kSaveExt[] = { L"png", L"jpg", L"bmp", L"gif", L"tif" };

void SaveAs() {
    if (g_shot.empty()) { SetStatus(T(L"Není co uložit. Nejdřív něco zachyťte.")); return; }
    IFileSaveDialog* dlg = nullptr;
    if (FAILED(CoCreateInstance(CLSID_FileSaveDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dlg)))) return;
    dlg->SetFileTypes(_countof(kSaveTypes), kSaveTypes);
    if (!g_cfg.confirmOverwrite) {
        DWORD opt = 0;
        dlg->GetOptions(&opt);
        dlg->SetOptions(opt & ~FOS_OVERWRITEPROMPT);
    }
    UINT idx = 1;
    for (UINT i = 0; i < _countof(kSaveExt); ++i)
        if (ExtForFormat(g_cfg.format) == kSaveExt[i]) idx = i + 1;
    dlg->SetFileTypeIndex(idx);
    dlg->SetDefaultExtension(kSaveExt[idx - 1]);
    std::wstring dir = g_cfg.saveDir;
    if (!dir.empty()) SHCreateDirectoryExW(nullptr, dir.c_str(), nullptr);
    std::wstring name = MakeDefaultFileName();
    dlg->SetFileName(name.c_str());
    IShellItem* folder = nullptr;
    if (!dir.empty() && SUCCEEDED(SHCreateItemFromParsingName(dir.c_str(), nullptr, IID_PPV_ARGS(&folder)))) {
        dlg->SetFolder(folder);
        folder->Release();
    }
    // Když Windows do zvolené složky nedovolí zapsat, nabídne se dialog znovu (jiná složka).
    for (bool again = true; again && SUCCEEDED(dlg->Show(g_main));) {
        again = false;
        IShellItem* it = nullptr;
        if (SUCCEEDED(dlg->GetResult(&it))) {
            PWSTR p = nullptr;
            if (SUCCEEDED(it->GetDisplayName(SIGDN_FILESYSPATH, &p))) {
                std::wstring err;
                HRESULT hr = S_OK;
                if (SaveImage(g_shot, p, err, &hr)) {
                    g_lastSaved = p;
                    SetStatus(T(L"Uloženo."));
                    UpdateTitle();
                    PlayUiSound(UiSound::Save);
                } else if (IsAccessDenied(hr)) {
                    dlg->SetTitle(T(L"Do této složky Windows nedovolí ukládat, vyberte prosím jinou"));
                    again = true;
                } else {
                    SetStatus(err);
                    PlayUiSound(UiSound::Error);
                }
                CoTaskMemFree(p);
            }
            it->Release();
        }
    }
    dlg->Release();
}

void OpenFile() {
    IFileOpenDialog* dlg = nullptr;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dlg)))) return;
    COMDLG_FILTERSPEC types[] = { { T(L"Obrázky"), L"*.png;*.jpg;*.jpeg;*.bmp;*.gif;*.tif;*.tiff;*.webp;*.jxr;*.ico" }, { T(L"Všechny soubory"), L"*.*" } };
    dlg->SetFileTypes(_countof(types), types);
    if (SUCCEEDED(dlg->Show(g_main))) {
        IShellItem* it = nullptr;
        if (SUCCEEDED(dlg->GetResult(&it))) {
            PWSTR p = nullptr;
            if (SUCCEEDED(it->GetDisplayName(SIGDN_FILESYSPATH, &p))) {
                Shot s;
                std::wstring err;
                if (LoadImageFile(p, s, err, g_main)) {
                    SetImage(std::move(s), true);
                    g_lastSaved = p;
                    SetStatus(FormatW(T(L"Otevřeno %d × %d px."), g_shot.w, g_shot.h));
                    UpdateTitle();
                } else if (!err.empty()) {   // prázdné = uživatel velký obrázek odmítl
                    SetStatus(err);
                    PlayUiSound(UiSound::Error);
                }
                CoTaskMemFree(p);
            }
            it->Release();
        }
    }
    dlg->Release();
}

bool IsImageExt(const std::wstring& path) {
    static const wchar_t* const kExt[] = { L"png", L"jpg", L"jpeg", L"bmp", L"gif", L"tif", L"tiff", L"webp", L"jxr", L"ico" };
    const wchar_t* e = PathFindExtensionW(path.c_str());
    if (*e != L'.') return false;
    for (const wchar_t* k : kExt)
        if (!lstrcmpiW(e + 1, k)) return true;
    return false;
}

void OpenSaveDir() {
    std::wstring d = g_cfg.saveDir;
    if (d.empty()) { SetStatus(T(L"Složka snímků není nastavená.")); return; }
    SHCreateDirectoryExW(nullptr, d.c_str(), nullptr);
    DWORD da = GetFileAttributesW(d.c_str());
    if (da == INVALID_FILE_ATTRIBUTES || !(da & FILE_ATTRIBUTE_DIRECTORY) || d.find(L'"') != std::wstring::npos) {
        SetStatus(FormatW(T(L"Složku %s nejde otevřít (chyba %d)."), d.c_str(), (int)ERROR_DIRECTORY));
        return;
    }
    bool fileExists = !g_lastSaved.empty() && GetFileAttributesW(g_lastSaved.c_str()) != INVALID_FILE_ATTRIBUTES;
    // Průzkumník spustit přímo: funguje i tam, kde ShellExecute na složku selže.
    std::wstring args = fileExists ? L"/select,\"" + g_lastSaved + L"\"" : L"\"" + d + L"\"";
    wchar_t win[MAX_PATH];
    GetWindowsDirectoryW(win, MAX_PATH);
    std::wstring exe = std::wstring(win) + L"\\explorer.exe";
    HINSTANCE r = ShellExecuteW(g_main, nullptr, exe.c_str(), args.c_str(), nullptr, SW_SHOWNORMAL);
    if ((INT_PTR)r <= 32) SetStatus(FormatW(T(L"Složku %s nejde otevřít (chyba %d)."), d.c_str(), (int)(INT_PTR)r));
}

// --- Přiblížení a plátno -------------------------------------------------------------

RECT ImageView() {
    RECT rc;
    GetClientRect(g_canvas, &rc);
    if (g_cfg.showPill) rc.bottom = std::max(rc.top, rc.bottom - S(56));   // plovoucí lišta úprav dole
    return rc;
}

double ZoomFactor() {
    if (g_shot.empty()) return 1.0;
    if (!g_cfg.zoomFit) return g_cfg.zoom / 100.0;
    RECT v = ImageView();
    int aw = std::max(1, (int)(v.right - v.left) - S(48));
    int ah = std::max(1, (int)(v.bottom - v.top) - S(32));
    return std::min({ 1.0, (double)aw / g_shot.w, (double)ah / g_shot.h });
}

int ZoomPercent() { return (int)std::lround(ZoomFactor() * 100); }

void SetZoom(int pct, bool fit) {
    if (g_shot.empty()) return;
    // Zachovat bod uprostřed pohledu.
    RECT v = ImageView();
    double old = ZoomFactor();
    const double hw = (v.right - v.left) / 2.0, hh = (v.bottom - v.top) / 2.0;
    // Obrázek, který se do pohledu vejde, je vycentrovaný: jeho střed je i střed pohledu.
    double cx = g_shot.w * old + S(48) <= 2 * hw ? g_shot.w / 2.0 : (g_scrollX - S(24) + hw) / old;
    double cy = g_shot.h * old + S(32) <= 2 * hh ? g_shot.h / 2.0 : (g_scrollY - S(20) + hh) / old;
    g_cfg.zoomFit = fit;
    g_cfg.zoom = std::clamp(pct, 10, 2000);
    double nz = ZoomFactor();
    g_scrollX = (int)(cx * nz + S(24) - hw);
    g_scrollY = (int)(cy * nz + S(20) - hh);
    UpdateCanvas();
    if (Btn* b = g_w.Find(ID_ZOOMMENU)) {
        b->hint = FormatW(L"%d %%", ZoomPercent());
        InvalidateRect(g_main, &b->rc, FALSE);
    }
}

void ZoomStep(int dir) {
    int cur = ZoomPercent();
    int next = cur;
    if (dir > 0) {
        for (int z : kZoomLevels) if (z > cur) { next = z; break; }
    } else {
        for (int i = _countof(kZoomLevels) - 1; i >= 0; --i) if (kZoomLevels[i] < cur) { next = kZoomLevels[i]; break; }
    }
    if (next == cur) return;   // pod 10 % (Přizpůsobit u velkého obrázku) dál nezmenšovat ani neskočit nahoru
    SetZoom(next, false);
}

void UpdateScrollbars() {
    static bool inside = false;   // ukázání nebo schování posuvníku pošle WM_SIZE a ten volá znovu sem
    if (!g_canvas || inside) return;
    double z = ZoomFactor();
    int cw = g_shot.empty() ? 0 : (int)std::lround(g_shot.w * z) + S(48);
    int ch = g_shot.empty() ? 0 : (int)std::lround(g_shot.h * z) + S(32);
    // Které posuvníky jsou potřeba, se počítá z plochy bez nich. Přepnout jen při změně: schovávání a ukazování
    // při každém posunu měnilo velikost plátna uprostřed tažení jezdce.
    const LONG style = GetWindowLongW(g_canvas, GWL_STYLE);
    const bool hadH = (style & WS_HSCROLL) != 0, hadV = (style & WS_VSCROLL) != 0;
    const int sbw = GetSystemMetricsForDpi(SM_CXVSCROLL, g_dpi), sbh = GetSystemMetricsForDpi(SM_CYHSCROLL, g_dpi);
    RECT v = ImageView();
    const int fullW = v.right - v.left + (hadV ? sbw : 0), fullH = v.bottom - v.top + (hadH ? sbh : 0);
    bool needH = false, needV = false;
    if (!g_cfg.zoomFit) {
        needV = ch > fullH;
        needH = cw > fullW - (needV ? sbw : 0);
        if (needH) needV = ch > fullH - sbh;
        if (needV) needH = cw > fullW - sbw;
    }
    if (needH != hadH || needV != hadV) {
        inside = true;
        if (needH != hadH) ShowScrollBar(g_canvas, SB_HORZ, needH);
        if (needV != hadV) ShowScrollBar(g_canvas, SB_VERT, needV);
        inside = false;
        if (g_cfg.zoomFit) {   // bez posuvníků je víc místa, přizpůsobený obrázek je jinak velký
            z = ZoomFactor();
            cw = g_shot.empty() ? 0 : (int)std::lround(g_shot.w * z) + S(48);
            ch = g_shot.empty() ? 0 : (int)std::lround(g_shot.h * z) + S(32);
        }
        v = ImageView();
    }
    const int vw = v.right - v.left, vh = v.bottom - v.top;
    g_scrollX = needH ? std::clamp(g_scrollX, 0, std::max(0, cw - vw)) : 0;
    g_scrollY = needV ? std::clamp(g_scrollY, 0, std::max(0, ch - vh)) : 0;
    SCROLLINFO si{ sizeof si, SIF_RANGE | SIF_PAGE | SIF_POS | SIF_DISABLENOSCROLL };
    si.nMin = 0;
    if (needH) {
        si.nMax = std::max(0, cw - 1);
        si.nPage = vw;
        si.nPos = g_scrollX;
        SetScrollInfo(g_canvas, SB_HORZ, &si, TRUE);
    }
    if (needV) {
        si.nMax = std::max(0, ch - 1);
        si.nPage = vh;
        si.nPos = g_scrollY;
        SetScrollInfo(g_canvas, SB_VERT, &si, TRUE);
    }
}

void UpdateCanvasButtons();

void UpdateCanvas() {
    UpdateScrollbars();
    UpdateCanvasButtons();
    if (Btn* b = g_w.Find(ID_ZOOMMENU)) b->hint = FormatW(L"%d %%", ZoomPercent());
    InvalidateAll();
}

void LayoutCanvasToolbar() {
    g_cw.Clear();
    if (!g_canvas) return;
    if (!g_cfg.showPill) { g_cw.SyncTooltips(); return; }   // Zobrazit: lišta obrázku skrytá
    RECT rc;
    GetClientRect(g_canvas, &rc);
    struct D { UINT id; const wchar_t* ic; const wchar_t* text; const wchar_t* tip; };
    const D defs[] = {
        { ID_FLIPH, Ico::FlipH, L"", T(L"Překlopit vodorovně") },
        { ID_FLIPV, Ico::FlipV, L"", T(L"Překlopit svisle") },
        { ID_ROTL, Ico::RotL, L"", T(L"Otočit doleva") },
        { ID_ROTR, Ico::RotR, L"", T(L"Otočit doprava") },
        { 0, nullptr, nullptr, nullptr },
        { ID_FRAME, Ico::Frame, T(L"Rámeček"), T(L"Přidat rámeček") },
        { ID_CURSOR, Ico::Cursor, T(L"Kurzor"), T(L"Přidat kurzor do obrázku") },
        { 0, nullptr, nullptr, nullptr },
        { ID_SAVEAS, Ico::Save, T(L"Uložit"), T(L"Uložit jako (Ctrl+S)") },
    };
    HDC dc = GetDC(g_canvas);
    int total = 0;
    std::vector<Btn> bs;
    for (bool narrow : { false, true }) {   // úzké okno: Rámeček a Kurzor jen jako ikony s tooltipem
    if (narrow && total + S(8) <= rc.right) break;
    total = 0;
    bs.clear();
    for (const D& d : defs) {
        Btn b;
        if (!d.ic) {
            b.kind = BtnKind::Separator;
        } else {
            b.id = d.id;
            b.icon = d.ic;
            if (!narrow || d.id == ID_SAVEAS) b.text = d.text;
            b.tip = d.tip;
            if (d.id == ID_SAVEAS) {   // hlavní akce lišty: modré tlačítko jako Zachytit
                b.kind = BtnKind::Primary;
                b.bold = true;
                b.iconPx = 18;
            }
        }
        int w = b.kind == BtnKind::Separator ? S(9) : MeasureBtnWidth(dc, b, g_dpi);
        if (b.kind == BtnKind::Primary) w += S(6);
        b.rc = { 0, 0, w, S(32) };
        total += w + S(2);
        bs.push_back(b);
    }
    }
    ReleaseDC(g_canvas, dc);
    total -= S(2);
    int x = (rc.right - total) / 2, y = rc.bottom - S(12) - S(5) - S(32);
    for (Btn& b : bs) {
        int w = b.rc.right;
        b.rc = { x, y, x + w, y + S(32) };
        x += w + S(2);
        b.disabled = g_shot.empty();
        g_cw.Add(b);
    }
    g_cw.SyncTooltips();
}

void UpdateCanvasButtons() {
    for (Btn& b : g_cw.items) b.disabled = g_shot.empty();
    for (Btn& b : g_w.items) if (b.id == ID_SAVEAS) b.disabled = g_shot.empty();   // na liště i vedle Zachytit
    for (UINT id : { (UINT)ID_COPY, (UINT)ID_PRINT, (UINT)ID_ZOOMIN, (UINT)ID_ZOOMOUT, (UINT)ID_ZOOMMENU })
        if (Btn* b = g_w.Find(id)) b->disabled = g_shot.empty();
    if (Btn* b = g_w.Find(ID_UNDO)) b->disabled = g_undo.empty();
    if (Btn* b = g_w.Find(ID_REDO)) b->disabled = g_redo.empty();
}

void PaintCanvas(HDC dc, const RECT& rc) {
    const Palette& P = Pal();
    COLORREF bg = g_cfg.canvasColor ? g_cfg.canvasColor : P.canvas;
    FillRect2(dc, rc, bg);
    RECT v = ImageView();
    if (!g_shot.empty()) {
        double z = ZoomFactor();
        int dw = std::max(1, (int)std::lround(g_shot.w * z)), dh = std::max(1, (int)std::lround(g_shot.h * z));
        int contentW = dw + S(48), contentH = dh + S(32);
        int vw = v.right - v.left, vh = v.bottom - v.top;
        int dx = v.left + (contentW <= vw ? (vw - dw) / 2 : S(24) - g_scrollX);
        int dy = v.top + (contentH <= vh ? (vh - dh) / 2 : S(20) - g_scrollY);
        // 1px obrys obrázku: černá 10 % ve světlém, bílá 10 % v tmavém režimu (zásady UI).
        // Stín jako v návrhu (0 2px 8px, černá 14 %): vrstvy od vnějšího okraje ke snímku.
        int saved = SaveDC(dc);
        IntersectClipRect(dc, v.left, v.top, v.right, v.bottom);   // ani stín nesmí pod lištu
        int blur = S(8), off = S(2);
        for (int i = blur; i >= 1; --i) {
            double f = 1.0 - (double)(i - 1) / blur;   // 1 u snímku, k nule na okraji
            RECT sr{ dx - i, dy + off - i, dx + dw + i, dy + dh + off + i };
            FillRect2(dc, sr, Blend(bg, RGB(0, 0, 0), 0.14 * f * f));
        }
        RECT outline{ dx - 1, dy - 1, dx + dw + 1, dy + dh + 1 };
        FillRect2(dc, outline, Blend(bg, UiIsDark() ? RGB(255, 255, 255) : RGB(0, 0, 0), 0.1));
        BITMAPINFO bi{};
        bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bi.bmiHeader.biWidth = g_shot.w;
        bi.bmiHeader.biHeight = -g_shot.h;
        bi.bmiHeader.biPlanes = 1;
        bi.bmiHeader.biBitCount = 32;
        bi.bmiHeader.biCompression = BI_RGB;
        if (z < 1.0) {
            SetStretchBltMode(dc, HALFTONE);
            SetBrushOrgEx(dc, 0, 0, nullptr);
            StretchDIBits(dc, dx, dy, dw, dh, 0, 0, g_shot.w, g_shot.h, g_shot.px.data(), &bi, DIB_RGB_COLORS, SRCCOPY);
        } else {
            // Při zvětšení kreslit jen viditelné pixely (rychlé i při 2000 %).
            int sx0 = std::max(0, (int)std::floor((v.left - dx) / z)), sy0 = std::max(0, (int)std::floor((v.top - dy) / z));
            int sx1 = std::min(g_shot.w, (int)std::ceil((v.right - dx) / z) + 1), sy1 = std::min(g_shot.h, (int)std::ceil((v.bottom - dy) / z) + 1);
            if (sx1 > sx0 && sy1 > sy0) {
                SetStretchBltMode(dc, COLORONCOLOR);
                int ox = dx + (int)std::lround(sx0 * z), oy = dy + (int)std::lround(sy0 * z);
                int ow = (int)std::lround(sx1 * z) - (int)std::lround(sx0 * z), oh = (int)std::lround(sy1 * z) - (int)std::lround(sy0 * z);
                // Předat jen viditelné řádky jako samostatný obrázek. Zdrojové Y u obrázků shora dolů GDI při 1:1
                // někdy počítá shora a jindy odspodu, na konci dlouhého obrázku se pak kreslil jeho začátek.
                bi.bmiHeader.biHeight = -(sy1 - sy0);
                const BYTE* rows = g_shot.px.data() + (size_t)sy0 * g_shot.w * 4;
                StretchDIBits(dc, ox, oy, ow, oh, sx0, 0, sx1 - sx0, sy1 - sy0, rows, &bi, DIB_RGB_COLORS, SRCCOPY);
            }
        }
        // Nastavení, Zachycení: značka tam, kde byl kurzor (jen v náhledu, do souboru se nekreslí).
        if (g_cfg.markCursor && g_shotCursor.x >= 0) {
            int mx = dx + (int)std::lround((g_shotCursor.x + 0.5) * z), my = dy + (int)std::lround((g_shotCursor.y + 0.5) * z);
            int arm = S(10), gap = S(3);
            COLORREF red = RGB(0xE8, 0x11, 0x23);
            for (int pass = 0; pass < 2; ++pass) {   // bílý obrys pod červeným křížem, aby byl vidět na každém pozadí
                int w = pass == 0 ? S(2) + 2 : S(2);
                COLORREF c = pass == 0 ? RGB(255, 255, 255) : red;
                int o = w / 2;
                FillRect2(dc, RECT{ mx - arm, my - o, mx - gap, my - o + w }, c);
                FillRect2(dc, RECT{ mx + gap + 1, my - o, mx + arm + 1, my - o + w }, c);
                FillRect2(dc, RECT{ mx - o, my - arm, mx - o + w, my - gap }, c);
                FillRect2(dc, RECT{ mx - o, my + gap + 1, mx - o + w, my + arm + 1 }, c);
            }
        }
        RestoreDC(dc, saved);
    } else {
        int cx = (v.left + v.right) / 2, cy = (v.top + v.bottom) / 2;
        HFONT ft = UiFont(20, FW_SEMIBOLD, g_dpi), fp = UiFont(14, FW_NORMAL, g_dpi);
        std::wstring para = T(L"Vyberte režim vlevo a klikněte na Zachytit, nebo použijte klávesovou zkratku. "
                            L"Obrázek můžete také otevřít (Ctrl+O) nebo vložit ze schránky (Ctrl+V).");
        int pw = std::min(S(420), (int)(v.right - v.left) - S(48));
        RECT pr{ 0, 0, pw, 0 };
        HGDIOBJ of = SelectObject(dc, fp);
        DrawTextW(dc, para.c_str(), (int)para.size(), &pr, DT_CALCRECT | DT_WORDBREAK | DT_CENTER | DT_NOPREFIX);
        SelectObject(dc, of);
        int th = S(28), gap = S(8), total = th + gap + (pr.bottom - pr.top);
        int y = cy - total / 2;
        DrawSvgIcon(dc, Ico::App, cx - S(24), y - S(64), S(48), P.muted, 1.25f);
        RECT t{ v.left, y, v.right, y + th };
        DrawTextIn(dc, ft, P.text, T(L"Zachyťte obrazovku"), t, DT_CENTER | DT_SINGLELINE | DT_VCENTER);
        RECT p{ cx - pw / 2, y + th + gap, cx - pw / 2 + pw, y + total };
        DrawTextIn(dc, fp, P.muted, para, p, DT_CENTER | DT_WORDBREAK);
    }
    // Plovoucí lišta úprav (pod obrázkem, neposouvá se).
    if (!g_cw.items.empty()) {
        RECT pill{ g_cw.items.front().rc.left - S(4), g_cw.items.front().rc.top - S(4),
                   g_cw.items.back().rc.right + S(4), g_cw.items.front().rc.bottom + S(4) };
        FillRound(dc, pill, (float)S(8), P.surface);
        StrokeRound(dc, pill, (float)S(8), P.line, (float)S(1));
        g_cw.Paint(dc, g_dpi, rc);
    }
}

// --- Rozvržení hlavního okna ------------------------------------------------------------

void PlaceEdit(HWND e, const RECT& field) {
    int eh = S(20);
    SetWindowPos(e, nullptr, field.left + S(10), field.top + (field.bottom - field.top - eh) / 2,
                 field.right - field.left - S(20), eh, SWP_NOZORDER | SWP_NOACTIVATE);
    SendMessageW(e, WM_SETFONT, (WPARAM)UiFont(14, FW_NORMAL, g_dpi), TRUE);
    SendMessageW(e, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN, 0);
}

void SyncEdits() {
    g_syncingEdits = true;
    SetWindowTextW(g_editW, std::to_wstring(g_cfg.fixedW).c_str());
    SetWindowTextW(g_editH, std::to_wstring(g_cfg.fixedH).c_str());
    g_syncingEdits = false;
}

void Layout() {
    if (!g_main) return;
    RECT rc;
    GetClientRect(g_main, &rc);
    g_w.Clear();
    g_labels.clear();
    HDC dc = GetDC(g_main);

    // Lišta
    // Vlastní záhlaví (40 px): ikona, název, soubor, motiv a tlačítka okna
    g_title = { 0, 0, rc.right, S(40) };
    {
        bool maxed = IsZoomed(g_main) != FALSE;
        struct C { UINT id; const wchar_t* ic; int px; const wchar_t* tip; bool danger; };
        const C caps[] = {
            { ID_CLOSE, Ico::Close, 14, T(L"Zavřít"), true },
            { ID_MAX, maxed ? Ico::Restore : Ico::Maximize, 14, maxed ? T(L"Obnovit") : T(L"Maximalizovat"), false },
            { ID_MIN, Ico::Minus, 14, g_cfg.minToTray ? T(L"Minimalizovat do oznamovací oblasti") : T(L"Minimalizovat"), false },
            { ID_THEME, UiIsDark() ? Ico::Sun : Ico::Moon, 16, UiIsDark() ? T(L"Přepnout na světlý vzhled") : T(L"Přepnout na tmavý vzhled"), false },
        };
        int cx = rc.right;
        for (const C& c : caps) {
            Btn b;
            b.id = c.id;
            b.kind = BtnKind::Caption;
            b.icon = c.ic;
            b.iconPx = c.px;
            b.tip = c.tip;
            b.danger = c.danger;
            b.rc = { cx - S(46), 0, cx, S(40) };
            cx -= S(46);
            g_w.Add(b);
        }
    }
    g_toolbar = { 0, g_title.bottom, rc.right, g_title.bottom + (g_cfg.showToolbar ? S(48) : 0) };
    size_t toolbarFrom = g_w.items.size();
    struct D { UINT id; const wchar_t* ic; const wchar_t* text; const wchar_t* tip; };
    const D left[] = {
        { ID_OPEN, Ico::Open, T(L"Otevřít"), T(L"Otevřít obrázek (Ctrl+O)") },
        { ID_SAVEAS, Ico::Save, T(L"Uložit"), T(L"Uložit jako (Ctrl+S)") },
        { ID_COPY, Ico::Copy, T(L"Kopírovat"), T(L"Kopírovat do schránky (Ctrl+C)") },
        { ID_PASTE, Ico::Paste, L"", T(L"Vložit ze schránky (Ctrl+V)") },
        { ID_PRINT, Ico::Print, L"", T(L"Tisk (Ctrl+P)") },
        { 0, nullptr, nullptr, nullptr },
        { ID_UNDO, Ico::Undo, L"", T(L"Zpět (Ctrl+Z)") },
        { ID_REDO, Ico::Redo, L"", T(L"Znovu (Ctrl+Y)") },
        { 0, nullptr, nullptr, nullptr },
        { ID_TOOL_BASE + 0, Ico::Ruler, L"", T(L"Pravítko") },
        { ID_TOOL_BASE + 1, Ico::Zoom, L"", T(L"Lupa") },
        { ID_TOOL_BASE + 2, Ico::Picker, L"", T(L"Kapátko barev") },
        { ID_TOOL_BASE + 3, Ico::WinInfo, L"", T(L"Informace o okně") },
    };
    std::vector<Btn> lb;
    for (const D& d : left) {
        Btn b;
        if (!d.ic) b.kind = BtnKind::Separator;
        else { b.id = d.id; b.icon = d.ic; b.text = d.text; b.tip = d.tip; }
        if (d.ic && d.id >= ID_TOOL_BASE && d.id < ID_TOOL_BASE + kToolCount) {
            const HotKey& k = g_cfg.toolHk[d.id - ID_TOOL_BASE];
            if (k.active) b.tip += L" (" + HotKeyText(k) + L")";
        }
        lb.push_back(b);
    }
    Btn tog;
    tog.id = ID_AUTOSAVE;
    tog.kind = BtnKind::Toggle;
    tog.text = T(L"Automatické ukládání");
    tog.on = g_cfg.autoSave;
    tog.tip = g_cfg.autoSave ? T(L"Automatické ukládání je zapnuté, snímky se ukládají do ") + g_cfg.saveDir
                             : T(L"Automatické ukládání je vypnuté, snímek zůstane v okně a ve schránce");
    Btn more;
    more.id = ID_MORE;
    more.icon = Ico::Settings;
    more.tip = T(L"Nastavení a další volby (Ctrl+G)");

    auto widthOf = [&](const std::vector<Btn>& v) {
        int w = 0;
        for (const Btn& b : v) w += MeasureBtnWidth(dc, b, g_dpi) + S(2);
        return w;
    };
    int need = S(8) + widthOf(lb) + S(16) + MeasureBtnWidth(dc, tog, g_dpi) + S(42) + S(8);
    if (need > rc.right) {   // úzké okno: popisky pryč, zůstanou ikony s tooltipy
        for (Btn& b : lb) b.text.clear();
        tog.text.clear();
    }
    int x = S(8), y = g_toolbar.top + S(4);
    for (Btn& b : lb) {
        int w = MeasureBtnWidth(dc, b, g_dpi);
        b.rc = { x, y, x + w, y + S(40) };
        x += w + S(2);
        g_w.Add(b);
    }
    int rx = rc.right - S(8);
    more.rc = { rx - S(40), y, rx, y + S(40) };
    rx -= S(42);
    g_w.Add(more);
    int tw = tog.text.empty() ? S(52) : MeasureBtnWidth(dc, tog, g_dpi);
    tog.rc = { rx - tw, y, rx, y + S(40) };
    g_w.Add(tog);
    if (!g_cfg.showToolbar) g_w.items.resize(toolbarFrom);   // Zobrazit: hlavní lišta skrytá

    // Stavový řádek
    g_statusRc = { 0, rc.bottom - (g_cfg.showStatus ? S(36) : 0), rc.right, rc.bottom };
    if (g_cfg.showStatus) {
        int sy = g_statusRc.top + S(4), sh = S(28);
        Btn plus; plus.id = ID_ZOOMIN; plus.icon = Ico::Plus; plus.iconPx = 14; plus.tip = T(L"Přiblížit (Ctrl++)");
        Btn minus; minus.id = ID_ZOOMOUT; minus.icon = Ico::Minus; minus.iconPx = 14; minus.tip = T(L"Oddálit (Ctrl+-)");
        Btn zm; zm.id = ID_ZOOMMENU; zm.kind = BtnKind::Dropdown; zm.textPx = 12; zm.tip = T(L"Přiblížení");
        zm.hint = FormatW(L"%d %%", ZoomPercent());
        int zr = rc.right - S(8);
        plus.rc = { zr - S(28), sy, zr, sy + sh };
        zm.rc = { plus.rc.left - S(2) - S(84), sy, plus.rc.left - S(2), sy + sh };
        minus.rc = { zm.rc.left - S(2) - S(28), sy, zm.rc.left - S(2), sy + sh };
        g_w.Add(minus); g_w.Add(zm); g_w.Add(plus);
        g_statusTextRight = minus.rc.left - S(16);
    }

    // Panel Zachytit
    g_rail = { 0, g_toolbar.bottom + 1, g_cfg.showRail ? S(312) : 0, g_statusRc.top };
    size_t railFrom = g_w.items.size(), railLabels = g_labels.size();
    int px = g_rail.left + S(12), pr = g_rail.right - S(12) - 1;
    int py = g_rail.top + S(16);
    g_labels.push_back({ { px + S(12), py, pr, py + S(16) }, T(L"Zachytit"), 12, true, false });
    py += S(16) + S(6);
    const wchar_t* icons[kModeCount] = { Ico::Fixed, Ico::Area, Ico::Window, Ico::Desktop, Ico::Last };
    for (int i = 0; i < kModeCount; ++i) {
        Btn b;
        b.id = ID_MODE_BASE + i;
        b.kind = BtnKind::Mode;
        b.icon = icons[i];
        b.text = T(kModeNames[i]);
        b.selected = (int)g_cfg.railMode == i;
        const HotKey& k = g_cfg.hk[i];
        b.hint = k.active ? HotKeyText(k) : L"";
        b.warnHint = k.active && !g_hkOk[i] && !g_renderOnly;
        b.tip = b.warnHint ? T(L"Zkratku ") + b.hint + T(L" teď používá jiná aplikace. Dvojklik zachytí.") : T(L"Dvojklik nebo Enter zachytí");
        b.rc = { px, py, pr, py + S(40) };
        g_w.Add(b);
        py += S(40) + S(4);
    }
    py += S(12) - S(4);
    g_divider = { px, py, pr, py + 1 };
    py += 1 + S(12);
    bool fixed = g_cfg.railMode == Mode::Fixed;
    int fx = px + S(4), fr = pr - S(4);
    if (fixed) {
        int colW = (fr - fx - S(16) - 2 * S(6)) / 2;
        g_labels.push_back({ { fx, py, fx + colW, py + S(16) }, T(L"Šířka"), 12, false, false });
        g_labels.push_back({ { fr - colW, py, fr, py + S(16) }, T(L"Výška"), 12, false, false });
        py += S(16) + S(4);
        g_fieldW = { fx, py, fx + colW, py + S(32) };
        g_fieldH = { fr - colW, py, fr, py + S(32) };
        g_times = { g_fieldW.right + S(6), py, g_fieldH.left - S(6), py + S(32) };
        PlaceEdit(g_editW, g_fieldW);
        PlaceEdit(g_editH, g_fieldH);
        ShowWindow(g_editW, SW_SHOW);
        ShowWindow(g_editH, SW_SHOW);
        py += S(32) + S(10);
        g_labels.push_back({ { fx, py, fr, py + S(16) }, T(L"Uložené velikosti"), 12, false, false });
        py += S(16) + S(4);
        Btn dd;
        dd.id = ID_SIZES;
        dd.kind = BtnKind::Dropdown;
        dd.textPx = 14;
        dd.hint = T(L"Vyberte velikost");
        dd.rc = { fx, py, fr, py + S(32) };
        g_w.Add(dd);
        py += S(32) + S(10);
        Btn ss;
        ss.id = ID_SAVESIZE;
        ss.icon = Ico::Plus;
        ss.iconPx = 16;
        ss.text = T(L"Uložit tuto velikost");
        ss.accentText = true;
        int sw = MeasureBtnWidth(dc, ss, g_dpi);
        ss.rc = { fx, py, fx + sw, py + S(32) };
        g_w.Add(ss);
        py += S(32);
    } else {
        ShowWindow(g_editW, SW_HIDE);
        ShowWindow(g_editH, SW_HIDE);
        SetRectEmpty(&g_fieldW);
        SetRectEmpty(&g_fieldH);
        SetRectEmpty(&g_times);
        std::wstring hint = T(kModeHints[(int)g_cfg.railMode]);
        RECT hr{ px + S(12), py, pr - S(12), py };
        HGDIOBJ of = SelectObject(dc, UiFont(13, FW_NORMAL, g_dpi));
        DrawTextW(dc, hint.c_str(), (int)hint.size(), &hr, DT_CALCRECT | DT_WORDBREAK | DT_NOPREFIX);
        SelectObject(dc, of);
        hr.right = pr - S(12);
        g_labels.push_back({ hr, hint, 13, false, true });
        py = hr.bottom;
    }
    py += S(12);
    g_labels.push_back({ { fx, py, fr, py + S(16) }, T(L"Zpoždění"), 12, false, false });
    py += S(16) + S(4);
    Btn dl;
    dl.id = ID_DELAY;
    dl.kind = BtnKind::Dropdown;
    dl.textPx = 14;
    dl.hint = DelayText(g_cfg.captureDelaySec);
    dl.rc = { fx, py, fr, py + S(32) };
    g_w.Add(dl);
    Btn go;
    go.id = ID_CAPTURE_GO;
    go.kind = BtnKind::Primary;
    go.icon = Ico::App;
    go.text = T(L"Zachytit");
    go.tip = T(L"Zachytit vybraným režimem (Enter)");
    int goTop = std::max<int>(g_rail.bottom - S(16) - S(44), py + S(32) + S(16));
    const int goW = (pr - px - S(8)) / 2;
    go.rc = { px, goTop, px + goW, goTop + S(44) };
    g_w.Add(go);
    Btn sv;   // vedle Zachytit, šedě: hlavní akce zůstává jedna
    sv.id = ID_SAVEAS;
    sv.kind = BtnKind::Secondary;
    sv.icon = Ico::Save;
    sv.text = T(L"Uložit snímek");
    sv.tip = T(L"Uložit jako (Ctrl+S)");
    sv.rc = { pr - goW, goTop, pr, goTop + S(44) };
    g_w.Add(sv);
    g_minClientH = py + S(32) + S(16) + S(44) + S(16) + (rc.bottom - g_rail.bottom);   // obsah panelu + tlačítko + spodní lišta
    if (!g_cfg.showRail) {   // Zobrazit: panel zachycení skrytý
        g_w.items.resize(railFrom);
        g_labels.resize(railLabels);
        ShowWindow(g_editW, SW_HIDE);
        ShowWindow(g_editH, SW_HIDE);
        SetRectEmpty(&g_fieldW);
        SetRectEmpty(&g_fieldH);
        SetRectEmpty(&g_times);
        SetRectEmpty(&g_divider);
        g_minClientH = 0;
    }
    if (!g_renderOnly && g_minClientH > rc.bottom && !IsZoomed(g_main)) PostMessageW(g_main, WM_APP_FITRAIL, 0, 0);

    ReleaseDC(g_main, dc);

    // Plátno
    g_canvasRc = { g_rail.right, g_toolbar.bottom + 1, rc.right, g_statusRc.top };
    if (g_canvas) {
        SetWindowPos(g_canvas, nullptr, g_canvasRc.left, g_canvasRc.top, g_canvasRc.right - g_canvasRc.left,
                     g_canvasRc.bottom - g_canvasRc.top, SWP_NOZORDER | SWP_NOACTIVATE);
        LayoutCanvasToolbar();
        UpdateScrollbars();
    }
    UpdateCanvasButtons();
    g_w.SyncTooltips();
}

void PaintMain(HDC dc, const RECT& rc, const RECT& clip) {
    const Palette& P = Pal();
    FillRect2(dc, rc, P.bg);
    {
        // Záhlaví: ikona v barvě akcentu, název aplikace a název souboru (šedě)
        int ip = S(18), ty = (g_title.bottom - ip) / 2;
        DrawSvgIcon(dc, Ico::App, S(14), ty, ip, g_active ? P.accent : P.muted);
        HFONT tf = UiFont(12, FW_NORMAL, g_dpi);
        int tx = S(14) + ip + S(12);
        int capLeft = g_title.right;
        for (const Btn& b : g_w.items) if (b.kind == BtnKind::Caption) capLeft = std::min(capLeft, (int)b.rc.left);
        std::wstring app = APP_NAME;
        int aw = MeasureText(dc, tf, app).cx;
        RECT ar{ tx, 0, std::min(tx + aw + S(2), capLeft - S(8)), g_title.bottom };
        DrawTextIn(dc, tf, g_active ? P.text : P.muted, app, ar, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        std::wstring file;
        if (!g_lastSaved.empty()) {
            size_t k = g_lastSaved.find_last_of(L'\\');
            file = k == std::wstring::npos ? g_lastSaved : g_lastSaved.substr(k + 1);
        } else if (!g_shot.empty()) {
            file = T(L"neuloženo");
        }
        if (!file.empty()) {
            RECT fr{ tx + aw + S(8), 0, capLeft - S(8), g_title.bottom };
            DrawTextIn(dc, tf, P.muted, file, fr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_PATH_ELLIPSIS);
        }
    }
    RECT l1{ 0, g_toolbar.bottom, rc.right, g_toolbar.bottom + 1 };
    FillRect2(dc, l1, P.line);
    RECT l2{ g_rail.right - 1, g_rail.top, g_rail.right, g_rail.bottom };
    FillRect2(dc, l2, P.line);
    RECT l3{ 0, g_statusRc.top, rc.right, g_statusRc.top + 1 };
    FillRect2(dc, l3, P.line);
    FillRect2(dc, g_divider, P.line);
    for (const Label& l : g_labels) {
        COLORREF c = P.muted;
        DrawTextIn(dc, UiFont(l.px, l.bold ? FW_SEMIBOLD : FW_NORMAL, g_dpi), c, l.text, l.rc,
                   l.wrap ? DT_WORDBREAK : (DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS));
    }
    for (const RECT* f : { &g_fieldW, &g_fieldH }) {
        if (IsRectEmpty(f)) continue;
        bool focus = GetFocus() == (f == &g_fieldW ? g_editW : g_editH);
        FillRound(dc, *f, (float)S(4), P.field);
        StrokeRound(dc, *f, (float)S(4), P.fieldLine, (float)S(1));
        RECT bot{ f->left + S(2), f->bottom - (focus ? S(2) : 1), f->right - S(2), f->bottom };
        FillRect2(dc, bot, focus ? P.accent : P.fieldBottom);
    }
    if (!IsRectEmpty(&g_times))
        DrawTextIn(dc, UiFont(14, FW_NORMAL, g_dpi), P.muted, L"×", g_times, DT_CENTER | DT_VCENTER | DT_SINGLELINE);

    // Stavový řádek
    std::vector<std::wstring> parts;
    if (!g_shot.empty()) {
        parts.push_back(FormatW(L"%d × %d px", g_shot.w, g_shot.h));
        parts.push_back(L"24 bit");
    }
    if (!g_status.empty()) parts.push_back(g_status);
    else if (!g_lastSaved.empty()) parts.push_back(T(L"Uloženo do: ") + g_lastSaved);
    else if (!g_shot.empty()) parts.push_back(T(L"Neuloženo"));
    int sx = S(16);
    HFONT sf = UiFont(12, FW_NORMAL, g_dpi);
    for (size_t i = 0; i < parts.size(); ++i) {
        bool last = i + 1 == parts.size();
        int w = last ? g_statusTextRight - sx : MeasureText(dc, sf, parts[i]).cx;
        if (w <= 0) break;
        RECT r{ sx, g_statusRc.top + 1, sx + w, g_statusRc.bottom };
        DrawTextIn(dc, sf, P.muted, parts[i], r, DT_LEFT | DT_VCENTER | DT_SINGLELINE | (last ? DT_PATH_ELLIPSIS : 0));
        sx += w + S(16);
    }
    g_w.Paint(dc, g_dpi, clip);
}

// --- Rozbalovací nabídky ---------------------------------------------------------

UINT PopupAt(HMENU m, const RECT& r, HWND owner) {
    RECT sr = r;
    MapWindowPoints(owner, nullptr, (POINT*)&sr, 2);
    TPMPARAMS tp{ sizeof tp, sr };
    return (UINT)TrackPopupMenuEx(m, TPM_RETURNCMD | TPM_LEFTALIGN | TPM_TOPALIGN | TPM_VERTICAL, sr.left, sr.bottom, owner, &tp);
}

std::vector<std::pair<int, int>> ParseSizes() {
    std::vector<std::pair<int, int>> out;
    const std::wstring& s = g_cfg.fixedSizes;
    size_t i = 0;
    while (i < s.size()) {
        size_t c = s.find(L',', i);
        if (c == std::wstring::npos) c = s.size();
        int w = 0, h = 0;
        if (ParseWxH(s.substr(i, c - i).c_str(), w, h) && w > 0 && h > 0 && w <= 30000 && h <= 30000) out.push_back({ w, h });
        i = c + 1;
    }
    return out;
}

void ShowSizesMenu(const RECT& r) {
    auto sizes = ParseSizes();
    HMENU m = CreatePopupMenu();
    for (size_t i = 0; i < sizes.size(); ++i) {
        bool cur = sizes[i].first == g_cfg.fixedW && sizes[i].second == g_cfg.fixedH;
        std::wstring t = FormatW(L"%d × %d", sizes[i].first, sizes[i].second);
        if (sizes[i].first == sizes[i].second && sizes[i].first <= 64) t += T(L" (ikona)");
        AppendMenuW(m, MF_STRING | (cur ? MF_CHECKED : 0), ID_SIZE_ITEM + i, t.c_str());
    }
    if (sizes.empty()) AppendMenuW(m, MF_STRING | MF_GRAYED, 0, T(L"Žádné uložené velikosti"));
    UINT id = PopupAt(m, r, g_main);
    DestroyMenu(m);
    if (id >= ID_SIZE_ITEM && id < ID_SIZE_ITEM + sizes.size()) {
        g_cfg.fixedW = sizes[id - ID_SIZE_ITEM].first;
        g_cfg.fixedH = sizes[id - ID_SIZE_ITEM].second;
        SyncEdits();
        ConfigSave();
    }
}

void SaveCurrentSize() {
    for (auto& s : ParseSizes())
        if (s.first == g_cfg.fixedW && s.second == g_cfg.fixedH) {
            SetStatus(FormatW(T(L"Velikost %d × %d už v seznamu je."), g_cfg.fixedW, g_cfg.fixedH));
            return;
        }
    if (!g_cfg.fixedSizes.empty()) g_cfg.fixedSizes += L",";
    g_cfg.fixedSizes += FormatW(L"%dx%d", g_cfg.fixedW, g_cfg.fixedH);
    ConfigSave();
    SetStatus(FormatW(T(L"Velikost %d × %d uložena do seznamu."), g_cfg.fixedW, g_cfg.fixedH));
}

void ShowDelayMenu(const RECT& r) {
    HMENU m = CreatePopupMenu();
    for (int i = 0; i < (int)_countof(kDelays); ++i)
        AppendMenuW(m, MF_STRING | (kDelays[i] == g_cfg.captureDelaySec ? MF_CHECKED : 0), ID_DELAY_ITEM + i, DelayText(kDelays[i]).c_str());
    UINT id = PopupAt(m, r, g_main);
    DestroyMenu(m);
    if (id >= ID_DELAY_ITEM && id < ID_DELAY_ITEM + _countof(kDelays)) {
        g_cfg.captureDelaySec = kDelays[id - ID_DELAY_ITEM];
        ConfigSave();
        if (Btn* b = g_w.Find(ID_DELAY)) {
            b->hint = DelayText(g_cfg.captureDelaySec);
            InvalidateRect(g_main, &b->rc, FALSE);
        }
    }
}

void ShowZoomMenu(const RECT& r) {
    HMENU m = CreatePopupMenu();
    int cur = ZoomPercent();
    for (int i = 0; i < (int)_countof(kZoomLevels); ++i)
        AppendMenuW(m, MF_STRING | (!g_cfg.zoomFit && kZoomLevels[i] == cur ? MF_CHECKED : 0), ID_ZOOM_ITEM + i, FormatW(L"%d %%", kZoomLevels[i]).c_str());
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING | (g_cfg.zoomFit ? MF_CHECKED : 0), ID_ZOOMFIT, T(L"Přizpůsobit oknu\tCtrl+0"));
    UINT id = PopupAt(m, r, g_main);
    DestroyMenu(m);
    if (id >= ID_ZOOM_ITEM && id < ID_ZOOM_ITEM + _countof(kZoomLevels)) SetZoom(kZoomLevels[id - ID_ZOOM_ITEM], false);
    else if (id == ID_ZOOMFIT) SetZoom(100, true);
}

void ApplyTheme() {
    UiSetThemeMode(g_cfg.themeMode);
    UiApplyWindowTheme(g_main);
    if (g_canvas) UiThemeControl(g_canvas);
    if (g_fieldBrush) DeleteObject(g_fieldBrush);
    g_fieldBrush = CreateSolidBrush(Pal().field);
    ToolsThemeChanged();
    Layout();
    InvalidateAll();
    if (g_editW) InvalidateRect(g_editW, nullptr, TRUE);
    if (g_editH) InvalidateRect(g_editH, nullptr, TRUE);
}

void SyncTrayIcon() {
    if (g_cfg.trayAlways || !IsWindowVisible(g_main)) TrayAdd();
    else TrayRemove();
}

void OnSettingsApplied() {
    RegisterHotkeys();
    SyncTrayIcon();
    ApplyTheme();
    if (g_cfg.updateCheck && UpdateDue()) SetTimer(g_main, kTimerUpdate, 30 * 1000, nullptr);
}

HMENU ViewMenu() {
    HMENU v = CreatePopupMenu();
    AppendMenuW(v, MF_STRING | (g_cfg.showToolbar ? MF_CHECKED : 0), ID_VIEW_TOOLBAR, T(L"Hlavní lišta"));
    AppendMenuW(v, MF_STRING | (g_cfg.showPill ? MF_CHECKED : 0), ID_VIEW_PILL, T(L"Lišta obrázku"));
    AppendMenuW(v, MF_STRING | (g_cfg.showRail ? MF_CHECKED : 0), ID_VIEW_RAIL, T(L"Panel zachycení"));
    AppendMenuW(v, MF_STRING | (g_cfg.showStatus ? MF_CHECKED : 0), ID_VIEW_STATUS, T(L"Stavový řádek"));
    AppendMenuW(v, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(v, MF_STRING, ID_VIEW_ALL, T(L"Ukázat vše"));
    AppendMenuW(v, MF_STRING, ID_VIEW_NONE, T(L"Skrýt vše"));
    AppendMenuW(v, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(v, MF_STRING | (g_cfg.zoomFit ? MF_CHECKED : 0), ID_ZOOMFIT, T(L"Přizpůsobit oknu\tCtrl+0"));
    return v;
}

HMENU FileMenu() {
    HMENU f = CreatePopupMenu();
    UINT on = (!g_lastSaved.empty() && GetFileAttributesW(g_lastSaved.c_str()) != INVALID_FILE_ATTRIBUTES) ? MF_STRING : MF_STRING | MF_GRAYED;
    AppendMenuW(f, on, ID_FILE_VIEW, T(L"Otevřít v prohlížeči obrázků"));
    AppendMenuW(f, on, ID_FILE_RENAME, T(L"Přejmenovat soubor..."));
    AppendMenuW(f, on, ID_FILE_DELETE, T(L"Smazat soubor do koše"));
    return f;
}

void ShowMoreMenu(const RECT& r) {
    HMENU m = CreatePopupMenu();
    AppendMenuW(m, MF_STRING, ID_SETTINGS, T(L"Nastavení...\tCtrl+G"));
    AppendMenuW(m, MF_STRING, ID_PICKDIR, T(L"Složka snímků..."));
    AppendMenuW(m, MF_STRING, ID_OPENDIR, T(L"Otevřít složku snímků"));
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING | (g_cfg.autoCopy ? MF_CHECKED : 0), ID_AUTOCOPY, T(L"Automaticky kopírovat do schránky"));
    AppendMenuW(m, MF_STRING | (g_cfg.hideBefore ? MF_CHECKED : 0), ID_HIDEBEFORE, T(L"Skrýt okno před zachycením"));
    HMENU th = CreatePopupMenu();
    AppendMenuW(th, MF_STRING | (g_cfg.themeMode == 0 ? MF_CHECKED : 0), ID_THEME_SYS, T(L"Podle systému"));
    AppendMenuW(th, MF_STRING | (g_cfg.themeMode == 1 ? MF_CHECKED : 0), ID_THEME_LIGHT, T(L"Světlý"));
    AppendMenuW(th, MF_STRING | (g_cfg.themeMode == 2 ? MF_CHECKED : 0), ID_THEME_DARK, T(L"Tmavý"));
    AppendMenuW(m, MF_POPUP, (UINT_PTR)th, T(L"Vzhled"));
    AppendMenuW(m, MF_POPUP, (UINT_PTR)ViewMenu(), T(L"Zobrazit"));
    AppendMenuW(m, MF_POPUP, (UINT_PTR)FileMenu(), T(L"Uložený soubor"));
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING, ID_EDITINI, T(L"Upravit soubor nastavení"));
    AppendMenuW(m, MF_STRING, ID_HELP, T(L"Nápověda\tF1"));
    AppendMenuW(m, MF_STRING, ID_ABOUT, T(L"O aplikaci"));
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING, ID_EXIT, T(L"Ukončit"));
    RECT rr = r;
    MapWindowPoints(g_main, nullptr, (POINT*)&rr, 2);
    TPMPARAMS tp{ sizeof tp, rr };
    UINT id = (UINT)TrackPopupMenuEx(m, TPM_RETURNCMD | TPM_RIGHTALIGN | TPM_TOPALIGN | TPM_VERTICAL, rr.right, rr.bottom, g_main, &tp);
    DestroyMenu(m);
    if (id) PostMessageW(g_main, WM_COMMAND, id, 0);
}

void ApplyView() {
    ConfigSave();
    Layout();
    LayoutCanvasToolbar();
    InvalidateAll();
}

// Přejmenovat naposledy uložený soubor (jako MWSnap 3: nabídka souboru).
void RenameSaved() {
    if (g_lastSaved.empty() || Blocked()) return;
    size_t k = g_lastSaved.find_last_of(L'\\');
    std::wstring dir = k == std::wstring::npos ? L"." : g_lastSaved.substr(0, k), name = g_lastSaved.substr(k + 1);
    IFileSaveDialog* dlg = nullptr;
    if (FAILED(CoCreateInstance(CLSID_FileSaveDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dlg)))) return;
    dlg->SetTitle(T(L"Přejmenovat soubor"));
    dlg->SetOkButtonLabel(T(L"Přejmenovat"));
    dlg->SetFileName(name.c_str());
    IShellItem* folder = nullptr;
    if (SUCCEEDED(SHCreateItemFromParsingName(dir.c_str(), nullptr, IID_PPV_ARGS(&folder)))) {
        dlg->SetFolder(folder);
        folder->Release();
    }
    DWORD opt = 0;
    dlg->GetOptions(&opt);
    dlg->SetOptions(opt | FOS_FORCEFILESYSTEM | FOS_OVERWRITEPROMPT | FOS_NOCHANGEDIR);
    std::wstring target;
    if (SUCCEEDED(dlg->Show(g_main))) {
        IShellItem* it = nullptr;
        if (SUCCEEDED(dlg->GetResult(&it))) {
            PWSTR p = nullptr;
            if (SUCCEEDED(it->GetDisplayName(SIGDN_FILESYSPATH, &p))) { target = p; CoTaskMemFree(p); }
            it->Release();
        }
    }
    dlg->Release();
    if (target.empty() || !lstrcmpiW(target.c_str(), g_lastSaved.c_str())) return;
    if (MoveFileExW(g_lastSaved.c_str(), target.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_COPY_ALLOWED)) {
        g_lastSaved = target;
        UpdateTitle();
        SetStatus(T(L"Přejmenováno na ") + target.substr(target.find_last_of(L'\\') + 1));
    } else {
        SetStatus(T(L"Soubor nejde přejmenovat (chyba ") + std::to_wstring(GetLastError()) + L").");
    }
}

// Smazat naposledy uložený soubor do koše; obrázek v okně zůstává.
void DeleteSaved() {
    if (g_lastSaved.empty() || Blocked()) return;
    size_t k = g_lastSaved.find_last_of(L'\\');   // název a složka zvlášť, aby se název souboru nelámal uprostřed
    std::wstring name = g_lastSaved.substr(k + 1), dir = k == std::wstring::npos ? L"" : g_lastSaved.substr(0, k);
    if (MessageBoxW(g_main, (T(L"Přesunout soubor do koše?\n\n") + name + T(L"\nSložka: ") + dir + T(L"\n\nObrázek v okně zůstane.")).c_str(), APP_NAME,
                    MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2) != IDYES) return;
    std::wstring from = g_lastSaved + L'\0';   // SHFileOperation chce seznam zakončený dvěma nulami
    SHFILEOPSTRUCTW op{};
    op.hwnd = g_main;
    op.wFunc = FO_DELETE;
    op.pFrom = from.c_str();
    op.fFlags = FOF_ALLOWUNDO | FOF_NOCONFIRMATION | FOF_SILENT | FOF_WANTNUKEWARNING;
    if (SHFileOperationW(&op) == 0 && !op.fAnyOperationsAborted) {
        SetStatus(T(L"Soubor je v koši: ") + name);
        g_lastSaved.clear();
        UpdateTitle();
    } else {
        SetStatus(T(L"Soubor nejde smazat."));
    }
}

// Poloha a velikost okna se pamatují, aby se aplikace otevřela tak, jak ji uživatel naposledy nechal.
void SavePlacement() {
    if (g_renderOnly || !g_main || !g_placementReady) return;
    WINDOWPLACEMENT wp{ sizeof wp };
    if (!GetWindowPlacement(g_main, &wp)) return;
    g_cfg.winRect = wp.rcNormalPosition;
    g_cfg.winMax = wp.showCmd == SW_SHOWMAXIMIZED || (wp.showCmd == SW_SHOWMINIMIZED && (wp.flags & WPF_RESTORETOMAXIMIZED));
}

void ShowMain() {
    int cmd = SW_SHOW;
    if (IsIconic(g_main)) cmd = SW_RESTORE;
    else if (!IsWindowVisible(g_main) && g_cfg.winMax && !IsZoomed(g_main)) cmd = SW_SHOWMAXIMIZED;   // start skrytě
    ShowWindow(g_main, cmd);
    SetForegroundWindow(g_main);
    if (g_cfg.firstRunDone && !g_cfg.updateAsked) PostMessageW(g_main, WM_APP_ASKUPD, 0, 0);
}

void SelectMode(int i) {
    g_cfg.railMode = (Mode)i;
    ConfigSave();   // zvolený režim platí i po příštím spuštění
    Layout();
    InvalidateRect(g_main, nullptr, FALSE);
}

void OnCommand(UINT id) {
    if (id >= ID_CAPTURE_BASE && id < ID_CAPTURE_BASE + kModeCount) {
        PostMessageW(g_main, WM_APP_CAPTURE, id - ID_CAPTURE_BASE, 0);
        return;
    }
    if (id >= ID_MODE_BASE && id < ID_MODE_BASE + kModeCount) { SelectMode(id - ID_MODE_BASE); return; }
    if (id >= ID_TOOL_BASE && id < ID_TOOL_BASE + kToolCount) { ToolShow((Tool)(id - ID_TOOL_BASE)); return; }
    switch (id) {
    case ID_CAPTURE_GO: PostMessageW(g_main, WM_APP_CAPTURE, (WPARAM)g_cfg.railMode, 0); break;
    case ID_OPEN: OpenFile(); break;
    case ID_SAVEAS: SaveAs(); break;
    case ID_OPENDIR: OpenSaveDir(); break;
    case ID_PRINT:
        if (!g_shot.empty()) { Shot copy = g_shot; PrintShot(g_main, copy, true); }
        break;
    case ID_COPY:
        if (CopyToClipboard(g_main, g_shot)) { SetStatus(T(L"Zkopírováno do schránky.")); PlayUiSound(UiSound::Copy); }
        break;
    case ID_PASTE: {
        Shot s;
        if (PasteFromClipboard(g_main, s)) {
            SetImage(std::move(s), true);
            g_lastSaved.clear();
            SetStatus(FormatW(T(L"Vloženo ze schránky %d × %d px."), g_shot.w, g_shot.h));
            UpdateTitle();
            PlayUiSound(UiSound::Paste);
        } else {
            SetStatus(T(L"Ve schránce není obrázek."));
            PlayUiSound(UiSound::Error);
        }
        break;
    }
    case ID_UNDO: Undo(); break;
    case ID_REDO: Redo(); break;
    case ID_FLIPH: EditImage(FlipHorizontal, T(L"Překlopeno vodorovně.")); break;
    case ID_FLIPV: EditImage(FlipVertical, T(L"Překlopeno svisle.")); break;
    case ID_ROTL: EditImage(RotateLeft, T(L"Otočeno doleva.")); break;
    case ID_ROTR: EditImage(RotateRight, T(L"Otočeno doprava.")); break;
    case ID_FRAME:
    case ID_CURSOR: {
        if (g_shot.empty()) break;
        Shot copy = g_shot;
        bool ok = id == ID_FRAME ? FrameDialog(g_main, copy) : CursorDialog(g_main, copy);
        if (ok) {
            PushUndo();
            g_shot = std::move(copy);
            g_lastSaved.clear();
            Layout();
            UpdateCanvas();
            UpdateTitle();
            SetStatus(id == ID_FRAME ? T(L"Rámeček přidán.") : T(L"Kurzor přidán."));
        }
        break;
    }
    case ID_ZOOMIN: ZoomStep(+1); break;
    case ID_ZOOMOUT: ZoomStep(-1); break;
    case ID_ZOOMFIT: SetZoom(100, true); break;
    case ID_ZOOM100: SetZoom(100, false); break;
    case ID_ZOOMMENU: if (Btn* b = g_w.Find(id)) ShowZoomMenu(b->rc); break;
    case ID_SIZES: if (Btn* b = g_w.Find(id)) ShowSizesMenu(b->rc); break;
    case ID_SAVESIZE: SaveCurrentSize(); break;
    case ID_DELAY: if (Btn* b = g_w.Find(id)) ShowDelayMenu(b->rc); break;
    case ID_AUTOSAVE: ToggleAutoSave(); break;
    case ID_AUTOCOPY: g_cfg.autoCopy = !g_cfg.autoCopy; ConfigSave(); break;
    case ID_HIDEBEFORE: g_cfg.hideBefore = !g_cfg.hideBefore; ConfigSave(); break;
    case ID_MIN:
        if (g_cfg.minToTray) ShowWindow(g_main, SW_HIDE);
        else ShowWindow(g_main, SW_MINIMIZE);
        break;
    case ID_MAX: ShowWindow(g_main, IsZoomed(g_main) ? SW_RESTORE : SW_MAXIMIZE); break;
    case ID_CLOSE: PostMessageW(g_main, WM_CLOSE, 0, 0); break;
    case ID_THEME: g_cfg.themeMode = UiIsDark() ? 1 : 2; ConfigSave(); ApplyTheme(); break;
    case ID_THEME_SYS: g_cfg.themeMode = 0; ConfigSave(); ApplyTheme(); break;
    case ID_THEME_LIGHT: g_cfg.themeMode = 1; ConfigSave(); ApplyTheme(); break;
    case ID_THEME_DARK: g_cfg.themeMode = 2; ConfigSave(); ApplyTheme(); break;
    case ID_MORE: if (Btn* b = g_w.Find(id)) ShowMoreMenu(b->rc); break;
    case ID_SETTINGS:
        ShowSettings(g_main, 0, OnSettingsApplied);
        if (g_restartRequested) { DestroyWindow(g_main); break; }   // změna jazyka
        Layout();
        InvalidateAll();
        break;
    case ID_EDITINI:
        ConfigSave();
        wchar_t np[MAX_PATH];
        GetSystemDirectoryW(np, MAX_PATH);
        ShellExecuteW(g_main, L"open", (std::wstring(np) + L"\\notepad.exe").c_str(), (L"\"" + ConfigPath() + L"\"").c_str(), nullptr, SW_SHOWNORMAL);
        SetStatus(T(L"Změny v souboru nastavení se projeví po restartu aplikace."));
        break;
    case ID_VIEW_TOOLBAR: g_cfg.showToolbar = !g_cfg.showToolbar; ApplyView(); break;
    case ID_VIEW_PILL: g_cfg.showPill = !g_cfg.showPill; ApplyView(); break;
    case ID_VIEW_RAIL: g_cfg.showRail = !g_cfg.showRail; ApplyView(); break;
    case ID_VIEW_STATUS: g_cfg.showStatus = !g_cfg.showStatus; ApplyView(); break;
    case ID_VIEW_ALL:
    case ID_VIEW_NONE:
        g_cfg.showToolbar = g_cfg.showPill = g_cfg.showRail = g_cfg.showStatus = id == ID_VIEW_ALL;
        ApplyView();
        SetStatus(id == ID_VIEW_NONE ? T(L"Lišty jsou skryté. Zpět je ukážete pravým tlačítkem na titulku okna, Zobrazit.") : L"");
        break;
    case ID_FILE_VIEW:
        // Jen obrázky: otevřený soubor může mít libovolnou příponu (např. .hta) a výchozí akce by ho spustila.
        if (!g_lastSaved.empty() && IsImageExt(g_lastSaved))
            ShellExecuteW(g_main, L"open", g_lastSaved.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        break;
    case ID_FILE_RENAME: RenameSaved(); break;
    case ID_FILE_DELETE: DeleteSaved(); break;
    case ID_ABOUT: AboutDialog(g_main); break;
    case ID_HELP: ShowHelp(); break;
    case ID_PICKDIR:
        if (ChooseSaveDir(nullptr)) { SetStatus(T(L"Snímky se budou ukládat do ") + g_cfg.saveDir); Layout(); }
        break;
    case ID_SHOW: ShowMain(); break;
    case ID_EXIT:
        if (!Blocked()) DestroyWindow(g_main);
        break;
    }
}

// Nápověda je v prostředcích exe (201 česky, 202 anglicky). Zapíše se do dočasné složky a otevře
// ve výchozím prohlížeči; při každém otevření se přepíše, aby odpovídala verzi aplikace.
void ShowHelp() {
    bool en = LangGet() == Lang::En;
    HRSRC r = FindResourceW(g_inst, MAKEINTRESOURCEW(en ? 202 : 201), (LPCWSTR)RT_RCDATA);
    HGLOBAL g = r ? LoadResource(g_inst, r) : nullptr;
    const void* data = g ? LockResource(g) : nullptr;
    DWORD size = r ? SizeofResource(g_inst, r) : 0;
    // Prostředek je zabalený MSZIP (tools\help_pack.py); cabinet.dll se načte jen teď a jen ze System32.
    std::vector<BYTE> html;
    if (HMODULE cab = data && size ? LoadLibraryExW(L"cabinet.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32) : nullptr) {
        using CreateFn = BOOL(WINAPI*)(DWORD, void*, HANDLE*);
        using DecompFn = BOOL(WINAPI*)(HANDLE, const void*, SIZE_T, void*, SIZE_T, SIZE_T*);
        using CloseFn = BOOL(WINAPI*)(HANDLE);
        auto create = reinterpret_cast<CreateFn>(GetProcAddress(cab, "CreateDecompressor"));
        auto decomp = reinterpret_cast<DecompFn>(GetProcAddress(cab, "Decompress"));
        auto close = reinterpret_cast<CloseFn>(GetProcAddress(cab, "CloseDecompressor"));
        HANDLE dh = nullptr;
        if (create && decomp && close && create(2 /* COMPRESS_ALGORITHM_MSZIP */, nullptr, &dh)) {
            SIZE_T need = 0;
            decomp(dh, data, size, nullptr, 0, &need);
            if (need && need < (4u << 20)) {
                html.resize(need);
                if (!decomp(dh, data, size, html.data(), html.size(), &need) || need != html.size()) html.clear();
            }
            close(dh);
        }
        FreeLibrary(cab);
    }
    data = html.data();
    size = (DWORD)html.size();
    wchar_t tmp[MAX_PATH];
    DWORD tn = GetTempPathW(MAX_PATH, tmp);
    if (!data || !size || !tn || tn >= MAX_PATH) { SetStatus(T(L"Nápovědu nejde otevřít.")); return; }
    std::wstring dir = std::wstring(tmp) + L"OKSnap";
    CreateDirectoryW(dir.c_str(), nullptr);
    DWORD da = GetFileAttributesW(dir.c_str());
    if (da == INVALID_FILE_ATTRIBUTES || !(da & FILE_ATTRIBUTE_DIRECTORY) || (da & FILE_ATTRIBUTE_REPARSE_POINT)) {
        SetStatus(T(L"Nápovědu nejde otevřít."));
        return;
    }
    std::wstring path = dir + (en ? L"\\help-en.html" : L"\\napoveda-cs.html");
    // Nikdy přes symbolický odkaz: zapisuje se do samotného souboru, ne do cíle odkazu.
    HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                           FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    DWORD w = 0;
    bool ok = h != INVALID_HANDLE_VALUE && WriteFile(h, data, size, &w, nullptr) && w == size;
    if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
    if (!ok || (INT_PTR)ShellExecuteW(g_main, L"open", path.c_str(), nullptr, nullptr, SW_SHOWNORMAL) <= 32)
        SetStatus(T(L"Nápovědu nejde otevřít."));
}

// Klávesové zkratky aplikace. Vrací true, když zprávu zpracovala.
bool HandleShortcut(const MSG& msg) {
    if (msg.message != WM_KEYDOWN && msg.message != WM_SYSKEYDOWN) return false;
    HWND top = GetAncestor(msg.hwnd, GA_ROOT);
    if (top != g_main) return false;
    bool inEdit = msg.hwnd == g_editW || msg.hwnd == g_editH;
    bool ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0, shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
    bool alt = (GetKeyState(VK_MENU) & 0x8000) != 0;
    WPARAM k = msg.wParam;
    if (k == VK_F1 && !ctrl && !alt && !shift) { OnCommand(ID_HELP); return true; }
    if (ctrl && !alt) {
        if (inEdit && (k == 'C' || k == 'V' || k == 'X' || k == 'Z' || k == 'A' || k == 'Y')) return false;
        UINT id = 0;
        switch (k) {
        case 'O': id = ID_OPEN; break;
        case 'S': id = ID_SAVEAS; break;
        case 'C': id = ID_COPY; break;
        case 'V': id = ID_PASTE; break;
        case 'P': id = ID_PRINT; break;
        case 'Z': id = shift ? ID_REDO : ID_UNDO; break;
        case 'Y': id = ID_REDO; break;
        case 'G': id = ID_SETTINGS; break;
        case VK_OEM_PLUS: case VK_ADD: id = ID_ZOOMIN; break;
        case VK_OEM_MINUS: case VK_SUBTRACT: id = ID_ZOOMOUT; break;
        case '0': case VK_NUMPAD0: id = ID_ZOOMFIT; break;
        case '1': case VK_NUMPAD1: id = ID_ZOOM100; break;
        }
        if (id) { OnCommand(id); return true; }
        return false;
    }
    if (ctrl || alt) return false;
    if (k == VK_RETURN) { OnCommand(ID_CAPTURE_GO); return true; }
    if (k == VK_ESCAPE) {
        if (inEdit) { SetFocus(g_main); return true; }
        ShowWindow(g_main, SW_HIDE);
        return true;
    }
    if (inEdit) return false;
    if (k == VK_UP || k == VK_DOWN) {
        int i = std::clamp((int)g_cfg.railMode + (k == VK_UP ? -1 : 1), 0, kModeCount - 1);
        SelectMode(i);
        return true;
    }
    return false;
}

void OnMouseCommon(Widgets& w, HWND h, UINT m, LPARAM lp) {
    int x = GET_X_LPARAM(lp), y = GET_Y_LPARAM(lp);
    switch (m) {
    case WM_MOUSEMOVE: w.OnMouseMove(x, y); break;
    case WM_MOUSELEAVE: w.OnMouseLeave(); break;
    case WM_LBUTTONDOWN: w.OnLButtonDown(x, y); SetCapture(h); break;
    case WM_LBUTTONUP: {
        if (GetCapture() == h) ReleaseCapture();
        if (UINT id = w.OnLButtonUp(x, y)) OnCommand(id);
        break;
    }
    }
}

LRESULT CanvasProcImpl(HWND h, UINT m, WPARAM wp, LPARAM lp);
LRESULT CALLBACK CanvasProc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
    try {
        return CanvasProcImpl(h, m, wp, lp);
    } catch (const std::bad_alloc&) {   // velký obrázek (otočení, rámeček, Zpět): hlásit, nepadat
        ReportNoMemory(g_main);
        return 0;
    }
}

LRESULT CanvasProcImpl(HWND h, UINT m, WPARAM wp, LPARAM lp) {
    switch (m) {
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        RECT rc;
        GetClientRect(h, &rc);
        HDC mem = CreateCompatibleDC(dc);
        HBITMAP bb = CreateCompatibleBitmap(dc, std::max(1L, rc.right), std::max(1L, rc.bottom));
        HGDIOBJ ob = SelectObject(mem, bb);
        PaintCanvas(mem, rc);
        BitBlt(dc, ps.rcPaint.left, ps.rcPaint.top, ps.rcPaint.right - ps.rcPaint.left, ps.rcPaint.bottom - ps.rcPaint.top,
               mem, ps.rcPaint.left, ps.rcPaint.top, SRCCOPY);
        SelectObject(mem, ob);
        DeleteObject(bb);
        DeleteDC(mem);
        EndPaint(h, &ps);
        return 0;
    }
    case WM_PRINTCLIENT: {
        RECT rc;
        GetClientRect(h, &rc);
        PaintCanvas((HDC)wp, rc);
        return 0;
    }
    case WM_ERASEBKGND:
        return 1;
    case WM_SIZE:
        LayoutCanvasToolbar();
        UpdateScrollbars();
        if (Btn* b = g_w.Find(ID_ZOOMMENU)) { b->hint = FormatW(L"%d %%", ZoomPercent()); InvalidateRect(g_main, &b->rc, FALSE); }
        InvalidateRect(h, nullptr, FALSE);
        return 0;
    case WM_HSCROLL:
    case WM_VSCROLL: {
        int bar = m == WM_HSCROLL ? SB_HORZ : SB_VERT;
        SCROLLINFO si{ sizeof si, SIF_ALL };
        GetScrollInfo(h, bar, &si);
        int pos = si.nPos, line = S(40);
        switch (LOWORD(wp)) {
        case SB_LINEUP: pos -= line; break;
        case SB_LINEDOWN: pos += line; break;
        case SB_PAGEUP: pos -= (int)si.nPage; break;
        case SB_PAGEDOWN: pos += (int)si.nPage; break;
        case SB_THUMBTRACK: case SB_THUMBPOSITION: pos = si.nTrackPos; break;
        case SB_TOP: pos = 0; break;
        case SB_BOTTOM: pos = si.nMax; break;
        }
        (bar == SB_HORZ ? g_scrollX : g_scrollY) = pos;
        UpdateScrollbars();
        InvalidateRect(h, nullptr, FALSE);
        return 0;
    }
    case WM_MOUSEWHEEL:
    case WM_MOUSEHWHEEL: {
        int delta = GET_WHEEL_DELTA_WPARAM(wp);
        if (m == WM_MOUSEWHEEL && (GET_KEYSTATE_WPARAM(wp) & MK_CONTROL)) {
            ZoomStep(delta > 0 ? 1 : -1);
            return 0;
        }
        bool horiz = m == WM_MOUSEHWHEEL || (GET_KEYSTATE_WPARAM(wp) & MK_SHIFT);
        int step = MulDiv(delta, S(120), WHEEL_DELTA);
        if (horiz) g_scrollX += m == WM_MOUSEHWHEEL ? step : -step;
        else g_scrollY -= step;
        UpdateScrollbars();
        InvalidateRect(h, nullptr, FALSE);
        return 0;
    }
    case WM_LBUTTONDOWN:
    case WM_LBUTTONDBLCLK: {
        SetFocus(g_main);
        int hit = g_cw.HitTest(GET_X_LPARAM(lp), GET_Y_LPARAM(lp));
        // Podle viditelných posuvníků: skrytý si pamatuje starý rozsah.
        bool scrollable = (GetWindowLongW(h, GWL_STYLE) & (WS_HSCROLL | WS_VSCROLL)) != 0;
        if (hit < 0 && scrollable && !g_shot.empty()) {
            g_panning = true;
            g_panFrom = { GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
            g_panSX = g_scrollX;
            g_panSY = g_scrollY;
            SetCapture(h);
            SetCursor(LoadCursorW(nullptr, IDC_SIZEALL));
            return 0;
        }
        OnMouseCommon(g_cw, h, WM_LBUTTONDOWN, lp);
        return 0;
    }
    case WM_MOUSEMOVE:
        if (g_panning) {
            g_scrollX = g_panSX - (GET_X_LPARAM(lp) - g_panFrom.x);
            g_scrollY = g_panSY - (GET_Y_LPARAM(lp) - g_panFrom.y);
            UpdateScrollbars();
            InvalidateRect(h, nullptr, FALSE);
            return 0;
        }
        OnMouseCommon(g_cw, h, m, lp);
        return 0;
    case WM_LBUTTONUP:
        if (g_panning) {
            g_panning = false;
            ReleaseCapture();
            return 0;
        }
        OnMouseCommon(g_cw, h, m, lp);
        return 0;
    case WM_CAPTURECHANGED:
        g_panning = false;
        return 0;
    case WM_MOUSELEAVE:
        OnMouseCommon(g_cw, h, m, lp);
        return 0;
    case WM_SETCURSOR:
        if (LOWORD(lp) == HTCLIENT && g_panning) { SetCursor(LoadCursorW(nullptr, IDC_SIZEALL)); return TRUE; }
        break;
    case WM_COMMAND:
        return SendMessageW(g_main, m, wp, lp);
    }
    return DefWindowProcW(h, m, wp, lp);
}

void OnEditChange(HWND e) {
    if (g_syncingEdits) return;
    wchar_t buf[16]{};
    GetWindowTextW(e, buf, _countof(buf));
    int v = _wtoi(buf);
    if (v <= 0) return;
    v = std::min(v, 30000);
    (e == g_editW ? g_cfg.fixedW : g_cfg.fixedH) = v;
}

LRESULT MainProcImpl(HWND h, UINT m, WPARAM wp, LPARAM lp);
LRESULT CALLBACK MainProc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
    try {
        return MainProcImpl(h, m, wp, lp);
    } catch (const std::bad_alloc&) {   // velký obrázek (otočení, rámeček, Zpět): hlásit, nepadat
        ReportNoMemory(g_main);
        return 0;
    }
}

LRESULT MainProcImpl(HWND h, UINT m, WPARAM wp, LPARAM lp) {
    if (m == g_taskbarCreated && g_taskbarCreated) {
        if (!g_renderOnly && (g_cfg.trayAlways || !IsWindowVisible(h))) TrayAdd();
        return 0;
    }
    switch (m) {
    case WM_CREATE: {
        g_main = h;
        g_dpi = (int)GetDpiForWindow(h);
        UiApplyWindowTheme(h);
        g_fieldBrush = CreateSolidBrush(Pal().field);
        g_w.Attach(h);
        g_canvas = CreateWindowExW(0, kCanvasClass, nullptr, WS_CHILD | WS_VISIBLE | WS_CLIPSIBLINGS | WS_HSCROLL | WS_VSCROLL,
                                   0, 0, 10, 10, h, nullptr, g_inst, nullptr);
        UiThemeControl(g_canvas);
        g_cw.Attach(g_canvas);
        for (HWND* e : { &g_editW, &g_editH }) {
            *e = CreateWindowExW(0, L"EDIT", nullptr, WS_CHILD | WS_TABSTOP | ES_NUMBER | ES_AUTOHSCROLL, 0, 0, 10, 10, h,
                                 (HMENU)(UINT_PTR)(e == &g_editW ? ID_EDIT_W : ID_EDIT_H), g_inst, nullptr);
            SendMessageW(*e, EM_LIMITTEXT, 5, 0);
        }
        SetWindowTextW(g_editW, L"");
        SyncEdits();
        if (!g_renderOnly) {
            TrayAdd();
            RegisterHotkeys();
        }
        Layout();
        return 0;
    }
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        RECT rc;
        GetClientRect(h, &rc);
        HDC mem = CreateCompatibleDC(dc);
        HBITMAP bb = CreateCompatibleBitmap(dc, std::max(1L, rc.right), std::max(1L, rc.bottom));
        HGDIOBJ ob = SelectObject(mem, bb);
        PaintMain(mem, rc, ps.rcPaint);
        BitBlt(dc, ps.rcPaint.left, ps.rcPaint.top, ps.rcPaint.right - ps.rcPaint.left, ps.rcPaint.bottom - ps.rcPaint.top,
               mem, ps.rcPaint.left, ps.rcPaint.top, SRCCOPY);
        SelectObject(mem, ob);
        DeleteObject(bb);
        DeleteDC(mem);
        EndPaint(h, &ps);
        return 0;
    }
    case WM_PRINTCLIENT: {
        RECT rc;
        GetClientRect(h, &rc);
        PaintMain((HDC)wp, rc, rc);
        return 0;
    }
    case WM_ERASEBKGND:
        return 1;
    case WM_NCCALCSIZE:
        if (wp) {
            // Systémový titulek pryč (kreslí se vlastní záhlaví), boční a spodní okraj pro změnu velikosti zůstává.
            auto* p = reinterpret_cast<NCCALCSIZE_PARAMS*>(lp);
            int dpi = (int)GetDpiForWindow(h);
            int fx = GetSystemMetricsForDpi(SM_CXFRAME, dpi) + GetSystemMetricsForDpi(SM_CXPADDEDBORDER, dpi);
            int fy = GetSystemMetricsForDpi(SM_CYFRAME, dpi) + GetSystemMetricsForDpi(SM_CXPADDEDBORDER, dpi);
            p->rgrc[0].left += fx;
            p->rgrc[0].right -= fx;
            p->rgrc[0].bottom -= fy;
            if (IsZoomed(h)) p->rgrc[0].top += fy;
            return 0;
        }
        break;
    case WM_NCRBUTTONUP:
        if (wp == HTCAPTION) {   // pravé tlačítko na titulku: stejná nabídka jako na liště (i když je lišta skrytá)
            POINT pt{ GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
            ScreenToClient(h, &pt);
            ShowMoreMenu(RECT{ pt.x, pt.y, pt.x, pt.y });
            return 0;
        }
        break;
    case WM_NCHITTEST: {
        LRESULT ht = DefWindowProcW(h, m, wp, lp);
        if (ht != HTCLIENT) return ht;
        POINT pt{ GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
        ScreenToClient(h, &pt);
        if (!IsZoomed(h)) {
            int dpi = (int)GetDpiForWindow(h);
            int fy = GetSystemMetricsForDpi(SM_CYFRAME, dpi) + GetSystemMetricsForDpi(SM_CXPADDEDBORDER, dpi);
            RECT rc;
            GetClientRect(h, &rc);
            if (pt.y < fy) return pt.x < fy * 2 ? HTTOPLEFT : (pt.x >= rc.right - fy * 2 ? HTTOPRIGHT : HTTOP);
        }
        if (pt.y < g_title.bottom && g_w.HitTest(pt.x, pt.y) < 0) return HTCAPTION;
        return HTCLIENT;
    }
    case WM_ACTIVATE:
        g_active = LOWORD(wp) != WA_INACTIVE;
        InvalidateRect(h, &g_title, FALSE);
        break;
    case WM_CTLCOLOREDIT: {
        HDC dc = (HDC)wp;
        SetTextColor(dc, Pal().text);
        SetBkColor(dc, Pal().field);
        return (LRESULT)g_fieldBrush;
    }
    case WM_SIZE:
        Layout();
        InvalidateRect(h, nullptr, FALSE);
        if (wp == SIZE_MAXIMIZED || wp == SIZE_RESTORED) SavePlacement();
        return 0;
    case WM_DPICHANGED: {
        g_dpi = HIWORD(wp);
        const RECT* r = reinterpret_cast<const RECT*>(lp);
        // Při obnově uložené polohy je velikost už ve fyzických pixelech cílového monitoru: nepřepočítávat.
        if (g_placementReady) SetWindowPos(h, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top, SWP_NOZORDER | SWP_NOACTIVATE);
        Layout();
        InvalidateAll();
        return 0;
    }
    case WM_SETTINGCHANGE:
        if (lp && lstrcmpiW(reinterpret_cast<LPCWSTR>(lp), L"ImmersiveColorSet") == 0 && g_cfg.themeMode == 0) ApplyTheme();
        return 0;
    case WM_GETMINMAXINFO: {
        auto* mm = reinterpret_cast<MINMAXINFO*>(lp);
        int dpi = g_main ? g_dpi : (int)GetDpiForSystem();
        RECT want{ 0, 0, Sx(720, dpi), std::max(Sx(640, dpi), g_minClientH) };
        AdjustWindowRectExForDpi(&want, WS_OVERLAPPEDWINDOW, FALSE, 0, dpi);
        mm->ptMinTrackSize = { want.right - want.left, want.bottom - want.top };
        return 0;
    }
    case WM_MOUSEMOVE:
    case WM_MOUSELEAVE:
    case WM_LBUTTONDOWN:
    case WM_LBUTTONUP:
        if (m == WM_LBUTTONDOWN) SetFocus(h);
        OnMouseCommon(g_w, h, m, lp);
        return 0;
    case WM_LBUTTONDBLCLK: {
        int hit = g_w.HitTest(GET_X_LPARAM(lp), GET_Y_LPARAM(lp));
        if (hit >= 0 && g_w.items[hit].kind == BtnKind::Mode) {
            SelectMode((int)(g_w.items[hit].id - ID_MODE_BASE));
            PostMessageW(h, WM_APP_CAPTURE, (WPARAM)g_cfg.railMode, 0);
            return 0;
        }
        OnMouseCommon(g_w, h, WM_LBUTTONDOWN, lp);
        return 0;
    }
    case WM_HOTKEY:
        if (Blocked()) return 0;
        if (wp >= 1 && wp <= kModeCount) PostMessageW(h, WM_APP_CAPTURE, wp - 1, 0);
        else if (wp > kModeCount && wp <= kModeCount + kToolCount) ToolShow((Tool)(wp - 1 - kModeCount));
        return 0;
    case WM_TIMER:
        if (wp == kTimerDelay) OnDelayTimer();
        else if (wp == kTimerUpdate) UpdateTick();
        return 0;
    case WM_APP_UPDATE:
        OnUpdateResult();
        return 0;
    case WM_APP_ASKUPD:
        AskUpdates();
        return 0;
    case WM_APP_CAPTURE:
        if (wp < (WPARAM)kModeCount) DoCapture((Mode)wp);
        return 0;
    case WM_APP_FITRAIL: {   // zvětšit okno, aby tlačítko Zachytit nepřekrylo nastavení režimu
        RECT cr, wr;
        GetClientRect(h, &cr);
        if (g_minClientH > cr.bottom && !IsZoomed(h) && !IsIconic(h)) {
            GetWindowRect(h, &wr);
            SetWindowPos(h, nullptr, 0, 0, wr.right - wr.left, wr.bottom - wr.top + g_minClientH - cr.bottom,
                         SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
        }
        return 0;
    }
    case WM_APP_SHOW:
        ShowMain();
        return 0;
    case WM_APP_TRAY:
        switch (LOWORD(lp)) {
        case WM_CONTEXTMENU: {   // u NOTIFYICON_VERSION_4 přichází pravé tlačítko jako WM_CONTEXTMENU
            if (Blocked()) break;
            POINT pt{ (short)LOWORD(wp), (short)HIWORD(wp) };
            ShowTrayMenu(pt);
            break;
        }
        case NIN_SELECT:       // s NOTIFYICON_VERSION_4 přijde klik jen jako NIN_SELECT; WM_LBUTTONUP by okno hned zase schovalo
        case NIN_KEYSELECT:
            if (!IsWindowEnabled(h)) { Blocked(); break; }
            ShowMain();
            break;
        case NIN_BALLOONUSERCLICK:   // bublinu ukazuje jen oznámení nové verze
            if (!g_cfg.updateLatest.empty()) UpdateOpenRelease(h, g_cfg.updateLatest);
            break;
        }
        return 0;
    case WM_COMMAND:
        if ((LOWORD(wp) == ID_EDIT_W || LOWORD(wp) == ID_EDIT_H) && lp) {
            if (HIWORD(wp) == EN_CHANGE) OnEditChange((HWND)lp);
            if (HIWORD(wp) == EN_SETFOCUS || HIWORD(wp) == EN_KILLFOCUS) {
                InvalidateRect(h, LOWORD(wp) == ID_EDIT_W ? &g_fieldW : &g_fieldH, FALSE);
                if (HIWORD(wp) == EN_KILLFOCUS) { SyncEdits(); ConfigSave(); }
            }
            return 0;
        }
        OnCommand(LOWORD(wp));
        return 0;
    case WM_EXITSIZEMOVE:
        SavePlacement();
        ConfigSave();
        return 0;
    case WM_CLOSE:
        SavePlacement();
        ConfigSave();
        if (g_cfg.closeToTray) ShowWindow(h, SW_HIDE);  // křížek schová do oznamovací oblasti
        else DestroyWindow(h);
        return 0;
    case WM_SHOWWINDOW:
        // Bez volby „ikona vždy“ je ikona v oznamovací oblasti jen tehdy, když je okno schované.
        if (!g_renderOnly && !g_cfg.trayAlways && !lp) {
            if (wp) TrayRemove(); else TrayAdd();
        }
        break;
    case WM_SYSCOMMAND:
        if ((wp & 0xFFF0) == SC_MINIMIZE && g_cfg.minToTray) { ShowWindow(h, SW_HIDE); return 0; }
        break;
    case WM_ENDSESSION:
        if (wp) ConfigSave();
        return 0;
    case WM_DESTROY:
        KillTimer(h, kTimerDelay);
        KillTimer(h, kTimerUpdate);
        for (int i = 0; i < kModeCount + kToolCount; ++i) UnregisterHotKey(h, 1 + i);
        if (!g_renderOnly) {
            TrayRemove();
            SavePlacement();
            ConfigSave();
        }
        ToolsCloseAll();
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(h, m, wp, lp);
}

#ifdef OKSNAP_TESTHOOKS
// Jen testovací build (build.cmd test): --capture desktop|last --out soubor
int RunCli(int argc, wchar_t** argv) {
    std::wstring what, out;
    for (int i = 1; i + 1 < argc; ++i) {
        if (!lstrcmpiW(argv[i], L"--capture")) what = argv[++i];
        else if (!lstrcmpiW(argv[i], L"--out")) out = argv[++i];
    }
    if (what.empty() || out.empty()) return 2;
    RECT r = VirtualScreen();
    if (what == L"last") {
        r = g_cfg.lastRect;
        RECT v = VirtualScreen();
        IntersectRect(&r, &r, &v);
    }
    Shot s;
    if (!GrabScreen(r, s)) return 3;
    std::wstring err;
    return SaveImage(s, out, err) ? 0 : 4;
}

// Vykreslení okna do PNG pro kontrolu vzhledu: --render soubor.png [--dark] [--light] [--mode 0-4]
// [--size ŠxV] [--image obrázek] [--zoom %]. Okno se ukáže mimo obrazovku a vyfotí přes PrintWindow.
int RunRender(HWND h, const std::wstring& out) {
    RECT wr;
    GetWindowRect(h, &wr);
    SetWindowPos(h, nullptr, -32000, -32000, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_SHOWWINDOW);
    MSG msg;
    for (int i = 0; i < 20; ++i) {
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) { TranslateMessage(&msg); DispatchMessageW(&msg); }
        Sleep(15);
    }
    RECT cr;
    GetClientRect(h, &cr);
    HDC sdc = GetDC(nullptr);
    HDC mem = CreateCompatibleDC(sdc);
    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = cr.right;
    bi.bmiHeader.biHeight = -cr.bottom;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    void* bits = nullptr;
    HBITMAP bmp = CreateDIBSection(sdc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!bmp || !bits) {
        if (bmp) DeleteObject(bmp);
        DeleteDC(mem);
        ReleaseDC(nullptr, sdc);
        return 4;
    }
    HGDIOBJ ob = SelectObject(mem, bmp);
    PrintWindow(h, mem, PW_CLIENTONLY | 2 /* PW_RENDERFULLCONTENT */);
    Shot s;
    s.w = cr.right;
    s.h = cr.bottom;
    s.px.assign((BYTE*)bits, (BYTE*)bits + (size_t)s.w * s.h * 4);
    for (size_t i = 3; i < s.px.size(); i += 4) s.px[i] = 255;
    SelectObject(mem, ob);
    DeleteObject(bmp);
    DeleteDC(mem);
    ReleaseDC(nullptr, sdc);
    std::wstring err;
    return SaveImage(s, out, err) ? 0 : 4;
}
#endif  // OKSNAP_TESTHOOKS

}  // namespace

void AppShowHelp() { ShowHelp(); }

// Hlavní okno už běžící kopie.
static HWND RunningWindow() {
    HWND h = nullptr;
    while ((h = FindWindowExW(nullptr, h, kMainClass, nullptr)) != nullptr) {
#ifdef OKSNAP_TESTHOOKS
        // Test běží vedle kopie uživatele: počítá se jen okno ze stejného exe.
        wchar_t path[MAX_PATH * 2]{};
        DWORD pid = 0, n = _countof(path);
        GetWindowThreadProcessId(h, &pid);
        HANDLE p = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
        bool same = p && QueryFullProcessImageNameW(p, 0, path, &n) && !lstrcmpiW(path, ModulePath().c_str());
        if (p) CloseHandle(p);
        if (!same) continue;
#endif
        return h;
    }
    return nullptr;
}

// Ukáže okno běžící kopie; když to nejde (okno chybí nebo patří procesu s vyššími právy), řekne to.
static int ShowRunning(HWND other) {
    if (other) {
        DWORD pid = 0;
        GetWindowThreadProcessId(other, &pid);
        AllowSetForegroundWindow(pid);
        if (PostMessageW(other, WM_APP_SHOW, 0, 0)) return 0;
    }
    MessageBoxW(nullptr, T(L"OKSnap už běží, ale jeho okno nejde ukázat.\n\nOtevřete ho ikonou v\u00A0oznamovací oblasti, nebo ho ukončete ve\u00A0Správci úloh a\u00A0spusťte znovu."),
                APP_NAME, MB_OK | MB_ICONWARNING | MB_SETFOREGROUND);
    return 0;
}

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, PWSTR, int show) {
    g_inst = inst;
    // DLL načítané za běhu (i uvnitř systémových komponent) jen ze System32, nikdy ze složky aplikace.
    SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_SYSTEM32);
    // Žádné DLL ze sítě ani s nízkou integritou, systémové knihovny přednostně ze System32.
    PROCESS_MITIGATION_IMAGE_LOAD_POLICY il{};
    il.NoRemoteImages = 1;
    il.NoLowMandatoryLabelImages = 1;
    il.PreferSystem32Images = 1;
    SetProcessMitigationPolicy(ProcessImageLoadPolicy, &il, sizeof il);
    if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE))) return 1;
    ConfigLoad();
    LangSet(g_cfg.langMode == 1 ? Lang::Cs : g_cfg.langMode == 2 ? Lang::En : LangSystem());
    ImageInit();

    int argc = 0;
    wchar_t** argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    bool startHidden = g_cfg.startHidden;
    std::wstring renderOut, instanceName;
    bool restarted = false;
    int renderW = 1200, renderH = 760;
#ifdef OKSNAP_TESTHOOKS
    std::wstring renderImage;
    int renderZoom = 0;
    bool updateNow = false;
#endif
    for (int i = 1; i < argc; ++i) {
        if (!lstrcmpiW(argv[i], L"--hidden")) startHidden = true;
        else if (!lstrcmpiW(argv[i], L"--lang") && i + 1 < argc) { ++i; LangSet(!lstrcmpiW(argv[i], L"en") ? Lang::En : Lang::Cs); }
        else if (!lstrcmpiW(argv[i], L"--restart")) restarted = true;
        else if (!lstrcmpiW(argv[i], L"--verify-update") && i + 1 < argc) {
            // Ověření staženého vydání (podpis OKSnap.update a hash OKSnap.exe), bez okna a bez sítě.
            int rc = UpdateVerifyCli(argv[i + 1]);
            LocalFree(argv);
            ImageDone();
            CoUninitialize();
            return rc;
        }
#ifdef OKSNAP_TESTHOOKS
        // Testovací přepínače: ve vydané verzi nejsou, aplikace tam běží vždy jen jednou.
        else if (!lstrcmpiW(argv[i], L"--capture")) {
            int rc = RunCli(argc, argv);
            LocalFree(argv);
            ImageDone();
            CoUninitialize();
            return rc;
        }
        else if (!lstrcmpiW(argv[i], L"--render") && i + 1 < argc) renderOut = argv[++i];
        else if (!lstrcmpiW(argv[i], L"--update-now")) updateNow = true;   // kontrola hned, i když je vypnutá
        else if (!lstrcmpiW(argv[i], L"--dark")) g_cfg.themeMode = 2;
        else if (!lstrcmpiW(argv[i], L"--light")) g_cfg.themeMode = 1;
        else if (!lstrcmpiW(argv[i], L"--mode") && i + 1 < argc) g_cfg.railMode = (Mode)std::clamp(_wtoi(argv[++i]), 0, kModeCount - 1);
        else if (!lstrcmpiW(argv[i], L"--size") && i + 1 < argc) ParseWxH(argv[++i], renderW, renderH);
        else if (!lstrcmpiW(argv[i], L"--image") && i + 1 < argc) renderImage = argv[++i];
        else if (!lstrcmpiW(argv[i], L"--zoom") && i + 1 < argc) renderZoom = _wtoi(argv[++i]);
        else if (!lstrcmpiW(argv[i], L"--instance") && i + 1 < argc) {   // jen pro testy vedle běžící kopie
            instanceName.clear();
            for (const wchar_t* c = argv[++i]; *c && instanceName.size() < 32; ++c)
                if (iswascii(*c) && (iswalnum(*c) || *c == L'_' || *c == L'-')) instanceName += *c;
        }
#endif
    }
    LocalFree(argv);
    g_renderOnly = !renderOut.empty();

    HANDLE mutex = nullptr, running = nullptr;
    if (!g_renderOnly) {
        std::wstring mutexName = L"Local\\OKSnapSingleInstance" + instanceName;
        // Volno = objekt jsme založili my. Selhání (cizí objekt, proces s jinými právy) = obsazeno.
        auto take = [](HANDLE& m, const std::wstring& name) {
            m = CreateMutexW(nullptr, TRUE, name.c_str());
            if (m && GetLastError() != ERROR_ALREADY_EXISTS) return true;
            if (m) CloseHandle(m);
            m = nullptr;
            return false;
        };
        bool first = take(mutex, mutexName);
        // Po restartu (změna jazyka) může předchozí proces ještě chvíli doběhnout.
        for (int i = 0; restarted && !first && i < 50; ++i) {
            Sleep(100);
            first = take(mutex, mutexName);
        }
        // Druhá kopie jen ukáže okno té první. Když okno chybí, první se možná teprve spouští nebo končí: počkat.
        for (int i = 0; !first && i < 30; ++i) {
            if (HWND other = RunningWindow()) return ShowRunning(other);
            Sleep(100);
            first = take(mutex, mutexName);
        }
        // Mutex může držet i cizí program, pak se OKSnap spustí. Druhý mutex drží každá běžící kopie,
        // takže ani tehdy neběží dvě.
        bool only = take(running, mutexName + L".run");
        for (int i = 0; !only && i < 50; ++i) {
            if (HWND other = RunningWindow()) return ShowRunning(other);
            Sleep(100);
            only = take(running, mutexName + L".run");
        }
        if (!only) return ShowRunning(nullptr);
    }

    UiInit();
    UiSetThemeMode(g_cfg.themeMode);
    ToolsInit(inst);
    ToolsSetCaptureWindow(CaptureWindowNow);
    g_taskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");

    WNDCLASSEXW wc{ sizeof wc };
    wc.style = CS_DBLCLKS;
    wc.lpfnWndProc = MainProc;
    wc.hInstance = inst;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = kMainClass;
    LoadIconMetric(inst, MAKEINTRESOURCEW(1), LIM_LARGE, &wc.hIcon);
    LoadIconMetric(inst, MAKEINTRESOURCEW(1), LIM_SMALL, &wc.hIconSm);
    RegisterClassExW(&wc);
    WNDCLASSEXW cc{ sizeof cc };
    cc.style = CS_DBLCLKS;
    cc.lpfnWndProc = CanvasProc;
    cc.hInstance = inst;
    cc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    cc.lpszClassName = kCanvasClass;
    RegisterClassExW(&cc);

    POINT origin{ 0, 0 };
    UINT sysDpi = GetDpiForSystem();
    MONITORINFO mi{ sizeof mi };
    GetMonitorInfoW(MonitorFromPoint(origin, MONITOR_DEFAULTTOPRIMARY), &mi);
    int w = MulDiv(1200, sysDpi, 96), hgt = MulDiv(760, sysDpi, 96);
    int maxW = (mi.rcWork.right - mi.rcWork.left) * 92 / 100, maxH = (mi.rcWork.bottom - mi.rcWork.top) * 92 / 100;
    w = std::min(w, maxW);
    hgt = std::min(hgt, maxH);
    int x = (mi.rcWork.left + mi.rcWork.right - w) / 2, y = (mi.rcWork.top + mi.rcWork.bottom - hgt) / 2;
    if (g_renderOnly) {
        RECT want{ 0, 0, MulDiv(renderW, sysDpi, 96), MulDiv(renderH, sysDpi, 96) };
        AdjustWindowRectExForDpi(&want, WS_OVERLAPPEDWINDOW, FALSE, 0, sysDpi);
        w = want.right - want.left;
        hgt = want.bottom - want.top;
        x = y = -32000;
    }
    HWND h = CreateWindowExW(g_renderOnly ? WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE : 0, kMainClass, APP_NAME, WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
                             x, y, w, hgt, nullptr, nullptr, inst, nullptr);
    if (!h) return 1;
    UpdateTitle();

#ifdef OKSNAP_TESTHOOKS
    if (g_renderOnly) {
        if (!renderImage.empty()) {
            Shot s;
            std::wstring err;
            if (LoadImageFile(renderImage, s, err, nullptr)) SetImage(std::move(s), false);
        }
        if (renderZoom > 0) SetZoom(renderZoom, false);
        int rc = RunRender(h, renderOut);
        DestroyWindow(h);
        UiDone();
        ImageDone();
        CoUninitialize();
        return rc;
    }
#endif

    SetWindowPos(h, nullptr, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
    // Obnovit poslední polohu, jen když je aspoň zčásti na některém z připojených monitorů.
    bool maxed = false;
    if (!IsRectEmpty(&g_cfg.winRect)) {
        RECT r = g_cfg.winRect;
        HMONITOR mon = MonitorFromRect(&r, MONITOR_DEFAULTTONULL);
        if (mon) {
            WINDOWPLACEMENT wp{ sizeof wp };
            wp.rcNormalPosition = r;
            wp.showCmd = SW_HIDE;
            SetWindowPlacement(h, &wp);
            maxed = g_cfg.winMax;
        }
    }
    if (!startHidden) {
        ShowWindow(h, maxed ? SW_SHOWMAXIMIZED : show);
        UpdateWindow(h);
    }
    g_placementReady = true;

    if (!g_cfg.firstRunDone) {
        if (startHidden) ShowWindow(h, SW_SHOW);
        FirstRun();
    } else if (!g_cfg.askDir.empty()) {
        AskNetworkDir();
    }
    if (ConfigIniFromInternet()) SetStatus(T(L"Nastavení vedle programu je stažené z internetu, nepoužilo se (nápověda F1)."));
    if (!g_cfg.updateAsked && !startHidden) {
        PostMessageW(h, WM_APP_ASKUPD, 0, 0);   // přechod ze starší verze; při skrytém startu až po zobrazení okna
    }
    SetTimer(h, kTimerUpdate, 30 * 1000, nullptr);
#ifdef OKSNAP_TESTHOOKS
    if (updateNow) UpdateCheckAsync(h);
    if (!renderImage.empty()) {   // --image bez --render: obrázek rovnou v běžícím okně (test posouvání)
        Shot s;
        std::wstring err;
        if (LoadImageFile(renderImage, s, err, h)) SetImage(std::move(s), false);
        if (renderZoom > 0) SetZoom(renderZoom, false);
    }
#endif

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        bool handled = false;
        try {
            handled = HandleShortcut(msg);   // běží mimo MainProc (např. Ctrl+P kopíruje celý obrázek)
        } catch (const std::bad_alloc&) {
            ReportNoMemory(g_main);
            handled = true;
        }
        if (handled) continue;
        if (IsDialogMessageW(g_main, &msg)) continue;
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    if (g_fieldBrush) DeleteObject(g_fieldBrush);
    UiDone();
    ImageDone();
    CoUninitialize();
    if (running) CloseHandle(running);
    if (mutex) CloseHandle(mutex);
    if (g_restartRequested) {
        // Nový proces se stejnými parametry (kromě starého --restart), jazyk si načte z nastavení.
        std::wstring exe = ModulePath();
        std::wstring cmd = L"\"" + exe + L"\" --restart";
#ifdef OKSNAP_TESTHOOKS
        if (!instanceName.empty()) cmd += L" --instance \"" + instanceName + L"\"";
#endif
        STARTUPINFOW si{ sizeof si };
        PROCESS_INFORMATION pi{};
        if (!exe.empty() && CreateProcessW(exe.c_str(), cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) {
            CloseHandle(pi.hThread);
            CloseHandle(pi.hProcess);
        }
    }
    return 0;
}
