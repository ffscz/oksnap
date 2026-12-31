// OKSnap: malý nativní nástroj na snímky obrazovky, inspirovaný MWSnap 3 (GPL). Win32 + GDI + WIC, bez runtime závislostí.
#pragma once
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <algorithm>
#include <string>
#include <vector>

#define APP_NAME L"OKSnap"
#define APP_VERSION L"0.1.4"

enum class Mode { Fixed = 0, Area = 1, Window = 2, Desktop = 3, Last = 4 };
constexpr int kModeCount = 5;
enum class Tool { Ruler = 0, Loupe = 1, Picker = 2, WinInfo = 3 };
constexpr int kToolCount = 4;

struct HotKey {
    UINT mods = 0;   // MOD_CONTROL | MOD_SHIFT | MOD_ALT
    UINT vk = 0;
    bool active = true;
};

struct Config {
    int fixedW = 640, fixedH = 420;
    bool autoSave = false;   // jako MWSnap 3: snímek zůstane v okně a ve schránce
    bool firstRunDone = false;
    bool autoCopy = true;
    bool hideBefore = true;
    bool restoreAfter = true;
    bool startHidden = false;
    int delayMs = 200;
    std::wstring saveDir;
    // Síťová složka z přenosného ini, kterou uživatel ještě nepotvrdil: do odpovědi se na ni nesahá.
    std::wstring askDir;
    bool askAutoSave = false;
    std::wstring format = L"png";   // png, jpg, bmp, gif, tif
    int jpegQuality = 90;
    std::wstring namePattern = L"snimek-{datum}-{cas}";
    RECT lastRect{};
    Mode lastMode = Mode::Area;
    HotKey hk[kModeCount];
    // Hlavní okno
    int themeMode = 0;            // 0 podle systému, 1 světlý, 2 tmavý
    int langMode = 0;             // jazyk rozhraní: 0 podle Windows, 1 čeština, 2 angličtina
    Mode railMode = Mode::Area;   // vybraný režim v panelu Zachytit
    int captureDelaySec = 0;      // zpoždění zachycení (0, 3, 5, 10 s)
    std::wstring fixedSizes = L"16x16,32x32,48x48,330x330,800x600,1280x720,1920x1080";
    int undoDepth = 10;
    RECT winRect{};               // poslední poloha a velikost okna (obnovená, ne maximalizovaná)
    bool winMax = false;
    bool zoomFit = true;          // přiblížení plátna: přizpůsobit oknu, jinak zoom v %
    int zoom = 100;
    // Zobrazit (jako MWSnap 3: Hlavní lišta, Lišta obrázku, Panel zachycení, Stavový řádek)
    bool showToolbar = true, showPill = true, showRail = true, showStatus = true;
    // Výběr na obrazovce: lupa u kurzoru (F6), počet zvětšených pixelů (+/-)
    bool selLoupe = true;
    int selLoupePx = 11;
    bool markCursor = false;      // zakreslit v náhledu, kde byl kurzor při zachycení
    // Nástroje: pravítko, lupa, kapátko, info o okně (Ctrl+Alt+R/Z/C/I)
    HotKey toolHk[kToolCount];
    // Ukládání (okno Nastavení)
    int colorDepth = 24;          // 1, 4, 8, 15, 16, 24, 32; co formát neumí, SaveImage nahradí nejbližší
    int transparentPick = 0;      // průhledná barva podle pixelu: 0 žádná, 1 vlevo nahoře, 2 vpravo nahoře,
                                  // 3 vlevo dole, 4 vpravo dole, 5 střed (jen PNG a GIF)
    bool confirmOverwrite = true; // potvrdit přepsání při Uložit jako (automatické ukládání nikdy nepřepisuje)
    bool autoPrint = false;       // po zachycení vytisknout (tiskne hlavní okno)
    bool askName = false;         // automatické ukládání se na název ptá u každého snímku (dialog dělá hlavní okno)
    bool numbered = false;        // číselná přípona od numFrom do numTo, obsazená čísla se přeskočí
    int numFrom = 1, numTo = 999;
    bool dateSuffix = false;      // přípona s datem a časem podle dateFormat
    std::wstring dateFormat = L"yyyy-mm-dd hh_nn_ss";   // yyyy yy mm dd hh nn ss zzz (mm po hh = minuty)
    // Systém
    bool trayAlways = true;       // ikona v oznamovací oblasti vždy
    bool minToTray = false;       // minimalizace schová okno do oznamovací oblasti
    bool closeToTray = true;      // křížek schová okno do oznamovací oblasti (jinak ukončí aplikaci)
    bool warnHkConflict = true;   // při spuštění upozornit na obsazené zkratky
    // Nové verze (update.cpp): výchozí vypnuto, zapíná se jen se souhlasem uživatele
    bool updateCheck = false;     // jednou týdně stáhnout podepsaný OKSnap.update z GitHubu
    bool updateAsked = false;     // uživatel už na otázku odpověděl (první spuštění nebo přechod z 0.1.x)
    long long updateLastCheck = 0;  // unixový čas poslední úspěšné kontroly
    std::wstring updateLatest;    // novější ověřená verze z poslední kontroly (jen k zobrazení)
    std::wstring updateNotified;  // verze, na kterou už upozornila bublina
    // Vzhled
    COLORREF canvasColor = 0;     // 0 = výchozí barva plátna z motivu, jinak RGB (černá se ukládá jako RGB(1, 1, 1))
    // Zvuky: index podle UiSound (kopírování, vložení, uložení, chyba)
    bool soundsOn = true;
    int soundMode[4] = { 1, 1, 1, 1 };   // 0 žádný, 1 vestavěný systémový, 2 vlastní soubor .wav
    std::wstring soundFile[4];
};
extern Config g_cfg;
extern bool g_restartRequested;   // Nastavení změnilo jazyk: po zavření Nastavení aplikaci restartovat
constexpr int kSoundCount = 4;

// config.cpp
void ConfigLoad();
void ConfigSave();
std::wstring ConfigPath();
bool ConfigIniFromInternet();   // oksnap.ini vedle exe je stažený z internetu, proto se nepoužil
void AppShowHelp();                                    // nápověda v prohlížeči (main.cpp)
bool AppCopyText(HWND owner, const std::wstring& s);   // text do schránky (tools.cpp)
bool DirWritable(const std::wstring& dir);

// Obrázek: 32bpp BGRA, shora dolů, alfa vždy 255.
struct Shot {
    std::vector<BYTE> px;
    int w = 0, h = 0;
    bool empty() const { return w <= 0 || h <= 0; }
    DWORD at(int x, int y) const { return reinterpret_cast<const DWORD*>(px.data())[(size_t)y * w + x]; }
};

// capture.cpp
RECT VirtualScreen();
bool GrabScreen(const RECT& r, Shot& out);
Shot Crop(const Shot& src, const RECT& r);   // r v souřadnicích src
bool RunSelection(HINSTANCE inst, Mode mode, const Shot& frozen, const RECT& virt, RECT& out);

// image.cpp
bool ImageInit();
void ImageDone();
// replace=false: existující soubor nepřepsat (chyba ERROR_ALREADY_EXISTS), pro automatické ukládání.
bool SaveImage(const Shot& s, const std::wstring& path, std::wstring& err, HRESULT* hrOut = nullptr, bool replace = true);
// Hlášení, že na operaci nestačí paměť (std::bad_alloc u velkých obrázků).
void ReportNoMemory(HWND owner);
// Na obrázek nad 100 Mpx se zeptá ještě před načtením (owner = okno pro dotaz, nullptr = neptat se).
// Odmítnutí vrací false a prázdný err.
bool LoadImageFile(const std::wstring& path, Shot& out, std::wstring& err, HWND owner);
bool CopyToClipboard(HWND owner, const Shot& s);
bool PasteFromClipboard(HWND owner, Shot& out);
// Plná cesta pro automatické uložení podle g_cfg (název, číslo od-do, datum a čas). Existující soubor
// potichu nevrátí. Při askName se zeptá dialogem (zrušení = prázdný řetězec). Při vyčerpaném rozsahu
// čísel to ohlásí zprávou a vrátí prázdný řetězec (důvod i v err). Prázdný = neukládat.
std::wstring MakeAutoName(const std::wstring& dir, std::wstring* err = nullptr);
// Jen název souboru s příponou formátu podle pravidel pojmenování (volný v g_cfg.saveDir),
// pro předvyplnění v Uložit jako. Na nic se neptá.
std::wstring MakeDefaultFileName();
// Ukázka názvu souboru (bez složky) pro zadané nastavení, do popisku v Nastavení.
std::wstring AutoNamePreview(const Config& c);
// Umí formát (png, jpg, bmp, gif, tif) uložit danou barevnou hloubku?
bool FormatSupportsDepth(const std::wstring& fmt, int depth);
std::wstring ExtForFormat(const std::wstring& fmt);
HBITMAP ShotToHBitmap(const Shot& s);

// util
std::wstring FormatW(const wchar_t* fmt, ...);
// "ŠxV" (např. 640x480): true, když se načtou obě čísla. Náhrada swscanf (ten táhne do exe 26 KB CRT).
inline bool ParseWxH(const wchar_t* s, int& w, int& h) {
    wchar_t* e = nullptr;
    long a = wcstol(s, &e, 10);
    if (e == s || *e != L'x') return false;
    const wchar_t* t = e + 1;
    long b = wcstol(t, &e, 10);
    if (e == t) return false;
    w = (int)a;
    h = (int)b;
    return true;
}
// Úplná cesta k exe (i delší než MAX_PATH).
std::wstring ModulePath();
