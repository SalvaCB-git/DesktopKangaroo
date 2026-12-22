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
    WM_SHUT,                              // drawer -> resident: it closes; wParam = the pointer is still inside
    WM_RENEW                              // drawer -> resident: replace me
};
enum Opener { BY_MOUSE, BY_DRAG, BY_KEYS };

constexpr wchar_t kAppKey[]    = L"Software\\" APP;
constexpr wchar_t kHiddenVal[] = L"IconsHidden";           // exists while it is us who hide the icons, or after a crash

inline DWORD RegRead(const wchar_t* key, const wchar_t* val, DWORD def) {
    DWORD v = def, cb = sizeof v;
    return RegGetValueW(HKEY_CURRENT_USER, key, val, RRF_RT_REG_DWORD, nullptr, &v, &cb) ? def : v;
}
inline void RegWrite(const wchar_t* key, const wchar_t* val, DWORD v) {
    RegSetKeyValueW(HKEY_CURRENT_USER, key, val, REG_DWORD, &v, sizeof v);
}
