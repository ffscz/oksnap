// Ukládání a načítání přes WIC, schránka (CF_DIB + PNG).
#include "app.h"
#include "i18n.h"
#include <wincodec.h>
#include <shlwapi.h>
#include <objidl.h>
#include <shobjidl.h>
#include <climits>

namespace {
IWICImagingFactory* g_wic = nullptr;

template <class T> void Release(T*& p) { if (p) { p->Release(); p = nullptr; } }

GUID ContainerFor(const std::wstring& ext) {
    if (ext == L"jpg" || ext == L"jpeg") return GUID_ContainerFormatJpeg;
    if (ext == L"bmp") return GUID_ContainerFormatBmp;
    if (ext == L"gif") return GUID_ContainerFormatGif;
    if (ext == L"tif" || ext == L"tiff") return GUID_ContainerFormatTiff;
    return GUID_ContainerFormatPng;
}

std::wstring LowerExt(const std::wstring& path) {
    size_t d = path.find_last_of(L'.');
    std::wstring e = d == std::wstring::npos ? L"" : path.substr(d + 1);
    for (auto& ch : e) ch = (wchar_t)towlower(ch);
    return e;
}

std::wstring FormatOfContainer(const GUID& c) {
    if (c == GUID_ContainerFormatJpeg) return L"jpg";
    if (c == GUID_ContainerFormatBmp) return L"bmp";
    if (c == GUID_ContainerFormatGif) return L"gif";
    if (c == GUID_ContainerFormatTiff) return L"tif";
    return L"png";
}

struct EncOpt {
    int depth = 24;        // 1, 4, 8, 15, 16, 24, 32
    int transparent = 0;   // 0 žádná, 1 až 5 podle Config::transparentPick
    int quality = 90;
};

// Barva pixelu, který určuje průhlednost (BGR bez alfy).
DWORD KeyColor(const Shot& s, int pick) {
    int x = 0, y = 0;
    switch (pick) {
    case 2: x = s.w - 1; break;
    case 3: y = s.h - 1; break;
    case 4: x = s.w - 1; y = s.h - 1; break;
    case 5: x = s.w / 2; y = s.h / 2; break;
    default: break;
    }
    return s.at(x, y) & 0x00FFFFFF;
}

HRESULT EncodeTo(IStream* stream, const Shot& s, const GUID& container, const EncOpt& o) {
    const std::wstring fmt = FormatOfContainer(container);
    int depth = o.depth;
    if (!FormatSupportsDepth(fmt, depth)) depth = fmt == L"gif" ? 8 : 24;
    bool trans = o.transparent >= 1 && o.transparent <= 5 && (fmt == L"png" || fmt == L"gif");
    if (trans && depth == 24) depth = 32;   // PNG s průhledností potřebuje alfa kanál
    DWORD key = trans ? KeyColor(s, o.transparent) : 0;

    WICPixelFormatGUID want = GUID_WICPixelFormat24bppBGR;
    UINT colors = 0;   // > 0 = indexované barvy
    switch (depth) {
    case 1: want = GUID_WICPixelFormat1bppIndexed; colors = 2; break;
    case 4: want = GUID_WICPixelFormat4bppIndexed; colors = 16; break;
    case 8: want = GUID_WICPixelFormat8bppIndexed; colors = 256; break;
    case 15: want = GUID_WICPixelFormat16bppBGR555; break;
    case 16: want = GUID_WICPixelFormat16bppBGR565; break;
    case 32: want = fmt == L"bmp" ? GUID_WICPixelFormat32bppBGR : GUID_WICPixelFormat32bppBGRA; break;
    default: break;
    }
    if (fmt == L"gif") want = GUID_WICPixelFormat8bppIndexed;   // GIF má vždy 8 bit, méně barev = menší paleta

    // Zdroj: u 32 bit s průhledností dostanou pixely klíčové barvy alfu 0.
    std::vector<BYTE> alphaPx;
    const BYTE* src = s.px.data();
    if (trans && !colors) {
        alphaPx = s.px;
        DWORD* p = reinterpret_cast<DWORD*>(alphaPx.data());
        for (size_t i = 0, n = (size_t)s.w * s.h; i < n; ++i)
            if ((p[i] & 0x00FFFFFF) == key) p[i] = key;   // alfa 0
        src = alphaPx.data();
    }

    IWICBitmapEncoder* enc = nullptr;
    IWICBitmapFrameEncode* frame = nullptr;
    IPropertyBag2* props = nullptr;
    IWICBitmap* bmp = nullptr;
    IWICFormatConverter* conv = nullptr;
    IWICPalette* pal = nullptr;
    IWICPalette* outPal = nullptr;
    const int quality = o.quality;
    HRESULT hr = g_wic->CreateEncoder(container, nullptr, &enc);
    if (SUCCEEDED(hr)) hr = enc->Initialize(stream, WICBitmapEncoderNoCache);
    if (SUCCEEDED(hr)) hr = enc->CreateNewFrame(&frame, &props);
    if (SUCCEEDED(hr) && container == GUID_ContainerFormatJpeg && props) {
        PROPBAG2 opt{};
        opt.pstrName = const_cast<LPOLESTR>(L"ImageQuality");
        VARIANT v;
        VariantInit(&v);
        v.vt = VT_R4;
        v.fltVal = std::clamp(quality, 1, 100) / 100.0f;
        props->Write(1, &opt, &v);
    }
    if (SUCCEEDED(hr)) hr = frame->Initialize(props);
    if (SUCCEEDED(hr)) hr = frame->SetSize(s.w, s.h);
    if (SUCCEEDED(hr))
        hr = g_wic->CreateBitmapFromMemory(s.w, s.h, GUID_WICPixelFormat32bppBGRA, s.w * 4,
                                           (UINT)s.px.size(), const_cast<BYTE*>(src), &bmp);
    if (SUCCEEDED(hr)) hr = frame->SetPixelFormat(&want);   // kodek může vrátit nejbližší, který umí
    UINT bpp = 24;
    if (want == GUID_WICPixelFormat1bppIndexed) bpp = 1;
    else if (want == GUID_WICPixelFormat2bppIndexed) bpp = 2;
    else if (want == GUID_WICPixelFormat4bppIndexed) bpp = 4;
    else if (want == GUID_WICPixelFormat8bppIndexed) bpp = 8;
    else if (want == GUID_WICPixelFormat16bppBGR555 || want == GUID_WICPixelFormat16bppBGR565) bpp = 16;
    else if (want == GUID_WICPixelFormat32bppBGR || want == GUID_WICPixelFormat32bppBGRA) bpp = 32;
    bool indexed = bpp <= 8;
    if (indexed) {
        if (!colors) colors = 1u << bpp;
        colors = std::min(colors, 1u << bpp);
    }
    UINT keyIndex = 0;
    bool keyFound = false;
    if (SUCCEEDED(hr)) hr = g_wic->CreateFormatConverter(&conv);
    if (SUCCEEDED(hr) && indexed) {
        hr = g_wic->CreatePalette(&pal);
        if (SUCCEEDED(hr)) {
            if (colors == 2 && !trans) hr = pal->InitializePredefined(WICBitmapPaletteTypeFixedBW, FALSE);
            else hr = pal->InitializeFromBitmap(bmp, colors, FALSE);
        }
        if (SUCCEEDED(hr) && trans) {
            // Klíčová barva musí být v paletě přesně; jinak nahradí nejbližší položku.
            WICColor cols[256]{};
            UINT n = 0;
            hr = pal->GetColors(256, cols, &n);
            if (SUCCEEDED(hr) && n) {
                const WICColor want32 = 0xFF000000u | key;
                UINT best = 0, bestD = UINT_MAX;
                for (UINT i = 0; i < n; ++i) {
                    if (cols[i] == want32) { best = i; bestD = 0; break; }
                    int dr = (int)((cols[i] >> 16) & 255) - (int)((key >> 16) & 255);
                    int dg = (int)((cols[i] >> 8) & 255) - (int)((key >> 8) & 255);
                    int db = (int)(cols[i] & 255) - (int)(key & 255);
                    UINT d = (UINT)(dr * dr + dg * dg + db * db);
                    if (d < bestD) { bestD = d; best = i; }
                }
                cols[best] = want32;
                hr = pal->InitializeCustom(cols, n);   // neprůhledná paleta pro převod
                keyIndex = best;
                keyFound = true;
                if (SUCCEEDED(hr)) hr = g_wic->CreatePalette(&outPal);
                cols[best] = key;                       // stejná paleta, klíčová barva s alfou 0
                if (SUCCEEDED(hr)) hr = outPal->InitializeCustom(cols, n);
            }
        }
        if (SUCCEEDED(hr)) hr = frame->SetPalette(outPal ? outPal : pal);
    }
    if (SUCCEEDED(hr))
        hr = conv->Initialize(bmp, want, indexed && !trans ? WICBitmapDitherTypeErrorDiffusion : WICBitmapDitherTypeNone,
                              indexed ? pal : nullptr, 0.0, WICBitmapPaletteTypeCustom);
    if (SUCCEEDED(hr) && keyFound && fmt == L"gif") {
        // GIF: průhlednost v rozšíření Graphic Control (když kodek nepřevezme alfu z palety).
        IWICMetadataQueryWriter* mw = nullptr;
        if (SUCCEEDED(frame->GetMetadataQueryWriter(&mw)) && mw) {
            PROPVARIANT v;
            PropVariantInit(&v);
            v.vt = VT_BOOL;
            v.boolVal = VARIANT_TRUE;
            mw->SetMetadataByName(L"/grctlext/TransparencyFlag", &v);
            PropVariantInit(&v);
            v.vt = VT_UI1;
            v.bVal = (BYTE)keyIndex;
            mw->SetMetadataByName(L"/grctlext/TransparentColorIndex", &v);
            mw->Release();
        }
    }
    // Pixely se zapíšou přímo (WritePixels), aby kodek nepřepočítal indexy proti jiné paletě.
    if (SUCCEEDED(hr)) {
        UINT stride = (((UINT)s.w * bpp + 31) / 32) * 4;
        std::vector<BYTE> out;
        try { out.resize((size_t)stride * s.h); } catch (...) { hr = E_OUTOFMEMORY; }
        if (SUCCEEDED(hr)) hr = conv->CopyPixels(nullptr, stride, (UINT)out.size(), out.data());
        if (SUCCEEDED(hr)) hr = frame->WritePixels((UINT)s.h, stride, (UINT)out.size(), out.data());
    }
    if (SUCCEEDED(hr)) hr = frame->Commit();
    if (SUCCEEDED(hr)) hr = enc->Commit();
    Release(outPal);
    Release(pal);
    Release(conv);
    Release(bmp);
    Release(props);
    Release(frame);
    Release(enc);
    return hr;
}
}  // namespace

bool ImageInit() {
    return SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&g_wic)));
}

void ImageDone() { Release(g_wic); }

std::wstring ExtForFormat(const std::wstring& fmt) {
    if (fmt == L"jpg" || fmt == L"jpeg") return L"jpg";
    if (fmt == L"bmp" || fmt == L"gif") return fmt;
    if (fmt == L"tif" || fmt == L"tiff") return L"tif";
    return L"png";
}

void ReportNoMemory(HWND owner) {
    MessageBoxW(owner, T(L"Na tuto operaci nestačí paměť. Obrázek zůstává beze změny."), APP_NAME, MB_OK | MB_ICONWARNING);
}

bool SaveImage(const Shot& s, const std::wstring& path, std::wstring& err, HRESULT* hrOut, bool replace) {
    if (hrOut) *hrOut = E_FAIL;
    if (s.empty() || !g_wic) { err = T(L"Není co uložit."); return false; }
    // Zápis do dočasného souboru a přejmenování: rozpracovaný soubor nikdy nepřepíše hotový.
    static LONG counter = 0;
    std::wstring tmp = path + FormatW(L".%lu-%llx-%ld.tmp", GetCurrentProcessId(), GetTickCount64(), InterlockedIncrement(&counter));
    IStream* st = nullptr;
    HRESULT hr = SHCreateStreamOnFileEx(tmp.c_str(), STGM_FAILIFTHERE | STGM_WRITE | STGM_SHARE_EXCLUSIVE,
                                        FILE_ATTRIBUTE_NORMAL, TRUE, nullptr, &st);
    const bool created = SUCCEEDED(hr);   // cizí soubor stejného jména nikdy nemazat
    EncOpt o;
    o.depth = g_cfg.colorDepth;
    o.transparent = g_cfg.transparentPick;
    o.quality = g_cfg.jpegQuality;
    if (SUCCEEDED(hr)) hr = EncodeTo(st, s, ContainerFor(LowerExt(path)), o);
    Release(st);
    if (SUCCEEDED(hr) && !MoveFileExW(tmp.c_str(), path.c_str(), (replace ? MOVEFILE_REPLACE_EXISTING : 0) | MOVEFILE_WRITE_THROUGH))
        hr = HRESULT_FROM_WIN32(GetLastError());
    if (hrOut) *hrOut = hr;
    if (FAILED(hr)) {
        if (created) DeleteFileW(tmp.c_str());
        wchar_t* msg = nullptr;
        FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
                       nullptr, (DWORD)hr, 0, (LPWSTR)&msg, 0, nullptr);
        std::wstring m = msg ? msg : L"";
        while (!m.empty() && (m.back() == L'\r' || m.back() == L'\n' || m.back() == L' ')) m.pop_back();
        err = FormatW(T(L"Uložení selhalo (0x%08X) %s"), (unsigned)hr, m.c_str());
        if (msg) LocalFree(msg);
        return false;
    }
    return true;
}

bool LoadImageFile(const std::wstring& path, Shot& out, std::wstring& err, HWND owner) {
    IWICBitmapDecoder* dec = nullptr;
    IWICBitmapFrameDecode* fr = nullptr;
    IWICFormatConverter* conv = nullptr;
    HRESULT hr = g_wic ? g_wic->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ,
                                                         WICDecodeMetadataCacheOnDemand, &dec) : E_FAIL;
    if (SUCCEEDED(hr)) hr = dec->GetFrame(0, &fr);
    if (SUCCEEDED(hr)) hr = g_wic->CreateFormatConverter(&conv);
    if (SUCCEEDED(hr)) hr = conv->Initialize(fr, GUID_WICPixelFormat32bppBGRA, WICBitmapDitherTypeNone, nullptr, 0.0, WICBitmapPaletteTypeCustom);
    UINT w = 0, h = 0;
    if (SUCCEEDED(hr)) hr = conv->GetSize(&w, &h);
    if (SUCCEEDED(hr) && (w == 0 || h == 0 || (unsigned long long)w * h > 400000000ull)) hr = E_INVALIDARG;
    // Malý soubor může mít obří rozměry (1 pixel = 4 B v paměti): nad 100 Mpx rozhodne uživatel.
    bool refused = SUCCEEDED(hr) && owner && (unsigned long long)w * h > 100000000ull &&
                   MessageBoxW(owner, FormatW(T(L"Obrázek má %u × %u px a v paměti zabere asi %u MB.\n\nChcete ho otevřít?"),
                                              w, h, (UINT)((unsigned long long)w * h * 4 >> 20)).c_str(),
                               APP_NAME, MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2) != IDYES;
    if (refused) hr = E_ABORT;
    if (SUCCEEDED(hr)) {
        Shot s;
        s.w = (int)w;
        s.h = (int)h;
        try { s.px.resize((size_t)w * h * 4); } catch (const std::bad_alloc&) { hr = E_OUTOFMEMORY; }
        if (SUCCEEDED(hr)) hr = conv->CopyPixels(nullptr, w * 4, (UINT)s.px.size(), s.px.data());
        if (SUCCEEDED(hr)) {
            // Průhlednost složit na bílou, aby se obrázek dal dál zpracovat jako neprůhledný.
            DWORD* p = reinterpret_cast<DWORD*>(s.px.data());
            for (size_t i = 0, n = (size_t)w * h; i < n; ++i) {
                DWORD c = p[i];
                UINT a = c >> 24;
                if (a == 255) continue;
                auto mix = [a](UINT ch) { return (ch * a + 255 * (255 - a)) / 255; };
                p[i] = 0xFF000000u | (mix((c >> 16) & 255) << 16) | (mix((c >> 8) & 255) << 8) | mix(c & 255);
            }
            out = std::move(s);
        }
    }
    Release(conv);
    Release(fr);
    Release(dec);
    if (refused) { err.clear(); return false; }
    if (FAILED(hr)) { err = FormatW(T(L"Obrázek nejde otevřít (0x%08X)."), (unsigned)hr); return false; }
    return true;
}

bool CopyToClipboard(HWND owner, const Shot& s) {
    if (s.empty()) return false;
    // CF_DIB, 32 bit BI_RGB, zdola nahoru (nejširší podpora v aplikacích).
    size_t img = (size_t)s.w * s.h * 4;
    HGLOBAL dib = GlobalAlloc(GMEM_MOVEABLE, sizeof(BITMAPINFOHEADER) + img);
    if (!dib) return false;
    auto* bih = static_cast<BITMAPINFOHEADER*>(GlobalLock(dib));
    if (!bih) {
        GlobalFree(dib);
        return false;
    }
    *bih = {};
    bih->biSize = sizeof(BITMAPINFOHEADER);
    bih->biWidth = s.w;
    bih->biHeight = s.h;
    bih->biPlanes = 1;
    bih->biBitCount = 32;
    bih->biCompression = BI_RGB;
    bih->biSizeImage = (DWORD)img;
    BYTE* dst = reinterpret_cast<BYTE*>(bih + 1);
    for (int y = 0; y < s.h; ++y)
        memcpy(dst + (size_t)(s.h - 1 - y) * s.w * 4, &s.px[(size_t)y * s.w * 4], (size_t)s.w * 4);
    GlobalUnlock(dib);

    // PNG pro aplikace, které ho umí (prohlížeče, Office, Teams).
    HGLOBAL png = nullptr;
    IStream* st = nullptr;
    if (g_wic && SUCCEEDED(CreateStreamOnHGlobal(nullptr, FALSE, &st))) {
        EncOpt o;
        o.quality = 100;
        bool encoded = SUCCEEDED(EncodeTo(st, s, GUID_ContainerFormatPng, o));
        STATSTG ss{};
        if (encoded) encoded = SUCCEEDED(st->Stat(&ss, STATFLAG_NONAME));
        if (FAILED(GetHGlobalFromStream(st, &png))) png = nullptr;
        st->Release();
        if (png && encoded) {   // blok proudu bývá větší než data: zkrátit, aby za PNG nebyly zbytky paměti
            HGLOBAL fit = GlobalReAlloc(png, (SIZE_T)ss.cbSize.QuadPart, GMEM_MOVEABLE);
            if (fit) png = fit;
            else encoded = false;
        }
        if (png && !encoded) {
            GlobalFree(png);
            png = nullptr;
        }
    }

    if (!OpenClipboard(owner)) {
        GlobalFree(dib);
        if (png) GlobalFree(png);
        return false;
    }
    EmptyClipboard();
    bool ok = SetClipboardData(CF_DIB, dib) != nullptr;
    if (!ok) GlobalFree(dib);
    if (png) {
        UINT fmt = RegisterClipboardFormatW(L"PNG");
        if (!SetClipboardData(fmt, png)) GlobalFree(png);
    }
    // Snímek obrazovky nepatří do historie schránky (Win+V) ani do cloudové schránky.
    for (const wchar_t* name : { L"CanIncludeInClipboardHistory", L"CanUploadToCloudClipboard" }) {
        if (HGLOBAL g = GlobalAlloc(GMEM_MOVEABLE, sizeof(DWORD))) {
            if (auto* d = static_cast<DWORD*>(GlobalLock(g))) {
                *d = 0;
                GlobalUnlock(g);
                if (SetClipboardData(RegisterClipboardFormatW(name), g)) continue;
            }
            GlobalFree(g);
        }
    }
    CloseClipboard();
    return ok;
}

bool PasteFromClipboard(HWND owner, Shot& out) {
    if (!IsClipboardFormatAvailable(CF_DIB) || !OpenClipboard(owner)) return false;
    bool ok = false;
    HANDLE h = GetClipboardData(CF_DIB);
    auto* bih = h ? static_cast<BITMAPINFOHEADER*>(GlobalLock(h)) : nullptr;
    SIZE_T gsz = h ? GlobalSize(h) : 0;
    if (bih && (gsz < sizeof(BITMAPINFOHEADER) || bih->biSize < sizeof(BITMAPINFOHEADER) || bih->biSize > gsz)) {
        GlobalUnlock(h);
        bih = nullptr;
    }
    if (bih) {
        int w = bih->biWidth, hh = bih->biHeight == INT_MIN ? 0 : std::abs(bih->biHeight);
        bool bottomUp = bih->biHeight > 0;
        int bpp = bih->biBitCount;
        if (w > 0 && hh > 0 && (bpp == 24 || bpp == 32) &&
            (bih->biCompression == BI_RGB || bih->biCompression == BI_BITFIELDS)) {
            const BYTE* src = reinterpret_cast<const BYTE*>(bih) + bih->biSize +
                              (bih->biCompression == BI_BITFIELDS && bih->biSize == sizeof(BITMAPINFOHEADER) ? 12 : 0);
            size_t stride = (((size_t)w * bpp + 31) / 32) * 4;
            size_t off = (size_t)(src - reinterpret_cast<const BYTE*>(bih));
            if (off > gsz || stride * (size_t)hh > gsz - off || (size_t)w * hh > (size_t)1 << 28) {
                GlobalUnlock(h);
                CloseClipboard();
                return false;
            }
            Shot s;
            s.w = w;
            s.h = hh;
            try {
                s.px.resize((size_t)w * hh * 4);
            } catch (const std::bad_alloc&) {   // schránku uvolnit, hlášení zajistí okenní procedura
                GlobalUnlock(h);
                CloseClipboard();
                throw;
            }
            DWORD* d = reinterpret_cast<DWORD*>(s.px.data());
            for (int y = 0; y < hh; ++y) {
                const BYTE* row = src + stride * (bottomUp ? (hh - 1 - y) : y);
                for (int x = 0; x < w; ++x) {
                    const BYTE* p = row + (size_t)x * (bpp / 8);
                    d[(size_t)y * w + x] = 0xFF000000u | (p[2] << 16) | (p[1] << 8) | p[0];
                }
            }
            out = std::move(s);
            ok = true;
        }
        GlobalUnlock(h);
    }
    CloseClipboard();
    return ok;
}

bool FormatSupportsDepth(const std::wstring& fmt, int depth) {
    std::wstring f = ExtForFormat(fmt);
    if (f == L"jpg") return depth == 24;
    if (f == L"gif") return depth == 1 || depth == 4 || depth == 8;
    if (f == L"bmp") return depth == 1 || depth == 4 || depth == 8 || depth == 15 || depth == 16 || depth == 24 || depth == 32;
    return depth == 1 || depth == 4 || depth == 8 || depth == 24 || depth == 32;   // png, tif
}

namespace {
// Datum a čas podle vzoru ve stylu Delphi (jako MWSnap 3): yyyy yy mm m dd d hh h nn n ss s zzz.
// "mm" hned po hodinách znamená minuty. Ostatní znaky se opíšou.
std::wstring FormatDateTime(const std::wstring& f, const SYSTEMTIME& t) {
    std::wstring out;
    bool afterHour = false;
    size_t i = 0;
    auto run = [&](wchar_t c) {
        size_t n = 0;
        while (i + n < f.size() && towlower(f[i + n]) == c) ++n;
        return n;
    };
    while (i < f.size()) {
        wchar_t c = (wchar_t)towlower(f[i]);
        size_t n = (c == L'y' || c == L'm' || c == L'd' || c == L'h' || c == L'n' || c == L's' || c == L'z') ? run(c) : 0;
        if (!n) { out += f[i++]; continue; }
        switch (c) {
        case L'y': out += n >= 3 ? FormatW(L"%04d", t.wYear) : FormatW(L"%02d", t.wYear % 100); afterHour = false; break;
        case L'm':
            if (afterHour) out += n >= 2 ? FormatW(L"%02d", t.wMinute) : FormatW(L"%d", t.wMinute);
            else out += n >= 2 ? FormatW(L"%02d", t.wMonth) : FormatW(L"%d", t.wMonth);
            afterHour = false;
            break;
        case L'd': out += n >= 2 ? FormatW(L"%02d", t.wDay) : FormatW(L"%d", t.wDay); afterHour = false; break;
        case L'h': out += n >= 2 ? FormatW(L"%02d", t.wHour) : FormatW(L"%d", t.wHour); afterHour = true; break;
        case L'n': out += n >= 2 ? FormatW(L"%02d", t.wMinute) : FormatW(L"%d", t.wMinute); afterHour = false; break;
        case L's': out += n >= 2 ? FormatW(L"%02d", t.wSecond) : FormatW(L"%d", t.wSecond); afterHour = false; break;
        default: out += FormatW(L"%03d", t.wMilliseconds); afterHour = false; break;
        }
        i += n;
    }
    return out;
}

int Digits(int v) {
    int d = 1;
    while (v >= 10) { v /= 10; ++d; }
    return d;
}

// Název bez přípony. num < 0 = bez čísla.
std::wstring BuildBaseName(const Config& c, const SYSTEMTIME& t, int num) {
    std::wstring name = c.namePattern;
    auto rep = [&](const std::wstring& k, const std::wstring& v) {
        for (size_t p; (p = name.find(k)) != std::wstring::npos;) name.replace(p, k.size(), v);
    };
    rep(L"{datum}", FormatW(L"%04d-%02d-%02d", t.wYear, t.wMonth, t.wDay));
    rep(L"{cas}", FormatW(L"%02d%02d%02d", t.wHour, t.wMinute, t.wSecond));
    rep(L"{čas}", FormatW(L"%02d%02d%02d", t.wHour, t.wMinute, t.wSecond));
    rep(L"{date}", FormatW(L"%04d-%02d-%02d", t.wYear, t.wMonth, t.wDay));   // anglické názvy proměnných
    rep(L"{time}", FormatW(L"%02d%02d%02d", t.wHour, t.wMinute, t.wSecond));
    auto addPart = [&](const std::wstring& part) {
        if (part.empty()) return;
        if (!name.empty() && !wcschr(L"-_ .", name.back())) name += L'-';
        name += part;
    };
    if (c.numbered && num >= 0) addPart(FormatW(L"%0*d", Digits(c.numTo), num));
    if (c.dateSuffix) addPart(FormatDateTime(c.dateFormat, t));
    for (auto& ch : name)
        if (wcschr(L"\\/:*?\"<>|", ch) || ch < 32) ch = L'-';
    while (!name.empty() && (name.back() == L' ' || name.back() == L'.')) name.pop_back();
    if (name.empty()) name = L"snimek";
    return name;
}

bool Exists(const std::wstring& p) { return GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES; }

// Volný název (bez dotazu). Prázdný = rozsah čísel vyčerpán.
std::wstring FreeName(const Config& c, const std::wstring& dir, std::wstring* err) {
    SYSTEMTIME t;
    GetLocalTime(&t);
    std::wstring ext = L"." + ExtForFormat(c.format);
    std::wstring prefix = dir.empty() ? L"" : dir + L"\\";
    if (c.numbered) {
        int from = std::max(0, c.numFrom), to = std::max(from, c.numTo);
        for (int n = from; n <= to; ++n) {
            std::wstring name = BuildBaseName(c, t, n) + ext;
            if (dir.empty() || !Exists(prefix + name)) return name;
        }
        if (err) *err = FormatW(T(L"Všechna čísla od %d do %d už jsou ve složce použitá. Zvětšete rozsah v Nastavení, Ukládání a tisk."), from, to);
        return L"";
    }
    std::wstring base = BuildBaseName(c, t, -1);
    std::wstring name = base + ext;
    for (int i = 2; !dir.empty() && Exists(prefix + name); ++i) {
        if (i > 99999) {
            if (err) *err = T(L"Ve složce není volný název souboru.");
            return L"";
        }
        name = base + FormatW(L"-%d", i) + ext;
    }
    return name;
}

// Dotaz na název při automatickém ukládání. Prázdný = zrušeno.
std::wstring AskName(const std::wstring& dir, const std::wstring& suggested) {
    std::wstring out;
    IFileSaveDialog* dlg = nullptr;
    if (FAILED(CoCreateInstance(CLSID_FileSaveDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dlg)))) return out;
    std::wstring ext = ExtForFormat(g_cfg.format);
    std::wstring spec = L"*." + ext;
    std::wstring label = ext == L"jpg" ? L"JPEG" : ext == L"tif" ? L"TIFF" : ext == L"bmp" ? L"BMP" : ext == L"gif" ? L"GIF" : L"PNG";
    COMDLG_FILTERSPEC types[] = { { label.c_str(), spec.c_str() } };
    dlg->SetFileTypes(1, types);
    dlg->SetDefaultExtension(ext.c_str());
    dlg->SetTitle(T(L"Název snímku"));
    DWORD opt = 0;
    dlg->GetOptions(&opt);
    opt |= FOS_FORCEFILESYSTEM;
    if (g_cfg.confirmOverwrite) opt |= FOS_OVERWRITEPROMPT; else opt &= ~FOS_OVERWRITEPROMPT;
    dlg->SetOptions(opt);
    dlg->SetFileName(suggested.c_str());
    IShellItem* folder = nullptr;
    if (!dir.empty() && SUCCEEDED(SHCreateItemFromParsingName(dir.c_str(), nullptr, IID_PPV_ARGS(&folder)))) {
        dlg->SetFolder(folder);
        folder->Release();
    }
    if (SUCCEEDED(dlg->Show(GetActiveWindow()))) {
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
}  // namespace

std::wstring MakeAutoName(const std::wstring& dir, std::wstring* err) {
    std::wstring why;
    std::wstring name = FreeName(g_cfg, dir, &why);
    if (name.empty()) {
        if (err) *err = why;
        MessageBoxW(GetActiveWindow(), (why + T(L"\n\nSnímek se neuložil, zůstává v okně.")).c_str(), APP_NAME, MB_OK | MB_ICONWARNING);
        return L"";
    }
    if (g_cfg.askName) {
        std::wstring p = AskName(dir, name);
        if (p.empty() && err) *err = T(L"Uložení zrušeno.");
        return p;
    }
    return dir + L"\\" + name;
}

std::wstring MakeDefaultFileName() {
    std::wstring name = FreeName(g_cfg, g_cfg.saveDir, nullptr);
    if (name.empty()) {
        // Rozsah čísel vyčerpán: návrh bez kontroly existence, Uložit jako se na přepsání zeptá samo.
        SYSTEMTIME t;
        GetLocalTime(&t);
        name = BuildBaseName(g_cfg, t, std::max(0, g_cfg.numTo)) + L"." + ExtForFormat(g_cfg.format);
    }
    return name;
}

std::wstring AutoNamePreview(const Config& c) {
    SYSTEMTIME t;
    GetLocalTime(&t);
    return BuildBaseName(c, t, c.numbered ? std::max(0, c.numFrom) : -1) + L"." + ExtForFormat(c.format);
}

HBITMAP ShotToHBitmap(const Shot& s) {
    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = s.w;
    bi.bmiHeader.biHeight = -s.h;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    void* bits = nullptr;
    HBITMAP b = CreateDIBSection(nullptr, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (b) memcpy(bits, s.px.data(), s.px.size());
    return b;
}
