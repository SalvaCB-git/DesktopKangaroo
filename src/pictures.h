// The images of the user: small ones, that Windows makes, for the lists, and a quick look at one of them, as big as it fits.
#pragma once
#include <windows.h>
#include <wincodec.h>
#include <string>

namespace Pictures {
inline HWND g_wnd;                        // of the quick look, while it is seen
void Look(HWND drawer, const std::wstring& path);
inline void Close() { if (g_wnd) DestroyWindow(g_wnd); }

bool IsOne(const std::wstring& name);     // by its extension
HBITMAP Small(const std::wstring& path, SIZE most);          // or null. It may have to read the whole file: from another thread
HBITMAP Fit(IWICImagingFactory* wic, IWICBitmapSource* image, SIZE most);          // premultiplied
}
