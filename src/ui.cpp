#include "ui.h"
#include <objidl.h>
#include <commctrl.h>
#include <uxtheme.h>
#include <dwmapi.h>
#include <cmath>
#include <map>
#include <set>
#include <tuple>
namespace Gdiplus { using std::min; using std::max; }
#pragma warning(push)
#pragma warning(disable : 4458)   // hlavičky GDI+ ze SDK
#include <gdiplus.h>
#pragma warning(pop)

namespace {
ULONG_PTR g_gdipToken = 0;
int g_themeMode = 0;
bool g_dark = false;

const Palette kLight{
    RGB(0xF3, 0xF3, 0xF3), RGB(0xFF, 0xFF, 0xFF), RGB(0xE9, 0xE9, 0xE9), RGB(0x1A, 0x1A, 0x1A), RGB(0x5C, 0x5C, 0x5C),
    RGB(0xA0, 0xA0, 0xA0), RGB(0xE0, 0xE0, 0xE0), RGB(0xCF, 0xCF, 0xCF), RGB(0x00, 0x5F, 0xB8), RGB(0xFF, 0xFF, 0xFF),
    RGB(0x00, 0x5F, 0xB8), RGB(0xFF, 0xFF, 0xFF), RGB(0xE0, 0xE0, 0xE0), RGB(0x8A, 0x8A, 0x8A), RGB(0xE1, 0xEA, 0xF4),
    RGB(0xE2, 0xE2, 0xE2), RGB(0xD6, 0xD6, 0xD6), RGB(0x9D, 0x5D, 0x00) };
const Palette kDark{
    RGB(0x20, 0x20, 0x20), RGB(0x2B, 0x2B, 0x2B), RGB(0x19, 0x19, 0x19), RGB(0xFF, 0xFF, 0xFF), RGB(0xC5, 0xC5, 0xC5),
    RGB(0x78, 0x78, 0x78), RGB(0x3A, 0x3A, 0x3A), RGB(0x40, 0x40, 0x40), RGB(0x60, 0xCD, 0xFF), RGB(0x00, 0x25, 0x3A),
    RGB(0x60, 0xCD, 0xFF), RGB(0x2D, 0x2D, 0x2D), RGB(0x3F, 0x3F, 0x3F), RGB(0x9A, 0x9A, 0x9A), RGB(0x2F, 0x3A, 0x42),
    RGB(0x33, 0x33, 0x33), RGB(0x3D, 0x3D, 0x3D), RGB(0xFF, 0xB4, 0x54) };

bool SystemDark() {
    DWORD v = 1, sz = sizeof v;
    RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                 L"AppsUseLightTheme", RRF_RT_REG_DWORD, nullptr, &v, &sz);
    return v == 0;
}

// Nezdokumentované, ale ve Windows 10 1903+ stabilní: tmavé kontextové nabídky aplikace.
using FnSetPreferredAppMode = int(WINAPI*)(int);
using FnFlushMenuThemes = void(WINAPI*)();
void ApplyAppMode() {
    if (UiWinBuild() < 18362) return;   // před 1903 mají ordinály jinou funkci nebo podpis
    HMODULE ux = GetModuleHandleW(L"uxtheme.dll");
    if (!ux) ux = LoadLibraryExW(L"uxtheme.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!ux) return;
    auto setMode = reinterpret_cast<FnSetPreferredAppMode>(GetProcAddress(ux, MAKEINTRESOURCEA(135)));
    auto flush = reinterpret_cast<FnFlushMenuThemes>(GetProcAddress(ux, MAKEINTRESOURCEA(136)));
    if (setMode) setMode(g_dark ? 2 : 3);   // ForceDark / ForceLight
    if (flush) flush();
}

Gdiplus::Color GC(COLORREF c, BYTE a = 255) { return Gdiplus::Color(a, GetRValue(c), GetGValue(c), GetBValue(c)); }

// --- SVG path -> GraphicsPath ---
struct PathBuilder {
    Gdiplus::GraphicsPath& gp;
    float cx = 0, cy = 0, sx = 0, sy = 0;
    bool open = false;
    void Move(float x, float y) { gp.StartFigure(); cx = sx = x; cy = sy = y; open = true; }
    void Line(float x, float y) { gp.AddLine(cx, cy, x, y); cx = x; cy = y; }
    void Cubic(float x1, float y1, float x2, float y2, float x, float y) {
        gp.AddBezier(cx, cy, x1, y1, x2, y2, x, y); cx = x; cy = y;
    }
    void Close() { gp.CloseFigure(); cx = sx; cy = sy; }
    // SVG eliptický oblouk (implementační poznámky SVG 1.1, F.6.5) převedený na Bézierovy křivky.
    void Arc(float rx, float ry, float rotDeg, bool large, bool sweep, float x, float y) {
        if (rx == 0 || ry == 0) { Line(x, y); return; }
        const double PI = 3.14159265358979323846;
        double phi = rotDeg * PI / 180, cphi = cos(phi), sphi = sin(phi);
        double dx = (cx - x) / 2.0, dy = (cy - y) / 2.0;
        double x1p = cphi * dx + sphi * dy, y1p = -sphi * dx + cphi * dy;
        double arx = fabs(rx), ary = fabs(ry);
        double lam = (x1p * x1p) / (arx * arx) + (y1p * y1p) / (ary * ary);
        if (lam > 1) { arx *= sqrt(lam); ary *= sqrt(lam); }
        double num = arx * arx * ary * ary - arx * arx * y1p * y1p - ary * ary * x1p * x1p;
        double den = arx * arx * y1p * y1p + ary * ary * x1p * x1p;
        double co = den == 0 ? 0 : sqrt(std::max(0.0, num / den));
        if (large == sweep) co = -co;
        double cxp = co * arx * y1p / ary, cyp = -co * ary * x1p / arx;
        double ccx = cphi * cxp - sphi * cyp + (cx + x) / 2.0, ccy = sphi * cxp + cphi * cyp + (cy + y) / 2.0;
        auto ang = [](double ux, double uy, double vx, double vy) {
            double a = atan2(ux * vy - uy * vx, ux * vx + uy * vy);
            return a;
        };
        double t1 = ang(1, 0, (x1p - cxp) / arx, (y1p - cyp) / ary);
        double dt = ang((x1p - cxp) / arx, (y1p - cyp) / ary, (-x1p - cxp) / arx, (-y1p - cyp) / ary);
        if (!sweep && dt > 0) dt -= 2 * PI;
        if (sweep && dt < 0) dt += 2 * PI;
        int segs = (int)ceil(fabs(dt) / (PI / 2));
        double step = dt / segs;
        double k = 4.0 / 3.0 * tan(step / 4);
        for (int i = 0; i < segs; ++i) {
            double a1 = t1 + i * step, a2 = a1 + step;
            double c1x = cos(a1) - k * sin(a1), c1y = sin(a1) + k * cos(a1);
            double c2x = cos(a2) + k * sin(a2), c2y = sin(a2) - k * cos(a2);
            auto mapx = [&](double ux, double uy) { return (float)(cphi * arx * ux - sphi * ary * uy + ccx); };
            auto mapy = [&](double ux, double uy) { return (float)(sphi * arx * ux + cphi * ary * uy + ccy); };
            float ex = i == segs - 1 ? x : mapx(cos(a2), sin(a2));
            float ey = i == segs - 1 ? y : mapy(cos(a2), sin(a2));
            Cubic(mapx(c1x, c1y), mapy(c1x, c1y), mapx(c2x, c2y), mapy(c2x, c2y), ex, ey);
        }
    }
};

struct Lexer {
    const wchar_t* p;
    void Skip() { while (*p == L' ' || *p == L',' || *p == L'\t') ++p; }
    bool AtNumber() {
        Skip();
        return (*p >= L'0' && *p <= L'9') || *p == L'-' || *p == L'.' || *p == L'+';
    }
    float Num() {
        Skip();
        // Jen [-+]číslice[.číslice] (ikony nemají exponent); bez wcstod, který táhne velký kód CRT.
        bool neg = false;
        if (*p == L'-' || *p == L'+') neg = *p++ == L'-';
        double v = 0, scale = 1;
        while (*p >= L'0' && *p <= L'9') v = v * 10 + (*p++ - L'0');
        if (*p == L'.') {
            ++p;
            while (*p >= L'0' && *p <= L'9') { v = v * 10 + (*p++ - L'0'); scale *= 10; }
        }
        v /= scale;
        return (float)(neg ? -v : v);
    }
    bool Flag() {
        Skip();
        bool v = *p == L'1';
        if (*p == L'0' || *p == L'1') ++p;
        return v;
    }
};

void ParsePath(const wchar_t* d, const wchar_t* end, Gdiplus::GraphicsPath& gp) {
    PathBuilder b{ gp };
    std::wstring s(d, end);
    Lexer lx{ s.c_str() };
    wchar_t cmd = 0;
    while (true) {
        lx.Skip();
        if (!*lx.p) break;
        if (!lx.AtNumber()) cmd = *lx.p++;
        bool rel = iswlower(cmd) != 0;
        float ox = rel ? b.cx : 0, oy = rel ? b.cy : 0;
        switch (towupper(cmd)) {
        case L'M': {
            float x = lx.Num() + ox, y = lx.Num() + oy;
            b.Move(x, y);
            cmd = rel ? L'l' : L'L';   // další dvojice jsou čáry
            break;
        }
        case L'L': { float x = lx.Num() + ox, y = lx.Num() + oy; b.Line(x, y); break; }
        case L'H': { float x = lx.Num() + ox; b.Line(x, b.cy); break; }
        case L'V': { float y = lx.Num() + oy; b.Line(b.cx, y); break; }
        case L'C': {
            float x1 = lx.Num() + ox, y1 = lx.Num() + oy, x2 = lx.Num() + ox, y2 = lx.Num() + oy, x = lx.Num() + ox, y = lx.Num() + oy;
            b.Cubic(x1, y1, x2, y2, x, y);
            break;
        }
        case L'A': {
            float rx = lx.Num(), ry = lx.Num(), rot = lx.Num();
            bool large = lx.Flag(), sweep = lx.Flag();
            float x = lx.Num() + ox, y = lx.Num() + oy;
            b.Arc(rx, ry, rot, large, sweep, x, y);
            break;
        }
        case L'Z': b.Close(); break;
        default: return;   // nepodporovaný příkaz: konec
        }
    }
}

void AddRoundRect(Gdiplus::GraphicsPath& gp, float x, float y, float w, float h, float r) {
    r = std::min({ r, w / 2, h / 2 });
    if (r <= 0.01f) { gp.AddRectangle(Gdiplus::RectF(x, y, w, h)); return; }
    float d = r * 2;
    gp.StartFigure();
    gp.AddArc(x, y, d, d, 180, 90);
    gp.AddArc(x + w - d, y, d, d, 270, 90);
    gp.AddArc(x + w - d, y + h - d, d, d, 0, 90);
    gp.AddArc(x, y + h - d, d, d, 90, 90);
    gp.CloseFigure();
}

struct FontKey { int px, w, dpi; bool mono; bool operator<(const FontKey& o) const { return std::tie(px, w, dpi, mono) < std::tie(o.px, o.w, o.dpi, o.mono); } };
std::map<FontKey, HFONT> g_fonts;
}  // namespace

namespace Ico {
const wchar_t* App = L"p:M3 7V3h4M13 3h4v4M17 13v4h-4M7 17H3v-4|c:10 10 2.5";
const wchar_t* Open = L"p:M2.5 6v9a1 1 0 0 0 1 1h13a1 1 0 0 0 1-1V8a1 1 0 0 0-1-1H10L8 5H3.5a1 1 0 0 0-1 1z";
const wchar_t* Save = L"p:M4 3h9l3 3v10a1 1 0 0 1-1 1H4a1 1 0 0 1-1-1V4a1 1 0 0 1 1-1z|p:M6.5 3v3.5h6V3M6.5 17v-5h7v5";
const wchar_t* Copy = L"r:7 7 10 10 1.5|p:M13 7V4.5A1.5 1.5 0 0 0 11.5 3h-7A1.5 1.5 0 0 0 3 4.5v7A1.5 1.5 0 0 0 4.5 13H7";
const wchar_t* Paste = L"r:4 4 12 13.5 1.5|p:M7.5 4V2.5h5V4";
const wchar_t* Print = L"p:M6 7V3h8v4|r:3 7 14 7 1.5|p:M6 11.5h8V17H6z";
const wchar_t* Undo = L"p:M7 5L3.5 8.5 7 12M4 8.5h8a4 4 0 0 1 0 8H9";
const wchar_t* Redo = L"p:M13 5l3.5 3.5L13 12M16 8.5H8a4 4 0 0 0 0 8h3";
const wchar_t* Ruler = L"p:M3 13L13 3l4 4L7 17z|p:M6 10l1.5 1.5M8.5 7.5L10 9M11 5l1.5 1.5";
const wchar_t* Zoom = L"c:8.5 8.5 5.5|p:M12.5 12.5L17 17M6.5 8.5h4M8.5 6.5v4";
const wchar_t* ZoomPlain = L"c:8.5 8.5 5.5|p:M12.5 12.5L17 17";
const wchar_t* Picker = L"p:M12.5 3.5l4 4-2 2-4-4z|p:M11.5 6.5L4 14v2h2l7.5-7.5";
const wchar_t* WinInfo = L"c:10 10 6|p:M10 2v4M10 14v4M2 10h4M14 10h4";
const wchar_t* Moon = L"p:M16 12.5A6.5 6.5 0 0 1 7.5 4a6.5 6.5 0 1 0 8.5 8.5z";
const wchar_t* Sun = L"c:10 10 3.5|p:M10 2v2M10 16v2M2 10h2M16 10h2M4.3 4.3l1.4 1.4M14.3 14.3l1.4 1.4M4.3 15.7l1.4-1.4M14.3 5.7l1.4-1.4";
const wchar_t* Settings = L"p:M3 6h8M15 6h2M3 14h2M9 14h8|c:13 6 2|c:7 14 2";
const wchar_t* Fixed = L"r:3 5.5 14 9 1|p:M3 2.5h14M3 17.5h14";
const wchar_t* Area = L"R:3 4 14 12 1";
const wchar_t* Window = L"r:2.5 3.5 15 13 2|p:M2.5 7.5h15";
const wchar_t* Desktop = L"r:2.5 3 15 10 1.5|p:M7 17h6M10 13v4";
const wchar_t* Last = L"p:M4 10a6 6 0 1 0 1.8-4.3M4 3v3.5h3.5";
const wchar_t* FlipH = L"p:M10 3v14M7.5 6L3 14h4.5zM12.5 6L17 14h-4.5z";
const wchar_t* FlipV = L"p:M3 10h14M6 7.5L14 3v4.5zM6 12.5L14 17v-4.5z";
const wchar_t* RotL = L"p:M4.5 9.5a6 6 0 1 1 1.8 4.3M4.5 4.5v5h5";
const wchar_t* RotR = L"p:M15.5 9.5a6 6 0 1 0-1.8 4.3M15.5 4.5v5h-5";
const wchar_t* Frame = L"r:3 3 14 14 1|r:6.5 6.5 7 7 0";
const wchar_t* Cursor = L"p:M5 3l10 6-4.5 1.2L8.5 15z";
const wchar_t* Plus = L"p:M4 10h12M10 4v12";
const wchar_t* Minus = L"p:M4 10h12";
const wchar_t* Chevron = L"p:M5 7.5l5 5 5-5";
const wchar_t* Close = L"p:M5 5l10 10M15 5L5 15";
const wchar_t* Check = L"p:M4 10.5l4 4 8-9";
const wchar_t* Maximize = L"r:4 4 12 12 1.5";
const wchar_t* Restore = L"r:4 6.5 9.5 9.5 1.5|p:M7 6.5V5.5A1.5 1.5 0 0 1 8.5 4h6A1.5 1.5 0 0 1 16 5.5v6a1.5 1.5 0 0 1-1.5 1.5h-1";
const wchar_t* Folder =L"p:M2.5 6v9a1 1 0 0 0 1 1h13a1 1 0 0 0 1-1V8a1 1 0 0 0-1-1H10L8 5H3.5a1 1 0 0 0-1 1z";
}  // namespace Ico

void UiInit() {
    Gdiplus::GdiplusStartupInput in;
    Gdiplus::GdiplusStartup(&g_gdipToken, &in, nullptr);
    UiSetThemeMode(g_themeMode);
}

void UiDone() {
    for (auto& f : g_fonts) DeleteObject(f.second);
    g_fonts.clear();
    if (g_gdipToken) Gdiplus::GdiplusShutdown(g_gdipToken);
    g_gdipToken = 0;
}

void UiSetThemeMode(int mode) {
    g_themeMode = mode;
    g_dark = mode == 2 || (mode == 0 && SystemDark());
    ApplyAppMode();
}

bool UiIsDark() { return g_dark; }
const Palette& Pal() { return g_dark ? kDark : kLight; }

void UiApplyWindowTheme(HWND h) {
    BOOL dark = g_dark;
    // 20 od Windows 10 2004, dřív (1809 až 1909) nezdokumentovaná hodnota 19.
    if (FAILED(DwmSetWindowAttribute(h, 20 /* DWMWA_USE_IMMERSIVE_DARK_MODE */, &dark, sizeof dark)))
        DwmSetWindowAttribute(h, 19, &dark, sizeof dark);
    COLORREF cap = Pal().bg, txt = Pal().text;
    DwmSetWindowAttribute(h, 35 /* DWMWA_CAPTION_COLOR */, &cap, sizeof cap);
    DwmSetWindowAttribute(h, 36 /* DWMWA_TEXT_COLOR */, &txt, sizeof txt);
}

void UiThemeControl(HWND ctl) {
    SetWindowTheme(ctl, g_dark ? L"DarkMode_Explorer" : L"Explorer", nullptr);
}

COLORREF Blend(COLORREF a, COLORREF b, double t) {
    auto m = [t](int x, int y) { return (BYTE)std::clamp((int)(x + (y - x) * t + 0.5), 0, 255); };
    return RGB(m(GetRValue(a), GetRValue(b)), m(GetGValue(a), GetGValue(b)), m(GetBValue(a), GetBValue(b)));
}

HFONT UiFont(int px, int weight, int dpi, bool mono) {
    FontKey k{ px, weight, dpi, mono };
    auto it = g_fonts.find(k);
    if (it != g_fonts.end()) return it->second;
    const wchar_t* face = mono ? L"Cascadia Mono" : (px >= 20 ? L"Segoe UI Variable Display" : L"Segoe UI Variable Text");
    HFONT f = CreateFontW(-Sx(px, dpi), 0, 0, 0, weight, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, face);
    {
        // Cascadia Mono může chybět (náhrada Consolas), Segoe UI Variable chybí ve Windows 10 (náhrada Segoe UI).
        HDC dc = GetDC(nullptr);
        HGDIOBJ o = SelectObject(dc, f);
        wchar_t got[LF_FACESIZE]{};
        GetTextFaceW(dc, LF_FACESIZE, got);
        SelectObject(dc, o);
        ReleaseDC(nullptr, dc);
        if (lstrcmpiW(got, face)) {
            DeleteObject(f);
            f = CreateFontW(-Sx(px, dpi), 0, 0, 0, weight, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0,
                            mono ? L"Consolas" : L"Segoe UI");
        }
    }
    g_fonts[k] = f;
    return f;
}

void DrawSvgIcon(HDC dc, const wchar_t* spec, int x, int y, int size, COLORREF c, float stroke) {
    if (!spec) return;
    Gdiplus::Graphics g(dc);
    g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);
    g.TranslateTransform((float)x, (float)y);
    g.ScaleTransform(size / 20.0f, size / 20.0f);
    Gdiplus::Pen pen(GC(c), stroke);
    pen.SetLineJoin(Gdiplus::LineJoinRound);
    pen.SetStartCap(Gdiplus::LineCapRound);
    pen.SetEndCap(Gdiplus::LineCapRound);
    const wchar_t* p = spec;
    while (*p) {
        const wchar_t* e = wcschr(p, L'|');
        if (!e) e = p + wcslen(p);
        if (e - p > 2 && p[1] == L':') {
            Gdiplus::GraphicsPath gp;
            wchar_t kind = p[0];
            const wchar_t* body = p + 2;
            if (kind == L'p') {
                ParsePath(body, e, gp);
                g.DrawPath(&pen, &gp);
            } else {
                std::wstring s(body, e);
                Lexer lx{ s.c_str() };
                if (kind == L'c') {
                    float cx = lx.Num(), cy = lx.Num(), r = lx.Num();
                    g.DrawEllipse(&pen, cx - r, cy - r, 2 * r, 2 * r);
                } else if (kind == L'r' || kind == L'R') {
                    float rx = lx.Num(), ry = lx.Num(), rw = lx.Num(), rh = lx.Num(), rr = lx.Num();
                    AddRoundRect(gp, rx, ry, rw, rh, rr);
                    if (kind == L'R') {
                        Gdiplus::Pen dash(GC(c), stroke);
                        dash.SetLineJoin(Gdiplus::LineJoinRound);
                        Gdiplus::REAL pat[] = { 2.5f / stroke, 2.0f / stroke };
                        dash.SetDashPattern(pat, 2);
                        g.DrawPath(&dash, &gp);
                    } else {
                        g.DrawPath(&pen, &gp);
                    }
                }
            }
        }
        p = *e ? e + 1 : e;
    }
}

void FillRect2(HDC dc, const RECT& r, COLORREF c) {
    SetDCBrushColor(dc, c);
    FillRect(dc, &r, (HBRUSH)GetStockObject(DC_BRUSH));
}

void FillRound(HDC dc, const RECT& r, float radius, COLORREF c) {
    Gdiplus::Graphics g(dc);
    g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);
    Gdiplus::GraphicsPath gp;
    AddRoundRect(gp, (float)r.left, (float)r.top, (float)(r.right - r.left), (float)(r.bottom - r.top), radius);
    Gdiplus::SolidBrush br(GC(c));
    g.FillPath(&br, &gp);
}

void StrokeRound(HDC dc, const RECT& r, float radius, COLORREF c, float width) {
    Gdiplus::Graphics g(dc);
    g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);
    Gdiplus::GraphicsPath gp;
    float h = width / 2;
    AddRoundRect(gp, r.left + h, r.top + h, r.right - r.left - width, r.bottom - r.top - width, std::max(0.0f, radius - h));
    Gdiplus::Pen pen(GC(c), width);
    g.DrawPath(&pen, &gp);
}

#ifdef OKSNAP_TESTHOOKS
// Kontrola useknutých textů, jen testovací build: proměnná prostředí OKSNAP_TEXTCHECK = cesta k logu.
// Zapíše každý text, který se do svého obdélníku nevejde (jednou za běh).
static void CheckTextFits(HDC dc, const std::wstring& t, const RECT& r, UINT flags) {
    static int enabled = -1;
    static wchar_t path[MAX_PATH]{};
    if (enabled < 0) enabled = GetEnvironmentVariableW(L"OKSNAP_TEXTCHECK", path, MAX_PATH) > 0 ? 1 : 0;
    if (!enabled || t.empty() || (flags & DT_CALCRECT)) return;
    int w = r.right - r.left, h = r.bottom - r.top;
    std::wstring why;
    if (flags & DT_WORDBREAK) {
        RECT c{ 0, 0, w, 0 };
        DrawTextW(dc, t.c_str(), (int)t.size(), &c, (flags & ~(DT_VCENTER | DT_BOTTOM | DT_END_ELLIPSIS)) | DT_CALCRECT | DT_NOPREFIX);
        if (c.bottom > h + 1) why = FormatW(L"vyska %d > %d", c.bottom, h);
        if (c.right > w + 1) why += FormatW(L" sirka %d > %d", c.right, w);
    } else {
        SIZE s{};
        GetTextExtentPoint32W(dc, t.c_str(), (int)t.size(), &s);
        if (s.cx > w + 1) why = FormatW(L"sirka %d > %d", s.cx, w);
        TEXTMETRICW tm{};
        GetTextMetricsW(dc, &tm);
        if (tm.tmHeight - tm.tmInternalLeading > h + 1) why += FormatW(L" vyska pisma %d > %d", tm.tmHeight, h);
        // Text přesahuje okraj kreslicí plochy (okna, bufferu)?
        RECT clip{};
        if (GetClipBox(dc, &clip) != ERROR) {
            int x0 = (flags & DT_CENTER) ? r.left + (w - s.cx) / 2 : (flags & DT_RIGHT) ? r.right - s.cx : r.left;
            int x1 = x0 + std::min<int>(s.cx, w);
            if (x0 < clip.left - 1 || x1 > clip.right + 1) why += FormatW(L" mimo plochu x %d..%d, plocha %d..%d", x0, x1, clip.left, clip.right);
        }
    }
    if (why.empty()) return;
    static std::set<std::wstring> seen;
    std::wstring line = why + L" | " + t;
    if (!seen.insert(line).second) return;
    HANDLE f = CreateFileW(path, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_ALWAYS, 0, nullptr);
    if (f == INVALID_HANDLE_VALUE) return;
    line += L"\r\n";
    int n = WideCharToMultiByte(CP_UTF8, 0, line.c_str(), (int)line.size(), nullptr, 0, nullptr, nullptr);
    std::string u((size_t)n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, line.c_str(), (int)line.size(), u.data(), n, nullptr, nullptr);
    DWORD wr = 0;
    WriteFile(f, u.data(), (DWORD)u.size(), &wr, nullptr);
    CloseHandle(f);
}
#endif

void DrawTextIn(HDC dc, HFONT f, COLORREF c, const std::wstring& t, RECT r, UINT flags) {
    HGDIOBJ of = SelectObject(dc, f);
#ifdef OKSNAP_TESTHOOKS
    CheckTextFits(dc, t, r, flags);
#endif
    SetTextColor(dc, c);
    SetBkMode(dc, TRANSPARENT);
    DrawTextW(dc, t.c_str(), (int)t.size(), &r, flags | DT_NOPREFIX);
    SelectObject(dc, of);
}

SIZE MeasureText(HDC dc, HFONT f, const std::wstring& t) {
    SIZE s{};
    HGDIOBJ of = SelectObject(dc, f);
    GetTextExtentPoint32W(dc, t.c_str(), (int)t.size(), &s);
    SelectObject(dc, of);
    return s;
}

// --- Widgets ---

int MeasureBtnWidth(HDC dc, const Btn& b, int dpi) {
    int w = 0;
    switch (b.kind) {
    case BtnKind::Separator: return Sx(13, dpi);
    case BtnKind::Toggle:
        w = Sx(10 + 32 + 8, dpi) + MeasureText(dc, UiFont(b.textPx, FW_NORMAL, dpi), b.text).cx + Sx(10, dpi);
        return w;
    default:
        if (b.text.empty()) return Sx(40, dpi);
        w = Sx(10, dpi) + (b.icon ? Sx(b.iconPx + 8, dpi) : 0) +
            MeasureText(dc, UiFont(b.textPx, b.bold ? FW_SEMIBOLD : FW_NORMAL, dpi), b.text).cx + Sx(10, dpi);
        if (b.icon) w -= Sx(2, dpi);   // na straně ikony o 2 px menší okraj (zásady UI)
        return std::max(w, Sx(40, dpi));
    }
}

void Widgets::Attach(HWND owner) {
    owner_ = owner;
    if (!tip_) {
        tip_ = CreateWindowExW(WS_EX_TOPMOST, TOOLTIPS_CLASSW, nullptr, WS_POPUP | TTS_NOPREFIX | TTS_ALWAYSTIP,
                               0, 0, 0, 0, owner, nullptr, GetModuleHandleW(nullptr), nullptr);
        SendMessageW(tip_, TTM_SETMAXTIPWIDTH, 0, 400);
    }
}

Btn* Widgets::Find(UINT id) {
    for (auto& b : items) if (b.id == id) return &b;
    return nullptr;
}

void Widgets::SyncTooltips() {
    if (!tip_) return;
    UiThemeControl(tip_);
    int n = (int)SendMessageW(tip_, TTM_GETTOOLCOUNT, 0, 0);
    for (int i = n - 1; i >= 0; --i) {
        TTTOOLINFOW ti{ sizeof ti };
        if (SendMessageW(tip_, TTM_ENUMTOOLSW, i, (LPARAM)&ti)) SendMessageW(tip_, TTM_DELTOOLW, 0, (LPARAM)&ti);
    }
    for (size_t i = 0; i < items.size(); ++i) {
        const Btn& b = items[i];
        if (b.tip.empty()) continue;
        TTTOOLINFOW ti{ sizeof ti };
        ti.uFlags = TTF_SUBCLASS;
        ti.hwnd = owner_;
        ti.uId = i + 1;
        ti.rect = b.rc;
        ti.lpszText = const_cast<wchar_t*>(b.tip.c_str());
        SendMessageW(tip_, TTM_ADDTOOLW, 0, (LPARAM)&ti);
    }
}

int Widgets::HitTest(int x, int y) const {
    POINT pt{ x, y };
    for (size_t i = 0; i < items.size(); ++i) {
        const Btn& b = items[i];
        if (b.kind == BtnKind::Separator || b.kind == BtnKind::Field) continue;
        if (PtInRect(&b.rc, pt)) return (int)i;
    }
    return -1;
}

void Widgets::Invalidate(int idx) const {
    if (idx >= 0 && idx < (int)items.size() && owner_) InvalidateRect(owner_, &items[idx].rc, FALSE);
}

void Widgets::OnMouseMove(int x, int y) {
    if (!tracking_ && owner_) {
        TRACKMOUSEEVENT t{ sizeof t, TME_LEAVE, owner_, 0 };
        TrackMouseEvent(&t);
        tracking_ = true;
    }
    int h = HitTest(x, y);
    if (h != hover_) {
        Invalidate(hover_);
        hover_ = h;
        Invalidate(hover_);
    }
}

void Widgets::OnMouseLeave() {
    tracking_ = false;
    Invalidate(hover_);
    hover_ = -1;
}

void Widgets::OnLButtonDown(int x, int y) {
    press_ = HitTest(x, y);
    if (press_ >= 0 && items[press_].disabled) press_ = -1;
    Invalidate(press_);
}

UINT Widgets::OnLButtonUp(int x, int y) {
    int was = press_;
    press_ = -1;
    Invalidate(was);
    if (was >= 0 && was == HitTest(x, y) && !items[was].disabled) return items[was].id;
    return 0;
}

void Widgets::Paint(HDC dc, int dpi, const RECT& clip) const {
    const Palette& P = Pal();
    auto S = [dpi](int v) { return Sx(v, dpi); };
    for (size_t i = 0; i < items.size(); ++i) {
        const Btn& b = items[i];
        RECT tmp;
        if (!IntersectRect(&tmp, &b.rc, &clip)) continue;
        bool hov = (int)i == hover_ && !b.disabled, prs = (int)i == press_;
        RECT r = b.rc;
        int h = r.bottom - r.top;
        COLORREF fg = b.disabled ? P.disabled : (b.accentText ? P.accentText : P.text);
        switch (b.kind) {
        case BtnKind::Separator: {
            int cx = (r.left + r.right) / 2, cy = (r.top + r.bottom) / 2;
            RECT l{ cx, cy - S(12), cx + 1, cy + S(12) };
            FillRect2(dc, l, P.line);
            break;
        }
        case BtnKind::Field:
            break;
        case BtnKind::Caption: {
            COLORREF ic = fg;
            if (b.danger && (hov || prs)) {
                FillRect2(dc, r, prs ? RGB(0x94, 0x1F, 0x14) : RGB(0xC4, 0x2B, 0x1C));
                ic = RGB(255, 255, 255);
            } else if (hov || prs) {
                FillRect2(dc, r, prs ? P.press : P.hover);
            }
            int ip = S(b.iconPx);
            DrawSvgIcon(dc, b.icon, (r.left + r.right - ip) / 2, r.top + (h - ip) / 2, ip, ic);
            break;
        }
        case BtnKind::Tool: {
            if (hov || prs || b.selected) FillRound(dc, r, (float)S(6), prs ? P.press : (b.selected ? P.sel : P.hover));
            int ip = S(b.iconPx);
            if (b.text.empty()) {
                DrawSvgIcon(dc, b.icon, (r.left + r.right - ip) / 2, r.top + (h - ip) / 2, ip, fg);
            } else {
                int x = r.left + (b.icon ? S(8) : S(10));
                if (b.icon) {
                    DrawSvgIcon(dc, b.icon, x, r.top + (h - ip) / 2, ip, fg);
                    x += ip + S(8);
                }
                RECT tr{ x, r.top, r.right, r.bottom };
                DrawTextIn(dc, UiFont(b.textPx, b.bold ? FW_SEMIBOLD : FW_NORMAL, dpi), fg, b.text, tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
            }
            break;
        }
        case BtnKind::Mode: {
            COLORREF bgc = b.selected ? P.sel : (prs ? P.press : (hov ? P.hover : 0xFFFFFFFF));
            if (bgc != 0xFFFFFFFF) FillRound(dc, r, (float)S(6), bgc);
            int ip = S(18);
            DrawSvgIcon(dc, b.icon, r.left + S(12), r.top + (h - ip) / 2, ip, fg, b.selected ? 1.75f : 1.5f);
            HFONT hf = UiFont(12, FW_NORMAL, dpi);
            int hw = b.hint.empty() ? 0 : MeasureText(dc, hf, b.hint).cx;
            RECT hr{ r.right - S(12) - hw, r.top, r.right - S(12), r.bottom };
            if (hw) DrawTextIn(dc, hf, b.warnHint ? P.warn : P.muted, b.hint, hr, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
            RECT tr{ r.left + S(12) + ip + S(12), r.top, hr.left - S(8), r.bottom };
            DrawTextIn(dc, UiFont(14, b.selected ? FW_SEMIBOLD : FW_NORMAL, dpi), fg, b.text, tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
            break;
        }
        case BtnKind::Primary:
        case BtnKind::Secondary: {   // Secondary: stejné rozměry, šedá výplň (vedlejší akce vedle hlavní)
            const bool sec = b.kind == BtnKind::Secondary;
            const COLORREF ink2 = sec ? fg : P.onAccent;
            COLORREF bgc = sec ? P.hover : b.disabled ? P.disabled : P.accent;
            if (sec) {
                if (prs) bgc = Blend(P.press, P.text, 0.08);
                else if (hov) bgc = P.press;
            } else if (prs) bgc = Blend(bgc, UiIsDark() ? RGB(0, 0, 0) : RGB(255, 255, 255), 0.2);
            else if (hov) bgc = Blend(bgc, UiIsDark() ? RGB(0, 0, 0) : RGB(255, 255, 255), 0.1);
            FillRound(dc, r, (float)S(6), bgc);
            HFONT f = UiFont(14, FW_SEMIBOLD, dpi);
            int tw = MeasureText(dc, f, b.text).cx;
            if (!b.icon) {   // jen text (např. Zavřít)
                DrawTextIn(dc, f, ink2, b.text, r, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
                break;
            }
            // Na střed se dává viditelná kresba: ikona 18 px má kresbu od 2,7 do 15,3 px, mezera kresba-text 8 px.
            int ip = S(18);
            double sc = ip / 20.0;   // skutečné měřítko ikony
            double ink = (14 + 1.75) * sc, margin = (3 - 0.875) * sc;   // kresba včetně tloušťky tahu
            double total = ink + S(8) + tw;
            int x0 = (int)((r.left + r.right) / 2.0 - total / 2 - margin + 0.5);
            DrawSvgIcon(dc, b.icon, x0, r.top + (h - ip) / 2, ip, ink2, 1.75f);
            int tx = (int)(x0 + margin + ink + S(8) + 0.5);
            RECT tr{ tx, r.top, tx + tw + S(2), r.bottom };
            DrawTextIn(dc, f, ink2, b.text, tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
            break;
        }
        case BtnKind::Toggle: {
            if (hov || prs) FillRound(dc, r, (float)S(6), prs ? P.press : P.hover);
            int sw = S(32), sh = S(18);
            RECT s{ r.left + S(10), r.top + (h - sh) / 2, r.left + S(10) + sw, r.top + (h - sh) / 2 + sh };
            int kn = S(12);
            if (b.on) {
                FillRound(dc, s, sh / 2.0f, b.disabled ? P.disabled : P.accent);
                RECT k{ s.right - S(3) - kn, s.top + (sh - kn) / 2, s.right - S(3), s.top + (sh - kn) / 2 + kn };
                FillRound(dc, k, kn / 2.0f, P.onAccent);
            } else {
                StrokeRound(dc, s, sh / 2.0f, P.muted, (float)S(1));
                int kk = S(10);
                RECT k{ s.left + S(4), s.top + (sh - kk) / 2, s.left + S(4) + kk, s.top + (sh - kk) / 2 + kk };
                FillRound(dc, k, kk / 2.0f, P.muted);
            }
            RECT tr{ s.right + S(8), r.top, r.right, r.bottom };
            DrawTextIn(dc, UiFont(b.textPx, FW_NORMAL, dpi), P.text, b.text, tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
            break;
        }
        case BtnKind::Dropdown: {
            bool flat = b.textPx < 13;   // malý přepínač ve stavovém řádku bez rámečku
            if (flat) {
                if (hov || prs) FillRound(dc, r, (float)S(4), prs ? P.press : P.hover);
            } else {
                FillRound(dc, r, (float)S(4), hov ? Blend(P.field, P.hover, 0.5) : P.field);
                StrokeRound(dc, r, (float)S(4), P.fieldLine, (float)S(1));
            }
            int cs = S(12);
            DrawSvgIcon(dc, Ico::Chevron, r.right - S(flat ? 6 : 10) - cs, r.top + (h - cs) / 2, cs, P.muted);
            RECT tr{ r.left + S(flat ? 6 : 10), r.top, r.right - S(flat ? 10 : 14) - cs, r.bottom };
            DrawTextIn(dc, UiFont(b.textPx, FW_NORMAL, dpi), fg, b.hint, tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
            break;
        }
        }
    }
}

DWORD UiWinBuild() {
    static DWORD build = 0;
    if (!build) {
        using RtlGetVersionFn = LONG(WINAPI*)(OSVERSIONINFOW*);
        OSVERSIONINFOW v{ sizeof v };
        if (auto fn = reinterpret_cast<RtlGetVersionFn>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "RtlGetVersion"))) fn(&v);
        build = v.dwBuildNumber ? v.dwBuildNumber : 1;
    }
    return build;
}
