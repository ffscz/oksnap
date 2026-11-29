// Snímání obrazovky a překryvné okno výběru (pevný obdélník, libovolná oblast, okno/prvek).
#include "app.h"
#include "i18n.h"
#include <dwmapi.h>
#include <shellscalingapi.h>

RECT VirtualScreen() {
    RECT r;
    r.left = GetSystemMetrics(SM_XVIRTUALSCREEN);
    r.top = GetSystemMetrics(SM_YVIRTUALSCREEN);
    r.right = r.left + GetSystemMetrics(SM_CXVIRTUALSCREEN);
    r.bottom = r.top + GetSystemMetrics(SM_CYVIRTUALSCREEN);
    return r;
}

bool GrabScreen(const RECT& r, Shot& out) {
    int w = r.right - r.left, h = r.bottom - r.top;
    if (w <= 0 || h <= 0) return false;
    HDC scr = GetDC(nullptr);
    HDC mem = CreateCompatibleDC(scr);
    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = w;
    bi.bmiHeader.biHeight = -h;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    void* bits = nullptr;
    HBITMAP dib = CreateDIBSection(scr, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    bool ok = false;
    if (dib) {
        HGDIOBJ old = SelectObject(mem, dib);
        ok = BitBlt(mem, 0, 0, w, h, scr, r.left, r.top, SRCCOPY | CAPTUREBLT) != FALSE;
        SelectObject(mem, old);
        if (ok) {
            out.w = w;
            out.h = h;
            try {
                out.px.resize((size_t)w * h * 4);
            } catch (const std::bad_alloc&) {   // uvolnit GDI a výjimku poslat dál
                DeleteObject(dib);
                DeleteDC(mem);
                ReleaseDC(nullptr, scr);
                out = Shot();
                throw;
            }
            DWORD* d = reinterpret_cast<DWORD*>(out.px.data());
            const DWORD* s = static_cast<const DWORD*>(bits);
            for (size_t i = 0, n = (size_t)w * h; i < n; ++i) d[i] = s[i] | 0xFF000000u;
        }
        DeleteObject(dib);
    }
    DeleteDC(mem);
    ReleaseDC(nullptr, scr);
    return ok;
}

Shot Crop(const Shot& src, const RECT& r0) {
    Shot o;
    RECT r{ std::max(0L, r0.left), std::max(0L, r0.top), std::min<LONG>(src.w, r0.right), std::min<LONG>(src.h, r0.bottom) };
    int w = r.right - r.left, h = r.bottom - r.top;
    if (w <= 0 || h <= 0) return o;
    o.w = w;
    o.h = h;
    o.px.resize((size_t)w * h * 4);
    for (int y = 0; y < h; ++y)
        memcpy(&o.px[(size_t)y * w * 4], &src.px[((size_t)(r.top + y) * src.w + r.left) * 4], (size_t)w * 4);
    return o;
}

// ---------------------------------------------------------------------------
// Překryvné okno výběru

namespace {

struct WinCand {
    RECT r;      // souřadnice překryvu
    int top;     // index okna nejvyšší úrovně
    bool child;
};

const COLORREF kAccent = RGB(0x00, 0x78, 0xD4);
const COLORREF kPanel = RGB(0x1F, 0x1F, 0x1F);
const COLORREF kLine = RGB(0x9A, 0xA0, 0xA6);

struct Sel {
    Mode mode = Mode::Area;
    const Shot* frozen = nullptr;
    RECT virt{};
    HDC frozenDC = nullptr, dimDC = nullptr;
    HBITMAP frozenBmp = nullptr, dimBmp = nullptr;
    HGDIOBJ frozenOld = nullptr, dimOld = nullptr;
    POINT cur{};
    bool anchored = false;
    bool dragged = false;
    bool pressed = false;   // tlačítko stisknuté nad překryvem (puštění dvojkliku z hlavního okna se nepočítá)
    POINT anchor{};
    bool done = false, ok = false;
    RECT result{};
    std::vector<WinCand> wins;
    std::vector<RECT> dirty;
    HFONT font = nullptr, fontBold = nullptr;
    int fontDpi = 0;
    HWND hwnd = nullptr;
};

Sel* g_sel = nullptr;

HDC MakeDibDC(const Shot& s, HBITMAP& bmp, HGDIOBJ& old, bool dim) {
    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = s.w;
    bi.bmiHeader.biHeight = -s.h;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    void* bits = nullptr;
    HDC dc = CreateCompatibleDC(nullptr);
    bmp = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!bmp) { DeleteDC(dc); return nullptr; }
    DWORD* d = static_cast<DWORD*>(bits);
    const DWORD* src = reinterpret_cast<const DWORD*>(s.px.data());
    size_t n = (size_t)s.w * s.h;
    if (dim) {
        for (size_t i = 0; i < n; ++i) d[i] = (src[i] >> 1) & 0x007F7F7Fu;  // 50 % tma
    } else {
        memcpy(d, src, n * 4);
    }
    old = SelectObject(dc, bmp);
    return dc;
}

int DpiAt(const Sel& s, POINT pOverlay) {
    POINT p{ pOverlay.x + s.virt.left, pOverlay.y + s.virt.top };
    HMONITOR mon = MonitorFromPoint(p, MONITOR_DEFAULTTONEAREST);
    UINT dx = 96, dy = 96;
    if (FAILED(GetDpiForMonitor(mon, MDT_EFFECTIVE_DPI, &dx, &dy))) dx = 96;
    return (int)dx;
}

RECT MonitorRectAt(const Sel& s, POINT pOverlay) {
    POINT p{ pOverlay.x + s.virt.left, pOverlay.y + s.virt.top };
    MONITORINFO mi{ sizeof mi };
    GetMonitorInfoW(MonitorFromPoint(p, MONITOR_DEFAULTTONEAREST), &mi);
    OffsetRect(&mi.rcMonitor, -s.virt.left, -s.virt.top);
    return mi.rcMonitor;
}

void EnsureFonts(Sel& s, int dpi) {
    if (s.font && s.fontDpi == dpi) return;
    if (s.font) DeleteObject(s.font);
    if (s.fontBold) DeleteObject(s.fontBold);
    int h = -MulDiv(12, dpi, 72) * 3 / 4;  // 12 px při 96 DPI
    h = -MulDiv(12, dpi, 96);
    // Segoe UI Variable je až ve Windows 11, jinak Segoe UI.
    const wchar_t* face = L"Segoe UI Variable Text";
    {
        HFONT f = CreateFontW(h, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, face);
        HDC dc = GetDC(nullptr);
        HGDIOBJ o = SelectObject(dc, f);
        wchar_t got[LF_FACESIZE]{};
        GetTextFaceW(dc, LF_FACESIZE, got);
        SelectObject(dc, o);
        ReleaseDC(nullptr, dc);
        DeleteObject(f);
        if (lstrcmpiW(got, face)) face = L"Segoe UI";
    }
    s.font = CreateFontW(h, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, face);
    s.fontBold = CreateFontW(h, 0, 0, 0, FW_SEMIBOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, face);
    s.fontDpi = dpi;
}

RECT Norm(POINT a, POINT b) {
    RECT r{ std::min(a.x, b.x), std::min(a.y, b.y), std::max(a.x, b.x) + 1, std::max(a.y, b.y) + 1 };
    return r;
}

const WinCand* HitWindow(const Sel& s, POINT p, bool deep) {
    const WinCand* topHit = nullptr;
    for (const auto& w : s.wins) {
        if (!w.child && PtInRect(&w.r, p)) { topHit = &w; break; }
    }
    if (!topHit || !deep) return topHit;
    const WinCand* best = topHit;
    long bestArea = (best->r.right - best->r.left) * (best->r.bottom - best->r.top);
    for (const auto& w : s.wins) {
        if (w.child && w.top == topHit->top && PtInRect(&w.r, p)) {
            long a = (w.r.right - w.r.left) * (w.r.bottom - w.r.top);
            if (a > 0 && a < bestArea) { best = &w; bestArea = a; }
        }
    }
    return best;
}

bool CurrentSel(const Sel& s, RECT& r) {
    switch (s.mode) {
    case Mode::Area:
        if (!s.anchored) return false;
        r = Norm(s.anchor, s.cur);
        return true;
    case Mode::Fixed:
        r = { s.cur.x, s.cur.y, s.cur.x + g_cfg.fixedW, s.cur.y + g_cfg.fixedH };
        return true;
    case Mode::Window: {
        const WinCand* w = HitWindow(s, s.cur, (GetKeyState(VK_CONTROL) & 0x8000) != 0);
        if (!w) return false;
        r = w->r;
        RECT all{ 0, 0, s.frozen->w, s.frozen->h };
        IntersectRect(&r, &r, &all);
        return !IsRectEmpty(&r);
    }
    default:
        return false;
    }
}

void FillRectColor(HDC dc, const RECT& r, COLORREF c) {
    SetDCBrushColor(dc, c);
    FillRect(dc, &r, (HBRUSH)GetStockObject(DC_BRUSH));
}

void FrameColor(HDC dc, RECT r, COLORREF c, int t) {
    for (int i = 0; i < t; ++i) {
        SetDCBrushColor(dc, c);
        FrameRect(dc, &r, (HBRUSH)GetStockObject(DC_BRUSH));
        InflateRect(&r, -1, -1);
    }
}

// Výpočet všech prvků pro aktuální stav. Každý prvek se vykresluje i zneplatňuje stejným obdélníkem.
struct Layout {
    bool hasSel = false;
    RECT sel{};
    RECT label{};
    std::wstring labelText;
    RECT loupe{};
    RECT info{};
    RECT hint{};
    std::wstring hintText;
    RECT hLine{}, vLine{};
    int scale100 = 100;
    int cell = 14;
};

Layout Compute(Sel& s, HDC measureDC) {
    Layout L;
    int dpi = DpiAt(s, s.cur);
    EnsureFonts(s, dpi);
    L.scale100 = dpi * 100 / 96;
    auto sc = [&](int v) { return v * L.scale100 / 100; };
    L.cell = sc(14);

    L.hasSel = CurrentSel(s, L.sel);
    RECT mon = MonitorRectAt(s, s.cur);

    if (L.hasSel) {
        L.labelText = FormatW(L"%d × %d px", L.sel.right - L.sel.left, L.sel.bottom - L.sel.top);
        HGDIOBJ of = SelectObject(measureDC, s.fontBold);
        SIZE ts{};
        GetTextExtentPoint32W(measureDC, L.labelText.c_str(), (int)L.labelText.size(), &ts);
        SelectObject(measureDC, of);
        int lw = ts.cx + sc(20), lh = sc(26);
        int lx = L.sel.left, ly = L.sel.top - lh - sc(6);
        if (ly < mon.top) ly = L.sel.top + sc(6);
        L.label = { lx, ly, lx + lw, ly + lh };
    }

    bool crosshair = s.mode == Mode::Area || s.mode == Mode::Fixed;
    if (crosshair) {
        L.hLine = { 0, s.cur.y, s.frozen->w, s.cur.y + 1 };
        L.vLine = { s.cur.x, 0, s.cur.x + 1, s.frozen->h };
    }

    int lsz = 11 * L.cell;   // velikost lupy je stálá, plus a minus mění počet zvětšených pixelů
    int n = std::clamp(g_cfg.selLoupePx | 1, 5, 41);
    L.cell = std::max(1, lsz / n);
    lsz = n * L.cell;
    int infoH = sc(48);
    int gx = s.cur.x + sc(24), gy = s.cur.y + sc(24);
    if (gx + lsz > mon.right) gx = s.cur.x - sc(24) - lsz;
    if (gy + lsz + infoH > mon.bottom) gy = s.cur.y - sc(24) - lsz - infoH;
    L.loupe = { gx, gy, gx + lsz, gy + lsz };
    L.info = { gx, gy + lsz, gx + lsz, gy + lsz + infoH };
    if (!g_cfg.selLoupe) {   // F6: lupa skrytá
        SetRectEmpty(&L.loupe);
        SetRectEmpty(&L.info);
    }

    switch (s.mode) {
    case Mode::Area:
        L.hintText = s.anchored
            ? T(L"Šipky: posun o 1 px   Shift: o 10 px   Ctrl+šipky: posun výběru   Mezerník: druhý roh   F6: lupa   Enter: zachytit   Esc: zrušit")
            : T(L"Táhněte myší nebo klikněte   Šipky: posun o 1 px   Shift: o 10 px   F6: lupa   Enter: začít   Esc: zrušit");
        break;
    case Mode::Fixed:
        L.hintText = FormatW(T(L"Pevný obdélník %d × %d px   Šipky: posun   Shift: o 10 px   Ctrl+šipky: velikost   F6: lupa   Enter: zachytit   Esc: zrušit"), g_cfg.fixedW, g_cfg.fixedH);
        break;
    default:
        L.hintText = T(L"Klikněte na okno nebo nabídku   Ctrl: ovládací prvek   F6: lupa   Enter: zachytit   Esc: zrušit");
        break;
    }
    HGDIOBJ of = SelectObject(measureDC, s.font);
    SIZE hs{};
    GetTextExtentPoint32W(measureDC, L.hintText.c_str(), (int)L.hintText.size(), &hs);
    SelectObject(measureDC, of);
    int hw = hs.cx + sc(32), hh = sc(36);
    int hx = (mon.left + mon.right) / 2 - hw / 2, hy = mon.bottom - hh - sc(24);
    L.hint = { hx, hy, hx + hw, hy + hh };
    return L;
}

void CollectDirty(const Layout& L, std::vector<RECT>& out, int pad) {
    auto add = [&](RECT r) { InflateRect(&r, pad, pad); out.push_back(r); };
    if (L.hasSel) {
        // Jen okraje výběru se mění; vnitřek je stále stejný snímek.
        RECT s = L.sel;
        add({ s.left - 8, s.top - 8, s.right + 8, s.top + 8 });
        add({ s.left - 8, s.bottom - 8, s.right + 8, s.bottom + 8 });
        add({ s.left - 8, s.top - 8, s.left + 8, s.bottom + 8 });
        add({ s.right - 8, s.top - 8, s.right + 8, s.bottom + 8 });
        add({ (s.left + s.right) / 2 - 8, s.top - 8, (s.left + s.right) / 2 + 8, s.bottom + 8 });
        add({ s.left - 8, (s.top + s.bottom) / 2 - 8, s.right + 8, (s.top + s.bottom) / 2 + 8 });
        add(L.label);
    }
    if (L.hLine.right) add(L.hLine);
    if (L.vLine.bottom) add(L.vLine);
    add(L.loupe);
    add(L.info);
    add(L.hint);
}

void Invalidate(Sel& s, const Layout& prev, const Layout& next) {
    // Vnitřek výběru se mění jen tam, kde se starý a nový obdélník liší (XOR).
    HRGN a = CreateRectRgn(0, 0, 0, 0), b = CreateRectRgn(0, 0, 0, 0), x = CreateRectRgn(0, 0, 0, 0);
    if (prev.hasSel) SetRectRgn(a, prev.sel.left, prev.sel.top, prev.sel.right, prev.sel.bottom);
    if (next.hasSel) SetRectRgn(b, next.sel.left, next.sel.top, next.sel.right, next.sel.bottom);
    CombineRgn(x, a, b, RGN_XOR);
    InvalidateRgn(s.hwnd, x, FALSE);
    DeleteObject(a);
    DeleteObject(b);
    DeleteObject(x);
    std::vector<RECT> rs;
    CollectDirty(prev, rs, 2);
    CollectDirty(next, rs, 2);
    for (auto& r : rs) InvalidateRect(s.hwnd, &r, FALSE);
}

Layout g_last;

void Paint(Sel& s, HDC dc, const Layout& L, const RECT& clip) {
    int cw = clip.right - clip.left, ch = clip.bottom - clip.top;
    if (cw <= 0 || ch <= 0) return;
    HDC mem = CreateCompatibleDC(dc);
    HBITMAP bb = CreateCompatibleBitmap(dc, cw, ch);
    HGDIOBJ ob = SelectObject(mem, bb);
    SetViewportOrgEx(mem, -clip.left, -clip.top, nullptr);
    auto sc = [&](int v) { return v * L.scale100 / 100; };

    BitBlt(mem, clip.left, clip.top, cw, ch, s.dimDC, clip.left, clip.top, SRCCOPY);

    if (L.hLine.right) {
        FillRectColor(mem, L.hLine, kLine);
        FillRectColor(mem, L.vLine, kLine);
    }

    if (L.hasSel) {
        RECT in;
        if (IntersectRect(&in, &L.sel, &clip))
            BitBlt(mem, in.left, in.top, in.right - in.left, in.bottom - in.top, s.frozenDC, in.left, in.top, SRCCOPY);
        RECT o = L.sel;
        InflateRect(&o, 1, 1);
        FrameColor(mem, o, kAccent, 1);
        int hsz = sc(4);
        int xs[3] = { L.sel.left, (L.sel.left + L.sel.right) / 2, L.sel.right };
        int ys[3] = { L.sel.top, (L.sel.top + L.sel.bottom) / 2, L.sel.bottom };
        for (int i = 0; i < 3; ++i)
            for (int j = 0; j < 3; ++j) {
                if (i == 1 && j == 1) continue;
                RECT h{ xs[i] - hsz, ys[j] - hsz, xs[i] + hsz, ys[j] + hsz };
                FillRectColor(mem, h, RGB(255, 255, 255));
                FrameColor(mem, h, kAccent, 1);
            }
        FillRectColor(mem, L.label, kPanel);
        SetBkMode(mem, TRANSPARENT);
        SetTextColor(mem, RGB(255, 255, 255));
        HGDIOBJ of = SelectObject(mem, s.fontBold);
        RECT lt = L.label;
        DrawTextW(mem, L.labelText.c_str(), -1, &lt, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
        SelectObject(mem, of);
    }

    // Lupa: n × n pixelů kolem kurzoru (F6 skryje, plus a minus mění n).
    if (!IsRectEmpty(&L.loupe)) {
        int n = (L.loupe.right - L.loupe.left) / L.cell, half = n / 2;
        SetStretchBltMode(mem, COLORONCOLOR);
        StretchBlt(mem, L.loupe.left, L.loupe.top, n * L.cell, n * L.cell, s.frozenDC, s.cur.x - half, s.cur.y - half, n, n, SRCCOPY);
        RECT c{ L.loupe.left + half * L.cell, L.loupe.top + half * L.cell, L.loupe.left + (half + 1) * L.cell, L.loupe.top + (half + 1) * L.cell };
        RECT co = c;
        InflateRect(&co, 1, 1);
        FrameColor(mem, co, RGB(0, 0, 0), 1);
        FrameColor(mem, c, RGB(255, 255, 255), 2);
        FrameColor(mem, L.loupe, kPanel, 1);
        FillRectColor(mem, L.info, kPanel);
        DWORD px = 0;
        if (s.cur.x >= 0 && s.cur.y >= 0 && s.cur.x < s.frozen->w && s.cur.y < s.frozen->h) px = s.frozen->at(s.cur.x, s.cur.y);
        int r = (px >> 16) & 255, g = (px >> 8) & 255, b = px & 255;
        int pad = sc(10);
        RECT sw{ L.info.left + pad, L.info.top + sc(26), L.info.left + pad + sc(14), L.info.top + sc(40) };
        FillRectColor(mem, sw, RGB(r, g, b));
        FrameColor(mem, sw, RGB(255, 255, 255), 1);
        SetBkMode(mem, TRANSPARENT);
        SetTextColor(mem, RGB(0xE6, 0xE6, 0xE6));
        HGDIOBJ of = SelectObject(mem, s.font);
        std::wstring pos = FormatW(L"X %d   Y %d", s.cur.x + s.virt.left, s.cur.y + s.virt.top);
        RECT t1{ L.info.left + pad, L.info.top + sc(6), L.info.right - pad, L.info.top + sc(22) };
        DrawTextW(mem, pos.c_str(), -1, &t1, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
        SelectObject(mem, s.fontBold);
        SetTextColor(mem, RGB(255, 255, 255));
        std::wstring hex = FormatW(L"#%02X%02X%02X", r, g, b);
        RECT t2{ sw.right + sc(8), sw.top - sc(2), L.info.right - pad, sw.bottom + sc(2) };
        DrawTextW(mem, hex.c_str(), -1, &t2, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
        SelectObject(mem, of);
    }

    // Lišta s nápovědou ke klávesám.
    {
        FillRectColor(mem, L.hint, RGB(0x20, 0x20, 0x20));
        SetBkMode(mem, TRANSPARENT);
        SetTextColor(mem, RGB(0xE6, 0xE6, 0xE6));
        HGDIOBJ of = SelectObject(mem, s.font);
        RECT t = L.hint;
        DrawTextW(mem, L.hintText.c_str(), -1, &t, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
        SelectObject(mem, of);
    }

    SetViewportOrgEx(mem, 0, 0, nullptr);
    BitBlt(dc, clip.left, clip.top, cw, ch, mem, 0, 0, SRCCOPY);
    SelectObject(mem, ob);
    DeleteObject(bb);
    DeleteDC(mem);
}

void Refresh(Sel& s, bool /*selChanged*/) {
    HDC mem = CreateCompatibleDC(nullptr);
    Layout next = Compute(s, mem);
    DeleteDC(mem);
    Invalidate(s, g_last, next);
    g_last = next;
    UpdateWindow(s.hwnd);  // kreslit hned, ne až s nízkou prioritou WM_PAINT
}

void Finish(Sel& s, bool ok) {
    if (ok) {
        RECT r;
        if (!CurrentSel(s, r) || r.right - r.left < 1 || r.bottom - r.top < 1) return;
        RECT all{ 0, 0, s.frozen->w, s.frozen->h };
        IntersectRect(&r, &r, &all);
        if (IsRectEmpty(&r)) return;
        s.result = r;
    }
    s.ok = ok;
    s.done = true;
}

void MoveCursorBy(Sel& s, int dx, int dy) {
    POINT p;
    GetCursorPos(&p);
    SetCursorPos(p.x + dx, p.y + dy);
    s.cur = { p.x + dx - s.virt.left, p.y + dy - s.virt.top };
    Refresh(s, true);
}

LRESULT SelProcImpl(HWND h, UINT m, WPARAM wp, LPARAM lp);
LRESULT CALLBACK SelProc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
    try {
        return SelProcImpl(h, m, wp, lp);
    } catch (const std::bad_alloc&) {   // výjimka nesmí projít přes systémový kód
        ReportNoMemory(nullptr);
        return 0;
    }
}

LRESULT SelProcImpl(HWND h, UINT m, WPARAM wp, LPARAM lp) {
    Sel* s = g_sel;
    if (!s) return DefWindowProcW(h, m, wp, lp);
    switch (m) {
    case WM_PAINT: {
        // Kreslit každý obdélník oblasti zvlášť: čáry přes celou obrazovku jsou úzké pruhy,
        // jejich obalový obdélník by byl celá obrazovka.
        HRGN rgn = CreateRectRgn(0, 0, 0, 0);
        int kind = GetUpdateRgn(h, rgn, FALSE);
        std::vector<BYTE> buf;
        if (kind != ERROR && kind != NULLREGION) {
            DWORD n = GetRegionData(rgn, 0, nullptr);
            buf.resize(n);
            if (!GetRegionData(rgn, n, reinterpret_cast<RGNDATA*>(buf.data()))) buf.clear();
        }
        DeleteObject(rgn);
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        const auto* rd = buf.empty() ? nullptr : reinterpret_cast<const RGNDATA*>(buf.data());
        if (rd && rd->rdh.nCount <= 512) {
            const RECT* r = reinterpret_cast<const RECT*>(rd->Buffer);
            for (DWORD i = 0; i < rd->rdh.nCount; ++i) Paint(*s, dc, g_last, r[i]);
        } else {
            Paint(*s, dc, g_last, ps.rcPaint);
        }
        EndPaint(h, &ps);
        return 0;
    }
    case WM_ERASEBKGND:
        return 1;
    case WM_SETCURSOR:
        SetCursor(LoadCursorW(nullptr, IDC_CROSS));
        return TRUE;
    case WM_MOUSEMOVE: {
        POINT p{ (short)LOWORD(lp), (short)HIWORD(lp) };
        if (p.x == s->cur.x && p.y == s->cur.y) return 0;
        s->cur = p;
        if (s->anchored && (wp & MK_LBUTTON)) s->dragged = true;
        Refresh(*s, true);
        return 0;
    }
    case WM_LBUTTONDOWN:
        s->pressed = true;
        SetCapture(h);
        s->cur = { (short)LOWORD(lp), (short)HIWORD(lp) };
        if (s->mode == Mode::Area) {
            if (!s->anchored) {
                s->anchored = true;
                s->dragged = false;
                s->anchor = s->cur;
                Refresh(*s, true);
            } else {
                Finish(*s, true);
            }
        }
        return 0;
    case WM_LBUTTONUP:
        if (!s->pressed) return 0;
        s->pressed = false;
        ReleaseCapture();
        s->cur = { (short)LOWORD(lp), (short)HIWORD(lp) };
        if (s->mode == Mode::Area) {
            if (s->anchored && s->dragged) Finish(*s, true);
        } else {
            Finish(*s, true);
        }
        return 0;
    case WM_RBUTTONUP:
        if (s->mode == Mode::Area && s->anchored) {
            s->anchored = false;
            Refresh(*s, true);
        } else {
            Finish(*s, false);
        }
        return 0;
    case WM_KEYDOWN:
    case WM_SYSKEYDOWN: {
        int step = (GetKeyState(VK_SHIFT) & 0x8000) ? 10 : 1;
        switch (wp) {
        case VK_ESCAPE: Finish(*s, false); return 0;
        case VK_RETURN:
            if (lp & 0x40000000) return 0;   // automatické opakování drženého Enteru
            if (s->mode == Mode::Area && !s->anchored) {
                s->anchored = true;
                s->anchor = s->cur;
                Refresh(*s, true);
            } else {
                Finish(*s, true);
            }
            return 0;
        case VK_SPACE:
            if (s->mode == Mode::Area && s->anchored) {
                POINT a = s->anchor;
                s->anchor = s->cur;
                SetCursorPos(a.x + s->virt.left, a.y + s->virt.top);
                s->cur = a;
                Refresh(*s, true);
            }
            return 0;
        case VK_F6:
            g_cfg.selLoupe = !g_cfg.selLoupe;
            Refresh(*s, true);
            return 0;
        case VK_ADD: case VK_OEM_PLUS:
        case VK_SUBTRACT: case VK_OEM_MINUS: {
            bool in = wp == VK_ADD || wp == VK_OEM_PLUS;   // přiblížit = méně pixelů v lupě
            g_cfg.selLoupePx = std::clamp((g_cfg.selLoupePx | 1) + (in ? -2 : 2), 5, 41);
            g_cfg.selLoupe = true;
            Refresh(*s, true);
            return 0;
        }
        case VK_LEFT: case VK_RIGHT: case VK_UP: case VK_DOWN: {
            int dx = wp == VK_LEFT ? -step : wp == VK_RIGHT ? step : 0;
            int dy = wp == VK_UP ? -step : wp == VK_DOWN ? step : 0;
            if (GetKeyState(VK_CONTROL) & 0x8000) {
                if (s->mode == Mode::Fixed) {   // Ctrl+šipky: velikost pevného obdélníku
                    g_cfg.fixedW = std::clamp(g_cfg.fixedW + dx, 1, 30000);
                    g_cfg.fixedH = std::clamp(g_cfg.fixedH + dy, 1, 30000);
                    Refresh(*s, true);
                    return 0;
                }
                if (s->mode == Mode::Area && s->anchored) {   // Ctrl+šipky: posun celého výběru
                    s->anchor.x += dx;
                    s->anchor.y += dy;
                }
            }
            MoveCursorBy(*s, dx, dy);
            return 0;
        }
        case VK_CONTROL: Refresh(*s, true); return 0;
        }
        break;
    }
    case WM_KEYUP:
        if (wp == VK_CONTROL) Refresh(*s, true);
        return 0;
    case WM_DPICHANGED:
        return 0;  // okno pokrývá celou virtuální plochu, velikost neměnit
    case WM_ACTIVATE:
        if (LOWORD(wp) == WA_INACTIVE && !s->done) {
            // Jiná aplikace vzala popředí: výběr nezahazovat, jen se vrátit nahoru.
            SetWindowPos(h, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        }
        return 0;
    case WM_CLOSE:
        Finish(*s, false);
        return 0;
    }
    return DefWindowProcW(h, m, wp, lp);
}

bool IsCloaked(HWND h) {
    DWORD c = 0;
    return SUCCEEDED(DwmGetWindowAttribute(h, DWMWA_CLOAKED, &c, sizeof c)) && c != 0;
}

struct EnumCtx {
    Sel* s;
    int topIndex;
    DWORD selfPid;
};

BOOL CALLBACK EnumChild(HWND h, LPARAM lp) {
    auto* c = reinterpret_cast<EnumCtx*>(lp);
    if (!IsWindowVisible(h)) return TRUE;
    RECT r;
    if (!GetWindowRect(h, &r) || IsRectEmpty(&r)) return TRUE;
    OffsetRect(&r, -c->s->virt.left, -c->s->virt.top);
    c->s->wins.push_back({ r, c->topIndex, true });
    return TRUE;
}

BOOL CALLBACK EnumTop(HWND h, LPARAM lp) {
    auto* c = reinterpret_cast<EnumCtx*>(lp);
    if (!IsWindowVisible(h) || IsIconic(h) || IsCloaked(h)) return TRUE;
    DWORD pid = 0;
    GetWindowThreadProcessId(h, &pid);
    if (pid == c->selfPid) return TRUE;
    RECT r{};
    if (FAILED(DwmGetWindowAttribute(h, DWMWA_EXTENDED_FRAME_BOUNDS, &r, sizeof r)) || IsRectEmpty(&r))
        GetWindowRect(h, &r);
    if (IsRectEmpty(&r)) return TRUE;
    LONG ex = GetWindowLongW(h, GWL_EXSTYLE);
    if ((ex & WS_EX_TRANSPARENT) && (ex & WS_EX_LAYERED)) return TRUE;  // průhledné vrstvy (např. efekty) přeskočit
    OffsetRect(&r, -c->s->virt.left, -c->s->virt.top);
    int idx = (int)c->s->wins.size();
    c->s->wins.push_back({ r, idx, false });
    EnumCtx cc{ c->s, idx, c->selfPid };
    EnumChildWindows(h, EnumChild, reinterpret_cast<LPARAM>(&cc));
    return TRUE;
}

}  // namespace

bool RunSelection(HINSTANCE inst, Mode mode, const Shot& frozen, const RECT& virt, RECT& out) {
    static bool registered = false;
    if (!registered) {
        WNDCLASSEXW wc{ sizeof wc };
        wc.lpfnWndProc = SelProc;
        wc.hInstance = inst;
        wc.hCursor = LoadCursorW(nullptr, IDC_CROSS);
        wc.lpszClassName = L"OKSnapSelection";
        RegisterClassExW(&wc);
        registered = true;
    }
    Sel s;
    s.mode = mode;
    s.frozen = &frozen;
    s.virt = virt;
    s.frozenDC = MakeDibDC(frozen, s.frozenBmp, s.frozenOld, false);
    s.dimDC = MakeDibDC(frozen, s.dimBmp, s.dimOld, true);
    if (!s.frozenDC || !s.dimDC) {
        if (s.frozenDC) { SelectObject(s.frozenDC, s.frozenOld); DeleteObject(s.frozenBmp); DeleteDC(s.frozenDC); }
        if (s.dimDC) { SelectObject(s.dimDC, s.dimOld); DeleteObject(s.dimBmp); DeleteDC(s.dimDC); }
        return false;
    }
    if (mode == Mode::Window) {
        EnumCtx c{ &s, 0, GetCurrentProcessId() };
        EnumWindows(EnumTop, reinterpret_cast<LPARAM>(&c));
    }
    POINT p;
    GetCursorPos(&p);
    s.cur = { p.x - virt.left, p.y - virt.top };
    g_sel = &s;
    g_last = Layout{};

    s.hwnd = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW, L"OKSnapSelection", T(L"OKSnap výběr"),
                             WS_POPUP, virt.left, virt.top, virt.right - virt.left, virt.bottom - virt.top,
                             nullptr, nullptr, inst, nullptr);
    ShowWindow(s.hwnd, SW_SHOW);
    SetForegroundWindow(s.hwnd);
    SetFocus(s.hwnd);
    Refresh(s, true);

    MSG msg{};
    bool quit = !s.hwnd;
    while (!quit && !s.done) {
        BOOL r = GetMessageW(&msg, nullptr, 0, 0);
        if (r <= 0) { quit = true; break; }
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    if (quit && msg.message == WM_QUIT) PostQuitMessage((int)msg.wParam);   // WM_QUIT předat hlavní smyčce
    DestroyWindow(s.hwnd);
    g_sel = nullptr;
    SelectObject(s.frozenDC, s.frozenOld);
    SelectObject(s.dimDC, s.dimOld);
    DeleteObject(s.frozenBmp);
    DeleteObject(s.dimBmp);
    DeleteDC(s.frozenDC);
    DeleteDC(s.dimDC);
    if (s.font) DeleteObject(s.font);
    if (s.fontBold) DeleteObject(s.fontBold);
    if (s.ok) out = s.result;
    return s.ok;
}
