// Names, messages and settings shared by the resident and the drawer.
#pragma once
#include <windows.h>
#include "version.h"

#ifndef APP                               // the tests use another name to stay away from the real one
#define APP L"DesktopKangaroo"
#endif

// The resident is the window of class APP. It starts the drawer and ends it.
enum : UINT {
    WM_OPEN = WM_APP + 1,                 // resident -> drawer: open; wParam = Opener, lParam = where the pointer is
    WM_END,                               // resident -> drawer: end; wParam = TRUE to show the icons of the desktop again
    WM_READY,                             // drawer -> resident: it can be opened; lParam = its window
    WM_RENEW                              // drawer -> resident: replace me
};
enum Opener { BY_MOUSE, BY_DRAG, BY_KEYS };

constexpr wchar_t kAppKey[]    = L"Software\\" APP;
constexpr wchar_t kHiddenVal[] = L"IconsHidden";           // exists while it is us who hide the icons, or until the next
                                                           // sign-in if the session or the programs ended that way

// The session is ending. Windows tells the two programs one after the other: the first to hear it tells the other.
inline bool g_leaving;
inline bool Leaving() { return g_leaving || GetSystemMetrics(SM_SHUTTINGDOWN); }

inline DWORD RegRead(const wchar_t* key, const wchar_t* val, DWORD def) {
    DWORD v = def, cb = sizeof v;
    return RegGetValueW(HKEY_CURRENT_USER, key, val, RRF_RT_REG_DWORD, nullptr, &v, &cb) ? def : v;
}
inline void RegWrite(const wchar_t* key, const wchar_t* val, DWORD v) {
    RegSetKeyValueW(HKEY_CURRENT_USER, key, val, REG_DWORD, &v, sizeof v);
}

// Colours. Nothing is dark, nor glass, in high contrast.
inline bool HighContrast() {
    HIGHCONTRASTW contrast = {};
    contrast.cbSize = sizeof contrast;
    SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof contrast, &contrast, 0);
    return contrast.dwFlags & HCF_HIGHCONTRASTON;
}
inline bool Dark() {
    return !HighContrast() &&
           !RegRead(L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize", L"AppsUseLightTheme", 1);
}
// Dark menus have no documented call. These are the ones Explorer uses: SetPreferredAppMode (force dark, force light) and
// FlushMenuThemes. Without them the menus are light.
inline void ColourMenus() {
    const HMODULE ux = GetModuleHandleW(L"uxtheme.dll");
    void* mode = reinterpret_cast<void*>(GetProcAddress(ux, MAKEINTRESOURCEA(135)));
    void* flush = reinterpret_cast<void*>(GetProcAddress(ux, MAKEINTRESOURCEA(136)));
    if (!mode || !flush) return;
    reinterpret_cast<int(WINAPI*)(int)>(mode)(Dark() ? 2 : 3);
    reinterpret_cast<void(WINAPI*)()>(flush)();
}
