// Společná sada pro kreslení UI: barvy motivu, písma, vektorové ikony (GDI+), tlačítka s hover a tooltipy.
// Používají ji hlavní okno, nástroje i Nastavení, aby vše vypadalo stejně.
#pragma once
#include "app.h"

struct Palette {
    COLORREF bg, surface, canvas, text, muted, disabled, line, frame,
             accent, onAccent, accentText, field, fieldLine, fieldBottom, sel, hover, press, warn;
};

// Motiv: 0 = podle systému, 1 = světlý, 2 = tmavý. UiIsDark() vrací skutečný stav.
void UiInit();          // GDI+, režim tmavých nabídek
DWORD UiWinBuild();     // číslo sestavení Windows (RtlGetVersion), např. 19041
void UiDone();
void UiSetThemeMode(int mode);
bool UiIsDark();
const Palette& Pal();
void UiApplyWindowTheme(HWND h);   // tmavý/světlý titulek, barva titulku = pozadí
void UiThemeControl(HWND ctl);     // scrollbary, tooltipy, edit pole v tmavém režimu

inline int Sx(int v, int dpi) { return MulDiv(v, dpi, 96); }
COLORREF Blend(COLORREF a, COLORREF b, double t);   // a*(1-t) + b*t

// Písma: velikost v px při 96 DPI, váha FW_*. Výsledek je v mezipaměti, nemazat.
HFONT UiFont(int px, int weight, int dpi, bool mono = false);

// Ikony: viewBox 20×20, tah currentColor jako v návrhu. Prvky oddělené '|':
//   "p:<svg path d>"  "c:cx cy r"  "r:x y w h rx"  "R:x y w h rx" (čárkovaný)
void DrawSvgIcon(HDC dc, const wchar_t* spec, int x, int y, int size, COLORREF c, float stroke = 1.5f);

namespace Ico {
extern const wchar_t *App, *Open, *Save, *Copy, *Paste, *Print, *Undo, *Redo, *Ruler, *Zoom, *ZoomPlain, *Picker,
    *WinInfo, *Moon, *Sun, *Settings, *Fixed, *Area, *Window, *Desktop, *Last, *FlipH, *FlipV, *RotL, *RotR,
    *Frame, *Cursor, *Plus, *Minus, *Chevron, *Close, *Check, *Folder, *Maximize, *Restore;
}

void FillRect2(HDC dc, const RECT& r, COLORREF c);
void FillRound(HDC dc, const RECT& r, float radius, COLORREF c);
void StrokeRound(HDC dc, const RECT& r, float radius, COLORREF c, float width = 1.0f);
void DrawTextIn(HDC dc, HFONT f, COLORREF c, const std::wstring& t, RECT r, UINT flags);
SIZE MeasureText(HDC dc, HFONT f, const std::wstring& t);

// --- Tlačítka kreslená ve vlastním okně ---
enum class BtnKind { Tool, Mode, Primary, Secondary, Toggle, Dropdown, Separator, Field, Caption };

struct Btn {
    UINT id = 0;
    BtnKind kind = BtnKind::Tool;
    const wchar_t* icon = nullptr;
    int iconPx = 18;
    std::wstring text;      // popisek
    std::wstring hint;      // pravý text (zkratka u Mode, hodnota u Dropdown)
    std::wstring tip;       // tooltip a název pro čtečku
    RECT rc{};
    int textPx = 13;
    bool disabled = false, selected = false, on = false, accentText = false, warnHint = false, bold = false;
    bool danger = false;    // Caption: zavírací tlačítko (červené při najetí)
};

class Widgets {
public:
    std::vector<Btn> items;
    void Attach(HWND owner);
    void Clear() { items.clear(); hover_ = press_ = -1; }
    Btn& Add(const Btn& b) { items.push_back(b); return items.back(); }
    Btn* Find(UINT id);
    void Paint(HDC dc, int dpi, const RECT& clip) const;
    void SyncTooltips();   // po každém rozvržení
    // Myš: vrací id tlačítka při kliknutí (pustit nad stejným), jinak 0.
    void OnMouseMove(int x, int y);
    void OnMouseLeave();
    void OnLButtonDown(int x, int y);
    UINT OnLButtonUp(int x, int y);
    int HitTest(int x, int y) const;
private:
    HWND owner_ = nullptr, tip_ = nullptr;
    int hover_ = -1, press_ = -1;
    bool tracking_ = false;
    void Invalidate(int idx) const;
};

// Jednotná šířka tlačítka podle obsahu (Tool, Toggle).
int MeasureBtnWidth(HDC dc, const Btn& b, int dpi);
