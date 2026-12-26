// Names, messages and settings shared by the resident, the drawer and the window of the settings.
#pragma once
#include <windows.h>

#ifndef APP                               // the tests use another name to stay away from the real one
#define APP L"DesktopKangaroo"
#endif

// The resident is the window of class APP. It starts the drawer and ends it.
enum : UINT {
    WM_OPEN = WM_APP + 1,                 // resident -> drawer: open; wParam = Opener, lParam = where the pointer is
    WM_END,                               // resident -> drawer: end; wParam = TRUE to show the icons of the desktop again
    WM_READY,                             // drawer -> resident: it can be opened; lParam = its window
    WM_RENEW,                             // drawer -> resident: replace me
    WM_PIN,                               // drawer -> resident: wParam = 0, or how it is pinned; lParam = where it was opened
    WM_RELOAD                             // settings -> resident -> drawer: read them again. FALSE: the shortcut is of another program
};
// To put the drawer over the windows or behind them. The shell leaves hidden windows of other threads that belong to it: without
// SWP_NOOWNERZORDER they go too, and it waits for those threads or stays where it is.
constexpr UINT kOrderOnly = SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER;
// How the drawer is opened. The last two are also how it is pinned: that way another one goes on in its place.
enum Opener { BY_MOUSE, BY_DRAG, BY_KEYS, PINNED_BEHIND, PINNED_ABOVE };

#define EXPLORER_KEY L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer"
constexpr wchar_t kAppKey[]    = L"Software\\" APP;
constexpr wchar_t kSettingsClass[] = APP L".Settings";
// What can be chosen. The shortcut is a key and, in the high word, what RegisterHotKey() calls modifiers
constexpr wchar_t kShortcutVal[] = L"Shortcut", kEdgeVal[] = L"OpenAtEdge", kArrowsVal[] = L"ShortcutArrows",
                  kPlayerVal[] = L"NowPlaying", kSpotifyVal[] = L"SpotifyBar", kDragVal[] = L"OpenOnDrag", kAlwaysVal[] = L"OpenOverWindows", kInsideVal[] = L"FolderContents",
                  kNamesVal[] = L"Names", kSizeVal[] = L"IconSize", kGlassVal[] = L"Glass", kTintVal[] = L"GlassColour";
constexpr wchar_t kSilentKey[] = L"Software\\" APP L"\\NotShown";                // the programs that are not in the strip: what Windows calls them, and their name
enum { FROSTED, DARK, CLEAR };            // kGlassVal
constexpr int kMinIcon = 33;              // the small ones of the desktop are of 32, but here those have the name beside
constexpr DWORD kShortcut = MAKELONG('D', MOD_WIN | MOD_SHIFT);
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

// Another of our programs, all in the same folder.
inline HANDLE Run(const wchar_t* name, const wchar_t* args) {
    wchar_t exe[MAX_PATH], cmd[MAX_PATH + 32];
    DWORD n = GetModuleFileNameW(nullptr, exe, MAX_PATH);
    while (n && exe[n - 1] != L'\\') n--;
    if (!n || n + lstrlenW(name) >= MAX_PATH) return nullptr;
    lstrcpyW(exe + n, name);
    wsprintfW(cmd, L"\"%s\"%s", exe, args);
    STARTUPINFOW si = {}; si.cb = sizeof si;
    PROCESS_INFORMATION pi;
    if (!CreateProcessW(exe, cmd, nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) return nullptr;
    CloseHandle(pi.hThread);
    return pi.hProcess;
}
inline void OpenSettings() {              // from a click: it may come to the front
    const HANDLE p = Run(APP L".Settings.exe", L"");
    if (!p) return;
    AllowSetForegroundWindow(GetProcessId(p));
    CloseHandle(p);
}

// "Show desktop icons" of Windows is off. Explorer writes it, some ms after the change.
inline bool IconsOff() { return RegRead(EXPLORER_KEY L"\\Advanced", L"HideIcons", 0); }
// The same option in the menu of the desktop, for when there is no other way. It goes from one state to the other: asked twice while
// Explorer is busy, the icons would end up hidden again. So first it has to answer, and the list to be hidden still.
inline void ShowIconsByMenu() {
    const HWND view = FindWindowExW(FindWindowW(L"Progman", nullptr), nullptr, L"SHELLDLL_DefView", nullptr);
    const HWND list = view ? FindWindowExW(view, nullptr, L"SysListView32", nullptr) : nullptr;
    if (list && SendMessageTimeoutW(view, WM_NULL, 0, 0, SMTO_ABORTIFHUNG, 2000, nullptr) && IconsOff() && !IsWindowVisible(list))
        SendMessageTimeoutW(view, WM_COMMAND, 0x7402, 0, SMTO_ABORTIFHUNG, 2000, nullptr);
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
