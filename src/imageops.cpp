// Úpravy obrázku a tisk: překlopení, otočení, rámeček a kurzor s náhledem, tisk přes GDI.
#include "imageops.h"
#include "i18n.h"
#include "ui.h"
#include "update.h"
#include <objbase.h>
#include <objidl.h>
#include <commdlg.h>
#include <winspool.h>
#include <shellapi.h>
#include <cmath>
#include <cwchar>
#include <cstring>
namespace Gdiplus { using std::min; using std::max; }
#pragma warning(push)
#pragma warning(disable : 4458)   // hlavičky GDI+ ze SDK
#include <gdiplus.h>
#pragma warning(pop)

namespace {

// ---------------------------------------------------------------- pixely

inline DWORD Bgra(COLORREF c) {
    return 0xFF000000u | ((DWORD)GetRValue(c) << 16) | ((DWORD)GetGValue(c) << 8) | GetBValue(c);
}
inline DWORD* Px(Shot& s) { return reinterpret_cast<DWORD*>(s.px.data()); }
inline const DWORD* Px(const Shot& s) { return reinterpret_cast<const DWORD*>(s.px.data()); }

BITMAPINFO TopDown32(int w, int h) {
    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof bi.bmiHeader;
    bi.bmiHeader.biWidth = w;
    bi.bmiHeader.biHeight = -h;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    return bi;
}

void ForceOpaque(Shot& s) {
    DWORD* p = Px(s);
    size_t n = (size_t)s.w * s.h;
    for (size_t i = 0; i < n; ++i) p[i] |= 0xFF000000u;
}

// Zmenšení nebo zvětšení přes GDI (HALFTONE = vyhlazené, jinak nejbližší soused).
Shot ScaleShot(const Shot& s, int dw, int dh, bool smooth) {
    Shot o;
    if (s.empty() || dw <= 0 || dh <= 0) return o;
    BITMAPINFO bi = TopDown32(dw, dh);
    void* bits = nullptr;
    HBITMAP dib = CreateDIBSection(nullptr, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!dib) return o;
    HDC mem = CreateCompatibleDC(nullptr);
    HGDIOBJ old = SelectObject(mem, dib);
    SetStretchBltMode(mem, smooth ? HALFTONE : COLORONCOLOR);
    SetBrushOrgEx(mem, 0, 0, nullptr);
    BITMAPINFO sb = TopDown32(s.w, s.h);
    StretchDIBits(mem, 0, 0, dw, dh, 0, 0, s.w, s.h, s.px.data(), &sb, DIB_RGB_COLORS, SRCCOPY);
    GdiFlush();
    o.w = dw;
    o.h = dh;
    o.px.assign(static_cast<BYTE*>(bits), static_cast<BYTE*>(bits) + (size_t)dw * dh * 4);
    SelectObject(mem, old);
    DeleteDC(mem);
    DeleteObject(dib);
    ForceOpaque(o);
    return o;
}

void BlitShot(HDC dc, const Shot& s, int x, int y) {
    if (s.empty()) return;
    BITMAPINFO bi = TopDown32(s.w, s.h);
    StretchDIBits(dc, x, y, s.w, s.h, 0, 0, s.w, s.h, s.px.data(), &bi, DIB_RGB_COLORS, SRCCOPY);
}

// Měřítko náhledu: zmenšit, aby se vešel; malý obrázek zvětšit celým násobkem (nejvýš 8×).
double FitScale(int w, int h, int aw, int ah) {
    if (w <= 0 || h <= 0 || aw <= 0 || ah <= 0) return 1;
    double f = std::min((double)aw / w, (double)ah / h);
    if (f >= 2) f = std::min(8.0, std::floor(f));
    else if (f > 1) f = 1;
    return f;
}

// ---------------------------------------------------------------- INI

void EnsureIni() {
    std::wstring path = ConfigPath();
    if (GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES) return;
    HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return;
    const WORD bom = 0xFEFF;
    DWORD wr = 0;
    WriteFile(h, &bom, sizeof bom, &wr, nullptr);
    CloseHandle(h);
}
int IniInt(const wchar_t* sec, const wchar_t* key, int def) {
    return (int)GetPrivateProfileIntW(sec, key, def, ConfigPath().c_str());
}
std::wstring IniStr(const wchar_t* sec, const wchar_t* key, const std::wstring& def) {
    wchar_t buf[1024];
    GetPrivateProfileStringW(sec, key, def.c_str(), buf, _countof(buf), ConfigPath().c_str());
    return buf;
}
void IniPut(const wchar_t* sec, const wchar_t* key, const std::wstring& v) {
    WritePrivateProfileStringW(sec, key, v.c_str(), ConfigPath().c_str());
}
void IniPut(const wchar_t* sec, const wchar_t* key, int v) { IniPut(sec, key, std::to_wstring(v)); }
COLORREF IniColor(const wchar_t* sec, const wchar_t* key, COLORREF def) {
    std::wstring s = IniStr(sec, key, L"");
    if (!s.empty() && s[0] == L'#') s.erase(0, 1);
    if (s.size() != 6) return def;
    wchar_t* end = nullptr;
    unsigned long v = wcstoul(s.c_str(), &end, 16);
    if (!end || *end) return def;
    return RGB((v >> 16) & 0xFF, (v >> 8) & 0xFF, v & 0xFF);
}
std::wstring Hex(COLORREF c) { return FormatW(L"#%02X%02X%02X", GetRValue(c), GetGValue(c), GetBValue(c)); }

// ---------------------------------------------------------------- rámeček

constexpr int kMaxFrame = 500;

struct FrameOpts {
    int type = 0;   // 0 jednoduchý, 1 stínovaný, 2 tlačítko
    COLORREF c[3][2] = { { RGB(0, 0, 0), RGB(0, 0, 0) },
                         { RGB(0x40, 0x40, 0x40), RGB(0xD8, 0xD8, 0xD8) },
                         { RGB(0xF4, 0xF4, 0xF4), RGB(0x50, 0x50, 0x50) } };
    int width[3] = { 2, 12, 6 };
    bool bevel = true;
};

FrameOpts LoadFrameOpts() {
    FrameOpts o;
    o.type = std::clamp(IniInt(L"Frame", L"Type", 0), 0, 2);
    o.c[0][0] = IniColor(L"Frame", L"SimpleColor", o.c[0][0]);
    o.width[0] = std::clamp(IniInt(L"Frame", L"SimpleWidth", o.width[0]), 1, kMaxFrame);
    o.c[1][0] = IniColor(L"Frame", L"ShadeFrom", o.c[1][0]);
    o.c[1][1] = IniColor(L"Frame", L"ShadeTo", o.c[1][1]);
    o.width[1] = std::clamp(IniInt(L"Frame", L"ShadeWidth", o.width[1]), 1, kMaxFrame);
    o.c[2][0] = IniColor(L"Frame", L"ButtonLight", o.c[2][0]);
    o.c[2][1] = IniColor(L"Frame", L"ButtonDark", o.c[2][1]);
    o.width[2] = std::clamp(IniInt(L"Frame", L"ButtonWidth", o.width[2]), 1, kMaxFrame);
    o.bevel = IniInt(L"Frame", L"Button3D", 1) != 0;
    return o;
}

void SaveFrameOpts(const FrameOpts& o) {
    EnsureIni();
    IniPut(L"Frame", L"Type", o.type);
    IniPut(L"Frame", L"SimpleColor", Hex(o.c[0][0]));
    IniPut(L"Frame", L"SimpleWidth", o.width[0]);
    IniPut(L"Frame", L"ShadeFrom", Hex(o.c[1][0]));
    IniPut(L"Frame", L"ShadeTo", Hex(o.c[1][1]));
    IniPut(L"Frame", L"ShadeWidth", o.width[1]);
    IniPut(L"Frame", L"ButtonLight", Hex(o.c[2][0]));
    IniPut(L"Frame", L"ButtonDark", Hex(o.c[2][1]));
    IniPut(L"Frame", L"ButtonWidth", o.width[2]);
    IniPut(L"Frame", L"Button3D", o.bevel ? 1 : 0);
}

// Nový obrázek větší o šířku rámečku na každé straně. Barva pixelu rámečku závisí na vzdálenosti
// od vnějšího okraje (prstenec d), u tlačítka i na straně (úhlopříčka dělí rohy).
Shot ApplyFrame(const Shot& s, const FrameOpts& o) {
    Shot r;
    if (s.empty()) return r;
    const int b = std::clamp(o.width[o.type], 1, kMaxFrame);
    r.w = s.w + 2 * b;
    r.h = s.h + 2 * b;
    r.px.resize((size_t)r.w * r.h * 4);
    std::vector<DWORD> ringA(b), ringB(b);
    for (int d = 0; d < b; ++d) {
        double t = b > 1 ? (double)d / (b - 1) : 0.0;
        switch (o.type) {
        case 0: ringA[d] = ringB[d] = Bgra(o.c[0][0]); break;
        case 1: ringA[d] = ringB[d] = Bgra(Blend(o.c[1][0], o.c[1][1], t)); break;
        default: {
            COLORREF lt = o.c[2][0], dk = o.c[2][1];
            if (o.bevel) {
                // 3D efekt: od vnějšího okraje k obrázku se strana zjemňuje k průměru obou barev.
                COLORREF mid = Blend(lt, dk, 0.5);
                ringA[d] = Bgra(Blend(lt, mid, 0.55 * t));
                ringB[d] = Bgra(Blend(dk, mid, 0.55 * t));
            } else {
                ringA[d] = Bgra(lt);
                ringB[d] = Bgra(dk);
            }
            break;
        }
        }
    }
    const DWORD* src = Px(s);
    DWORD* dst = Px(r);
    const int W = r.w, H = r.h;
    auto border = [&](int x, int y) {
        int dt = y, db = H - 1 - y, dl = x, dr = W - 1 - x;
        int tl = std::min(dt, dl), br = std::min(db, dr);
        int d = std::min(tl, br);
        return tl <= br ? ringA[d] : ringB[d];
    };
    for (int y = 0; y < H; ++y) {
        DWORD* row = dst + (size_t)y * W;
        if (y < b || y >= H - b) {
            for (int x = 0; x < W; ++x) row[x] = border(x, y);
        } else {
            for (int x = 0; x < b; ++x) row[x] = border(x, y);
            memcpy(row + b, src + (size_t)(y - b) * s.w, (size_t)s.w * 4);
            for (int x = W - b; x < W; ++x) row[x] = border(x, y);
        }
    }
    return r;
}

// ---------------------------------------------------------------- kurzory

enum VecKind { V_None = 0, V_Drag, V_NoDrop, V_HSplit, V_VSplit, V_MultiDrag, V_SqlWait };

struct CursorKind {
    const wchar_t* name;
    WORD sys;     // OCR_* / IDC_* systémového kurzoru, 0 = jen vektor
    int vec;      // vektorová kresba (u šipky s doplňkem se kreslí přes systémovou šipku)
};

// Pořadí jako TCursor v Delphi (crArrow až crSizeAll), tedy 21 typů jako v MWSnap 3.
const CursorKind kCursors[] = {
    { L"Šipka", 32512, V_None },
    { L"Kříž", 32515, V_None },
    { L"Textový kurzor (I-beam)", 32513, V_None },
    { L"Změna velikosti všemi směry", 32646, V_None },   // crSize: IDC_SIZE už systém nekreslí, od NT je to IDC_SIZEALL
    { L"Změna velikosti šikmo (vpravo nahoru)", 32643, V_None },
    { L"Změna velikosti svisle", 32645, V_None },
    { L"Změna velikosti šikmo (vlevo nahoru)", 32642, V_None },
    { L"Změna velikosti vodorovně", 32644, V_None },
    { L"Šipka nahoru", 32516, V_None },
    { L"Přesýpací hodiny", 32514, V_None },
    { L"Přetažení (drag)", 32512, V_Drag },
    { L"Nelze pustit (no-drop)", 32512, V_NoDrop },
    { L"Rozdělení vodorovně (HSplit)", 0, V_HSplit },
    { L"Rozdělení svisle (VSplit)", 0, V_VSplit },
    { L"Přetažení více položek", 32512, V_MultiDrag },
    { L"Čekání na SQL", 32512, V_SqlWait },
    { L"Zákaz", 32648, V_None },
    { L"Start aplikace", 32650, V_None },
    { L"Nápověda", 32651, V_None },
    { L"Ruka", 32649, V_None },
    { L"Posun", 32646, V_None },
};
constexpr int kCursorCount = (int)(sizeof kCursors / sizeof kCursors[0]);
static_assert(kCursorCount == 21, "MWSnap 3 má 21 typů kurzoru");

// Velikost kurzoru podle systému: základní velikost ukazatele (Přístupnost) krát DPI systému.
int SystemCursorSize() {
    DWORD base = 32, sz = sizeof base;
    if (RegGetValueW(HKEY_CURRENT_USER, L"Control Panel\\Cursors", L"CursorBaseSize", RRF_RT_REG_DWORD, nullptr, &base, &sz) != ERROR_SUCCESS)
        base = 32;
    base = std::clamp<DWORD>(base, 16, 256);
    return std::clamp(MulDiv((int)base, (int)GetDpiForSystem(), 96), 16, 256);
}

int CursorSizeFor(int sel) {
    switch (sel) {
    case 1: return 32;
    case 2: return 48;
    case 3: return 64;
    default: return SystemCursorSize();
    }
}

// Systémový kurzor v požadované velikosti a jeho hrot přepočtený na tuto velikost.
struct SysCursor {
    HCURSOR h = nullptr;
    bool own = false;
    POINT hot{ 0, 0 };
    ~SysCursor() { if (own && h) DestroyCursor(h); }
};

const wchar_t* CursorRegName(WORD id) {
    switch (id) {
    case 32512: return L"Arrow";
    case 32513: return L"IBeam";
    case 32514: return L"Wait";
    case 32515: return L"Crosshair";
    case 32516: return L"UpArrow";
    case 32642: return L"SizeNWSE";
    case 32643: return L"SizeNESW";
    case 32644: return L"SizeWE";
    case 32645: return L"SizeNS";
    case 32646: return L"SizeAll";
    case 32648: return L"No";
    case 32649: return L"Hand";
    case 32650: return L"AppStarting";
    case 32651: return L"Help";
    default: return nullptr;
    }
}

// Nejdřív soubor z aktuálního schématu kurzorů (.cur má víc velikostí, takže je ostrý i ve 48 a 64 px),
// pak vestavěný systémový kurzor.
void LoadSysCursor(WORD id, int sz, SysCursor& c) {
    wchar_t path[MAX_PATH]{};
    DWORD cb = sizeof path;
    const wchar_t* reg = CursorRegName(id);
    if (reg && RegGetValueW(HKEY_CURRENT_USER, L"Control Panel\\Cursors", reg, RRF_RT_REG_SZ | RRF_RT_REG_EXPAND_SZ,
                            nullptr, path, &cb) == ERROR_SUCCESS && path[0]) {
        c.h = static_cast<HCURSOR>(LoadImageW(nullptr, path, IMAGE_CURSOR, sz, sz, LR_LOADFROMFILE));
        c.own = c.h != nullptr;
    }
    if (!c.h) c.h = static_cast<HCURSOR>(LoadImageW(nullptr, MAKEINTRESOURCEW(id), IMAGE_CURSOR, sz, sz, LR_SHARED));
    if (!c.h) c.h = LoadCursorW(nullptr, MAKEINTRESOURCEW(id));
    if (!c.h) return;
    ICONINFO ii{};
    if (GetIconInfo(c.h, &ii)) {
        BITMAP bm{};
        GetObjectW(ii.hbmMask, sizeof bm, &bm);
        int nw = std::max(1L, bm.bmWidth), nh = std::max(1L, ii.hbmColor ? bm.bmHeight : bm.bmHeight / 2);
        c.hot.x = MulDiv((int)ii.xHotspot, sz, nw);
        c.hot.y = MulDiv((int)ii.yHotspot, sz, nh);
        if (ii.hbmMask) DeleteObject(ii.hbmMask);
        if (ii.hbmColor) DeleteObject(ii.hbmColor);
    }
}

// Vektorové doplňky a kurzory, které systém nemá. Souřadnice v mřížce 32 × 32.
void DrawVectorCursor(HDC dc, int vec, int sz) {
    using namespace Gdiplus;
    Graphics g(dc);
    g.SetSmoothingMode(SmoothingModeAntiAlias);
    g.SetPixelOffsetMode(PixelOffsetModeHalf);
    g.ScaleTransform(sz / 32.0f, sz / 32.0f);
    Color black(255, 0, 0, 0), white(255, 255, 255, 255);
    SolidBrush wb(white), bb(black);
    Pen line(black, 1.0f);
    line.SetLineJoin(LineJoinMiter);
    auto boxed = [&](float x, float y, float w, float h, bool dashed) {
        g.FillRectangle(&wb, x, y, w, h);
        if (dashed) {
            Pen d(black, 1.0f);
            REAL pat[] = { 1.5f, 1.5f };
            d.SetDashPattern(pat, 2);
            g.DrawRectangle(&d, x, y, w, h);
        } else {
            g.DrawRectangle(&line, x, y, w, h);
        }
    };
    switch (vec) {
    case V_Drag:
        boxed(13.5f, 20.5f, 10, 8, true);
        break;
    case V_MultiDrag:
        boxed(18.5f, 16.5f, 10, 7, false);
        boxed(16.0f, 19.5f, 10, 7, false);
        boxed(13.5f, 22.5f, 10, 7, false);
        break;
    case V_NoDrop: {
        g.FillEllipse(&wb, 13.0f, 17.0f, 14.0f, 14.0f);
        Pen ring(black, 2.0f);
        g.DrawEllipse(&ring, 14.0f, 18.0f, 12.0f, 12.0f);
        g.DrawLine(&ring, 15.8f, 19.8f, 24.2f, 28.2f);
        break;
    }
    case V_SqlWait: {
        PointF hg[] = { { 15, 11 }, { 25, 11 }, { 25, 12.5f }, { 21.2f, 16.5f }, { 25, 20.5f }, { 25, 22 },
                        { 15, 22 }, { 15, 20.5f }, { 18.8f, 16.5f }, { 15, 12.5f } };
        g.FillPolygon(&wb, hg, 10);
        g.DrawPolygon(&line, hg, 10);
        boxed(12.5f, 23.0f, 18.0f, 8.0f, false);
        FontFamily ff(L"Segoe UI");
        Font f(&ff, 6.5f, FontStyleBold, UnitPixel);
        StringFormat sf;
        sf.SetAlignment(StringAlignmentCenter);
        sf.SetLineAlignment(StringAlignmentCenter);
        g.SetTextRenderingHint(TextRenderingHintAntiAlias);
        g.DrawString(L"SQL", 3, &f, RectF(12.5f, 23.0f, 18.0f, 8.0f), &sf, &bb);
        break;
    }
    case V_HSplit:
    case V_VSplit: {
        // Svislé dělení: dvě vodorovné lišty a šipky nahoru a dolů; vodorovné je totéž otočené o 90°.
        GraphicsPath p;
        PointF up[] = { { 16, 2.5f }, { 21.5f, 8 }, { 17.6f, 8 }, { 17.6f, 12 }, { 14.4f, 12 }, { 14.4f, 8 }, { 10.5f, 8 } };
        PointF dn[] = { { 16, 29.5f }, { 21.5f, 24 }, { 17.6f, 24 }, { 17.6f, 20 }, { 14.4f, 20 }, { 14.4f, 24 }, { 10.5f, 24 } };
        p.AddPolygon(up, 7);
        p.AddRectangle(RectF(5.5f, 13.0f, 21.0f, 2.2f));
        p.AddRectangle(RectF(5.5f, 16.8f, 21.0f, 2.2f));
        p.AddPolygon(dn, 7);
        if (vec == V_HSplit) {
            Matrix m;
            m.RotateAt(90.0f, PointF(16, 16));
            p.Transform(&m);
        }
        Pen halo(white, 2.2f);
        halo.SetLineJoin(LineJoinRound);
        g.DrawPath(&halo, &p);
        g.FillPath(&bb, &p);
        break;
    }
    default:
        break;
    }
}

// Vloží kurzor do obrázku tak, že jeho hrot je na (x, y). Kreslí se přímo do kopie pixelů
// pod kurzorem, takže DrawIconEx správně složí masku AND/XOR i alfa kanál.
void CompositeCursor(Shot& s, int kind, int sz, int x, int y) {
    if (s.empty() || kind < 0 || kind >= kCursorCount || sz <= 0) return;
    const CursorKind& ck = kCursors[kind];
    SysCursor sc;
    POINT hot{ sz / 2, sz / 2 };
    if (ck.sys) {
        LoadSysCursor(ck.sys, sz, sc);
        hot = sc.hot;
    }
    const int ox = x - hot.x, oy = y - hot.y;
    RECT img{ 0, 0, s.w, s.h }, cur{ ox, oy, ox + sz, oy + sz }, part;
    if (!IntersectRect(&part, &img, &cur)) return;
    BITMAPINFO bi = TopDown32(sz, sz);
    void* bits = nullptr;
    HBITMAP dib = CreateDIBSection(nullptr, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!dib) return;
    DWORD* d = static_cast<DWORD*>(bits);
    DWORD* p = Px(s);
    for (int yy = part.top; yy < part.bottom; ++yy)
        memcpy(d + (size_t)(yy - oy) * sz + (part.left - ox), p + (size_t)yy * s.w + part.left, (size_t)(part.right - part.left) * 4);
    HDC mem = CreateCompatibleDC(nullptr);
    HGDIOBJ old = SelectObject(mem, dib);
    if (sc.h) DrawIconEx(mem, 0, 0, sc.h, sz, sz, 0, nullptr, DI_NORMAL);
    if (ck.vec != V_None) DrawVectorCursor(mem, ck.vec, sz);
    GdiFlush();
    for (int yy = part.top; yy < part.bottom; ++yy) {
        DWORD* row = p + (size_t)yy * s.w;
        const DWORD* from = d + (size_t)(yy - oy) * sz;
        for (int xx = part.left; xx < part.right; ++xx) row[xx] = from[xx - ox] | 0xFF000000u;
    }
    SelectObject(mem, old);
    DeleteDC(mem);
    DeleteObject(dib);
}

// ---------------------------------------------------------------- tisk: výpočet

struct PrintOpts {
    int copies = 1;
    int orient = 0;   // 0 na výšku, 1 na šířku
    int pos = 0;      // 0 na střed, 1 vlevo nahoře
    int size = 0;     // 0 originál, 1 měřítko, 2 přizpůsobit stránce
    int scale = 100;  // %
    bool smooth = true;
    std::wstring header, footer;
};

PrintOpts LoadPrintOpts() {
    PrintOpts o;
    o.copies = std::clamp(IniInt(L"Print", L"Copies", 1), 1, 99);
    o.orient = std::clamp(IniInt(L"Print", L"Orientation", 0), 0, 1);
    o.pos = std::clamp(IniInt(L"Print", L"Position", 0), 0, 1);
    o.size = std::clamp(IniInt(L"Print", L"Size", 0), 0, 2);
    o.scale = std::clamp(IniInt(L"Print", L"Scale", 100), 1, 1000);
    o.smooth = IniInt(L"Print", L"Smooth", 1) != 0;
    o.header = IniStr(L"Print", L"Header", L"");
    o.footer = IniStr(L"Print", L"Footer", L"");
    return o;
}

void SavePrintOpts(const PrintOpts& o) {
    EnsureIni();
    IniPut(L"Print", L"Copies", o.copies);
    IniPut(L"Print", L"Orientation", o.orient);
    IniPut(L"Print", L"Position", o.pos);
    IniPut(L"Print", L"Size", o.size);
    IniPut(L"Print", L"Scale", o.scale);
    IniPut(L"Print", L"Smooth", o.smooth ? 1 : 0);
    // Uvozovky zachovají mezery na začátku a konci textu.
    IniPut(L"Print", L"Header", L"\"" + o.header + L"\"");
    IniPut(L"Print", L"Footer", L"\"" + o.footer + L"\"");
}

// Rozměry stránky v bodech zařízení. Souřadnice DC začínají v levém horním rohu tisknutelné oblasti.
struct PageMetrics {
    int pageW = 0, pageH = 0;   // tisknutelná oblast (HORZRES, VERTRES)
    int physW = 0, physH = 0;   // celý papír (PHYSICALWIDTH, PHYSICALHEIGHT)
    int offX = 0, offY = 0;     // okraj tiskárny (PHYSICALOFFSETX, Y)
    int dpiX = 600, dpiY = 600;
};

struct PageLayout {
    RECT content{}, header{}, footer{}, area{}, image{};
};

PageMetrics A4Metrics(int orient) {
    PageMetrics m;   // A4 při 600 DPI, okraj tiskárny 4,2 mm
    m.physW = 4961; m.physH = 7016;
    if (orient == 1) std::swap(m.physW, m.physH);
    m.offX = m.offY = 100;
    m.pageW = m.physW - 200;
    m.pageH = m.physH - 200;
    return m;
}

PageMetrics MetricsFromDc(HDC dc) {
    PageMetrics m;
    m.pageW = GetDeviceCaps(dc, HORZRES);
    m.pageH = GetDeviceCaps(dc, VERTRES);
    m.physW = GetDeviceCaps(dc, PHYSICALWIDTH);
    m.physH = GetDeviceCaps(dc, PHYSICALHEIGHT);
    m.offX = GetDeviceCaps(dc, PHYSICALOFFSETX);
    m.offY = GetDeviceCaps(dc, PHYSICALOFFSETY);
    m.dpiX = std::max(1, GetDeviceCaps(dc, LOGPIXELSX));
    m.dpiY = std::max(1, GetDeviceCaps(dc, LOGPIXELSY));
    if (m.physW <= 0) { m.physW = m.pageW; m.offX = 0; }
    if (m.physH <= 0) { m.physH = m.pageH; m.offY = 0; }
    return m;
}

int LineHeight(const PageMetrics& m) { return (int)std::lround(m.dpiY * 12 / 72.0); }   // písmo 9 b, řádek 12 b

// Rozvržení stránky: okraj 10 mm od hrany papíru (nejméně okraj tiskárny), záhlaví nahoře,
// zápatí dole, obrázek ve zbytku. Originál = 1 pixel obrazovky má na papíře stejnou délku
// jako na monitoru (DPI tiskárny / DPI obrazovky). Co se nevejde, se zmenší na stránku.
PageLayout ComputeLayout(const PageMetrics& m, int imgW, int imgH, const PrintOpts& o, int screenDpi,
                         bool hasHeader, bool hasFooter) {
    PageLayout L;
    const int mx = (int)std::lround(m.dpiX * 10 / 25.4), my = (int)std::lround(m.dpiY * 10 / 25.4);
    RECT c{ std::max(0, mx - m.offX), std::max(0, my - m.offY),
            std::min(m.pageW, m.physW - m.offX - mx), std::min(m.pageH, m.physH - m.offY - my) };
    if (c.right - c.left < 16 || c.bottom - c.top < 16) c = { 0, 0, m.pageW, m.pageH };
    L.content = c;
    RECT a = c;
    const int line = LineHeight(m);
    if (hasHeader) {
        L.header = { c.left, c.top, c.right, c.top + line };
        a.top += line + line / 2;
    }
    if (hasFooter) {
        L.footer = { c.left, c.bottom - line, c.right, c.bottom };
        a.bottom -= line + line / 2;
    }
    if (a.bottom - a.top < 1) a.bottom = a.top + 1;
    L.area = a;
    const double aw = a.right - a.left, ah = a.bottom - a.top;
    const double sx = m.dpiX / (double)std::max(1, screenDpi), sy = m.dpiY / (double)std::max(1, screenDpi);
    const double w0 = std::max(1, imgW) * sx, h0 = std::max(1, imgH) * sy;
    double k = 1;
    if (o.size == 1) k = std::clamp(o.scale, 1, 1000) / 100.0;
    else if (o.size == 2) k = std::min(aw / w0, ah / h0);
    double dw = w0 * k, dh = h0 * k;
    if (dw > aw || dh > ah) {
        double f = std::min(aw / dw, ah / dh);
        dw *= f;
        dh *= f;
    }
    const int iw = std::max(1, (int)std::lround(dw)), ih = std::max(1, (int)std::lround(dh));
    int x = a.left, y = a.top;
    if (o.pos == 0) {
        x = a.left + (int)((aw - iw) / 2);
        y = a.top + (int)((ah - ih) / 2);
    }
    L.image = { x, y, x + iw, y + ih };
    return L;
}

std::wstring g_printFile;

std::wstring PrintFileName(HWND owner) {
    if (!g_printFile.empty()) return g_printFile;
    HWND root = owner ? GetAncestor(owner, GA_ROOT) : nullptr;
    if (root) {
        wchar_t t[512]{};
        GetWindowTextW(root, t, _countof(t));
        std::wstring s = t;
        size_t k = s.find(L" - ");
        if (k == std::wstring::npos) k = s.find(L" – ");
        if (k != std::wstring::npos && k > 0) {
            std::wstring name = s.substr(0, k);
            if (name != APP_NAME) return name;
        }
    }
    return T(L"bez názvu");
}

std::wstring ExpandVars(const std::wstring& tpl, const std::wstring& file, int w, int h, int page, int pages) {
    if (tpl.find(L'{') == std::wstring::npos) return tpl;
    SYSTEMTIME st;
    GetLocalTime(&st);
    wchar_t date[64]{}, time[64]{};
    GetDateFormatEx(LOCALE_NAME_USER_DEFAULT, DATE_SHORTDATE, &st, nullptr, date, _countof(date), nullptr);
    GetTimeFormatEx(LOCALE_NAME_USER_DEFAULT, TIME_NOSECONDS, &st, nullptr, time, _countof(time));
    const std::pair<const wchar_t*, std::wstring> vars[] = {
        { L"{soubor}", file }, { L"{datum}", date }, { L"{cas}", time }, { L"{čas}", time },
        { L"{sirka}", std::to_wstring(w) }, { L"{šířka}", std::to_wstring(w) },
        { L"{vyska}", std::to_wstring(h) }, { L"{výška}", std::to_wstring(h) },
        { L"{stranka}", std::to_wstring(page) }, { L"{stránka}", std::to_wstring(page) },
        { L"{stranek}", std::to_wstring(pages) }, { L"{stránek}", std::to_wstring(pages) },
        { L"{file}", file }, { L"{date}", date }, { L"{time}", time }, { L"{width}", std::to_wstring(w) },
        { L"{height}", std::to_wstring(h) }, { L"{page}", std::to_wstring(page) }, { L"{pages}", std::to_wstring(pages) },
    };
    std::wstring out;
    out.reserve(tpl.size() + 32);
    for (size_t i = 0; i < tpl.size();) {
        bool hit = false;
        if (tpl[i] == L'{') {
            for (const auto& v : vars) {
                size_t n = wcslen(v.first);
                if (tpl.compare(i, n, v.first) == 0) {
                    out += v.second;
                    i += n;
                    hit = true;
                    break;
                }
            }
        }
        if (!hit) out += tpl[i++];
    }
    return out;
}

std::wstring DefaultPrinter() {
    DWORD n = 0;
    GetDefaultPrinterW(nullptr, &n);
    if (!n) return L"";
    std::wstring s(n, L'\0');
    if (!GetDefaultPrinterW(s.data(), &n)) return L"";
    s.resize(wcslen(s.c_str()));
    return s;
}

// DEVMODE tiskárny s nastavenou orientací a jednou kopií (kopie tiskneme sami kvůli {stranka}).
std::vector<BYTE> PrinterDevMode(const std::wstring& name, int orient) {
    std::vector<BYTE> buf;
    if (name.empty()) return buf;
    std::wstring nm = name;
    HANDLE hp = nullptr;
    if (!OpenPrinterW(nm.data(), &hp, nullptr)) return buf;
    LONG sz = DocumentPropertiesW(nullptr, hp, nm.data(), nullptr, nullptr, 0);
    if (sz > 0) {
        buf.resize((size_t)sz);
        auto* dm = reinterpret_cast<DEVMODEW*>(buf.data());
        if (DocumentPropertiesW(nullptr, hp, nm.data(), dm, nullptr, DM_OUT_BUFFER) == IDOK) {
            dm->dmOrientation = (short)(orient == 1 ? DMORIENT_LANDSCAPE : DMORIENT_PORTRAIT);
            dm->dmCopies = 1;
            dm->dmFields |= DM_ORIENTATION | DM_COPIES;
            DocumentPropertiesW(nullptr, hp, nm.data(), dm, dm, DM_IN_BUFFER | DM_OUT_BUFFER);
        } else {
            buf.clear();
        }
    }
    ClosePrinter(hp);
    return buf;
}

bool QueryPrinterMetrics(const std::wstring& name, int orient, PageMetrics& m) {
    if (name.empty()) return false;
    std::vector<BYTE> dm = PrinterDevMode(name, orient);
    HDC ic = CreateICW(L"WINSPOOL", name.c_str(), nullptr, dm.empty() ? nullptr : reinterpret_cast<DEVMODEW*>(dm.data()));
    if (!ic) return false;
    m = MetricsFromDc(ic);
    DeleteDC(ic);
    return m.pageW > 0 && m.pageH > 0;
}

int ScreenDpi() { return (int)GetDpiForSystem(); }

bool PrintToDc(HDC dc, const Shot& s, const PrintOpts& o, int copies, const std::wstring& file, std::wstring& err) {
    const PageMetrics m = MetricsFromDc(dc);
    if (!(GetDeviceCaps(dc, RASTERCAPS) & RC_STRETCHDIB)) {
        err = T(L"Tiskárna neumí tisknout obrázky (StretchDIBits).");
        return false;
    }
    const PageLayout L = ComputeLayout(m, s.w, s.h, o, ScreenDpi(), !o.header.empty(), !o.footer.empty());
    // 24 bitů zdola nahoru: tento formát berou všechny ovladače tiskáren.
    const int stride = (s.w * 3 + 3) & ~3;
    std::vector<BYTE> bits;
    try {
        bits.resize((size_t)stride * s.h);
    } catch (const std::bad_alloc&) {
        err = T(L"Na tuto operaci nestačí paměť. Obrázek zůstává beze změny.");
        return false;
    }
    const DWORD* src = Px(s);
    for (int y = 0; y < s.h; ++y) {
        BYTE* d = bits.data() + (size_t)(s.h - 1 - y) * stride;
        const DWORD* r = src + (size_t)y * s.w;
        for (int x = 0; x < s.w; ++x) {
            DWORD v = r[x];
            d[x * 3] = (BYTE)(v & 0xFF);
            d[x * 3 + 1] = (BYTE)((v >> 8) & 0xFF);
            d[x * 3 + 2] = (BYTE)((v >> 16) & 0xFF);
        }
    }
    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof bi.bmiHeader;
    bi.bmiHeader.biWidth = s.w;
    bi.bmiHeader.biHeight = s.h;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 24;
    bi.bmiHeader.biCompression = BI_RGB;

    std::wstring doc = L"OKSnap: " + file;
    DOCINFOW di{ sizeof di };
    di.lpszDocName = doc.c_str();
    if (StartDocW(dc, &di) <= 0) {
        err = FormatW(T(L"Tisk nejde spustit (chyba %lu)."), GetLastError());
        return false;
    }
    HFONT font = CreateFontW(-MulDiv(9, m.dpiY, 72), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0,
                             DEFAULT_QUALITY, 0, L"Segoe UI");
    bool ok = true;
    const int iw = L.image.right - L.image.left, ih = L.image.bottom - L.image.top;
    for (int c = 1; c <= copies && ok; ++c) {
        if (StartPage(dc) <= 0) { ok = false; break; }
        SetStretchBltMode(dc, o.smooth ? HALFTONE : COLORONCOLOR);
        SetBrushOrgEx(dc, 0, 0, nullptr);
        if (StretchDIBits(dc, L.image.left, L.image.top, iw, ih, 0, 0, s.w, s.h, bits.data(), &bi, DIB_RGB_COLORS, SRCCOPY) == (int)GDI_ERROR)
            ok = false;
        HGDIOBJ of = SelectObject(dc, font);
        SetTextColor(dc, RGB(0, 0, 0));
        SetBkMode(dc, TRANSPARENT);
        const UINT tf = DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX;
        if (!o.header.empty()) {
            std::wstring t = ExpandVars(o.header, file, s.w, s.h, c, copies);
            RECT r = L.header;
            DrawTextW(dc, t.c_str(), (int)t.size(), &r, tf);
        }
        if (!o.footer.empty()) {
            std::wstring t = ExpandVars(o.footer, file, s.w, s.h, c, copies);
            RECT r = L.footer;
            DrawTextW(dc, t.c_str(), (int)t.size(), &r, tf);
        }
        SelectObject(dc, of);
        if (EndPage(dc) <= 0) ok = false;
    }
    DeleteObject(font);
    if (ok) {
        if (EndDoc(dc) <= 0) ok = false;
    } else {
        AbortDoc(dc);
    }
    if (!ok && err.empty()) err = FormatW(T(L"Tisk se nepodařil (chyba %lu)."), GetLastError());
    return ok;
}

// ---------------------------------------------------------------- společný dialog

constexpr UINT kOk = IDOK, kCancel = IDCANCEL;
constexpr int kFooterH = 64;   // DIP
const wchar_t kDlgClass[] = L"OKSnapImageDialog";

class Dialog {
public:
    virtual ~Dialog() {
        if (hwnd_) {   // Run neskončil řádně: okno nesmí přežít objekt (ukazatel v GWLP_USERDATA)
            SetWindowLongPtrW(hwnd_, GWLP_USERDATA, 0);
            if (owner_) EnableWindow(owner_, TRUE);
            DestroyWindow(hwnd_);
        }
        if (brField_) DeleteObject(brField_);
        if (brOff_) DeleteObject(brOff_);
    }
    bool Run(HWND owner, const std::wstring& title, int cw, int ch);

protected:
    struct EditF { UINT id; HWND h; RECT rc; bool numeric; int lo, hi; bool visible; };
    struct Label { RECT rc; std::wstring text; int px; int weight; bool muted; bool disabled; UINT flags; };
    struct Framed { UINT id; std::wstring caption; bool swatch; COLORREF color; };

    HWND hwnd_ = nullptr, owner_ = nullptr;
    int dpi_ = 96;
    RECT client_{};
    Widgets w_;
    std::vector<EditF> edits_;
    std::vector<Label> labels_;
    std::vector<Framed> framed_;
    std::vector<UINT> order_;
    UINT focusBtn_ = 0;
    bool cues_ = false, result_ = false, done_ = false, created_ = false;
    int suppress_ = 0;

    int S(int v) const { return Sx(v, dpi_); }

    void AddEdit(UINT id, bool numeric, int lo, int hi, const std::wstring& text, int limit) {
        HWND h = CreateWindowExW(0, L"EDIT", text.c_str(), WS_CHILD | WS_TABSTOP | ES_AUTOHSCROLL | (numeric ? ES_NUMBER : 0),
                                 0, 0, 10, 10, hwnd_, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(id)), GetModuleHandleW(nullptr), nullptr);
        SendMessageW(h, EM_SETLIMITTEXT, (WPARAM)limit, 0);
        UiThemeControl(h);
        edits_.push_back({ id, h, {}, numeric, lo, hi, false });
    }
    EditF* FindEdit(UINT id) {
        for (auto& e : edits_) if (e.id == id) return &e;
        return nullptr;
    }
    EditF* FindEdit(HWND h) {
        for (auto& e : edits_) if (e.h == h) return &e;
        return nullptr;
    }
    void PlaceEdit(UINT id, const RECT& frame) {
        EditF* e = FindEdit(id);
        if (!e) return;
        e->rc = frame;
        e->visible = true;
        int x = frame.left + S(10), y = frame.top + (frame.bottom - frame.top - editH_) / 2;
        MoveWindow(e->h, x, y, frame.right - S(8) - x, editH_, FALSE);
        order_.push_back(id);
    }
    std::wstring EditText(UINT id) {
        EditF* e = FindEdit(id);
        if (!e) return L"";
        int n = GetWindowTextLengthW(e->h);
        std::wstring s((size_t)n + 1, L'\0');
        GetWindowTextW(e->h, s.data(), n + 1);
        s.resize((size_t)n);
        return s;
    }
    void SetEditText(UINT id, const std::wstring& t) {
        EditF* e = FindEdit(id);
        if (!e) return;
        ++suppress_;
        SetWindowTextW(e->h, t.c_str());
        --suppress_;
    }
    // Číslo z pole; false, když je pole prázdné nebo mimo rozsah.
    bool EditInt(UINT id, int& v) {
        EditF* e = FindEdit(id);
        std::wstring t = EditText(id);
        if (!e || t.empty()) return false;
        wchar_t* end = nullptr;
        long n = wcstol(t.c_str(), &end, 10);
        if (!end || *end || n < e->lo || n > e->hi) return false;
        v = (int)n;
        return true;
    }
    void EnableEdit(UINT id, bool on) {
        if (EditF* e = FindEdit(id)) {
            if (!on && GetFocus() == e->h) SetFocus(hwnd_);
            EnableWindow(e->h, on);
        }
    }
    bool EditEnabled(const EditF& e) const { return IsWindowEnabled(e.h) != FALSE; }
    // Chybná hodnota: pípnout, označit pole a vrátit false.
    bool RejectEdit(UINT id) {
        MessageBeep(MB_ICONWARNING);
        if (EditF* e = FindEdit(id)) {
            SetFocus(e->h);
            SendMessageW(e->h, EM_SETSEL, 0, -1);
        }
        return false;
    }

    void AddLabel(RECT rc, const std::wstring& t, int px = 14, bool muted = false, int weight = FW_NORMAL,
                  UINT flags = DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS, bool disabled = false) {
        labels_.push_back({ rc, t, px, weight, muted, disabled, flags });
    }
    // Výška víceřádkového textu v dané šířce.
    int TextHeight(const std::wstring& t, int px, int width) {
        HDC dc = GetDC(hwnd_);
        HGDIOBJ of = SelectObject(dc, UiFont(px, FW_NORMAL, dpi_));
        RECT r{ 0, 0, width, 0 };
        DrawTextW(dc, t.c_str(), (int)t.size(), &r, DT_WORDBREAK | DT_CALCRECT | DT_NOPREFIX);
        SelectObject(dc, of);
        ReleaseDC(hwnd_, dc);
        return r.bottom;
    }
    void AddButton(const Btn& b) {
        w_.Add(b);
        if (b.kind != BtnKind::Separator && b.kind != BtnKind::Field) order_.push_back(b.id);
    }
    void AddDropdown(UINT id, RECT rc, const std::wstring& value, const std::wstring& tip) {
        Btn b;
        b.id = id;
        b.kind = BtnKind::Dropdown;
        b.hint = value;
        b.tip = tip;
        b.textPx = 14;
        b.rc = rc;
        AddButton(b);
    }
    void AddFramed(UINT id, RECT rc, const std::wstring& caption, bool swatch, COLORREF c, const std::wstring& tip) {
        Btn b;
        b.id = id;
        b.kind = BtnKind::Tool;
        b.tip = tip;
        b.rc = rc;
        AddButton(b);
        framed_.push_back({ id, caption, swatch, c });
    }
    void AddToggle(UINT id, int x, int y, const std::wstring& text, bool on) {
        Btn b;
        b.id = id;
        b.kind = BtnKind::Toggle;
        b.text = text;
        b.textPx = 14;
        b.on = on;
        HDC dc = GetDC(hwnd_);
        int wdt = MeasureBtnWidth(dc, b, dpi_);
        ReleaseDC(hwnd_, dc);
        b.rc = { x, y, x + wdt, y + S(32) };
        AddButton(b);
    }
    void AddFooter(const std::wstring& okText, const wchar_t* okIcon) {
        int y = client_.bottom - S(16) - S(32), r = client_.right - S(20);
        Btn ok;
        ok.id = kOk;
        ok.kind = BtnKind::Primary;
        ok.icon = okIcon;
        ok.text = okText;
        ok.rc = { r - S(120) - S(8) - S(132), y, r - S(120) - S(8), y + S(32) };
        AddButton(ok);
        AddFramed(kCancel, { r - S(120), y, r, y + S(32) }, T(L"Zrušit"), false, 0, L"");
    }
    // Rozbalovací výběr pod tlačítkem; vrací index nebo -1.
    int Choose(UINT id, const std::vector<std::wstring>& items, int cur) {
        Btn* b = w_.Find(id);
        if (!b) return -1;
        HMENU m = CreatePopupMenu();
        for (size_t i = 0; i < items.size(); ++i)
            AppendMenuW(m, MF_STRING | ((int)i == cur ? MF_CHECKED : 0), i + 1, items[i].c_str());
        RECT rc = b->rc;
        MapWindowPoints(hwnd_, nullptr, reinterpret_cast<POINT*>(&rc), 2);
        TPMPARAMS tp{ sizeof tp };
        tp.rcExclude = rc;
        int r = (int)TrackPopupMenuEx(m, TPM_RETURNCMD | TPM_LEFTALIGN | TPM_TOPALIGN | TPM_VERTICAL | TPM_NONOTIFY,
                                      rc.left, rc.bottom, hwnd_, &tp);
        DestroyMenu(m);
        return r - 1;
    }
    bool PickColor(COLORREF& c) {
        static COLORREF custom[16] = { RGB(255, 255, 255), RGB(255, 255, 255), RGB(255, 255, 255), RGB(255, 255, 255),
                                       RGB(255, 255, 255), RGB(255, 255, 255), RGB(255, 255, 255), RGB(255, 255, 255),
                                       RGB(255, 255, 255), RGB(255, 255, 255), RGB(255, 255, 255), RGB(255, 255, 255),
                                       RGB(255, 255, 255), RGB(255, 255, 255), RGB(255, 255, 255), RGB(255, 255, 255) };
        CHOOSECOLORW cc{ sizeof cc };
        cc.hwndOwner = hwnd_;
        cc.rgbResult = c;
        cc.lpCustColors = custom;
        cc.Flags = CC_RGBINIT | CC_FULLOPEN | CC_ANYCOLOR;
        if (!ChooseColorW(&cc)) return false;
        c = cc.rgbResult;
        return true;
    }
    void Relayout() {
        if (!created_) return;
        GetClientRect(hwnd_, &client_);
        w_.Clear();
        labels_.clear();
        framed_.clear();
        order_.clear();
        for (auto& e : edits_) e.visible = false;
        Layout();
        for (auto& e : edits_) {
            if (!e.visible && GetFocus() == e.h) SetFocus(hwnd_);
            ShowWindow(e.h, e.visible ? SW_SHOWNA : SW_HIDE);
        }
        if (focusBtn_ && std::find(order_.begin(), order_.end(), focusBtn_) == order_.end()) focusBtn_ = 0;
        w_.SyncTooltips();
        InvalidateRect(hwnd_, nullptr, FALSE);
    }
    void InvalidateRc(const RECT& r) { InvalidateRect(hwnd_, &r, FALSE); }

    virtual void CreateControls() {}
    virtual void Layout() = 0;
    virtual void PaintBody(HDC) {}
    virtual void OnButton(UINT) {}
    virtual void OnEdit(UINT) {}
    virtual bool OnOk() { return true; }
    virtual bool OnMouse(UINT, int, int) { return false; }
    virtual bool OnSetCursor(int, int) { return false; }
    // Vlastní zprávy WM_APP a vyšší (např. výsledek kontroly nové verze); true = zpracováno.
    virtual bool OnAppMessage(UINT, WPARAM, LPARAM) { return false; }

private:
    HBRUSH brField_ = nullptr, brOff_ = nullptr;
    COLORREF brFieldC_ = CLR_INVALID, brOffC_ = CLR_INVALID;
    HWND lastEdit_ = nullptr;
    int editH_ = 20;

    static LRESULT CALLBACK Proc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
        Dialog* d = reinterpret_cast<Dialog*>(GetWindowLongPtrW(h, GWLP_USERDATA));
        if (m == WM_NCCREATE) {
            d = static_cast<Dialog*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
            d->hwnd_ = h;
            SetWindowLongPtrW(h, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(d));
        }
        if (!d) return DefWindowProcW(h, m, wp, lp);
        try {
            return d->Handle(m, wp, lp);
        } catch (const std::bad_alloc&) {
            ReportNoMemory(h);
            return 0;
        }
    }

    COLORREF OffFieldColor() const { return Blend(Pal().field, Pal().bg, 0.6); }

    HBRUSH FieldBrush(bool enabled) {
        COLORREF c = enabled ? Pal().field : OffFieldColor();
        HBRUSH& br = enabled ? brField_ : brOff_;
        COLORREF& bc = enabled ? brFieldC_ : brOffC_;
        if (!br || bc != c) {
            if (br) DeleteObject(br);
            br = CreateSolidBrush(c);
            bc = c;
        }
        return br;
    }

    void ApplyFonts() {
        HFONT f = UiFont(14, FW_NORMAL, dpi_);
        HDC dc = GetDC(hwnd_);
        HGDIOBJ of = SelectObject(dc, f);
        TEXTMETRICW tm{};
        GetTextMetricsW(dc, &tm);
        SelectObject(dc, of);
        ReleaseDC(hwnd_, dc);
        editH_ = tm.tmHeight + S(2);
        for (auto& e : edits_) {
            SendMessageW(e.h, WM_SETFONT, (WPARAM)f, FALSE);
            SendMessageW(e.h, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN, 0);
        }
    }

    void Activate(UINT id) {
        if (id == kOk) {
            if (OnOk()) { result_ = true; done_ = true; }
        } else if (id == kCancel) {
            done_ = true;
        } else {
            OnButton(id);
        }
    }

    bool Focusable(UINT id) {
        if (EditF* e = FindEdit(id)) return e->visible && EditEnabled(*e);
        Btn* b = w_.Find(id);
        return b && !b->disabled;
    }

    void FocusItem(UINT id) {
        if (EditF* e = FindEdit(id)) {
            focusBtn_ = 0;
            SetFocus(e->h);
            SendMessageW(e->h, EM_SETSEL, 0, -1);
        } else {
            focusBtn_ = id;
            SetFocus(hwnd_);
        }
        InvalidateRect(hwnd_, nullptr, FALSE);
    }

    void MoveFocus(bool back) {
        if (order_.empty()) return;
        cues_ = true;
        int n = (int)order_.size(), cur = -1;
        HWND f = GetFocus();
        for (int i = 0; i < n; ++i) {
            EditF* e = FindEdit(order_[i]);
            if ((e && e->h == f) || (!e && f == hwnd_ && order_[i] == focusBtn_)) { cur = i; break; }
        }
        for (int step = 1; step <= n; ++step) {
            int i = cur < 0 ? (back ? n - step : step - 1) : ((cur + (back ? -step : step)) % n + n) % n;
            if (Focusable(order_[i])) { FocusItem(order_[i]); return; }
        }
    }

    bool Key(const MSG& m) {
        if (m.message != WM_KEYDOWN) return false;
        const bool onDialog = GetFocus() == hwnd_;
        switch (m.wParam) {
        case VK_TAB:
            MoveFocus(GetKeyState(VK_SHIFT) < 0);
            return true;
        case VK_ESCAPE:
            done_ = true;
            return true;
        case VK_RETURN: {
            // Enter spustí tlačítko s fokusem; u výběru a přepínače (jako u pole) potvrdí dialog.
            Btn* b = onDialog && focusBtn_ ? w_.Find(focusBtn_) : nullptr;
            bool push = b && b->kind != BtnKind::Dropdown && b->kind != BtnKind::Toggle;
            Activate(push ? focusBtn_ : kOk);
            return true;
        }
        case VK_SPACE:
        case VK_F4:   // F4 otevře výběr jako u rozbalovacího seznamu
            if (onDialog && focusBtn_) {
                Btn* b = w_.Find(focusBtn_);
                if (m.wParam == VK_SPACE || (b && b->kind == BtnKind::Dropdown)) Activate(focusBtn_);
                return true;
            }
            return false;
        case VK_UP:
        case VK_DOWN: {
            EditF* e = FindEdit(m.hwnd);
            if (!e || !e->numeric) return false;
            int v = e->lo;
            EditInt(e->id, v);
            int step = GetKeyState(VK_SHIFT) < 0 ? 10 : 1;
            v = std::clamp(v + (m.wParam == VK_UP ? step : -step), e->lo, e->hi);
            SetWindowTextW(e->h, std::to_wstring(v).c_str());   // vyvolá EN_CHANGE
            SendMessageW(e->h, EM_SETSEL, 0, -1);
            return true;
        }
        }
        return false;
    }

    void Paint(HDC dc) {
        const Palette& P = Pal();
        FillRect2(dc, client_, P.bg);
        PaintBody(dc);
        RECT fl{ 0, client_.bottom - S(kFooterH), client_.right, client_.bottom - S(kFooterH) + std::max(1, S(1)) };
        FillRect2(dc, fl, P.line);
        for (const auto& l : labels_) {
            COLORREF c = l.disabled ? P.disabled : (l.muted ? P.muted : P.text);
            DrawTextIn(dc, UiFont(l.px, l.weight, dpi_), c, l.text, l.rc, l.flags);
        }
        const float rad = (float)S(4);
        HWND focus = GetFocus();
        for (const auto& e : edits_) {
            if (!e.visible) continue;
            bool en = EditEnabled(e), foc = focus == e.h;
            FillRound(dc, e.rc, rad, en ? P.field : OffFieldColor());
            StrokeRound(dc, e.rc, rad, P.fieldLine, (float)S(1));
            if (en) {
                int t = foc ? S(2) : std::max(1, S(1));
                RECT bl{ e.rc.left + S(3), e.rc.bottom - t, e.rc.right - S(3), e.rc.bottom };
                FillRect2(dc, bl, foc ? P.accent : P.fieldBottom);
            }
        }
        for (const auto& f : framed_) {
            if (Btn* b = w_.Find(f.id)) FillRound(dc, b->rc, rad, P.field);
        }
        w_.Paint(dc, dpi_, client_);
        for (const auto& f : framed_) {
            Btn* b = w_.Find(f.id);
            if (!b) continue;
            RECT r = b->rc;
            StrokeRound(dc, r, rad, P.fieldLine, (float)S(1));
            HFONT font = UiFont(14, FW_NORMAL, dpi_);
            if (f.swatch) {
                int q = S(18), cy = (r.top + r.bottom) / 2;
                RECT sq{ r.right - S(8) - q, cy - q / 2, r.right - S(8), cy - q / 2 + q };
                FillRound(dc, sq, (float)S(3), f.color);
                StrokeRound(dc, sq, (float)S(3), P.fieldBottom, (float)S(1));
                RECT tr{ r.left + S(10), r.top, sq.left - S(8), r.bottom };
                DrawTextIn(dc, font, P.text, f.caption, tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
            } else {
                DrawTextIn(dc, font, P.text, f.caption, r, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            }
        }
        if (cues_ && focusBtn_ && focus == hwnd_) {
            if (Btn* b = w_.Find(focusBtn_)) {
                RECT r = b->rc;
                InflateRect(&r, S(3), S(3));
                StrokeRound(dc, r, (float)S(7), P.text, (float)S(2));
            }
        }
    }

    LRESULT Handle(UINT m, WPARAM wp, LPARAM lp) {
        if (m >= WM_APP && m <= 0xBFFF && OnAppMessage(m, wp, lp)) return 0;
        switch (m) {
        case WM_CREATE:
            dpi_ = (int)GetDpiForWindow(hwnd_);
            UiApplyWindowTheme(hwnd_);
            w_.Attach(hwnd_);
            CreateControls();
            ApplyFonts();
            created_ = true;
            Relayout();
            return 0;
        case WM_SIZE:
            Relayout();
            return 0;
        case WM_DPICHANGED: {
            dpi_ = HIWORD(wp);
            ApplyFonts();
            const RECT* r = reinterpret_cast<const RECT*>(lp);
            SetWindowPos(hwnd_, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top, SWP_NOZORDER | SWP_NOACTIVATE);
            Relayout();
            return 0;
        }
        case WM_SETTINGCHANGE:
            if (lp && lstrcmpiW(reinterpret_cast<LPCWSTR>(lp), L"ImmersiveColorSet") == 0) {
                UiSetThemeMode(g_cfg.themeMode);
                UiApplyWindowTheme(hwnd_);
                for (auto& e : edits_) UiThemeControl(e.h);
                w_.SyncTooltips();
                RedrawWindow(hwnd_, nullptr, nullptr, RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN);
            }
            return 0;
        case WM_ERASEBKGND:
            return 1;
        case WM_PAINT: {
            PAINTSTRUCT ps;
            HDC dc = BeginPaint(hwnd_, &ps);
            RECT rc = client_;
            HDC mem = CreateCompatibleDC(dc);
            HBITMAP bb = CreateCompatibleBitmap(dc, std::max(1L, rc.right), std::max(1L, rc.bottom));
            HGDIOBJ ob = SelectObject(mem, bb);
            Paint(mem);
            BitBlt(dc, ps.rcPaint.left, ps.rcPaint.top, ps.rcPaint.right - ps.rcPaint.left, ps.rcPaint.bottom - ps.rcPaint.top,
                   mem, ps.rcPaint.left, ps.rcPaint.top, SRCCOPY);
            SelectObject(mem, ob);
            DeleteObject(bb);
            DeleteDC(mem);
            EndPaint(hwnd_, &ps);
            return 0;
        }
        case WM_PRINTCLIENT:   // PrintWindow, náhledy oken a testy
            Paint(reinterpret_cast<HDC>(wp));
            return 0;
        case WM_CTLCOLOREDIT:
        case WM_CTLCOLORSTATIC: {
            HDC dc = reinterpret_cast<HDC>(wp);
            bool en = IsWindowEnabled(reinterpret_cast<HWND>(lp)) != FALSE;
            SetTextColor(dc, en ? Pal().text : Pal().disabled);
            SetBkColor(dc, en ? Pal().field : OffFieldColor());
            return reinterpret_cast<LRESULT>(FieldBrush(en));
        }
        case WM_COMMAND:
            if (lp) {
                UINT id = LOWORD(wp), code = HIWORD(wp);
                EditF* e = FindEdit(id);
                if (e && code == EN_CHANGE && !suppress_) OnEdit(id);
                if (e && (code == EN_SETFOCUS || code == EN_KILLFOCUS)) {
                    if (code == EN_SETFOCUS) {
                        focusBtn_ = 0;
                        lastEdit_ = e->h;
                        InvalidateRect(hwnd_, nullptr, FALSE);
                    }
                    RECT r = e->rc;
                    InflateRect(&r, S(4), S(4));
                    InvalidateRc(r);
                }
            }
            return 0;
        case WM_ACTIVATE:
            if (LOWORD(wp) != WA_INACTIVE) {
                if (lastEdit_ && IsWindowVisible(lastEdit_) && IsWindowEnabled(lastEdit_) && !focusBtn_) SetFocus(lastEdit_);
                else SetFocus(hwnd_);
                return 0;
            }
            break;
        case WM_SETCURSOR:
            if (LOWORD(lp) == HTCLIENT) {
                POINT pt;
                GetCursorPos(&pt);
                ScreenToClient(hwnd_, &pt);
                if (OnSetCursor(pt.x, pt.y)) return TRUE;
            }
            break;
        case WM_MOUSEMOVE: {
            int x = (short)LOWORD(lp), y = (short)HIWORD(lp);
            OnMouse(m, x, y);
            w_.OnMouseMove(x, y);
            return 0;
        }
        case WM_MOUSELEAVE:
            w_.OnMouseLeave();
            return 0;
        case WM_LBUTTONDOWN: {
            int x = (short)LOWORD(lp), y = (short)HIWORD(lp);
            if (OnMouse(m, x, y)) return 0;
            if (w_.HitTest(x, y) >= 0) {
                SetFocus(hwnd_);
                lastEdit_ = nullptr;
            }
            w_.OnLButtonDown(x, y);
            SetCapture(hwnd_);
            return 0;
        }
        case WM_LBUTTONUP: {
            int x = (short)LOWORD(lp), y = (short)HIWORD(lp);
            if (OnMouse(m, x, y)) return 0;
            if (GetCapture() == hwnd_) ReleaseCapture();
            UINT id = w_.OnLButtonUp(x, y);
            if (id) {
                focusBtn_ = id;
                cues_ = false;
                Activate(id);
            }
            return 0;
        }
        case WM_CLOSE:
            done_ = true;
            return 0;
        case WM_DESTROY:
            done_ = true;
            return 0;
        case WM_NCDESTROY:
            SetWindowLongPtrW(hwnd_, GWLP_USERDATA, 0);
            hwnd_ = nullptr;
            return 0;
        }
        return DefWindowProcW(hwnd_, m, wp, lp);
    }
};

bool Dialog::Run(HWND owner, const std::wstring& title, int cw, int ch) {
    HINSTANCE inst = GetModuleHandleW(nullptr);
    static bool registered = false;
    if (!registered) {
        WNDCLASSEXW wc{ sizeof wc };
        wc.lpfnWndProc = Proc;
        wc.hInstance = inst;
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.lpszClassName = kDlgClass;
        registered = RegisterClassExW(&wc) != 0;
        if (!registered) return false;
    }
    owner_ = owner ? GetAncestor(owner, GA_ROOT) : nullptr;
    const DWORD style = WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_CLIPCHILDREN, ex = WS_EX_DLGMODALFRAME;
    int dpi = owner_ ? (int)GetDpiForWindow(owner_) : (int)GetDpiForSystem();
    HMONITOR mon = owner_ ? MonitorFromWindow(owner_, MONITOR_DEFAULTTONEAREST) : MonitorFromPoint(POINT{ 0, 0 }, MONITOR_DEFAULTTOPRIMARY);
    MONITORINFO mi{ sizeof mi };
    GetMonitorInfoW(mon, &mi);
    auto place = [&](int d, RECT& out) {
        RECT r{ 0, 0, Sx(cw, d), Sx(ch, d) };
        AdjustWindowRectExForDpi(&r, style, FALSE, ex, (UINT)d);
        int ww = r.right - r.left, wh = r.bottom - r.top;
        RECT around = mi.rcWork;
        if (owner_ && IsWindowVisible(owner_) && !IsIconic(owner_)) GetWindowRect(owner_, &around);
        int x = (around.left + around.right - ww) / 2, y = (around.top + around.bottom - wh) / 2;
        x = std::clamp(x, (int)mi.rcWork.left, std::max((int)mi.rcWork.left, (int)mi.rcWork.right - ww));
        y = std::clamp(y, (int)mi.rcWork.top, std::max((int)mi.rcWork.top, (int)mi.rcWork.bottom - wh));
        out = { x, y, x + ww, y + wh };
    };
    RECT wr;
    place(dpi, wr);
    CreateWindowExW(ex, kDlgClass, title.c_str(), style, wr.left, wr.top, wr.right - wr.left, wr.bottom - wr.top,
                    owner_, nullptr, inst, this);
    if (!hwnd_) return false;
    if (dpi_ != dpi) {   // okno vzniklo na monitoru s jiným DPI
        place(dpi_, wr);
        SetWindowPos(hwnd_, nullptr, wr.left, wr.top, wr.right - wr.left, wr.bottom - wr.top, SWP_NOZORDER | SWP_NOACTIVATE);
    }
    if (owner_) EnableWindow(owner_, FALSE);
    ShowWindow(hwnd_, SW_SHOW);
    if (!order_.empty()) {
        if (EditF* e = FindEdit(order_[0])) { SetFocus(e->h); SendMessageW(e->h, EM_SETSEL, 0, -1); }
        else { focusBtn_ = order_[0]; SetFocus(hwnd_); }
    }
    bool quit = false;
    WPARAM quitCode = 0;
    MSG msg;
    while (!done_) {
        BOOL g = GetMessageW(&msg, nullptr, 0, 0);
        if (g == 0) { quit = true; quitCode = msg.wParam; break; }
        if (g == -1) break;
        try {
            if (hwnd_ && (msg.hwnd == hwnd_ || IsChild(hwnd_, msg.hwnd)) && Key(msg)) continue;
        } catch (const std::bad_alloc&) {   // Enter nebo mezerník spustí OK mimo Proc (např. rámeček velkého obrázku)
            ReportNoMemory(hwnd_);
            continue;
        }
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    if (owner_) EnableWindow(owner_, TRUE);
    if (hwnd_) DestroyWindow(hwnd_);
    if (owner_) SetForegroundWindow(owner_);
    if (quit) PostQuitMessage((int)quitCode);
    return result_;
}

// Rozvržení pravého panelu: popisek vlevo, ovládací prvek vpravo, řádek 40 DIP.
struct PanelGrid {
    int lx, cx, cr, y;
};

void DrawPreviewFrame(HDC dc, const RECT& r) {
    // 1px obrys snímku: černá 10 % ve světlém, bílá 10 % v tmavém režimu.
    const Palette& P = Pal();
    COLORREF c = Blend(P.canvas, UiIsDark() ? RGB(255, 255, 255) : RGB(0, 0, 0), 0.1);
    RECT t{ r.left - 1, r.top - 1, r.right + 1, r.top };
    RECT b{ r.left - 1, r.bottom, r.right + 1, r.bottom + 1 };
    RECT l{ r.left - 1, r.top, r.left, r.bottom };
    RECT rr{ r.right, r.top, r.right + 1, r.bottom };
    FillRect2(dc, t, c);
    FillRect2(dc, b, c);
    FillRect2(dc, l, c);
    FillRect2(dc, rr, c);
}

// ---------------------------------------------------------------- dialog Rámeček

class FrameDlg : public Dialog {
public:
    explicit FrameDlg(Shot& s) : s_(s), o_(LoadFrameOpts()) {}

private:
    enum : UINT { kType = 100, kC1, kC2, kWidth, kBevel };
    Shot& s_;
    FrameOpts o_;
    Shot thumb_;
    RECT pv_{}, img_{};
    SIZE pvSize_{};

    static const wchar_t* TypeName(int t) {
        static const wchar_t* n[] = { T(L"Jednoduchý"), T(L"Stínovaný"), T(L"Tlačítko") };
        return n[std::clamp(t, 0, 2)];
    }

    void CreateControls() override { AddEdit(kWidth, true, 1, kMaxFrame, std::to_wstring(o_.width[o_.type]), 3); }

    void Rebuild() {
        Shot f = ApplyFrame(s_, o_);
        RECT a = pv_;
        InflateRect(&a, -S(16), -S(16));
        double k = FitScale(f.w, f.h, a.right - a.left, a.bottom - a.top);
        int tw = std::max(1, (int)std::lround(f.w * k)), th = std::max(1, (int)std::lround(f.h * k));
        thumb_ = (tw == f.w && th == f.h) ? std::move(f) : ScaleShot(f, tw, th, k < 1);
        int x = (a.left + a.right - tw) / 2, y = (a.top + a.bottom - th) / 2;
        img_ = { x, y, x + tw, y + th };
        InvalidateRc(pv_);
    }

    void Layout() override {
        const int panelW = S(330);
        const int px = client_.right - panelW;
        pv_ = { S(16), S(16), px - S(4), client_.bottom - S(kFooterH) - S(16) };
        PanelGrid g{ px + S(12), px + S(12) + S(104), client_.right - S(20), S(16) };
        AddLabel({ g.lx, g.y, g.cr, g.y + S(32) }, T(L"Rámeček"), 20, false, FW_SEMIBOLD);
        g.y += S(48);
        auto row = [&](const wchar_t* label) { AddLabel({ g.lx, g.y, g.cx - S(8), g.y + S(32) }, label); };
        row(T(L"Typ"));
        AddDropdown(kType, { g.cx, g.y, g.cr, g.y + S(32) }, TypeName(o_.type), T(L"Typ rámečku"));
        g.y += S(40);
        const int t = o_.type;
        static const wchar_t* names[3][2] = { { T(L"Barva"), L"" }, { T(L"Z barvy"), T(L"Do barvy") }, { T(L"Vlevo nahoře"), T(L"Vpravo dole") } };
        for (int i = 0; i < (t == 0 ? 1 : 2); ++i) {
            row(names[t][i]);
            std::wstring tip = std::wstring(names[t][i]) + T(L": vybrat barvu");
            AddFramed(i == 0 ? kC1 : kC2, { g.cx, g.y, g.cr, g.y + S(32) }, Hex(o_.c[t][i]), true, o_.c[t][i], tip);
            g.y += S(40);
        }
        row(T(L"Šířka"));
        PlaceEdit(kWidth, { g.cx, g.y, g.cx + S(88), g.y + S(32) });
        AddLabel({ g.cx + S(96), g.y, g.cr, g.y + S(32) }, L"px", 14, true);
        g.y += S(40);
        if (t == 2) {
            AddToggle(kBevel, g.cx - S(10), g.y, T(L"3D efekt"), o_.bevel);
            g.y += S(40);
        }
        g.y += S(8);
        int b = std::clamp(o_.width[t], 1, kMaxFrame);
        AddLabel({ g.lx, g.y, g.cr, g.y + S(20) }, FormatW(T(L"Nový rozměr: %d × %d px"), s_.w + 2 * b, s_.h + 2 * b), 13, true);
        AddFooter(T(L"Použít"), Ico::Check);
        SIZE sz{ pv_.right - pv_.left, pv_.bottom - pv_.top };
        if (sz.cx != pvSize_.cx || sz.cy != pvSize_.cy) {
            pvSize_ = sz;
            Rebuild();
        }
    }

    void PaintBody(HDC dc) override {
        FillRound(dc, pv_, (float)S(8), Pal().canvas);
        BlitShot(dc, thumb_, img_.left, img_.top);
        DrawPreviewFrame(dc, img_);
    }

    void Changed() {
        Rebuild();
        Relayout();
    }

    void OnButton(UINT id) override {
        const int t = o_.type;
        switch (id) {
        case kType: {
            int r = Choose(kType, { TypeName(0), TypeName(1), TypeName(2) }, t);
            if (r >= 0 && r != t) {
                o_.type = r;
                SetEditText(kWidth, std::to_wstring(o_.width[r]));
                Changed();
            }
            break;
        }
        case kC1:
        case kC2:
            if (PickColor(o_.c[t][id == kC1 ? 0 : 1])) Changed();
            break;
        case kBevel:
            o_.bevel = !o_.bevel;
            Changed();
            break;
        }
    }

    void OnEdit(UINT id) override {
        int v = 0;
        if (id == kWidth && EditInt(kWidth, v) && v != o_.width[o_.type]) {
            o_.width[o_.type] = v;
            Changed();
        }
    }

    bool OnOk() override {
        int v = 0;
        if (!EditInt(kWidth, v)) return RejectEdit(kWidth);
        o_.width[o_.type] = v;
        Shot r = ApplyFrame(s_, o_);
        if (r.empty()) return false;
        s_ = std::move(r);
        SaveFrameOpts(o_);
        return true;
    }
};

// ---------------------------------------------------------------- dialog Kurzor

class CursorDlg : public Dialog {
public:
    explicit CursorDlg(Shot& s) : s_(s) {
        kind_ = std::clamp(IniInt(L"Cursor", L"Type", 0), 0, kCursorCount - 1);
        sizeSel_ = std::clamp(IniInt(L"Cursor", L"Size", 0), 0, 3);
        x_ = s.w / 2;
        y_ = s.h / 2;
    }

private:
    enum : UINT { kKind = 100, kSize, kX, kY };
    Shot& s_;
    int kind_ = 0, sizeSel_ = 0, x_ = 0, y_ = 0;
    Shot base_, comp_;
    double k_ = 1;
    RECT pv_{}, img_{};
    SIZE pvSize_{};
    bool drag_ = false;

    static std::wstring SizeName(int sel) {
        if (sel == 0) return FormatW(T(L"Podle systému (%d px)"), SystemCursorSize());
        return FormatW(L"%d px", CursorSizeFor(sel));
    }

    void CreateControls() override {
        AddEdit(kX, true, 0, std::max(0, s_.w - 1), std::to_wstring(x_), 6);
        AddEdit(kY, true, 0, std::max(0, s_.h - 1), std::to_wstring(y_), 6);
    }

    void RebuildBase() {
        RECT a = pv_;
        InflateRect(&a, -S(16), -S(16));
        k_ = FitScale(s_.w, s_.h, a.right - a.left, a.bottom - a.top);
        int tw = std::max(1, (int)std::lround(s_.w * k_)), th = std::max(1, (int)std::lround(s_.h * k_));
        base_ = (tw == s_.w && th == s_.h) ? s_ : ScaleShot(s_, tw, th, k_ < 1);
        int x = (a.left + a.right - tw) / 2, y = (a.top + a.bottom - th) / 2;
        img_ = { x, y, x + tw, y + th };
        Recompose();
    }

    void Recompose() {
        comp_ = base_;
        int sz = std::max(2, (int)std::lround(CursorSizeFor(sizeSel_) * k_));
        int px = (int)((x_ + 0.5) * k_), py = (int)((y_ + 0.5) * k_);
        CompositeCursor(comp_, kind_, sz, px, py);
        InvalidateRc(pv_);
    }

    void Layout() override {
        const int panelW = S(360);
        const int px = client_.right - panelW;
        pv_ = { S(16), S(16), px - S(4), client_.bottom - S(kFooterH) - S(16) };
        PanelGrid g{ px + S(12), px + S(12) + S(88), client_.right - S(20), S(16) };
        AddLabel({ g.lx, g.y, g.cr, g.y + S(32) }, T(L"Přidat kurzor"), 20, false, FW_SEMIBOLD);
        g.y += S(48);
        auto row = [&](const wchar_t* label) { AddLabel({ g.lx, g.y, g.cx - S(8), g.y + S(32) }, label); };
        row(T(L"Kurzor"));
        AddDropdown(kKind, { g.cx, g.y, g.cr, g.y + S(32) }, T(kCursors[kind_].name), T(L"Typ kurzoru"));
        g.y += S(40);
        row(T(L"Velikost"));
        AddDropdown(kSize, { g.cx, g.y, g.cr, g.y + S(32) }, SizeName(sizeSel_), T(L"Velikost kurzoru"));
        g.y += S(40);
        row(T(L"Pozice X"));
        PlaceEdit(kX, { g.cx, g.y, g.cx + S(88), g.y + S(32) });
        AddLabel({ g.cx + S(104), g.y, g.cx + S(124), g.y + S(32) }, L"Y");
        PlaceEdit(kY, { g.cx + S(124), g.y, g.cx + S(212), g.y + S(32) });
        g.y += S(48);
        std::wstring hint = T(L"Klepnutím nebo tažením v náhledu umístíte hrot kurzoru. Přesnou pozici zadáte v polích X a Y.");
        int hh = TextHeight(hint, 13, g.cr - g.lx);
        AddLabel({ g.lx, g.y, g.cr, g.y + hh }, hint, 13, true, FW_NORMAL, DT_LEFT | DT_TOP | DT_WORDBREAK);
        AddFooter(T(L"Přidat"), Ico::Check);
        SIZE sz{ pv_.right - pv_.left, pv_.bottom - pv_.top };
        if (sz.cx != pvSize_.cx || sz.cy != pvSize_.cy) {
            pvSize_ = sz;
            RebuildBase();
        }
    }

    void PaintBody(HDC dc) override {
        FillRound(dc, pv_, (float)S(8), Pal().canvas);
        BlitShot(dc, comp_, img_.left, img_.top);
        DrawPreviewFrame(dc, img_);
    }

    void SetFromPoint(int mx, int my) {
        int x = (int)std::floor((mx - img_.left) / k_), y = (int)std::floor((my - img_.top) / k_);
        x = std::clamp(x, 0, s_.w - 1);
        y = std::clamp(y, 0, s_.h - 1);
        if (x == x_ && y == y_) return;
        x_ = x;
        y_ = y;
        SetEditText(kX, std::to_wstring(x_));
        SetEditText(kY, std::to_wstring(y_));
        Recompose();
    }

    bool OnMouse(UINT m, int x, int y) override {
        POINT pt{ x, y };
        switch (m) {
        case WM_LBUTTONDOWN:
            if (!PtInRect(&img_, pt)) return false;
            drag_ = true;
            SetCapture(hwnd_);
            SetFromPoint(x, y);
            return true;
        case WM_MOUSEMOVE:
            if (drag_) SetFromPoint(x, y);
            return drag_;
        case WM_LBUTTONUP:
            if (!drag_) return false;
            drag_ = false;
            ReleaseCapture();
            return true;
        }
        return false;
    }

    bool OnSetCursor(int x, int y) override {
        POINT pt{ x, y };
        if (!PtInRect(&img_, pt)) return false;
        SetCursor(LoadCursorW(nullptr, IDC_CROSS));
        return true;
    }

    void OnButton(UINT id) override {
        if (id == kKind) {
            std::vector<std::wstring> items;
            for (const auto& c : kCursors) items.push_back(T(c.name));
            int r = Choose(kKind, items, kind_);
            if (r >= 0 && r != kind_) { kind_ = r; Recompose(); Relayout(); }
        } else if (id == kSize) {
            int r = Choose(kSize, { SizeName(0), SizeName(1), SizeName(2), SizeName(3) }, sizeSel_);
            if (r >= 0 && r != sizeSel_) { sizeSel_ = r; Recompose(); Relayout(); }
        }
    }

    void OnEdit(UINT id) override {
        int v = 0;
        if (!EditInt(id, v)) return;
        if (id == kX && v != x_) { x_ = v; Recompose(); }
        if (id == kY && v != y_) { y_ = v; Recompose(); }
    }

    bool OnOk() override {
        int x = 0, y = 0;
        if (!EditInt(kX, x)) return RejectEdit(kX);
        if (!EditInt(kY, y)) return RejectEdit(kY);
        CompositeCursor(s_, kind_, CursorSizeFor(sizeSel_), x, y);
        EnsureIni();
        IniPut(L"Cursor", L"Type", kind_);
        IniPut(L"Cursor", L"Size", sizeSel_);
        return true;
    }
};

// ---------------------------------------------------------------- dialog Tisk

class PrintOptionsDlg : public Dialog {
public:
    PrintOptionsDlg(const Shot& s, const PrintOpts& o, const std::wstring& file) : s_(s), o_(o), file_(file) {
        printer_ = DefaultPrinter();
    }
    const PrintOpts& Opts() const { return o_; }

private:
    enum : UINT { kCopies = 100, kOrient, kPos, kSize, kScale, kSmooth, kHeader, kFooter };
    const Shot& s_;
    PrintOpts o_;
    std::wstring file_, printer_;
    PageMetrics pm_[2];
    bool havePm_[2] = { false, false };
    RECT pv_{};
    Shot thumb_;

    const PageMetrics& Metrics(int orient) {
        if (!havePm_[orient]) {
            if (!QueryPrinterMetrics(printer_, orient, pm_[orient])) pm_[orient] = A4Metrics(orient);
            havePm_[orient] = true;
        }
        return pm_[orient];
    }

    void CreateControls() override {
        AddEdit(kCopies, true, 1, 99, std::to_wstring(o_.copies), 2);
        AddEdit(kScale, true, 1, 1000, std::to_wstring(o_.scale), 4);
        AddEdit(kHeader, false, 0, 0, o_.header, 200);
        AddEdit(kFooter, false, 0, 0, o_.footer, 200);
    }

    void Layout() override {
        const int panelW = S(380);
        const int px = client_.right - panelW;
        pv_ = { S(16), S(16), px - S(4), client_.bottom - S(kFooterH) - S(16) };
        PanelGrid g{ px + S(12), px + S(12) + S(96), client_.right - S(20), S(16) };
        AddLabel({ g.lx, g.y, g.cr, g.y + S(32) }, T(L"Tisk"), 20, false, FW_SEMIBOLD);
        g.y += S(40);
        AddLabel({ g.lx, g.y, g.cr, g.y + S(20) },
                 printer_.empty() ? std::wstring(T(L"Výchozí tiskárna není nastavená")) : T(L"Výchozí tiskárna: ") + printer_, 13, true);
        g.y += S(28);
        auto row = [&](const wchar_t* label, bool disabled = false) {
            AddLabel({ g.lx, g.y, g.cx - S(8), g.y + S(32) }, label, 14, false, FW_NORMAL,
                     DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS, disabled);
        };
        auto full = [&]() { return RECT{ g.cx, g.y, g.cr, g.y + S(32) }; };
        row(T(L"Kopie"));
        PlaceEdit(kCopies, { g.cx, g.y, g.cx + S(72), g.y + S(32) });
        g.y += S(40);
        row(T(L"Orientace"));
        AddDropdown(kOrient, full(), OrientName(o_.orient), T(L"Orientace stránky"));
        g.y += S(40);
        row(T(L"Pozice"));
        AddDropdown(kPos, full(), PosName(o_.pos), T(L"Pozice na stránce"));
        g.y += S(40);
        row(T(L"Velikost"));
        AddDropdown(kSize, full(), SizeName(o_.size), T(L"Velikost obrázku"));
        g.y += S(40);
        const bool sc = o_.size == 1;
        row(T(L"Měřítko"), !sc);
        PlaceEdit(kScale, { g.cx, g.y, g.cx + S(88), g.y + S(32) });
        AddLabel({ g.cx + S(96), g.y, g.cr, g.y + S(32) }, L"%", 14, true, FW_NORMAL, DT_LEFT | DT_VCENTER | DT_SINGLELINE, !sc);
        EnableEdit(kScale, sc);
        g.y += S(40);
        AddToggle(kSmooth, g.cx - S(10), g.y, T(L"Vyhlazení"), o_.smooth);
        g.y += S(40);
        row(T(L"Záhlaví"));
        PlaceEdit(kHeader, full());
        g.y += S(40);
        row(T(L"Zápatí"));
        PlaceEdit(kFooter, full());
        g.y += S(44);
        std::wstring hint = T(L"Proměnné v záhlaví a zápatí: {soubor}, {datum}, {cas}, {sirka}, {vyska}, {stranka}, {stranek}. "
                            L"Větší obrázek se zmenší, aby se vešel na stránku.");
        int hh = TextHeight(hint, 13, g.cr - g.lx);
        AddLabel({ g.lx, g.y, g.cr, g.y + hh }, hint, 13, true, FW_NORMAL, DT_LEFT | DT_TOP | DT_WORDBREAK);
        AddFooter(T(L"Tisknout"), Ico::Print);
    }

    static const wchar_t* OrientName(int v) { return v ? T(L"Na šířku") : T(L"Na výšku"); }
    static const wchar_t* PosName(int v) { return v ? T(L"Vlevo nahoře") : T(L"Na střed"); }
    static const wchar_t* SizeName(int v) {
        static const wchar_t* n[] = { T(L"Originál"), T(L"Měřítko"), T(L"Přizpůsobit stránce") };
        return n[std::clamp(v, 0, 2)];
    }

    void PaintBody(HDC dc) override {
        const Palette& P = Pal();
        FillRound(dc, pv_, (float)S(8), P.canvas);
        const PageMetrics& m = Metrics(o_.orient);
        RECT a = pv_;
        InflateRect(&a, -S(24), -S(24));
        double pf = std::min((a.right - a.left) / (double)m.physW, (a.bottom - a.top) / (double)m.physH);
        int pw = std::max(1, (int)std::lround(m.physW * pf)), ph = std::max(1, (int)std::lround(m.physH * pf));
        RECT page{ (a.left + a.right - pw) / 2, (a.top + a.bottom - ph) / 2, 0, 0 };
        page.right = page.left + pw;
        page.bottom = page.top + ph;
        RECT sh = page;
        OffsetRect(&sh, 0, S(2));
        InflateRect(&sh, S(1), S(1));
        FillRound(dc, sh, (float)S(3), Blend(P.canvas, RGB(0, 0, 0), UiIsDark() ? 0.45 : 0.12));
        FillRect2(dc, page, RGB(255, 255, 255));
        PageLayout L = ComputeLayout(m, s_.w, s_.h, o_, ScreenDpi(), !o_.header.empty(), !o_.footer.empty());
        auto map = [&](const RECT& r) {
            return RECT{ page.left + (int)std::lround((r.left + m.offX) * pf), page.top + (int)std::lround((r.top + m.offY) * pf),
                         page.left + (int)std::lround((r.right + m.offX) * pf), page.top + (int)std::lround((r.bottom + m.offY) * pf) };
        };
        RECT ir = map(L.image);
        if (ir.right <= ir.left) ir.right = ir.left + 1;
        if (ir.bottom <= ir.top) ir.bottom = ir.top + 1;
        int tw = ir.right - ir.left, th = ir.bottom - ir.top;
        if (thumb_.w != tw || thumb_.h != th) thumb_ = ScaleShot(s_, tw, th, true);
        BlitShot(dc, thumb_, ir.left, ir.top);
        const int fpx = (int)std::lround(m.dpiY * 9 / 72.0 * pf);
        auto text = [&](const std::wstring& tpl, const RECT& r) {
            if (tpl.empty()) return;
            std::wstring t = ExpandVars(tpl, file_, s_.w, s_.h, 1, std::max(1, o_.copies));
            RECT tr = map(r);
            if (fpx >= 6) {
                DrawTextIn(dc, UiFont(fpx, FW_NORMAL, 96), RGB(0x40, 0x40, 0x40), t, tr,
                           DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
            } else {
                int cy = (tr.top + tr.bottom) / 2, w = std::min((int)(tr.right - tr.left), (int)t.size() * std::max(2, fpx) / 2 + 4);
                RECT bar{ (tr.left + tr.right - w) / 2, cy - 1, (tr.left + tr.right + w) / 2, cy + 1 };
                FillRect2(dc, bar, RGB(0xA0, 0xA0, 0xA0));
            }
        };
        text(o_.header, L.header);
        text(o_.footer, L.footer);
    }

    void OnButton(UINT id) override {
        int r = -1;
        switch (id) {
        case kOrient:
            r = Choose(kOrient, { OrientName(0), OrientName(1) }, o_.orient);
            if (r >= 0) o_.orient = r;
            break;
        case kPos:
            r = Choose(kPos, { PosName(0), PosName(1) }, o_.pos);
            if (r >= 0) o_.pos = r;
            break;
        case kSize:
            r = Choose(kSize, { SizeName(0), SizeName(1), SizeName(2) }, o_.size);
            if (r >= 0) o_.size = r;
            break;
        case kSmooth:
            o_.smooth = !o_.smooth;
            r = 0;
            break;
        }
        if (r >= 0) Relayout();
    }

    void OnEdit(UINT id) override {
        int v = 0;
        switch (id) {
        case kCopies: if (EditInt(id, v)) o_.copies = v; break;
        case kScale: if (EditInt(id, v)) o_.scale = v; break;
        case kHeader: o_.header = EditText(id); break;
        case kFooter: o_.footer = EditText(id); break;
        }
        InvalidateRc(pv_);
    }

    bool OnOk() override {
        int v = 0;
        if (!EditInt(kCopies, v)) return RejectEdit(kCopies);
        o_.copies = v;
        if (o_.size == 1) {
            if (!EditInt(kScale, v)) return RejectEdit(kScale);
            o_.scale = v;
        }
        o_.header = EditText(kHeader);
        o_.footer = EditText(kFooter);
        return true;
    }
};

}  // namespace

// ---------------------------------------------------------------- veřejné API

void FlipHorizontal(Shot& s) {
    if (s.empty()) return;
    DWORD* p = Px(s);
    for (int y = 0; y < s.h; ++y) {
        DWORD* r = p + (size_t)y * s.w;
        std::reverse(r, r + s.w);
    }
}

void FlipVertical(Shot& s) {
    if (s.empty()) return;
    DWORD* p = Px(s);
    for (int a = 0, b = s.h - 1; a < b; ++a, --b)
        std::swap_ranges(p + (size_t)a * s.w, p + (size_t)(a + 1) * s.w, p + (size_t)b * s.w);
}

namespace {
// Otočení po dlaždicích 64 × 64, aby se zápis i čtení držely v cache.
void Rotate(Shot& s, bool right) {
    if (s.empty()) return;
    Shot r;
    r.w = s.h;
    r.h = s.w;
    r.px.resize(s.px.size());
    const DWORD* src = Px(s);
    DWORD* dst = Px(r);
    const int T = 64;
    for (int by = 0; by < s.h; by += T) {
        const int ey = std::min(by + T, s.h);
        for (int bx = 0; bx < s.w; bx += T) {
            const int ex = std::min(bx + T, s.w);
            for (int y = by; y < ey; ++y) {
                const DWORD* sr = src + (size_t)y * s.w;
                if (right) {   // (x, y) -> (h-1-y, x)
                    DWORD* col = dst + (size_t)(s.h - 1 - y);
                    for (int x = bx; x < ex; ++x) col[(size_t)x * r.w] = sr[x];
                } else {       // (x, y) -> (y, w-1-x)
                    DWORD* col = dst + (size_t)y;
                    for (int x = bx; x < ex; ++x) col[(size_t)(s.w - 1 - x) * r.w] = sr[x];
                }
            }
        }
    }
    s = std::move(r);
}
}  // namespace

void RotateLeft(Shot& s) { Rotate(s, false); }
void RotateRight(Shot& s) { Rotate(s, true); }

bool FrameDialog(HWND owner, Shot& s) {
    if (s.empty()) return false;
    FrameDlg d(s);
    return d.Run(owner, T(L"Rámeček"), 900, 560);
}

bool CursorDialog(HWND owner, Shot& s) {
    if (s.empty()) return false;
    CursorDlg d(s);
    return d.Run(owner, T(L"Přidat kurzor"), 920, 560);
}

void SetPrintFileName(const std::wstring& name) { g_printFile = name; }

bool PrintShot(HWND owner, const Shot& s, bool showDialog) {
    if (s.empty()) return false;
    PrintOpts o = LoadPrintOpts();
    const std::wstring file = PrintFileName(owner);
    std::wstring err;
    if (!showDialog) {
        std::wstring name = DefaultPrinter();
        if (name.empty()) return false;
        std::vector<BYTE> dm = PrinterDevMode(name, o.orient);
        HDC dc = CreateDCW(L"WINSPOOL", name.c_str(), nullptr, dm.empty() ? nullptr : reinterpret_cast<DEVMODEW*>(dm.data()));
        if (!dc) return false;
        bool ok = PrintToDc(dc, s, o, o.copies, file, err);
        DeleteDC(dc);
        return ok;
    }

    PrintOptionsDlg dlg(s, o, file);
    if (!dlg.Run(owner, T(L"Tisk"), 940, 640)) return false;
    o = dlg.Opts();
    SavePrintOpts(o);

    HWND root = owner ? GetAncestor(owner, GA_ROOT) : nullptr;
    PRINTDLGEXW pd{};
    pd.lStructSize = sizeof pd;
    pd.hwndOwner = root ? root : GetDesktopWindow();
    std::vector<BYTE> dm = PrinterDevMode(DefaultPrinter(), o.orient);
    if (!dm.empty()) {
        pd.hDevMode = GlobalAlloc(GMEM_MOVEABLE, dm.size());
        if (void* p = pd.hDevMode ? GlobalLock(pd.hDevMode) : nullptr) {
            memcpy(p, dm.data(), dm.size());
            GlobalUnlock(pd.hDevMode);
        }
    }
    pd.Flags = PD_RETURNDC | PD_NOPAGENUMS | PD_NOSELECTION | PD_NOCURRENTPAGE;
    pd.nCopies = (DWORD)o.copies;
    pd.nStartPage = START_PAGE_GENERAL;
    HRESULT hr = PrintDlgExW(&pd);
    bool ok = false;
    if (SUCCEEDED(hr) && pd.dwResultAction == PD_RESULT_PRINT && pd.hDC) {
        int copies = std::clamp((int)pd.nCopies, 1, 999);
        if (pd.hDevMode) {
            if (auto* d = static_cast<DEVMODEW*>(GlobalLock(pd.hDevMode))) {
                if (d->dmFields & DM_ORIENTATION) o.orient = d->dmOrientation == DMORIENT_LANDSCAPE ? 1 : 0;
                if ((d->dmFields & DM_COPIES) && d->dmCopies > 1) {   // kopie tiskneme sami
                    copies = std::clamp(std::max(copies, (int)d->dmCopies), 1, 999);
                    d->dmCopies = 1;
                    ResetDCW(pd.hDC, d);
                }
                GlobalUnlock(pd.hDevMode);
            }
        }
        o.copies = std::min(copies, 99);
        SavePrintOpts(o);
        ok = PrintToDc(pd.hDC, s, o, copies, file, err);
        if (!ok) MessageBoxW(root, err.c_str(), APP_NAME, MB_OK | MB_ICONWARNING);
    } else if (FAILED(hr)) {
        MessageBoxW(root, FormatW(T(L"Dialog tisku nejde otevřít (0x%08X)."), (unsigned)hr).c_str(), APP_NAME, MB_OK | MB_ICONWARNING);
    }
    if (pd.hDC) DeleteDC(pd.hDC);
    if (pd.hDevMode) GlobalFree(pd.hDevMode);
    if (pd.hDevNames) GlobalFree(pd.hDevNames);
    return ok;
}

// ---------------------------------------------------------------- O aplikaci

namespace {
constexpr UINT kAboutCopy = 3001, kAboutHelp = 3002, kAboutFolder = 3003, kAboutUpdate = 3004;
constexpr size_t kAboutUpdRow = 3;   // řádek Aktualizace v kartě

std::wstring RegStr(const wchar_t* name) {
    wchar_t buf[256]{};
    DWORD cb = sizeof buf;
    if (RegGetValueW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion", name, RRF_RT_REG_SZ, nullptr, buf, &cb) != ERROR_SUCCESS)
        return L"";
    return buf;
}

// „Windows 11 Pro 25H2 (26200.7171), x64“. ProductName v registru říká u Windows 11 stále „Windows 10“.
std::wstring WindowsText() {
    using RtlGetVersionFn = LONG(WINAPI*)(OSVERSIONINFOW*);
    OSVERSIONINFOW v{ sizeof v };
    if (auto fn = reinterpret_cast<RtlGetVersionFn>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "RtlGetVersion"))) fn(&v);
    std::wstring name = RegStr(L"ProductName");
    if (name.empty()) name = L"Windows";
    if (v.dwBuildNumber >= 22000 && name.rfind(L"Windows 10", 0) == 0) name.replace(0, 10, L"Windows 11");
    std::wstring disp = RegStr(L"DisplayVersion");
    if (!disp.empty()) name += L" " + disp;
    DWORD ubr = 0, cb = sizeof ubr;
    RegGetValueW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion", L"UBR", RRF_RT_REG_DWORD, nullptr, &ubr, &cb);
    name += ubr ? FormatW(L" (%lu.%lu)", v.dwBuildNumber, ubr) : FormatW(L" (%lu)", v.dwBuildNumber);
    SYSTEM_INFO si{};
    GetNativeSystemInfo(&si);
    const wchar_t* arch = si.wProcessorArchitecture == PROCESSOR_ARCHITECTURE_ARM64 ? L"ARM64"
                        : si.wProcessorArchitecture == PROCESSOR_ARCHITECTURE_AMD64 ? L"x64" : L"x86";
    return name + L", " + arch;
}

// Datum sestavení z __DATE__ („Nov 29 2026“): česky „29. 11. 2026“, anglicky „Nov 29, 2026“.
std::wstring BuildDate() {
    static const char kMon[] = "JanFebMarAprMayJunJulAugSepOctNovDec";
    const char* d = __DATE__;
    int m = 0;
    for (int i = 0; i < 12; ++i)
        if (strncmp(d, kMon + i * 3, 3) == 0) m = i + 1;
    int day = atoi(d + 4), year = atoi(d + 7);
    if (LangGet() == Lang::En) return FormatW(L"%.3S %d, %d", d, day, year);
    return FormatW(L"%d. %d. %d", day, m, year);
}

class AboutDlg : public Dialog {
public:
    ~AboutDlg() override {
        if (logo_) DestroyIcon(logo_);
    }

private:
    struct Row { std::wstring key, value; };
    std::vector<Row> rows_;
    std::wstring path_;
    RECT card_{}, pathRc_{}, logoRc_{};
    HICON logo_ = nullptr;
    int logoPx_ = 0;
    bool copied_ = false;
    UpdResult upd_;

    std::wstring UpdText() const {
        switch (upd_.state) {
        case UpdState::Checking: return T(L"Kontroluji…");
        case UpdState::UpToDate: return T(L"Máte nejnovější verzi");
        case UpdState::Available: return FormatW(T(L"K dispozici je verze %s"), upd_.version.c_str());
        case UpdState::NetFailed: return T(L"Kontrolu se nepodařilo dokončit");
        case UpdState::Invalid: return T(L"Vydání se nepodařilo ověřit");
        default: return g_cfg.updateCheck ? T(L"Kontroluje se jednou týdně") : T(L"Automatická kontrola je vypnutá");
        }
    }

    static const wchar_t* Desc() {
        return T(L"Snímky obrazovky, pravítko, lupa, kapátko barev a informace o okně v jednom malém programu.");
    }

    void CreateControls() override {
        path_ = ConfigPath();
        upd_ = UpdateSubscribe(hwnd_);   // běžící kontrola (automatická nebo z dřívějšího okna) pošle výsledek i sem
        if ((upd_.state == UpdState::None || upd_.state == UpdState::UpToDate) && UpdateIsNewer(g_cfg.updateLatest))
            upd_ = UpdResult{ UpdState::Available, g_cfg.updateLatest };   // z dřívější kontroly
        rows_ = { { T(L"Sestaveno"), BuildDate() },
                  { T(L"Systém"), WindowsText() },
                  { T(L"Jazyk"), LangGet() == Lang::En ? L"English" : L"Čeština" },
                  { T(L"Aktualizace"), L"" },
                  { T(L"Soubor nastavení"), path_ } };
        // Výška okna podle skutečného zalomení popisu (jazyk, DPI).
        int need = S(92) + TextHeight(Desc(), 14, S(472)) + S(16 + 5 * 40 + 2 + 16 + 36 + 20 + kFooterH);
        RECT cr;
        GetClientRect(hwnd_, &cr);
        if (cr.bottom != need) {
            const DWORD style = (DWORD)GetWindowLongPtrW(hwnd_, GWL_STYLE), ex = (DWORD)GetWindowLongPtrW(hwnd_, GWL_EXSTYLE);
            RECT r{ 0, 0, cr.right, need };
            AdjustWindowRectExForDpi(&r, style, FALSE, ex, (UINT)dpi_);
            RECT wr;
            GetWindowRect(hwnd_, &wr);
            int dy = (r.bottom - r.top) - (wr.bottom - wr.top);
            SetWindowPos(hwnd_, nullptr, wr.left, wr.top - dy / 2, r.right - r.left, r.bottom - r.top, SWP_NOZORDER | SWP_NOACTIVATE);
        }
    }

    void Layout() override {
        const int W = client_.right, pad = S(24);
        if (logoPx_ != S(56)) {
            if (logo_) DestroyIcon(logo_);
            logoPx_ = S(56);
            logo_ = static_cast<HICON>(LoadImageW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(1), IMAGE_ICON, logoPx_, logoPx_, LR_DEFAULTCOLOR));
        }
        logoRc_ = { pad, S(20), pad + S(56), S(76) };
        const int tx = logoRc_.right + S(16);
        AddLabel({ tx, S(20), W - pad, S(48) }, APP_NAME, 20, false, FW_SEMIBOLD, DT_LEFT | DT_BOTTOM | DT_SINGLELINE);
        AddLabel({ tx, S(50), W - pad, S(70) }, FormatW(T(L"Verze %s, 64bitová"), APP_VERSION), 13, true, FW_NORMAL, DT_LEFT | DT_TOP | DT_SINGLELINE);

        int y = S(92);
        int dh = TextHeight(Desc(), 14, W - 2 * pad);
        AddLabel({ pad, y, W - pad, y + dh }, Desc(), 14, false, FW_NORMAL, DT_LEFT | DT_TOP | DT_WORDBREAK | DT_NOPREFIX);
        y += dh + S(16);

        card_ = { pad, y, W - pad, y + (int)rows_.size() * S(40) + S(2) };
        const int kx = pad + S(16), vx = kx + S(128) + S(12), vr = W - pad - S(16);
        rows_[kAboutUpdRow].value = UpdText();
        for (size_t i = 0; i < rows_.size(); ++i) {
            int ry = card_.top + S(1) + (int)i * S(40);
            AddLabel({ kx, ry, vx - S(12), ry + S(40) }, rows_[i].key, 13, true);
            if (i == kAboutUpdRow) {
                // Ruční kontrola funguje i při vypnuté automatické (je to výslovný požadavek uživatele).
                int right = vr + S(6);
                if (upd_.state != UpdState::Checking) {
                    const std::wstring cap = upd_.state == UpdState::Available ? T(L"Stránka vydání") : T(L"Zkontrolovat");
                    HDC dc = GetDC(hwnd_);
                    int bw = MeasureText(dc, UiFont(14, FW_NORMAL, dpi_), cap).cx + S(24);
                    ReleaseDC(hwnd_, dc);
                    int cy = ry + S(20);
                    RECT br{ vr + S(6) - bw, cy - S(14), vr + S(6), cy + S(14) };
                    AddFramed(kAboutUpdate, br, cap, false, 0,
                              upd_.state == UpdState::Available ? T(L"Otevře stránku vydání na GitHubu")
                                                                : T(L"Zeptá se GitHubu na novou verzi a ověří její podpis"));
                    right = br.left - S(8);
                }
                AddLabel({ vx, ry, right, ry + S(40) }, rows_[i].value, 13);
                continue;
            }
            if (i + 1 < rows_.size()) {
                AddLabel({ vx, ry, vr, ry + S(40) }, rows_[i].value, 13);
                continue;
            }
            Btn f;
            f.id = kAboutFolder;
            f.kind = BtnKind::Tool;
            f.icon = Ico::Folder;
            f.iconPx = 16;
            f.accentText = true;
            f.tip = T(L"Otevřít složku");
            int cy = ry + S(20);
            f.rc = { vr - S(22), cy - S(14), vr + S(6), cy + S(14) };
            AddButton(f);
            pathRc_ = { vx, ry, f.rc.left - S(8), ry + S(40) };
        }
        y = card_.bottom + S(16);
        AddLabel({ pad, y, W - pad, y + S(18) }, T(L"Inspirováno programem MWSnap 3 od Mirka Wójtowicze."), 12, true);
        AddLabel({ pad, y + S(18), W - pad, y + S(36) }, T(L"Šířeno pod licencí GNU GPL bez jakékoli záruky."), 12, true);

        // Patička: Kopírovat informace vlevo, Nápověda a Zavřít vpravo. Zavřít je první v pořadí fokusu.
        const int by = client_.bottom - S(16) - S(32), r = W - pad;
        Btn ok;
        ok.id = kOk;
        ok.kind = BtnKind::Primary;
        ok.text = T(L"Zavřít");
        ok.rc = { r - S(96), by, r, by + S(32) };
        AddButton(ok);
        HDC dc = GetDC(hwnd_);
        HFONT f14 = UiFont(14, FW_NORMAL, dpi_);
        int hw = MeasureText(dc, f14, T(L"Nápověda")).cx + S(24);
        int cw = std::max(MeasureText(dc, f14, T(L"Kopírovat informace")).cx, MeasureText(dc, f14, T(L"Zkopírováno")).cx) + S(8 + 16 + 8 + 12);
        ReleaseDC(hwnd_, dc);
        AddFramed(kAboutHelp, { ok.rc.left - S(8) - hw, by, ok.rc.left - S(8), by + S(32) }, T(L"Nápověda"), false, 0, L"");
        AddFramed(kAboutCopy, { pad, by, pad + cw, by + S(32) }, L"", false, 0, T(L"Zkopíruje údaje o verzi a systému do schránky"));
        if (Btn* c = w_.Find(kAboutCopy)) {
            c->icon = copied_ ? Ico::Check : Ico::Copy;
            c->iconPx = 16;
            c->text = copied_ ? T(L"Zkopírováno") : T(L"Kopírovat informace");
            c->textPx = 14;
        }
    }

    void PaintBody(HDC dc) override {
        const Palette& P = Pal();
        FillRound(dc, card_, (float)S(6), P.surface);
        StrokeRound(dc, card_, (float)S(6), P.line, (float)S(1));
        COLORREF sep = Blend(P.surface, P.line, 0.6);
        for (int i = 1; i < (int)rows_.size(); ++i) {
            int ry = card_.top + S(1) + i * S(40);
            RECT l{ card_.left + S(1), ry, card_.right - S(1), ry + std::max(1, S(1)) };
            FillRect2(dc, l, sep);
        }
        if (logo_) DrawIconEx(dc, logoRc_.left, logoRc_.top, logo_, logoPx_, logoPx_, 0, nullptr, DI_NORMAL);
        DrawTextIn(dc, UiFont(12, FW_NORMAL, dpi_, true), P.text, path_, pathRc_,
                   DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_PATH_ELLIPSIS | DT_NOPREFIX);
    }

    bool OnAppMessage(UINT m, WPARAM, LPARAM) override {
        if (m != WM_APP_UPDATE) return false;
        upd_ = UpdateApplyResult();
        Relayout();
        return true;
    }

    std::wstring InfoText() const {
        std::wstring s = std::wstring(APP_NAME L" ") + APP_VERSION + L" (64-bit)\r\n";
        for (const auto& r : rows_) s += r.key + L": " + r.value + L"\r\n";
        return s;
    }

    void OnButton(UINT id) override {
        if (id == kAboutCopy) {
            copied_ = AppCopyText(hwnd_, InfoText());
            if (!copied_) MessageBeep(MB_ICONWARNING);
            Relayout();
        } else if (id == kAboutUpdate) {
            if (upd_.state == UpdState::Available) {
                UpdateOpenRelease(hwnd_, upd_.version);
            } else {
                upd_ = UpdResult{ UpdState::Checking, L"" };
                UpdateCheckAsync(hwnd_, owner_);
                Relayout();
            }
        } else if (id == kAboutHelp) {
            AppShowHelp();
        } else if (id == kAboutFolder) {
            // Průzkumník vždy s plnou cestou: bez ní by ShellExecute hledal explorer.exe i v pracovní složce.
            wchar_t win[MAX_PATH];
            GetWindowsDirectoryW(win, MAX_PATH);
            std::wstring exe = std::wstring(win) + L"\\explorer.exe";
            std::wstring arg = GetFileAttributesW(path_.c_str()) != INVALID_FILE_ATTRIBUTES
                ? L"/select,\"" + path_ + L"\""
                : L"\"" + path_.substr(0, path_.find_last_of(L'\\')) + L"\"";
            ShellExecuteW(hwnd_, nullptr, exe.c_str(), arg.c_str(), nullptr, SW_SHOWNORMAL);
        }
    }
};
}  // namespace

void AboutDialog(HWND owner) {
    AboutDlg d;
    d.Run(owner, T(L"O aplikaci"), 520, 446);
}
