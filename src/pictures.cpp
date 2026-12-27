#include "pictures.h"
#include "look.h"
#include <shlobj.h>
#include <shlwapi.h>
#include <algorithm>
#include <cmath>

namespace Pictures {
bool IsOne(const std::wstring& name) {
    return PathMatchSpecW(name.c_str(), L"*.png;*.jpg;*.jpeg;*.jfif;*.gif;*.bmp;*.webp;*.heic;*.avif;*.tif;*.tiff");
}
static HBITMAP Ask(const std::wstring& path, SIZE most, SIIGBF how) {
    IShellItemImageFactory* file = nullptr;
    HBITMAP picture = nullptr;
    if (FAILED(SHCreateItemFromParsingName(path.c_str(), nullptr, IID_PPV_ARGS(&file)))) return nullptr;
    file->GetImage(most, SIIGBF_THUMBNAILONLY | how, &picture);
    file->Release();
    return picture;
}
HBITMAP Fit(IWICImagingFactory* wic, IWICBitmapSource* image, SIZE most) {     // as high as it is asked, not wider than that, and with round corners
    IWICBitmapScaler* scaled = nullptr;
    IWICFormatConverter* pixels = nullptr;
    UINT w = 0, h = 0;
    if (FAILED(image->GetSize(&w, &h)) || !w || !h) return nullptr;
    const int high = most.cy, whole = std::max(1, MulDiv(w, high, h)), wide = std::min<int>(whole, most.cx);
    BITMAPINFO info = {};
    info.bmiHeader.biSize = sizeof info.bmiHeader;
    info.bmiHeader.biWidth = wide; info.bmiHeader.biHeight = -high; info.bmiHeader.biPlanes = 1; info.bmiHeader.biBitCount = 32;
    DWORD* bits = nullptr;
    HBITMAP picture = CreateDIBSection(nullptr, &info, DIB_RGB_COLORS, reinterpret_cast<void**>(&bits), nullptr, 0);
    const WICRect middle = {(whole - wide) / 2, 0, wide, high};
    if (picture && (FAILED(wic->CreateBitmapScaler(&scaled)) || FAILED(scaled->Initialize(image, whole, high, WICBitmapInterpolationModeFant)) ||
                    FAILED(wic->CreateFormatConverter(&pixels)) ||
                    FAILED(pixels->Initialize(scaled, GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom)) ||
                    FAILED(pixels->CopyPixels(&middle, wide * 4, wide * high * 4, reinterpret_cast<BYTE*>(bits))))) {
        DeleteObject(picture);
        picture = nullptr;
    }
    if (scaled) scaled->Release();
    if (pixels) pixels->Release();
    if (!picture) return nullptr;
    const float r = std::min(high / 10.f, wide / 2.f);
    for (int y = 0; y < high; y++) for (int x = 0; x < wide; x++) {
        const float dx = std::max(0.f, r - std::min(x + .5f, wide - x - .5f)), dy = std::max(0.f, r - std::min(y + .5f, high - y - .5f));
        const float in = std::clamp(r + .5f - std::sqrt(dx * dx + dy * dy), 0.f, 1.f);
        if (in < 1) for (int c = 0; c < 4; c++) { BYTE& b = reinterpret_cast<BYTE*>(&bits[y * wide + x])[c]; b = static_cast<BYTE>(b * in); }
    }
    return picture;
}
HBITMAP Small(const std::wstring& path, SIZE most) {
    const HBITMAP whole = Ask(path, most, SIIGBF_BIGGERSIZEOK);
    IWICImagingFactory* wic = nullptr;
    IWICBitmap* image = nullptr;
    HBITMAP picture = nullptr;
    if (whole && SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wic))) &&
        SUCCEEDED(wic->CreateBitmapFromHBITMAP(whole, nullptr, WICBitmapUsePremultipliedAlpha, &image))) picture = Fit(wic, image, most);
    if (image) image->Release();
    if (wic) wic->Release();
    DeleteObject(whole);
    return picture;
}

// ---------------------------------------------------------------- The quick look
static HBITMAP g_picture;
static LRESULT CALLBACK WndProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_NCACTIVATE:                   // glass is only for active windows, and this one is not
        return DefWindowProcW(h, msg, TRUE, lp);
    case WM_ERASEBKGND: {
        const HDC dc = reinterpret_cast<HDC>(wp), from = CreateCompatibleDC(dc);
        const HGDIOBJ was = SelectObject(from, g_picture);
        RECT r;
        BITMAP b = {};
        GetClientRect(h, &r);
        GetObjectW(g_picture, sizeof b, &b);
        Fill(dc, r, BackColour());
        GdiAlphaBlend(dc, (r.right - b.bmWidth) / 2, (r.bottom - b.bmHeight) / 2, b.bmWidth, b.bmHeight, from, 0, 0, b.bmWidth, b.bmHeight,
                      {AC_SRC_OVER, 0, 255, AC_SRC_ALPHA});
        SelectObject(from, was);
        DeleteDC(from);
        return 1;
    }
    case WM_DESTROY:
        DeleteObject(g_picture);
        g_picture = nullptr;
        g_wnd = nullptr;
        return 0;
    }
    return DefWindowProcW(h, msg, wp, lp);
}
// shortcut: the drawer waits for the picture, ask for it in another thread if a file of a slow disk is ever noticed.
void Look(HWND drawer, const std::wstring& path) {           // under the drawer, over everything else of it
    RECT r;
    MONITORINFO mi = {};
    mi.cbSize = sizeof mi;
    GetWindowRect(drawer, &r);
    GetMonitorInfoW(MonitorFromWindow(drawer, MONITOR_DEFAULTTONEAREST), &mi);
    const int gap = MulDiv(8, GetDpiForWindow(drawer), 96), top = r.bottom + gap;
    BITMAP b = {};
    Close();
    const SIZE most = {(mi.rcWork.right - mi.rcWork.left) * 3 / 5, std::max<LONG>(1, (mi.rcWork.bottom - top) * 4 / 5)};
    g_picture = Ask(path, most, SIIGBF_RESIZETOFIT);
    if (!g_picture || !GetObjectW(g_picture, sizeof b, &b)) return;
    if (b.bmWidth > most.cx || b.bmHeight > most.cy) {        // Windows only minds the longest side: an upright picture comes too high
        const int longest = std::max(b.bmWidth, b.bmHeight), side = std::min(MulDiv(longest, most.cx, b.bmWidth), MulDiv(longest, most.cy, b.bmHeight));
        DeleteObject(g_picture);
        g_picture = Ask(path, {side, side}, SIIGBF_RESIZETOFIT);
        if (!g_picture || !GetObjectW(g_picture, sizeof b, &b)) return;
    }
    WNDCLASSW wc = {};
    wc.lpfnWndProc = WndProc; wc.hInstance = GetModuleHandleW(nullptr); wc.lpszClassName = APP L".Picture"; wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    RegisterClassW(&wc);
    const int width = b.bmWidth + 2 * gap, height = b.bmHeight + 2 * gap;
    g_wnd = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_NOACTIVATE, wc.lpszClassName, PathFindFileNameW(path.c_str()), WS_POPUP,
                            (r.left + r.right - width) / 2, top, width, height, drawer, nullptr, wc.hInstance, nullptr);
    if (!g_wnd) return;
    SendMessageW(g_wnd, WM_NCACTIVATE, TRUE, 0);
    Cloak(g_wnd, TRUE);
    Glass(g_wnd);
    ShowWindow(g_wnd, SW_SHOWNOACTIVATE);
    UpdateWindow(g_wnd);
    GdiFlush();
    Cloak(g_wnd, FALSE);
}
}
