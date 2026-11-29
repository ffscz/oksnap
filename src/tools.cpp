// Nástroje OKSnap: pravítko, lupa, kapátko barev a informace o okně.
// Každý nástroj je samostatné malé okno nahoře (topmost) bez systémového titulku, kreslené přes ui.h
// do paměťového DIB (dvojitý buffer). Časovače běží jen u otevřeného nástroje.
#include "tools.h"
#include "i18n.h"
#include "ui.h"
#include <windowsx.h>
#include <commdlg.h>
#include <dwmapi.h>
#include <shellscalingapi.h>
#include <cmath>
#include <cstring>
#include <cwchar>
#include <initializer_list>

#ifndef WDA_EXCLUDEFROMCAPTURE
#define WDA_EXCLUDEFROMCAPTURE 0x00000011
#endif

namespace {

constexpr wchar_t kToolClass[] = L"OKSnapTool";
constexpr wchar_t kOverlayClass[] = L"OKSnapPickOverlay";
constexpr wchar_t kFrameClass[] = L"OKSnapSpyFrame";
constexpr UINT_PTR kTimerTrack = 1, kTimerCopied = 2;
constexpr UINT kTrackMs = 30, kSpyMs = 50, kCopiedMs = 1200;
constexpr int kRulerMax = 16000;
constexpr COLORREF kSpyColor = RGB(0x00, 0x78, 0xD4);   // stejná barva jako rámeček výběru v capture.cpp

enum : UINT {
    ID_CLOSE = 1, ID_ROTATE, ID_COLOR, ID_ZOOMOUT, ID_ZOOMIN, ID_FOLLOW, ID_GRID, ID_PICK, ID_COPYALL, ID_CAPWIN,
    ID_COPY_BASE = 100,     // + řádek kapátka
    ID_RECENT_BASE = 200,   // + index poslední barvy
};

HINSTANCE g_inst = nullptr;
void (*g_captureWindow)(HWND) = nullptr;   // Informace o okně: Zachytit toto okno

struct ToolWnd {
    Tool tool = Tool::Ruler;
    HWND h = nullptr;
    int dpi = 96;
    Widgets w;
    HDC mem = nullptr;
    HBITMAP bmp = nullptr;
    HGDIOBJ oldBmp = nullptr;
    DWORD* bits = nullptr;   // zadní buffer: 32bpp, shora dolů, 0x00RRGGBB
    int bw = 0, bh = 0;
    bool dragging = false;
    bool resizing = false;   // pravítko: tažení za konec mění délku
    POINT dragOff{};
    UINT copiedId = 0;
    int S(int v) const { return Sx(v, dpi); }
};
ToolWnd g_tw[kToolCount];
ToolWnd& TW(Tool t) { return g_tw[(int)t]; }

const wchar_t* kSection[kToolCount] = { L"Ruler", L"Loupe", L"Picker", L"WinInfo" };
const wchar_t* kTitle[kToolCount] = { L"Pravítko", L"Lupa", L"Kapátko", L"Informace o okně" };

// --- INI ----------------------------------------------------------------------

// INI v UTF-16 LE s BOM jako config.cpp: kdyby soubor vytvořil první zápis nástroje, byl by v ANSI
// a cesty s diakritikou z hlavního nastavení by se poškodily.
void EnsureIni() {
    static bool done = false;
    if (done) return;
    done = true;
    std::wstring p = ConfigPath();
    if (GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES) return;
    HANDLE f = CreateFileW(p.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) return;
    const WORD bom = 0xFEFF;
    DWORD wr = 0;
    WriteFile(f, &bom, sizeof bom, &wr, nullptr);
    CloseHandle(f);
}

std::wstring IniStr(const wchar_t* sec, const wchar_t* key) {
    wchar_t buf[512];
    GetPrivateProfileStringW(sec, key, L"", buf, _countof(buf), ConfigPath().c_str());
    return buf;
}

// GetPrivateProfileInt neumí záporná čísla (pozice na monitoru vlevo od hlavního), proto přes text.
bool IniIntOpt(const wchar_t* sec, const wchar_t* key, int& out) {
    std::wstring s = IniStr(sec, key);
    if (s.empty()) return false;
    out = _wtoi(s.c_str());
    return true;
}

int IniInt(const wchar_t* sec, const wchar_t* key, int def) {
    int v = def;
    return IniIntOpt(sec, key, v) ? v : def;
}

void IniPut(const wchar_t* sec, const wchar_t* key, const std::wstring& v) {
    EnsureIni();
    WritePrivateProfileStringW(sec, key, v.c_str(), ConfigPath().c_str());
}

void IniPutInt(const wchar_t* sec, const wchar_t* key, int v) { IniPut(sec, key, std::to_wstring(v)); }

std::wstring ColorHex(COLORREF c) { return FormatW(L"%02X%02X%02X", GetRValue(c), GetGValue(c), GetBValue(c)); }

bool ParseHex(const std::wstring& s, COLORREF& out) {
    std::wstring t = s;
    while (!t.empty() && (t[0] == L' ' || t[0] == L'#')) t.erase(0, 1);
    if (t.size() < 6) return false;
    wchar_t* end = nullptr;
    unsigned long v = wcstoul(t.substr(0, 6).c_str(), &end, 16);
    if (!end || *end) return false;
    out = RGB((v >> 16) & 255, (v >> 8) & 255, v & 255);
    return true;
}

COLORREF IniColor(const wchar_t* sec, const wchar_t* key, COLORREF def) {
    COLORREF c = def;
    return ParseHex(IniStr(sec, key), c) ? c : def;
}

// --- Pomocné ------------------------------------------------------------------

int Lum(COLORREF c) { return (GetRValue(c) * 299 + GetGValue(c) * 587 + GetBValue(c) * 114) / 1000; }
COLORREF FromPx(DWORD p) { return RGB((p >> 16) & 255, (p >> 8) & 255, p & 255); }

bool CopyText(HWND owner, const std::wstring& s) {
    if (!OpenClipboard(owner)) return false;
    EmptyClipboard();
    size_t bytes = (s.size() + 1) * sizeof(wchar_t);
    bool ok = false;
    HGLOBAL g = GlobalAlloc(GMEM_MOVEABLE, bytes);
    if (g) {
        void* p = GlobalLock(g);
        if (p) {
            memcpy(p, s.c_str(), bytes);
            GlobalUnlock(g);
            ok = SetClipboardData(CF_UNICODETEXT, g) != nullptr;
        }
        if (!ok) GlobalFree(g);
    }
    CloseClipboard();
    return ok;
}

int DpiAtPoint(POINT p) {
    UINT dx = 96, dy = 96;
    if (FAILED(GetDpiForMonitor(MonitorFromPoint(p, MONITOR_DEFAULTTONEAREST), MDT_EFFECTIVE_DPI, &dx, &dy))) dx = 96;
    return (int)dx;
}

// Malý výřez obrazovky do vlastního DIB (n × n, střed na bodu c). Bez CAPTUREBLT: nebliká kurzor
// a nezachytí průhledné překryvné okno kapátka.
struct Grab {
    HDC dc = nullptr;
    HBITMAP bmp = nullptr;
    HGDIOBJ old = nullptr;
    DWORD* bits = nullptr;
    int n = 0;
    bool Take(POINT c, int size) {
        if (size <= 0) return false;
        if (size != n || !dc) {
            Free();
            BITMAPINFO bi{};
            bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
            bi.bmiHeader.biWidth = size;
            bi.bmiHeader.biHeight = -size;
            bi.bmiHeader.biPlanes = 1;
            bi.bmiHeader.biBitCount = 32;
            bi.bmiHeader.biCompression = BI_RGB;
            dc = CreateCompatibleDC(nullptr);
            void* b = nullptr;
            bmp = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &b, nullptr, 0);
            if (!bmp) { DeleteDC(dc); dc = nullptr; return false; }
            bits = static_cast<DWORD*>(b);
            old = SelectObject(dc, bmp);
            n = size;
        }
        HDC scr = GetDC(nullptr);
        BOOL ok = BitBlt(dc, 0, 0, n, n, scr, c.x - n / 2, c.y - n / 2, SRCCOPY);
        ReleaseDC(nullptr, scr);
        GdiFlush();
        return ok != FALSE;
    }
    DWORD Center() const { return bits ? (bits[(n / 2) * n + n / 2] & 0xFFFFFFu) : 0; }
    void Free() {
        if (dc) {
            SelectObject(dc, old);
            DeleteObject(bmp);
            DeleteDC(dc);
        }
        dc = nullptr;
        bmp = nullptr;
        bits = nullptr;
        n = 0;
    }
};

Btn MkBtn(UINT id, const wchar_t* icon, const std::wstring& tip, RECT rc, BtnKind kind = BtnKind::Tool) {
    Btn b;
    b.id = id;
    b.kind = kind;
    b.icon = icon;
    b.iconPx = 16;
    b.tip = tip;
    b.rc = rc;
    return b;
}

// Tlačítka v záhlaví zprava doleva, 36 × 32 px.
int AddHeaderBtns(ToolWnd& t, int cw, std::initializer_list<Btn> rightToLeft) {
    int x = cw - t.S(4);
    for (Btn b : rightToLeft) {
        b.rc = { x - t.S(36), t.S(4), x, t.S(36) };
        t.w.Add(b);
        x -= t.S(36);
    }
    return x;
}

// Ikona, název a nápověda vlevo v záhlaví; right je pravý okraj volného místa.
void PaintHeader(ToolWnd& t, HDC dc, int cw, const wchar_t* icon, const wchar_t* title, const std::wstring& hint, int right) {
    const Palette& P = Pal();
    int hh = t.S(40), ip = t.S(16), x = t.S(14);
    DrawSvgIcon(dc, icon, x, (hh - ip) / 2, ip, P.text, 1.75f);
    x += ip + t.S(8);
    HFONT ft = UiFont(12, FW_SEMIBOLD, t.dpi);
    int tw = MeasureText(dc, ft, title).cx;
    if (x + tw <= right) {
        DrawTextIn(dc, ft, P.text, title, RECT{ x, 0, x + tw + t.S(2), hh }, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        x += tw + t.S(8);
        if (!hint.empty() && right - x > t.S(40))
            DrawTextIn(dc, UiFont(12, FW_NORMAL, t.dpi), P.muted, hint, RECT{ x, 0, right, hh },
                       DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    }
    FillRect2(dc, RECT{ 0, hh - 1, cw, hh }, P.line);
}

COLORREF SoftLine() { return Blend(Pal().line, Pal().surface, 0.35); }

// Ztmavení nebo zesvětlení pixelů zadního bufferu (mřížka a pruhy lupy); amt 0 až 256.
void Shade(ToolWnd& t, RECT r, const RECT& clip, int amt) {
    RECT all{ 0, 0, t.bw, t.bh };
    IntersectRect(&r, &r, &clip);
    IntersectRect(&r, &r, &all);
    for (int y = r.top; y < r.bottom; ++y) {
        DWORD* row = t.bits + (size_t)y * t.bw;
        for (int x = r.left; x < r.right; ++x) {
            DWORD p = row[x];
            int R = (p >> 16) & 255, G = (p >> 8) & 255, B = p & 255;
            int tg = (R * 299 + G * 587 + B * 114) / 1000 > 140 ? 0 : 255;
            R += (tg - R) * amt / 256;
            G += (tg - G) * amt / 256;
            B += (tg - B) * amt / 256;
            row[x] = ((DWORD)R << 16) | ((DWORD)G << 8) | (DWORD)B;
        }
    }
}

// Rámeček středového pixelu: černý vně, bílý uvnitř, aby byl vidět na každé barvě.
void CenterFrame(HDC dc, RECT c) {
    RECT o = c;
    InflateRect(&o, 1, 1);
    SetDCBrushColor(dc, RGB(0, 0, 0));
    FrameRect(dc, &o, (HBRUSH)GetStockObject(DC_BRUSH));
    SetDCBrushColor(dc, RGB(255, 255, 255));
    FrameRect(dc, &c, (HBRUSH)GetStockObject(DC_BRUSH));
}

void SetCopied(ToolWnd& t, UINT id) {
    t.copiedId = id;
    for (auto& b : t.w.items)
        if (b.icon == Ico::Copy || b.icon == Ico::Check) b.icon = (b.id == id && id) ? Ico::Check : Ico::Copy;
    if (id) SetTimer(t.h, kTimerCopied, kCopiedMs, nullptr);
    InvalidateRect(t.h, nullptr, FALSE);
}

// ============================================================================
// Pravítko

struct RulerState {
    int length = 600;   // fyzické pixely
    bool vertical = false;
    COLORREF color = RGB(0xFF, 0xFB, 0xEA);
    int pos = -1;       // poloha kurzoru od začátku pravítka, -1 mimo
    COLORREF custom[16]{};
} g_ruler;

int RulerMin(int dpi) { return g_ruler.vertical ? Sx(170, dpi) : Sx(340, dpi); }   // vodorovně se musí vejít nadpis i délka

void LayoutRuler(ToolWnd& t, int cw) {
    t.w.Clear();
    Btn rot = MkBtn(ID_ROTATE, Ico::RotL, g_ruler.vertical ? T(L"Otočit na vodorovné (mezerník)") : T(L"Otočit na svislé (mezerník)"), {});
    Btn col = MkBtn(ID_COLOR, nullptr, T(L"Barva pravítka"), {});
    Btn cl = MkBtn(ID_CLOSE, Ico::Close, T(L"Zavřít pravítko (Esc)"), {});
    if (!g_ruler.vertical) {
        AddHeaderBtns(t, cw, { cl, col, rot });
    } else {
        int x0 = t.S(56) + (t.S(44) - t.S(36)) / 2, y = t.S(4);
        for (Btn* b : { &cl, &rot, &col }) {
            b->rc = { x0, y, x0 + t.S(36), y + t.S(32) };
            t.w.Add(*b);
            y += t.S(32);
        }
    }
}

void PaintRuler(ToolWnd& t, HDC dc, int cw, int chh) {
    const Palette& P = Pal();
    bool vert = g_ruler.vertical;
    FillRect2(dc, RECT{ 0, 0, cw, chh }, P.surface);
    RECT strip = vert ? RECT{ 0, 0, t.S(56), chh } : RECT{ 0, t.S(40), cw, chh };
    COLORREF bg = g_ruler.color;
    bool darkBg = Lum(bg) < 128;
    COLORREF ink = darkBg ? RGB(0xF0, 0xF0, 0xF0) : RGB(0x1A, 0x1A, 0x1A);
    COLORREF lbl = Blend(bg, ink, 0.7);
    COLORREF acc = darkBg ? RGB(0x60, 0xCD, 0xFF) : RGB(0x00, 0x5F, 0xB8);
    FillRect2(dc, strip, bg);
    int len = vert ? chh : cw;

    // Dílky: 5 px krátké, 10 px střední, 50 px dlouhé (vzdálenosti ve fyzických pixelech obrazovky).
    for (int i = 0; i < len; i += 5) {
        int tl = i % 50 == 0 ? t.S(16) : (i % 10 == 0 ? t.S(8) : t.S(4));
        RECT r = vert ? RECT{ strip.left, i, strip.left + tl, i + 1 } : RECT{ i, strip.top, i + 1, strip.top + tl };
        FillRect2(dc, r, ink);
    }
    HFONT f10 = UiFont(10, FW_NORMAL, t.dpi);
    int labW = MeasureText(dc, f10, L"0000").cx;
    int step = labW + t.S(6) <= 50 ? 50 : 100;
    for (int i = 0; i < len; i += step) {
        int need = vert ? t.S(14) : MeasureText(dc, f10, std::to_wstring(i)).cx;
        if (i + t.S(2) + need > len) break;   // poslední číslo by se uřízlo o konec pravítka
        RECT r = vert ? RECT{ strip.left + t.S(18), i + 1, strip.right - t.S(2), i + 1 + t.S(14) }
                      : RECT{ i + t.S(2), strip.top + t.S(18), i + t.S(2) + labW * 2, strip.top + t.S(32) };
        DrawTextIn(dc, f10, lbl, std::to_wstring(i), r, DT_LEFT | DT_TOP | DT_SINGLELINE);
    }

    // Ryska pod kurzorem a pruh od začátku pravítka.
    int pos = g_ruler.pos;
    bool inside = pos >= 0 && pos < len;
    if (inside) {
        COLORREF barC = Blend(bg, acc, 0.35);
        if (!vert) {
            FillRound(dc, RECT{ 0, strip.bottom - t.S(12), pos + 1, strip.bottom - t.S(8) }, (float)t.S(2), barC);
            FillRect2(dc, RECT{ pos, strip.top, pos + 1, strip.bottom }, acc);
        } else {
            FillRound(dc, RECT{ strip.right - t.S(12), 0, strip.right - t.S(8), pos + 1 }, (float)t.S(2), barC);
            FillRect2(dc, RECT{ strip.left, pos, strip.right, pos + 1 }, acc);
        }
    }

    Btn* colBtn = t.w.Find(ID_COLOR);
    if (!vert) {
        std::wstring lt = inside ? FormatW(T(L"%d px"), pos) : FormatW(T(L"Délka %d px"), len);
        HFONT fl = UiFont(13, FW_SEMIBOLD, t.dpi);
        Btn* rot = t.w.Find(ID_ROTATE);
        int right = (rot ? rot->rc.left : cw) - t.S(8);
        int lw = MeasureText(dc, fl, lt).cx;
        DrawTextIn(dc, fl, inside ? P.accentText : P.muted, lt, RECT{ right - lw - t.S(2), 0, right, t.S(40) },
                   DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
        PaintHeader(t, dc, cw, Ico::Ruler, T(L"Pravítko"), T(L"Délku mění tah za konec i šipky, mezerník otočí"), right - lw - t.S(14));
    } else {
        FillRect2(dc, RECT{ strip.right, 0, strip.right + 1, chh }, P.line);
        std::wstring num = std::to_wstring(inside ? pos : len);
        DrawTextIn(dc, UiFont(13, FW_SEMIBOLD, t.dpi), inside ? P.accentText : P.muted, num,
                   RECT{ strip.right, chh - t.S(46), cw, chh - t.S(26) }, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        DrawTextIn(dc, UiFont(12, FW_NORMAL, t.dpi), P.muted, L"px", RECT{ strip.right, chh - t.S(26), cw, chh - t.S(8) },
                   DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    }

    t.w.Paint(dc, t.dpi, RECT{ 0, 0, cw, chh });
    if (colBtn) {
        RECT r = colBtn->rc;
        int s = t.S(16), cx = (r.left + r.right) / 2, cy = (r.top + r.bottom) / 2;
        RECT sw{ cx - s / 2, cy - s / 2, cx - s / 2 + s, cy - s / 2 + s };
        FillRound(dc, sw, (float)t.S(4), bg);
        StrokeRound(dc, sw, (float)t.S(4), P.muted, 1.0f);
    }
}

void RulerTrack(ToolWnd& t) {
    POINT p;
    RECT wr;
    if (!GetCursorPos(&p) || !GetWindowRect(t.h, &wr)) return;
    int len = g_ruler.vertical ? wr.bottom - wr.top : wr.right - wr.left;
    int pos = g_ruler.vertical ? p.y - wr.top : p.x - wr.left;
    if (pos < 0 || pos >= len) pos = -1;
    if (pos != g_ruler.pos) {
        g_ruler.pos = pos;
        InvalidateRect(t.h, nullptr, FALSE);
    }
}

void RulerPickColor(ToolWnd& t) {
    CHOOSECOLORW cc{ sizeof cc };
    cc.hwndOwner = t.h;
    cc.rgbResult = g_ruler.color;
    cc.lpCustColors = g_ruler.custom;
    cc.Flags = CC_RGBINIT | CC_FULLOPEN | CC_ANYCOLOR;
    if (ChooseColorW(&cc)) {
        g_ruler.color = cc.rgbResult;
        IniPut(L"Ruler", L"Color", ColorHex(g_ruler.color));
        InvalidateRect(t.h, nullptr, FALSE);
    }
}

// ============================================================================
// Lupa

const int kZooms[] = { 200, 300, 400, 600, 800, 1200, 1600 };
constexpr int kZoomCount = (int)(sizeof kZooms / sizeof kZooms[0]);

struct LoupeState {
    int zoomIdx = 4;
    bool grid = true, follow = true;
    POINT pt{};
    Grab grab;
    std::vector<DWORD> prev;
    POINT prevPt{ -99999, -99999 };
} g_loupe;

int LoupeCell() { return kZooms[g_loupe.zoomIdx] / 100; }

void SyncLoupeBtns(ToolWnd& t) {
    if (Btn* b = t.w.Find(ID_ZOOMOUT)) b->disabled = g_loupe.zoomIdx <= 0;
    if (Btn* b = t.w.Find(ID_ZOOMIN)) b->disabled = g_loupe.zoomIdx >= kZoomCount - 1;
    if (Btn* b = t.w.Find(ID_FOLLOW)) b->on = g_loupe.follow;
    if (Btn* b = t.w.Find(ID_GRID)) b->on = g_loupe.grid;
}

void LayoutLoupe(ToolWnd& t, int cw) {
    t.w.Clear();
    int x = AddHeaderBtns(t, cw, { MkBtn(ID_CLOSE, Ico::Close, T(L"Zavřít lupu (Esc)"), {}),
                                   MkBtn(ID_ZOOMIN, Ico::Plus, T(L"Přiblížit (+)"), {}) });
    Btn out = MkBtn(ID_ZOOMOUT, Ico::Minus, T(L"Oddálit (−)"), {});
    x -= t.S(52);
    out.rc = { x - t.S(36), t.S(4), x, t.S(36) };
    t.w.Add(out);
    int y0 = t.S(40) + t.S(330);
    HDC dc = GetDC(t.h);
    Btn f = MkBtn(ID_FOLLOW, nullptr, T(L"Sledovat kurzor (mezerník)"), {}, BtnKind::Toggle);
    f.text = T(L"Sledovat kurzor");
    f.textPx = 12;
    Btn g = MkBtn(ID_GRID, nullptr, T(L"Mřížka pixelů (G)"), {}, BtnKind::Toggle);
    g.text = T(L"Mřížka");
    g.textPx = 12;
    int fw = MeasureBtnWidth(dc, f, t.dpi), gw = MeasureBtnWidth(dc, g, t.dpi);
    ReleaseDC(t.h, dc);
    f.rc = { t.S(4), y0 + t.S(2), t.S(4) + fw, y0 + t.S(38) };
    g.rc = { f.rc.right + t.S(4), f.rc.top, f.rc.right + t.S(4) + gw, f.rc.bottom };
    t.w.Add(f);
    t.w.Add(g);
    SyncLoupeBtns(t);
}

void LoupeUpdate(ToolWnd& t, bool force) {
    if (g_loupe.follow) {
        POINT c;
        RECT wr;
        if (GetCursorPos(&c) && GetWindowRect(t.h, &wr) && !PtInRect(&wr, c)) g_loupe.pt = c;   // nad lupou nezobrazovat ji samu
    }
    int v = t.S(330), cell = LoupeCell();
    int n = (v / cell + 3) | 1;
    if (!g_loupe.grab.Take(g_loupe.pt, n)) return;
    size_t cnt = (size_t)n * n;
    bool changed = force || g_loupe.pt.x != g_loupe.prevPt.x || g_loupe.pt.y != g_loupe.prevPt.y || g_loupe.prev.size() != cnt ||
                   memcmp(g_loupe.prev.data(), g_loupe.grab.bits, cnt * 4) != 0;
    if (!changed) return;
    g_loupe.prev.assign(g_loupe.grab.bits, g_loupe.grab.bits + cnt);
    g_loupe.prevPt = g_loupe.pt;
    InvalidateRect(t.h, nullptr, FALSE);
}

void LoupeZoom(ToolWnd& t, int d) {
    int z = std::clamp(g_loupe.zoomIdx + d, 0, kZoomCount - 1);
    if (z == g_loupe.zoomIdx) return;
    g_loupe.zoomIdx = z;
    SyncLoupeBtns(t);
    LoupeUpdate(t, true);
}

void PaintLoupe(ToolWnd& t, HDC dc, int cw, int chh) {
    const Palette& P = Pal();
    FillRect2(dc, RECT{ 0, 0, cw, chh }, P.surface);
    Btn* out = t.w.Find(ID_ZOOMOUT);
    Btn* in = t.w.Find(ID_ZOOMIN);
    if (out && in) {
        DrawTextIn(dc, UiFont(12, FW_NORMAL, t.dpi), P.text, FormatW(T(L"%d %%"), kZooms[g_loupe.zoomIdx]),
                   RECT{ out->rc.right, 0, in->rc.left, t.S(40) }, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    }
    PaintHeader(t, dc, cw, Ico::ZoomPlain, T(L"Lupa"), L"", (out ? out->rc.left : cw) - t.S(4));

    int v = t.S(330);
    RECT vr{ 0, t.S(40), v, t.S(40) + v };
    const Grab& g = g_loupe.grab;
    DWORD center = 0;
    if (g.dc) {
        int cell = LoupeCell(), n = g.n;
        int x0 = vr.left + v / 2 - cell / 2 - (n / 2) * cell;
        int y0 = vr.top + v / 2 - cell / 2 - (n / 2) * cell;
        int saved = SaveDC(dc);
        IntersectClipRect(dc, vr.left, vr.top, vr.right, vr.bottom);
        SetStretchBltMode(dc, COLORONCOLOR);
        StretchBlt(dc, x0, y0, n * cell, n * cell, g.dc, 0, 0, n, n, SRCCOPY);
        RestoreDC(dc, saved);
        GdiFlush();
        if (g_loupe.grid && cell >= 4) {
            for (int x = x0; x < vr.right; x += cell) Shade(t, RECT{ x, vr.top, x + 1, vr.bottom }, vr, 30);
            for (int y = y0; y < vr.bottom; y += cell) Shade(t, RECT{ vr.left, y, vr.right, y + 1 }, vr, 30);
        }
        int cx = x0 + (n / 2) * cell, cy = y0 + (n / 2) * cell;
        // Pruhy středového sloupce a řádku jako v návrhu.
        Shade(t, RECT{ cx - 1, vr.top, cx, vr.bottom }, vr, 90);
        Shade(t, RECT{ cx + cell, vr.top, cx + cell + 1, vr.bottom }, vr, 90);
        Shade(t, RECT{ vr.left, cy - 1, vr.right, cy }, vr, 90);
        Shade(t, RECT{ vr.left, cy + cell, vr.right, cy + cell + 1 }, vr, 90);
        if (cell >= 4) CenterFrame(dc, RECT{ cx, cy, cx + cell, cy + cell });
        center = g.Center();
    }

    // Spodní řádek: barva pixelu pod kurzorem a souřadnice.
    int y2 = vr.bottom + t.S(40);
    int s14 = t.S(14);
    RECT sw{ t.S(14), y2 + (t.S(28) - s14) / 2, t.S(14) + s14, y2 + (t.S(28) - s14) / 2 + s14 };
    FillRound(dc, sw, (float)t.S(3), FromPx(center));
    StrokeRound(dc, sw, (float)t.S(3), P.muted, 1.0f);
    COLORREF cc = FromPx(center);
    DrawTextIn(dc, UiFont(12, FW_NORMAL, t.dpi, true), P.text, L"#" + ColorHex(cc),
               RECT{ sw.right + t.S(8), y2, cw / 2 + t.S(20), y2 + t.S(28) }, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    DrawTextIn(dc, UiFont(12, FW_NORMAL, t.dpi), P.muted, FormatW(L"X %d, Y %d", g_loupe.pt.x, g_loupe.pt.y),
               RECT{ cw / 2, y2, cw - t.S(14), y2 + t.S(28) }, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);

    t.w.Paint(dc, t.dpi, RECT{ 0, 0, cw, chh });
}

// ============================================================================
// Kapátko

enum class PickSrc { None, Live, Picked, Recent };

struct PickerState {
    COLORREF color = RGB(0xFF, 0xFF, 0xFF);
    POINT at{};
    PickSrc src = PickSrc::None;
    bool picking = false;
    HWND overlay = nullptr;
    COLORREF prevColor = 0;
    POINT prevAt{};
    PickSrc prevSrc = PickSrc::None;
    std::vector<COLORREF> recent;
    Grab grab;   // 9 × 9 pixelů kolem kurzoru během výběru
} g_pick;

constexpr int kPickRows = 5;
constexpr int kRecentMax = 6;
const wchar_t* kPickLabels[kPickRows] = { L"RGB", L"HSL", L"HTML", L"Delphi", L"Systémová barva" };

const struct { int idx; const wchar_t* name; } kSysColors[] = {
    { COLOR_SCROLLBAR, L"COLOR_SCROLLBAR" }, { COLOR_BACKGROUND, L"COLOR_BACKGROUND" },
    { COLOR_ACTIVECAPTION, L"COLOR_ACTIVECAPTION" }, { COLOR_INACTIVECAPTION, L"COLOR_INACTIVECAPTION" },
    { COLOR_MENU, L"COLOR_MENU" }, { COLOR_WINDOW, L"COLOR_WINDOW" }, { COLOR_WINDOWFRAME, L"COLOR_WINDOWFRAME" },
    { COLOR_MENUTEXT, L"COLOR_MENUTEXT" }, { COLOR_WINDOWTEXT, L"COLOR_WINDOWTEXT" },
    { COLOR_CAPTIONTEXT, L"COLOR_CAPTIONTEXT" }, { COLOR_ACTIVEBORDER, L"COLOR_ACTIVEBORDER" },
    { COLOR_INACTIVEBORDER, L"COLOR_INACTIVEBORDER" }, { COLOR_APPWORKSPACE, L"COLOR_APPWORKSPACE" },
    { COLOR_HIGHLIGHT, L"COLOR_HIGHLIGHT" }, { COLOR_HIGHLIGHTTEXT, L"COLOR_HIGHLIGHTTEXT" },
    { COLOR_BTNFACE, L"COLOR_BTNFACE" }, { COLOR_BTNSHADOW, L"COLOR_BTNSHADOW" }, { COLOR_GRAYTEXT, L"COLOR_GRAYTEXT" },
    { COLOR_BTNTEXT, L"COLOR_BTNTEXT" }, { COLOR_INACTIVECAPTIONTEXT, L"COLOR_INACTIVECAPTIONTEXT" },
    { COLOR_BTNHIGHLIGHT, L"COLOR_BTNHIGHLIGHT" }, { COLOR_3DDKSHADOW, L"COLOR_3DDKSHADOW" },
    { COLOR_3DLIGHT, L"COLOR_3DLIGHT" }, { COLOR_INFOTEXT, L"COLOR_INFOTEXT" }, { COLOR_INFOBK, L"COLOR_INFOBK" },
    { COLOR_HOTLIGHT, L"COLOR_HOTLIGHT" }, { COLOR_GRADIENTACTIVECAPTION, L"COLOR_GRADIENTACTIVECAPTION" },
    { COLOR_GRADIENTINACTIVECAPTION, L"COLOR_GRADIENTINACTIVECAPTION" }, { COLOR_MENUHILIGHT, L"COLOR_MENUHILIGHT" },
    { COLOR_MENUBAR, L"COLOR_MENUBAR" },
};

std::wstring SysColorNames(COLORREF c) {
    std::wstring o;
    for (const auto& s : kSysColors) {
        if ((GetSysColor(s.idx) & 0xFFFFFFu) != (c & 0xFFFFFFu)) continue;
        if (!o.empty()) o += L", ";
        o += s.name;
    }
    return o;
}

std::wstring HslText(COLORREF c) {
    double r = GetRValue(c) / 255.0, g = GetGValue(c) / 255.0, b = GetBValue(c) / 255.0;
    double mx = std::max({ r, g, b }), mn = std::min({ r, g, b }), l = (mx + mn) / 2, d = mx - mn, hue = 0, s = 0;
    if (d > 1e-9) {
        s = l > 0.5 ? d / (2 - mx - mn) : d / (mx + mn);
        if (mx == r) hue = (g - b) / d + (g < b ? 6 : 0);
        else if (mx == g) hue = (b - r) / d + 2;
        else hue = (r - g) / d + 4;
        hue *= 60;
    }
    return FormatW(L"%d°, %d %%, %d %%", (int)std::lround(hue) % 360, (int)std::lround(s * 100), (int)std::lround(l * 100));
}

std::wstring PickValue(int i) {
    COLORREF c = g_pick.color;
    int r = GetRValue(c), g = GetGValue(c), b = GetBValue(c);
    switch (i) {
    case 0: return FormatW(L"%d, %d, %d", r, g, b);
    case 1: return HslText(c);
    case 2: return FormatW(L"#%02X%02X%02X", r, g, b);
    case 3: return FormatW(L"$00%02X%02X%02X", b, g, r);
    default: return SysColorNames(c);
    }
}

int PickRowsTop(const ToolWnd& t) { return t.S(140); }
int PickBtnTop(const ToolWnd& t) { return PickRowsTop(t) + kPickRows * t.S(32); }
int PickRecentTop(const ToolWnd& t) { return PickBtnTop(t) + t.S(52); }

void SyncPickerBtns(ToolWnd& t) {
    if (Btn* b = t.w.Find(ID_COPY_BASE + 4)) b->disabled = SysColorNames(g_pick.color).empty();
    for (int i = 0; i < 4; ++i)
        if (Btn* b = t.w.Find(ID_COPY_BASE + i)) b->disabled = g_pick.src == PickSrc::None;
    if (Btn* b = t.w.Find(ID_PICK)) b->selected = g_pick.picking;
}

void LayoutPicker(ToolWnd& t, int cw) {
    t.w.Clear();
    AddHeaderBtns(t, cw, { MkBtn(ID_CLOSE, Ico::Close, T(L"Zavřít kapátko (Esc)"), {}) });
    int rh = t.S(32);
    for (int i = 0; i < kPickRows; ++i) {
        int y = PickRowsTop(t) + i * rh;
        t.w.Add(MkBtn(ID_COPY_BASE + i, Ico::Copy, std::wstring(T(L"Kopírovat ")) + T(kPickLabels[i]),
                      RECT{ cw - t.S(8) - t.S(32), y + t.S(2), cw - t.S(8), y + rh - t.S(2) }));
    }
    Btn pick = MkBtn(ID_PICK, Ico::Picker, T(L"Vybrat barvu kliknutím kamkoli na obrazovce (Enter)"), {});
    pick.text = T(L"Vybrat z obrazovky");
    pick.textPx = 13;
    HDC dc = GetDC(t.h);
    int pw = MeasureBtnWidth(dc, pick, t.dpi);
    ReleaseDC(t.h, dc);
    int py = PickBtnTop(t) + t.S(10);
    pick.rc = { t.S(14), py, t.S(14) + pw, py + t.S(32) };
    t.w.Add(pick);
    int ry = PickRecentTop(t) + t.S(24);
    for (size_t i = 0; i < g_pick.recent.size(); ++i) {
        int x = t.S(14) + (int)i * t.S(34);
        t.w.Add(MkBtn(ID_RECENT_BASE + (UINT)i, nullptr, T(L"Barva #") + ColorHex(g_pick.recent[i]),
                      RECT{ x - t.S(3), ry - t.S(3), x + t.S(31), ry + t.S(31) }));
    }
    SyncPickerBtns(t);
    SetCopied(t, t.copiedId);
}

void PaintPicker(ToolWnd& t, HDC dc, int cw, int chh) {
    const Palette& P = Pal();
    FillRect2(dc, RECT{ 0, 0, cw, chh }, P.surface);
    Btn* cl = t.w.Find(ID_CLOSE);
    PaintHeader(t, dc, cw, Ico::Picker, T(L"Kapátko"), g_pick.picking ? T(L"Klikněte na barvu, Esc zruší") : T(L"Ctrl+C kopíruje HEX"),
                (cl ? cl->rc.left : cw) - t.S(4));

    // Náhled: při výběru zvětšené okolí kurzoru 9 × 9, jinak plná barva.
    RECT sw{ t.S(14), t.S(54), t.S(86), t.S(126) };
    if (g_pick.picking && g_pick.grab.dc) {
        int cell = (sw.right - sw.left) / 9;
        RECT z{ sw.left, sw.top, sw.left + cell * 9, sw.top + cell * 9 };
        SetStretchBltMode(dc, COLORONCOLOR);
        StretchBlt(dc, z.left, z.top, cell * 9, cell * 9, g_pick.grab.dc, 0, 0, 9, 9, SRCCOPY);
        CenterFrame(dc, RECT{ z.left + 4 * cell, z.top + 4 * cell, z.left + 5 * cell, z.top + 5 * cell });
        SetDCBrushColor(dc, P.frame);
        FrameRect(dc, &z, (HBRUSH)GetStockObject(DC_BRUSH));
    } else {
        FillRound(dc, sw, (float)t.S(6), g_pick.color);
        StrokeRound(dc, sw, (float)t.S(6), P.frame, 1.0f);
    }
    int tx = t.S(100), ty = t.S(65);
    DrawTextIn(dc, UiFont(20, FW_SEMIBOLD, t.dpi), P.text, PickValue(2), RECT{ tx, ty, cw - t.S(14), ty + t.S(30) },
               DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    std::wstring sub;
    switch (g_pick.src) {
    case PickSrc::None: sub = T(L"Klikněte na Vybrat z obrazovky"); break;
    case PickSrc::Live: sub = FormatW(T(L"pod kurzorem na X %d, Y %d"), g_pick.at.x, g_pick.at.y); break;
    case PickSrc::Picked: sub = FormatW(T(L"vybráno na X %d, Y %d"), g_pick.at.x, g_pick.at.y); break;
    case PickSrc::Recent: sub = T(L"z posledních barev"); break;
    }
    DrawTextIn(dc, UiFont(12, FW_NORMAL, t.dpi), P.muted, sub, RECT{ tx, ty + t.S(32), cw - t.S(14), ty + t.S(50) },
               DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);

    int rh = t.S(32), y = PickRowsTop(t);
    COLORREF sl = SoftLine();
    FillRect2(dc, RECT{ 0, y, cw, y + 1 }, sl);
    HFONT fl = UiFont(12, FW_NORMAL, t.dpi), fv = UiFont(12, FW_NORMAL, t.dpi, true);
    for (int i = 0; i < kPickRows; ++i, y += rh) {
        std::wstring val = g_pick.src == PickSrc::None ? L"–" : PickValue(i);
        if (val.empty()) val = T(L"žádná");
        DrawTextIn(dc, fl, P.muted, T(kPickLabels[i]), RECT{ t.S(14), y, t.S(124), y + rh }, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        DrawTextIn(dc, fv, P.text, val, RECT{ t.S(132), y, cw - t.S(46), y + rh }, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        FillRect2(dc, RECT{ 0, y + rh - 1, cw, y + rh }, sl);
    }

    Btn* pick = t.w.Find(ID_PICK);
    if (pick) FillRound(dc, pick->rc, (float)t.S(6), P.field);

    int ry = PickRecentTop(t);
    DrawTextIn(dc, fl, P.muted, T(L"Poslední barvy"), RECT{ t.S(14), ry, cw - t.S(14), ry + t.S(20) }, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    if (g_pick.recent.empty())
        DrawTextIn(dc, fl, P.disabled, T(L"Zatím žádné"), RECT{ t.S(14), ry + t.S(24), cw - t.S(14), ry + t.S(52) },
                   DT_LEFT | DT_VCENTER | DT_SINGLELINE);

    t.w.Paint(dc, t.dpi, RECT{ 0, 0, cw, chh });
    if (pick) StrokeRound(dc, pick->rc, (float)t.S(6), P.frame, 1.0f);
    for (size_t i = 0; i < g_pick.recent.size(); ++i) {
        if (Btn* b = t.w.Find(ID_RECENT_BASE + (UINT)i)) {
            RECT r = b->rc;
            InflateRect(&r, -t.S(3), -t.S(3));
            FillRound(dc, r, (float)t.S(4), g_pick.recent[i]);
            StrokeRound(dc, r, (float)t.S(4), P.frame, 1.0f);
        }
    }
}

void PickSample(ToolWnd& t) {
    POINT p;
    if (!GetCursorPos(&p) || !g_pick.grab.Take(p, 9)) return;
    COLORREF c = FromPx(g_pick.grab.Center());
    g_pick.color = c;
    g_pick.at = p;
    g_pick.src = PickSrc::Live;
    if (t.h) {
        SyncPickerBtns(t);
        InvalidateRect(t.h, nullptr, FALSE);
    }
}

void SavePicker() {
    IniPut(L"Picker", L"Color", ColorHex(g_pick.color));
    std::wstring s;
    for (COLORREF c : g_pick.recent) s += (s.empty() ? L"" : L",") + ColorHex(c);
    IniPut(L"Picker", L"Recent", s);
}

void PickEnd(bool ok) {
    if (!g_pick.picking) return;
    ToolWnd& t = TW(Tool::Picker);
    g_pick.picking = false;
    if (t.h) KillTimer(t.h, kTimerTrack);
    HWND ov = g_pick.overlay;
    g_pick.overlay = nullptr;
    if (ok) {
        PickSample(t);
        g_pick.src = PickSrc::Picked;
        auto& rc = g_pick.recent;
        rc.erase(std::remove(rc.begin(), rc.end(), g_pick.color), rc.end());
        rc.insert(rc.begin(), g_pick.color);
        if ((int)rc.size() > kRecentMax) rc.resize(kRecentMax);
        SavePicker();
    } else {
        g_pick.color = g_pick.prevColor;
        g_pick.at = g_pick.prevAt;
        g_pick.src = g_pick.prevSrc;
    }
    if (ov) DestroyWindow(ov);
    if (t.h) {
        RECT cr;
        GetClientRect(t.h, &cr);
        LayoutPicker(t, cr.right);
        t.w.SyncTooltips();
        InvalidateRect(t.h, nullptr, FALSE);
        SetForegroundWindow(t.h);
    }
}

void PickStart(ToolWnd& t) {
    if (g_pick.picking || !t.h) return;
    g_pick.prevColor = g_pick.color;
    g_pick.prevAt = g_pick.at;
    g_pick.prevSrc = g_pick.src;
    g_pick.picking = true;
    // Téměř neviditelné okno přes celou plochu zachytí klik kamkoli; obraz pod ním zůstává živý.
    RECT v = VirtualScreen();
    HWND ov = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_LAYERED, kOverlayClass, T(L"Kapátko: výběr barvy"), WS_POPUP,
                              v.left, v.top, v.right - v.left, v.bottom - v.top, nullptr, nullptr, g_inst, nullptr);
    if (!ov) {
        g_pick.picking = false;
        return;
    }
    g_pick.overlay = ov;
    SetLayeredWindowAttributes(ov, 0, 1, LWA_ALPHA);
    // Nesmí ovlivnit čtení barvy z obrazovky. Před Windows 10 2004 by se chovalo jako WDA_MONITOR (černé okno),
    // tam stačí, že BitBlt bez CAPTUREBLT vrstvené okno nečte.
    if (UiWinBuild() >= 19041) SetWindowDisplayAffinity(ov, WDA_EXCLUDEFROMCAPTURE);
    ShowWindow(ov, SW_SHOW);
    SetForegroundWindow(ov);
    SetFocus(ov);
    SetWindowPos(t.h, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);   // kapátko nad překryvem
    SetTimer(t.h, kTimerTrack, kTrackMs, nullptr);
    PickSample(t);
    SyncPickerBtns(t);
    InvalidateRect(t.h, nullptr, FALSE);
}

void MoveCursorBy(int dx, int dy) {
    POINT p;
    if (GetCursorPos(&p)) SetCursorPos(p.x + dx, p.y + dy);
}

LRESULT OverlayProcImpl(HWND h, UINT m, WPARAM wp, LPARAM lp);
LRESULT CALLBACK OverlayProc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
    try {
        return OverlayProcImpl(h, m, wp, lp);
    } catch (const std::bad_alloc&) {   // výjimka nesmí projít přes systémový kód
        ReportNoMemory(nullptr);
        return 0;
    }
}

LRESULT OverlayProcImpl(HWND h, UINT m, WPARAM wp, LPARAM lp) {
    switch (m) {
    case WM_SETCURSOR:
        SetCursor(LoadCursorW(nullptr, IDC_CROSS));
        return TRUE;
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        FillRect2(dc, ps.rcPaint, RGB(0, 0, 0));
        EndPaint(h, &ps);
        return 0;
    }
    case WM_MOUSEMOVE:
        if (g_pick.picking) PickSample(TW(Tool::Picker));
        return 0;
    case WM_LBUTTONDOWN:
        PickEnd(true);
        return 0;
    case WM_RBUTTONUP:
        PickEnd(false);
        return 0;
    case WM_KEYDOWN: {
        int step = (GetKeyState(VK_SHIFT) & 0x8000) ? 10 : 1;
        switch (wp) {
        case VK_ESCAPE: PickEnd(false); return 0;
        case VK_RETURN: case VK_SPACE: PickEnd(true); return 0;
        case VK_LEFT: MoveCursorBy(-step, 0); return 0;
        case VK_RIGHT: MoveCursorBy(step, 0); return 0;
        case VK_UP: MoveCursorBy(0, -step); return 0;
        case VK_DOWN: MoveCursorBy(0, step); return 0;
        }
        break;
    }
    case WM_ACTIVATE:
        // Jiná aplikace vzala popředí: výběr zrušit. Kliknutí do kapátka výběr dokončí v jeho okně.
        if (LOWORD(wp) == WA_INACTIVE && g_pick.picking && (HWND)lp != TW(Tool::Picker).h) PickEnd(false);
        return 0;
    }
    return DefWindowProcW(h, m, wp, lp);
}

// ============================================================================
// Informace o okně

constexpr int kInfoRows = 14;
const wchar_t* kInfoLabels[kInfoRows] = { L"Titulek", L"Třída", L"Handle", L"Rodič", L"Vlastník", L"Proces", L"Vlákno",
                                          L"Obdélník", L"Velikost", L"Klientská oblast", L"Styl", L"Rozšířený styl",
                                          L"ID prvku", L"DPI" };

struct InfoState {
    HWND target = nullptr;
    bool has = false;
    std::wstring shown[kInfoRows], full[kInfoRows];
    bool tracking = false, keyMode = false;
    HWND frame = nullptr;
} g_info;

std::wstring HwndText(HWND h) { return FormatW(L"0x%08llX", (unsigned long long)(UINT_PTR)h); }

std::wstring ClassOf(HWND h) {
    wchar_t buf[256]{};
    GetClassNameW(h, buf, _countof(buf));
    return buf;
}

std::wstring DecodeStyle(DWORD s, bool child) {
    std::wstring o;
    auto add = [&o](const wchar_t* n) {
        if (!o.empty()) o += L" | ";
        o += n;
    };
    if (!child && (s & WS_OVERLAPPEDWINDOW) == WS_OVERLAPPEDWINDOW) {
        add(L"WS_OVERLAPPEDWINDOW");
        s &= ~(DWORD)WS_OVERLAPPEDWINDOW;
    }
    if ((s & WS_CAPTION) == WS_CAPTION) {
        add(L"WS_CAPTION");
        s &= ~(DWORD)WS_CAPTION;
    }
    static const struct { DWORD v; const wchar_t* n; } f[] = {
        { WS_POPUP, L"WS_POPUP" }, { WS_CHILD, L"WS_CHILD" }, { WS_MINIMIZE, L"WS_MINIMIZE" }, { WS_VISIBLE, L"WS_VISIBLE" },
        { WS_DISABLED, L"WS_DISABLED" }, { WS_CLIPSIBLINGS, L"WS_CLIPSIBLINGS" }, { WS_CLIPCHILDREN, L"WS_CLIPCHILDREN" },
        { WS_MAXIMIZE, L"WS_MAXIMIZE" }, { WS_BORDER, L"WS_BORDER" }, { WS_DLGFRAME, L"WS_DLGFRAME" },
        { WS_VSCROLL, L"WS_VSCROLL" }, { WS_HSCROLL, L"WS_HSCROLL" }, { WS_SYSMENU, L"WS_SYSMENU" },
        { WS_THICKFRAME, L"WS_THICKFRAME" },
    };
    for (const auto& x : f)
        if (s & x.v) add(x.n);
    if (s & 0x00020000u) add(child ? L"WS_GROUP" : L"WS_MINIMIZEBOX");
    if (s & 0x00010000u) add(child ? L"WS_TABSTOP" : L"WS_MAXIMIZEBOX");
    if (s & 0xFFFFu) add(FormatW(T(L"styl třídy 0x%04X"), s & 0xFFFFu).c_str());
    return o.empty() ? L"WS_OVERLAPPED" : o;
}

std::wstring DecodeExStyle(DWORD s) {
    static const struct { DWORD v; const wchar_t* n; } f[] = {
        { WS_EX_DLGMODALFRAME, L"WS_EX_DLGMODALFRAME" }, { WS_EX_NOPARENTNOTIFY, L"WS_EX_NOPARENTNOTIFY" },
        { WS_EX_TOPMOST, L"WS_EX_TOPMOST" }, { WS_EX_ACCEPTFILES, L"WS_EX_ACCEPTFILES" },
        { WS_EX_TRANSPARENT, L"WS_EX_TRANSPARENT" }, { WS_EX_MDICHILD, L"WS_EX_MDICHILD" },
        { WS_EX_TOOLWINDOW, L"WS_EX_TOOLWINDOW" }, { WS_EX_WINDOWEDGE, L"WS_EX_WINDOWEDGE" },
        { WS_EX_CLIENTEDGE, L"WS_EX_CLIENTEDGE" }, { WS_EX_CONTEXTHELP, L"WS_EX_CONTEXTHELP" },
        { WS_EX_RIGHT, L"WS_EX_RIGHT" }, { WS_EX_RTLREADING, L"WS_EX_RTLREADING" },
        { WS_EX_LEFTSCROLLBAR, L"WS_EX_LEFTSCROLLBAR" }, { WS_EX_CONTROLPARENT, L"WS_EX_CONTROLPARENT" },
        { WS_EX_STATICEDGE, L"WS_EX_STATICEDGE" }, { WS_EX_APPWINDOW, L"WS_EX_APPWINDOW" },
        { WS_EX_LAYERED, L"WS_EX_LAYERED" }, { WS_EX_NOINHERITLAYOUT, L"WS_EX_NOINHERITLAYOUT" },
        { 0x00200000u, L"WS_EX_NOREDIRECTIONBITMAP" }, { WS_EX_LAYOUTRTL, L"WS_EX_LAYOUTRTL" },
        { WS_EX_COMPOSITED, L"WS_EX_COMPOSITED" }, { WS_EX_NOACTIVATE, L"WS_EX_NOACTIVATE" },
    };
    std::wstring o;
    for (const auto& x : f) {
        if (!(s & x.v)) continue;
        if (!o.empty()) o += L" | ";
        o += x.n;
    }
    return o.empty() ? T(L"žádný") : o;
}

struct MonEnum {
    HMONITOR target;
    int idx, found;
};

BOOL CALLBACK MonProc(HMONITOR m, HDC, LPRECT, LPARAM lp) {
    auto* e = reinterpret_cast<MonEnum*>(lp);
    ++e->idx;
    if (m == e->target) {
        e->found = e->idx;
        return FALSE;
    }
    return TRUE;
}

std::wstring Related(HWND h, const wchar_t* none) {
    if (!h) return none;
    if (h == GetDesktopWindow()) return HwndText(h) + T(L" (plocha)");
    return HwndText(h) + L" (" + ClassOf(h) + L")";
}

// Hodnoty se předávají hodnotou: dřív odkazy na dočasné řetězce v lambdě vedly v optimalizovaném
// buildu k poškození krátkých textů (titulek „Claude“, „žádný“ se vykreslily jako nesmyslné znaky).
static void InfoSet(int i, std::wstring shown, std::wstring full = std::wstring()) {
    g_info.full[i] = full.empty() ? shown : std::move(full);
    g_info.shown[i] = std::move(shown);
}

void FillInfo(HWND w) {
    InfoState& I = g_info;
    I.target = w;
    I.has = true;
    auto set = [](int i, std::wstring shown, std::wstring full) { InfoSet(i, std::move(shown), std::move(full)); };
    wchar_t buf[512]{};
    GetWindowTextW(w, buf, _countof(buf));
    std::wstring title = buf[0] ? std::wstring(buf) : std::wstring(T(L"(bez titulku)"));
    set(0, title, {});
    set(1, ClassOf(w), {});
    set(2, HwndText(w), {});
    set(3, Related(GetAncestor(w, GA_PARENT), T(L"žádný")), {});
    set(4, Related(GetWindow(w, GW_OWNER), T(L"žádný")), {});
    DWORD pid = 0;
    DWORD tid = GetWindowThreadProcessId(w, &pid);
    std::wstring exe, path;
    if (HANDLE p = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid)) {
        wchar_t pb[MAX_PATH * 2]{};
        DWORD n = _countof(pb);
        if (QueryFullProcessImageNameW(p, 0, pb, &n)) {
            path = pb;
            size_t k = path.find_last_of(L'\\');
            exe = k == std::wstring::npos ? path : path.substr(k + 1);
        }
        CloseHandle(p);
    }
    if (exe.empty()) set(5, FormatW(T(L"PID %lu (bez přístupu)"), pid), {});
    else set(5, FormatW(L"%s, PID %lu", exe.c_str(), pid), FormatW(L"%s, PID %lu", path.c_str(), pid));
    set(6, FormatW(L"TID %lu", tid), {});
    RECT r{}, c{};
    GetWindowRect(w, &r);
    GetClientRect(w, &c);
    set(7, FormatW(T(L"%ld, %ld až %ld, %ld"), r.left, r.top, r.right, r.bottom), {});
    set(8, FormatW(L"%ld × %ld px", r.right - r.left, r.bottom - r.top), {});
    set(9, FormatW(L"%ld × %ld px", c.right - c.left, c.bottom - c.top), {});
    DWORD st = (DWORD)GetWindowLongW(w, GWL_STYLE), ex = (DWORD)GetWindowLongW(w, GWL_EXSTYLE);
    bool child = (st & WS_CHILD) != 0;
    std::wstring sd = FormatW(L"0x%08lX (", st) + DecodeStyle(st, child) + L")";
    set(10, sd, {});
    set(11, FormatW(L"0x%08lX (", ex) + DecodeExStyle(ex) + L")", {});
    if (child) {
        int id = GetDlgCtrlID(w);
        set(12, FormatW(L"%d (0x%X)", id, (unsigned)id), {});
    } else {
        set(12, T(L"není (okno nejvyšší úrovně)"), {});
    }
    UINT dpi = GetDpiForWindow(w);
    MonEnum me{ MonitorFromWindow(w, MONITOR_DEFAULTTONEAREST), 0, 0 };
    EnumDisplayMonitors(nullptr, nullptr, MonProc, reinterpret_cast<LPARAM>(&me));
    const wchar_t* aw = L"";
    DPI_AWARENESS_CONTEXT ctx = GetWindowDpiAwarenessContext(w);
    if (AreDpiAwarenessContextsEqual(ctx, DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2)) aw = T(L"podle monitoru v2");
    else switch (GetAwarenessFromDpiAwarenessContext(ctx)) {
        case DPI_AWARENESS_UNAWARE: aw = T(L"nevnímá DPI"); break;
        case DPI_AWARENESS_SYSTEM_AWARE: aw = T(L"systémové DPI"); break;
        case DPI_AWARENESS_PER_MONITOR_AWARE: aw = T(L"podle monitoru"); break;
        default: aw = T(L"neznámé"); break;
        }
    set(13, FormatW(T(L"%u (%u %%), monitor %d, %s"), dpi, dpi * 100 / 96, me.found, aw), {});
}

std::wstring InfoAllText() {
    std::wstring s;
    for (int i = 0; i < kInfoRows; ++i) s += std::wstring(T(kInfoLabels[i])) + L": " + (g_info.has ? g_info.full[i] : L"–") + L"\r\n";
    return s;
}

LRESULT FrameProcImpl(HWND h, UINT m, WPARAM wp, LPARAM lp);
LRESULT CALLBACK FrameProc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
    try {
        return FrameProcImpl(h, m, wp, lp);
    } catch (const std::bad_alloc&) {   // výjimka nesmí projít přes systémový kód
        ReportNoMemory(nullptr);
        return 0;
    }
}

LRESULT FrameProcImpl(HWND h, UINT m, WPARAM wp, LPARAM lp) {
    switch (m) {
    case WM_NCHITTEST: return HTTRANSPARENT;
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        FillRect2(dc, ps.rcPaint, kSpyColor);
        EndPaint(h, &ps);
        return 0;
    }
    }
    return DefWindowProcW(h, m, wp, lp);
}

void HideFrame() {
    if (g_info.frame) ShowWindow(g_info.frame, SW_HIDE);
}

// Zvýraznění okna pod zaměřovačem: rámeček uvnitř jeho obdélníku, myš jím prochází.
void ShowFrame(HWND target) {
    RECT r{};
    if (GetAncestor(target, GA_ROOT) != target ||
        FAILED(DwmGetWindowAttribute(target, DWMWA_EXTENDED_FRAME_BOUNDS, &r, sizeof r)) || IsRectEmpty(&r))
        GetWindowRect(target, &r);
    if (IsRectEmpty(&r)) { HideFrame(); return; }
    if (!g_info.frame) {
        g_info.frame = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_LAYERED | WS_EX_TRANSPARENT,
                                       kFrameClass, L"", WS_POPUP, 0, 0, 0, 0, nullptr, nullptr, g_inst, nullptr);
        if (!g_info.frame) return;
        SetLayeredWindowAttributes(g_info.frame, 0, 255, LWA_ALPHA);
    }
    int w = r.right - r.left, hgt = r.bottom - r.top;
    int th = std::max(2, TW(Tool::WinInfo).S(3));
    HRGN outer = CreateRectRgn(0, 0, w, hgt);
    if (w > 2 * th && hgt > 2 * th) {
        HRGN inner = CreateRectRgn(th, th, w - th, hgt - th);
        CombineRgn(outer, outer, inner, RGN_DIFF);
        DeleteObject(inner);
    }
    SetWindowPos(g_info.frame, HWND_TOPMOST, r.left, r.top, w, hgt, SWP_NOACTIVATE | SWP_SHOWWINDOW);
    SetWindowRgn(g_info.frame, outer, TRUE);   // oblast od teď patří systému
    InvalidateRect(g_info.frame, nullptr, FALSE);
}

void ResizeTool(ToolWnd& t);

void InspectAt(ToolWnd& t, POINT pt) {
    HWND w = WindowFromPoint(pt);
    // Okno pod bodem včetně zakázaných podřízených prvků (WindowFromPoint je přeskakuje).
    for (int guard = 0; w && guard < 32; ++guard) {
        POINT cp = pt;
        ScreenToClient(w, &cp);
        HWND c = ChildWindowFromPointEx(w, cp, CWP_SKIPINVISIBLE | CWP_SKIPTRANSPARENT);
        if (!c || c == w) break;
        w = c;
    }
    if (!w || w == g_info.frame || w == g_info.target) return;
    FillInfo(w);
    ShowFrame(w);
    ResizeTool(t);   // výška podle zalomených hodnot
}

RECT InfoTargetRect(const ToolWnd& t) { return { t.S(14), t.S(50), t.S(58), t.S(94) }; }
int InfoRowsTop(const ToolWnd& t) { return t.S(104); }
int InfoWidth(const ToolWnd& t) { return t.S(440); }

// Výška řádku: dlouhé hodnoty (styl, titulek, třída) se zalomí, nic se neusekne.
int InfoRowH(const ToolWnd& t, HDC dc, int i, int cw) {
    std::wstring v = g_info.has ? g_info.shown[i] : L"–";
    RECT r{ 0, 0, cw - t.S(14) - t.S(132), 0 };
    HGDIOBJ o = SelectObject(dc, UiFont(12, FW_NORMAL, t.dpi, true));
    DrawTextW(dc, v.c_str(), (int)v.size(), &r, DT_CALCRECT | DT_WORDBREAK | DT_EDITCONTROL | DT_NOPREFIX);
    SelectObject(dc, o);
    return std::max(t.S(30), (int)r.bottom + t.S(14));
}

int InfoRowsHeight(const ToolWnd& t, int cw) {
    HDC dc = GetDC(nullptr);
    int sum = 0;
    for (int i = 0; i < kInfoRows; ++i) sum += InfoRowH(t, dc, i, cw);
    ReleaseDC(nullptr, dc);
    return sum;
}

void LayoutInfo(ToolWnd& t, int cw) {
    t.w.Clear();
    AddHeaderBtns(t, cw, { MkBtn(ID_CLOSE, Ico::Close, T(L"Zavřít informace o okně (Esc)"), {}),
                           MkBtn(ID_COPYALL, Ico::Copy, T(L"Kopírovat vše (Ctrl+C)"), {}) });
    Btn cap = MkBtn(ID_CAPWIN, nullptr, T(L"Zachytit nalezené okno do OKSnap"), {});
    cap.text = T(L"Zachytit toto okno");
    cap.textPx = 13;
    cap.disabled = !g_info.has || !g_captureWindow;
    HDC dc = GetDC(t.h);
    int bw = MeasureBtnWidth(dc, cap, t.dpi);
    ReleaseDC(t.h, dc);
    int by = InfoRowsTop(t) + InfoRowsHeight(t, cw) + t.S(12);
    cap.rc = { t.S(14), by, t.S(14) + bw, by + t.S(32) };
    t.w.Add(cap);
    SetCopied(t, t.copiedId);
}

void PaintInfo(ToolWnd& t, HDC dc, int cw, int chh) {
    const Palette& P = Pal();
    FillRect2(dc, RECT{ 0, 0, cw, chh }, P.surface);
    Btn* cp = t.w.Find(ID_COPYALL);
    PaintHeader(t, dc, cw, Ico::WinInfo, T(L"Informace o okně"), L"", (cp ? cp->rc.left : cw) - t.S(4));

    // Zaměřovač: při tažení je prázdný, ikona je „v ruce“ jako kurzor.
    RECT tg = InfoTargetRect(t);
    FillRound(dc, tg, (float)t.S(6), g_info.tracking ? P.sel : P.field);
    StrokeRound(dc, tg, (float)t.S(6), g_info.tracking ? P.accent : P.frame, 1.0f);
    if (!g_info.tracking) {
        int ip = t.S(24);
        DrawSvgIcon(dc, Ico::WinInfo, (tg.left + tg.right - ip) / 2, (tg.top + tg.bottom - ip) / 2, ip, P.text, 1.5f);
    }
    int tx = tg.right + t.S(12);
    DrawTextIn(dc, UiFont(12, FW_NORMAL, t.dpi), P.text,
               g_info.tracking ? T(L"Pusťte tlačítko nad hledaným oknem") : T(L"Přetáhněte zaměřovač na okno"),
               RECT{ tx, tg.top + t.S(4), cw - t.S(14), tg.top + t.S(22) }, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    DrawTextIn(dc, UiFont(12, FW_NORMAL, t.dpi), P.muted, T(L"nebo podržte Ctrl+Shift a ukazujte myší"),
               RECT{ tx, tg.top + t.S(22), cw - t.S(14), tg.top + t.S(40) }, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);

    int y = InfoRowsTop(t);
    COLORREF sl = SoftLine();
    FillRect2(dc, RECT{ 0, y, cw, y + 1 }, sl);
    HFONT fl = UiFont(12, FW_NORMAL, t.dpi), fv = UiFont(12, FW_NORMAL, t.dpi, true);
    for (int i = 0; i < kInfoRows; ++i) {
        int rh = InfoRowH(t, dc, i, cw);
        DrawTextIn(dc, fl, P.muted, T(kInfoLabels[i]), RECT{ t.S(14), y, t.S(128), y + t.S(30) }, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        DrawTextIn(dc, fv, P.text, g_info.has ? g_info.shown[i] : L"–", RECT{ t.S(132), y + t.S(7), cw - t.S(14), y + rh },
                   DT_LEFT | DT_TOP | DT_WORDBREAK | DT_EDITCONTROL);
        y += rh;
        FillRect2(dc, RECT{ 0, y - 1, cw, y }, sl);
    }
    Btn* cap = t.w.Find(ID_CAPWIN);
    if (cap) {
        cap->disabled = !g_info.has || !g_captureWindow;
        FillRound(dc, cap->rc, (float)t.S(6), P.field);   // stejné tlačítko jako Vybrat z obrazovky v kapátku
    }
    t.w.Paint(dc, t.dpi, RECT{ 0, 0, cw, chh });
    if (cap) StrokeRound(dc, cap->rc, (float)t.S(6), cap->disabled ? SoftLine() : P.frame, 1.0f);
}

void InfoEndTracking(ToolWnd& t) {
    if (!g_info.tracking) return;
    g_info.tracking = false;
    if (GetCapture() == t.h) ReleaseCapture();
    HideFrame();
    InvalidateRect(t.h, nullptr, FALSE);
}

void InfoTimer(ToolWnd& t) {
    bool keys = (GetAsyncKeyState(VK_CONTROL) & 0x8000) && (GetAsyncKeyState(VK_SHIFT) & 0x8000);
    if (keys && !g_info.tracking) {
        if (!g_info.keyMode) g_info.target = nullptr;   // znovu ukázat rámeček i nad stejným oknem
        POINT p;
        if (GetCursorPos(&p)) InspectAt(t, p);
        g_info.keyMode = true;
    } else if (!keys && g_info.keyMode) {
        g_info.keyMode = false;
        HideFrame();
    }
}

// ============================================================================
// Společné okno nástroje

SIZE ToolSize(ToolWnd& t) {
    switch (t.tool) {
    case Tool::Ruler: {
        g_ruler.length = std::clamp(g_ruler.length, RulerMin(t.dpi), kRulerMax);
        return g_ruler.vertical ? SIZE{ t.S(100), g_ruler.length } : SIZE{ g_ruler.length, t.S(96) };
    }
    case Tool::Loupe: return { t.S(330), t.S(40) + t.S(330) + t.S(40) + t.S(30) };
    case Tool::Picker: return { t.S(330), PickRecentTop(t) + t.S(70) };
    case Tool::WinInfo: return { InfoWidth(t), InfoRowsTop(t) + InfoRowsHeight(t, InfoWidth(t)) + t.S(12) + t.S(32) + t.S(14) };
    }
    return { t.S(300), t.S(200) };
}

void LayoutTool(ToolWnd& t) {
    if (!t.h) return;
    RECT cr;
    GetClientRect(t.h, &cr);
    switch (t.tool) {
    case Tool::Ruler: LayoutRuler(t, cr.right); break;
    case Tool::Loupe: LayoutLoupe(t, cr.right); break;
    case Tool::Picker: LayoutPicker(t, cr.right); break;
    case Tool::WinInfo: LayoutInfo(t, cr.right); break;
    }
    t.w.SyncTooltips();
}

void ResizeTool(ToolWnd& t) {
    SIZE s = ToolSize(t);
    SetWindowPos(t.h, nullptr, 0, 0, s.cx, s.cy, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    LayoutTool(t);
    InvalidateRect(t.h, nullptr, FALSE);
}

void FreeBuffer(ToolWnd& t) {
    if (t.mem) {
        SelectObject(t.mem, t.oldBmp);
        DeleteObject(t.bmp);
        DeleteDC(t.mem);
    }
    t.mem = nullptr;
    t.bmp = nullptr;
    t.bits = nullptr;
    t.bw = t.bh = 0;
}

bool EnsureBuffer(ToolWnd& t, int cw, int chh) {
    if (cw <= 0 || chh <= 0) return false;
    if (t.mem && t.bw == cw && t.bh == chh) return true;
    FreeBuffer(t);
    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = cw;
    bi.bmiHeader.biHeight = -chh;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    t.mem = CreateCompatibleDC(nullptr);
    void* b = nullptr;
    t.bmp = CreateDIBSection(t.mem, &bi, DIB_RGB_COLORS, &b, nullptr, 0);
    if (!t.bmp) {
        DeleteDC(t.mem);
        t.mem = nullptr;
        return false;
    }
    t.bits = static_cast<DWORD*>(b);
    t.oldBmp = SelectObject(t.mem, t.bmp);
    t.bw = cw;
    t.bh = chh;
    return true;
}

void PaintTool(ToolWnd& t, HDC dc, int cw, int chh) {
    switch (t.tool) {
    case Tool::Ruler: PaintRuler(t, dc, cw, chh); break;
    case Tool::Loupe: PaintLoupe(t, dc, cw, chh); break;
    case Tool::Picker: PaintPicker(t, dc, cw, chh); break;
    case Tool::WinInfo: PaintInfo(t, dc, cw, chh); break;
    }
}

void CloseTool(ToolWnd& t) {
    if (t.h) DestroyWindow(t.h);
}

void Command(ToolWnd& t, UINT id) {
    if (id == ID_CLOSE) { CloseTool(t); return; }
    switch (t.tool) {
    case Tool::Ruler:
        if (id == ID_ROTATE) {
            g_ruler.vertical = !g_ruler.vertical;
            g_ruler.pos = -1;
            ResizeTool(t);
        } else if (id == ID_COLOR) {
            RulerPickColor(t);
        }
        break;
    case Tool::Loupe:
        if (id == ID_ZOOMIN) LoupeZoom(t, 1);
        else if (id == ID_ZOOMOUT) LoupeZoom(t, -1);
        else if (id == ID_FOLLOW) { g_loupe.follow = !g_loupe.follow; SyncLoupeBtns(t); LoupeUpdate(t, true); }
        else if (id == ID_GRID) { g_loupe.grid = !g_loupe.grid; SyncLoupeBtns(t); LoupeUpdate(t, true); }
        break;
    case Tool::Picker:
        if (id == ID_PICK) {
            if (g_pick.picking) PickEnd(false);
            else PickStart(t);
        } else if (id >= ID_COPY_BASE && id < ID_COPY_BASE + kPickRows) {
            std::wstring v = PickValue((int)(id - ID_COPY_BASE));
            if (!v.empty() && CopyText(t.h, v)) SetCopied(t, id);
        } else if (id >= ID_RECENT_BASE && id < ID_RECENT_BASE + g_pick.recent.size()) {
            g_pick.color = g_pick.recent[id - ID_RECENT_BASE];
            g_pick.src = PickSrc::Recent;
            IniPut(L"Picker", L"Color", ColorHex(g_pick.color));
            SyncPickerBtns(t);
            InvalidateRect(t.h, nullptr, FALSE);
        }
        break;
    case Tool::WinInfo:
        if (id == ID_COPYALL && CopyText(t.h, InfoAllText())) SetCopied(t, id);
        if (id == ID_CAPWIN && g_info.has && g_captureWindow) {
            HWND target = g_info.target;
            if (!IsWindow(target)) {
                g_info.has = false;
                LayoutTool(t);
                InvalidateRect(t.h, nullptr, FALSE);
                MessageBeep(MB_ICONWARNING);
                break;
            }
            ShowWindow(t.h, SW_HIDE);   // aby nástroj nebyl na snímku
            g_captureWindow(target);
            if (IsWindow(t.h)) ShowWindow(t.h, SW_SHOWNOACTIVATE);
        }
        break;
    }
}

// Pravítko: je bod (klientské souřadnice) u konce pravítka, kde se tahem mění délka?
bool RulerAtEnd(const ToolWnd& t, POINT p) {
    if (t.tool != Tool::Ruler || !t.h) return false;
    RECT cr;
    GetClientRect(t.h, &cr);
    int grip = t.S(10);
    if (t.w.HitTest(p.x, p.y) >= 0) return false;
    return g_ruler.vertical ? p.y >= cr.bottom - grip : p.x >= cr.right - grip;
}

// Pravítko: je bod na stupnici (ne v hlavičce s tlačítky)?
bool RulerOnStrip(const ToolWnd& t, POINT p) {
    return g_ruler.vertical ? p.x < t.S(56) : p.y >= t.S(40);
}

void RulerMenu(ToolWnd& t, POINT screen) {
    HMENU m = CreatePopupMenu();
    AppendMenuW(m, MF_STRING, ID_ROTATE, g_ruler.vertical ? T(L"Otočit na vodorovné\tMezerník") : T(L"Otočit na svislé\tMezerník"));
    AppendMenuW(m, MF_STRING, ID_COLOR, T(L"Barva pravítka..."));
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING, ID_CLOSE, T(L"Zavřít\tEsc"));
    SetForegroundWindow(t.h);
    UINT id = (UINT)TrackPopupMenu(m, TPM_RETURNCMD | TPM_RIGHTBUTTON, screen.x, screen.y, 0, t.h, nullptr);
    DestroyMenu(m);
    if (id) Command(t, id);
}

bool OnKey(ToolWnd& t, WPARAM vk) {
    bool shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0, ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
    int step = shift ? 10 : 1;
    if (vk == VK_ESCAPE) {
        if (t.tool == Tool::Picker && g_pick.picking) PickEnd(false);
        else if (t.tool == Tool::WinInfo && g_info.tracking) InfoEndTracking(t);
        else CloseTool(t);
        return true;
    }
    switch (t.tool) {
    case Tool::Ruler: {
        if (vk == VK_SPACE) { Command(t, ID_ROTATE); return true; }
        int dx = vk == VK_LEFT ? -1 : (vk == VK_RIGHT ? 1 : 0), dy = vk == VK_UP ? -1 : (vk == VK_DOWN ? 1 : 0);
        if (!dx && !dy) return false;
        if (ctrl) {
            RECT wr;
            GetWindowRect(t.h, &wr);
            SetWindowPos(t.h, nullptr, wr.left + dx * step, wr.top + dy * step, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
        } else {
            g_ruler.length += (dx + dy) * step;
            ResizeTool(t);
        }
        RulerTrack(t);
        return true;
    }
    case Tool::Loupe: {
        if (vk == VK_ADD || vk == VK_OEM_PLUS) { LoupeZoom(t, 1); return true; }
        if (vk == VK_SUBTRACT || vk == VK_OEM_MINUS) { LoupeZoom(t, -1); return true; }
        if (vk == 'G') { Command(t, ID_GRID); return true; }
        if (vk == VK_SPACE) { Command(t, ID_FOLLOW); return true; }
        if (vk == 'C' && ctrl) {
            CopyText(t.h, L"#" + ColorHex(FromPx(g_loupe.grab.Center())));
            return true;
        }
        int dx = vk == VK_LEFT ? -1 : (vk == VK_RIGHT ? 1 : 0), dy = vk == VK_UP ? -1 : (vk == VK_DOWN ? 1 : 0);
        if (!dx && !dy) return false;
        if (g_loupe.follow) {
            MoveCursorBy(dx * step, dy * step);
        } else {
            g_loupe.pt.x += dx * step;
            g_loupe.pt.y += dy * step;
        }
        LoupeUpdate(t, true);
        return true;
    }
    case Tool::Picker:
        if (vk == 'C' && ctrl) { Command(t, ID_COPY_BASE + 2); return true; }
        if (vk == VK_RETURN) {
            if (g_pick.picking) PickEnd(true);
            else PickStart(t);
            return true;
        }
        return false;
    case Tool::WinInfo:
        if (vk == 'C' && ctrl) { Command(t, ID_COPYALL); return true; }
        return false;
    }
    return false;
}

void SavePos(ToolWnd& t) {
    RECT wr;
    if (!GetWindowRect(t.h, &wr)) return;
    const wchar_t* sec = kSection[(int)t.tool];
    IniPutInt(sec, L"X", wr.left);
    IniPutInt(sec, L"Y", wr.top);
}

void OnDestroy(ToolWnd& t) {
    KillTimer(t.h, kTimerTrack);
    KillTimer(t.h, kTimerCopied);
    SavePos(t);
    switch (t.tool) {
    case Tool::Ruler:
        IniPutInt(L"Ruler", L"Length", g_ruler.length);
        IniPutInt(L"Ruler", L"Vertical", g_ruler.vertical);
        IniPut(L"Ruler", L"Color", ColorHex(g_ruler.color));
        g_ruler.pos = -1;
        break;
    case Tool::Loupe:
        IniPutInt(L"Loupe", L"Zoom", kZooms[g_loupe.zoomIdx]);
        IniPutInt(L"Loupe", L"Grid", g_loupe.grid);
        IniPutInt(L"Loupe", L"Follow", g_loupe.follow);
        g_loupe.grab.Free();
        g_loupe.prev.clear();
        g_loupe.prevPt = { -99999, -99999 };
        break;
    case Tool::Picker:
        if (g_pick.picking) {
            g_pick.picking = false;
            if (g_pick.overlay) DestroyWindow(g_pick.overlay);
            g_pick.overlay = nullptr;
            g_pick.color = g_pick.prevColor;
            g_pick.at = g_pick.prevAt;
            g_pick.src = g_pick.prevSrc;
        }
        SavePicker();
        g_pick.grab.Free();
        break;
    case Tool::WinInfo:
        g_info.tracking = g_info.keyMode = false;
        if (g_info.frame) DestroyWindow(g_info.frame);
        g_info.frame = nullptr;
        g_info.target = nullptr;
        break;
    }
    t.copiedId = 0;
    t.dragging = false;
}

LRESULT ToolProcImpl(HWND h, UINT m, WPARAM wp, LPARAM lp);
LRESULT CALLBACK ToolProc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
    try {
        return ToolProcImpl(h, m, wp, lp);
    } catch (const std::bad_alloc&) {   // výjimka nesmí projít přes systémový kód
        ReportNoMemory(nullptr);
        return 0;
    }
}

LRESULT ToolProcImpl(HWND h, UINT m, WPARAM wp, LPARAM lp) {
    auto* t = reinterpret_cast<ToolWnd*>(GetWindowLongPtrW(h, GWLP_USERDATA));
    if (m == WM_NCCREATE) {
        t = static_cast<ToolWnd*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
        t->h = h;
        SetWindowLongPtrW(h, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(t));
    }
    if (!t) return DefWindowProcW(h, m, wp, lp);
    switch (m) {
    case WM_CREATE: {
        t->dpi = (int)GetDpiForWindow(h);
        t->w = Widgets{};
        t->w.Attach(h);
        UiApplyWindowTheme(h);
        DWORD corner = 2;   // DWMWA_WINDOW_CORNER_PREFERENCE = DWMWCP_ROUND
        DwmSetWindowAttribute(h, 33, &corner, sizeof corner);
        MARGINS mg{ 0, 0, 0, 1 };   // stín DWM i bez systémového rámečku
        DwmExtendFrameIntoClientArea(h, &mg);
        return 0;
    }
    case WM_NCCALCSIZE:
        if (wp) return 0;   // celé okno je klientská oblast
        break;
    case WM_NCHITTEST:
        return HTCLIENT;    // bez změny velikosti tažením okraje
    case WM_NCACTIVATE:
        return DefWindowProcW(h, m, wp, -1);
    case WM_GETMINMAXINFO:
        reinterpret_cast<MINMAXINFO*>(lp)->ptMinTrackSize = { 1, 1 };
        return 0;
    case WM_SYSCOMMAND: {
        UINT sc = (UINT)(wp & 0xFFF0);
        if (sc == SC_MAXIMIZE || sc == SC_MINIMIZE || sc == SC_SIZE || sc == SC_RESTORE) return 0;
        break;
    }
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        RECT cr;
        GetClientRect(h, &cr);
        if (EnsureBuffer(*t, cr.right, cr.bottom)) {
            PaintTool(*t, t->mem, cr.right, cr.bottom);
            BitBlt(dc, ps.rcPaint.left, ps.rcPaint.top, ps.rcPaint.right - ps.rcPaint.left, ps.rcPaint.bottom - ps.rcPaint.top,
                   t->mem, ps.rcPaint.left, ps.rcPaint.top, SRCCOPY);
        }
        EndPaint(h, &ps);
        return 0;
    }
    case WM_SIZE:
        LayoutTool(*t);
        InvalidateRect(h, nullptr, FALSE);
        return 0;
    case WM_DPICHANGED: {
        t->dpi = HIWORD(wp);
        const RECT* r = reinterpret_cast<const RECT*>(lp);
        SIZE s = ToolSize(*t);
        SetWindowPos(h, nullptr, r->left, r->top, s.cx, s.cy, SWP_NOZORDER | SWP_NOACTIVATE);
        LayoutTool(*t);
        InvalidateRect(h, nullptr, FALSE);
        return 0;
    }
    case WM_SETCURSOR:
        if (t->tool == Tool::Ruler && LOWORD(lp) == HTCLIENT) {
            POINT p;
            GetCursorPos(&p);
            ScreenToClient(h, &p);
            if (t->resizing || RulerAtEnd(*t, p)) {
                SetCursor(LoadCursorW(nullptr, g_ruler.vertical ? IDC_SIZENS : IDC_SIZEWE));
                return TRUE;
            }
        }
        if (t->tool == Tool::WinInfo && LOWORD(lp) == HTCLIENT) {
            POINT p;
            GetCursorPos(&p);
            ScreenToClient(h, &p);
            RECT tg = InfoTargetRect(*t);
            if (PtInRect(&tg, p)) {
                SetCursor(LoadCursorW(nullptr, IDC_CROSS));
                return TRUE;
            }
        }
        break;
    case WM_MOUSEMOVE: {
        if (t->resizing) {   // klientské souřadnice = od začátku pravítka (okno nemá rámeček)
            g_ruler.length = (g_ruler.vertical ? GET_Y_LPARAM(lp) : GET_X_LPARAM(lp)) + t->dragOff.x;
            ResizeTool(*t);
            RulerTrack(*t);
            return 0;
        }
        if (t->dragging) {
            POINT sp;
            GetCursorPos(&sp);
            SetWindowPos(h, nullptr, sp.x - t->dragOff.x, sp.y - t->dragOff.y, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
            return 0;
        }
        if (t->tool == Tool::WinInfo && g_info.tracking) {
            POINT sp{ GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
            ClientToScreen(h, &sp);
            InspectAt(*t, sp);
            return 0;
        }
        t->w.OnMouseMove(GET_X_LPARAM(lp), GET_Y_LPARAM(lp));
        return 0;
    }
    case WM_MOUSELEAVE:
        t->w.OnMouseLeave();
        return 0;
    case WM_LBUTTONDOWN: {
        int x = GET_X_LPARAM(lp), y = GET_Y_LPARAM(lp);
        SetFocus(h);
        if (t->w.HitTest(x, y) >= 0) {
            t->w.OnLButtonDown(x, y);
            SetCapture(h);
            return 0;
        }
        if (t->tool == Tool::Picker && g_pick.picking) {
            PickEnd(true);   // klik do kapátka během výběru vezme barvu pod kurzorem
            return 0;
        }
        POINT pt{ x, y };
        if (RulerAtEnd(*t, pt)) {
            RECT cr;
            GetClientRect(h, &cr);
            t->dragOff.x = g_ruler.vertical ? cr.bottom - y : cr.right - x;   // odstup kurzoru od konce
            t->resizing = true;
            SetCapture(h);
            return 0;
        }
        RECT tg = InfoTargetRect(*t);
        if (t->tool == Tool::WinInfo && PtInRect(&tg, pt)) {
            g_info.tracking = true;
            g_info.target = nullptr;
            SetCapture(h);
            SetCursor(LoadCursorW(nullptr, IDC_CROSS));
            InvalidateRect(h, nullptr, FALSE);
            return 0;
        }
        POINT sp;
        RECT wr;
        GetCursorPos(&sp);
        GetWindowRect(h, &wr);
        t->dragOff = { sp.x - wr.left, sp.y - wr.top };
        t->dragging = true;
        SetCapture(h);
        return 0;
    }
    case WM_LBUTTONUP: {
        if (t->dragging || t->resizing) {
            t->dragging = t->resizing = false;
            ReleaseCapture();
            return 0;
        }
        if (t->tool == Tool::WinInfo && g_info.tracking) {
            InfoEndTracking(*t);
            return 0;
        }
        UINT id = t->w.OnLButtonUp(GET_X_LPARAM(lp), GET_Y_LPARAM(lp));
        if (GetCapture() == h) ReleaseCapture();
        if (id) Command(*t, id);   // může okno zavřít
        return 0;
    }
    case WM_LBUTTONDBLCLK: {
        POINT pt{ GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
        if (t->tool == Tool::Ruler && t->w.HitTest(pt.x, pt.y) < 0 && RulerOnStrip(*t, pt) && !RulerAtEnd(*t, pt)) {
            Command(*t, ID_ROTATE);   // dvojklik na stupnici otočí
            return 0;
        }
        return SendMessageW(h, WM_LBUTTONDOWN, wp, lp);
    }
    case WM_CONTEXTMENU:
        if (t->tool == Tool::Ruler) {
            POINT sp{ GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
            if (sp.x == -1 && sp.y == -1) {   // z klávesnice: u levého horního rohu
                RECT wr;
                GetWindowRect(h, &wr);
                sp = { wr.left + t->S(20), wr.top + t->S(20) };
            }
            RulerMenu(*t, sp);
            return 0;
        }
        break;
    case WM_CAPTURECHANGED:
        t->dragging = t->resizing = false;
        if (t->tool == Tool::WinInfo && g_info.tracking && (HWND)lp != h) {
            g_info.tracking = false;
            HideFrame();
            InvalidateRect(h, nullptr, FALSE);
        }
        return 0;
    case WM_MOUSEWHEEL: {
        int d = GET_WHEEL_DELTA_WPARAM(wp) > 0 ? 1 : -1;
        if (t->tool == Tool::Loupe) {
            LoupeZoom(*t, d);
        } else if (t->tool == Tool::Ruler) {
            g_ruler.length += d * ((GET_KEYSTATE_WPARAM(wp) & MK_CONTROL) ? 1 : 10);
            ResizeTool(*t);
            RulerTrack(*t);
        }
        return 0;
    }
    case WM_KEYDOWN:
        if (OnKey(*t, wp)) return 0;
        break;
    case WM_TIMER:
        if (wp == kTimerCopied) {
            KillTimer(h, kTimerCopied);
            SetCopied(*t, 0);
        } else if (wp == kTimerTrack) {
            switch (t->tool) {
            case Tool::Ruler: RulerTrack(*t); break;
            case Tool::Loupe: LoupeUpdate(*t, false); break;
            case Tool::Picker: if (g_pick.picking) PickSample(*t); break;
            case Tool::WinInfo: InfoTimer(*t); break;
            }
        }
        return 0;
    case WM_CLOSE:
        DestroyWindow(h);
        return 0;
    case WM_DESTROY:
        OnDestroy(*t);
        return 0;
    case WM_NCDESTROY:
        FreeBuffer(*t);
        t->h = nullptr;
        SetWindowLongPtrW(h, GWLP_USERDATA, 0);
        break;
    }
    return DefWindowProcW(h, m, wp, lp);
}

void LoadStates() {
    g_ruler.length = IniInt(L"Ruler", L"Length", 600);
    g_ruler.vertical = IniInt(L"Ruler", L"Vertical", 0) != 0;
    g_ruler.color = IniColor(L"Ruler", L"Color", RGB(0xFF, 0xFB, 0xEA));
    int z = IniInt(L"Loupe", L"Zoom", 800), best = 0;
    for (int i = 0; i < kZoomCount; ++i)
        if (std::abs(kZooms[i] - z) < std::abs(kZooms[best] - z)) best = i;
    g_loupe.zoomIdx = best;
    g_loupe.grid = IniInt(L"Loupe", L"Grid", 1) != 0;
    g_loupe.follow = IniInt(L"Loupe", L"Follow", 1) != 0;
    COLORREF c = 0;
    if (ParseHex(IniStr(L"Picker", L"Color"), c)) {
        g_pick.color = c;
        g_pick.src = PickSrc::Recent;
    }
    g_pick.recent.clear();
    std::wstring rs = IniStr(L"Picker", L"Recent");
    size_t p = 0;
    while (p < rs.size() && (int)g_pick.recent.size() < kRecentMax) {
        size_t e = rs.find(L',', p);
        if (e == std::wstring::npos) e = rs.size();
        if (ParseHex(rs.substr(p, e - p), c)) g_pick.recent.push_back(c);
        p = e + 1;
    }
}

POINT DefaultPos(Tool tool, SIZE s) {
    POINT cur;
    GetCursorPos(&cur);
    MONITORINFO mi{ sizeof mi };
    GetMonitorInfoW(MonitorFromPoint(cur, MONITOR_DEFAULTTONEAREST), &mi);
    const RECT& wa = mi.rcWork;
    int off = Sx(24, DpiAtPoint(cur)) * (int)tool;
    return { (wa.left + wa.right - s.cx) / 2 + off, (wa.top + wa.bottom - s.cy) / 2 + off };
}

void OpenTool(Tool tool) {
    ToolWnd& t = TW(tool);
    t.tool = tool;
    const wchar_t* sec = kSection[(int)tool];
    HWND fg = GetForegroundWindow();   // pro Informace o okně: okno, ze kterého uživatel přišel
    int ix = 0, iy = 0;
    bool have = IniIntOpt(sec, L"X", ix) && IniIntOpt(sec, L"Y", iy);
    POINT pos{ ix, iy };
    POINT probe = pos;
    if (!have) GetCursorPos(&probe);
    t.dpi = DpiAtPoint(probe);
    SIZE s = ToolSize(t);
    RECT r{ pos.x, pos.y, pos.x + s.cx, pos.y + s.cy };
    if (!have || !MonitorFromRect(&r, MONITOR_DEFAULTTONULL)) {
        pos = DefaultPos(tool, s);
    }
    HWND h = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW, kToolClass, T(kTitle[(int)tool]),
                             WS_POPUP | WS_THICKFRAME | WS_CAPTION | WS_SYSMENU, pos.x, pos.y, s.cx, s.cy,
                             nullptr, nullptr, g_inst, &t);
    if (!h) return;
    // Bez toho Windows nechá systémový titulek (druhý křížek) a ten ubere výšku obsahu.
    SetWindowPos(h, nullptr, 0, 0, 0, 0, SWP_FRAMECHANGED | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
    SIZE s2 = ToolSize(t);   // DPI okna se mohlo lišit od odhadu
    if (s2.cx != s.cx || s2.cy != s.cy) ResizeTool(t);
    switch (tool) {
    case Tool::Ruler:
        SetTimer(h, kTimerTrack, kTrackMs, nullptr);
        break;
    case Tool::Loupe:
        GetCursorPos(&g_loupe.pt);
        SetTimer(h, kTimerTrack, kTrackMs, nullptr);
        LoupeUpdate(t, true);
        break;
    case Tool::Picker:
        break;
    case Tool::WinInfo: {
        g_info.has = false;
        DWORD pid = 0;
        if (fg) GetWindowThreadProcessId(fg, &pid);
        if (fg && pid != GetCurrentProcessId()) {
            FillInfo(fg);
            ResizeTool(t);
        }
        SetTimer(h, kTimerTrack, kSpyMs, nullptr);
        break;
    }
    }
    ShowWindow(h, SW_SHOW);
    SetForegroundWindow(h);
    if (tool == Tool::Picker) PickStart(t);   // nově otevřené kapátko rovnou vybírá
}

}  // namespace

bool AppCopyText(HWND owner, const std::wstring& s) { return CopyText(owner, s); }

void ToolsSetCaptureWindow(void (*fn)(HWND)) { g_captureWindow = fn; }

void ToolsInit(HINSTANCE inst) {
    g_inst = inst;
    WNDCLASSEXW wc{ sizeof wc };
    wc.style = CS_DBLCLKS;
    wc.lpfnWndProc = ToolProc;
    wc.hInstance = inst;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hIcon = LoadIconW(inst, MAKEINTRESOURCEW(1));
    wc.lpszClassName = kToolClass;
    RegisterClassExW(&wc);

    WNDCLASSEXW oc{ sizeof oc };
    oc.lpfnWndProc = OverlayProc;
    oc.hInstance = inst;
    oc.hCursor = LoadCursorW(nullptr, IDC_CROSS);
    oc.lpszClassName = kOverlayClass;
    RegisterClassExW(&oc);

    WNDCLASSEXW fc{ sizeof fc };
    fc.lpfnWndProc = FrameProc;
    fc.hInstance = inst;
    fc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    fc.lpszClassName = kFrameClass;
    RegisterClassExW(&fc);

    LoadStates();
}

void ToolShow(Tool t) {
    int i = (int)t;
    if (i < 0 || i >= kToolCount) return;
    ToolWnd& tw = g_tw[i];
    if (tw.h) {
        ShowWindow(tw.h, SW_SHOW);
        SetWindowPos(tw.h, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE);
        SetForegroundWindow(tw.h);
        return;
    }
    OpenTool(t);
}

void ToolsThemeChanged() {
    for (auto& t : g_tw) {
        if (!t.h) continue;
        UiApplyWindowTheme(t.h);
        t.w.SyncTooltips();
        InvalidateRect(t.h, nullptr, FALSE);
    }
}

void ToolsCloseAll() {
    for (auto& t : g_tw)
        if (t.h) DestroyWindow(t.h);
}
