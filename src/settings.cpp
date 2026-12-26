// DesktopKangaroo settings window: writes the registry and tells the resident, which tells the drawer.
// It is a separate program so that none of this stays in memory once the window is closed.
#include "common.h"
#include "resource.h"
#include <commctrl.h>
#include <dwmapi.h>
#include <uxtheme.h>
#include <vssym32.h>
#include <algorithm>

constexpr wchar_t kRunKey[]      = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
constexpr wchar_t kApprovedKey[] = EXPLORER_KEY L"\\StartupApproved\\Run";
constexpr COLORREF kDarkBack = RGB(32, 32, 32), kDarkText = RGB(255, 255, 255), kDarkFaint = RGB(160, 160, 160);
enum : UINT { WM_KEYS = WM_APP + 100, WM_CHOSEN, WM_SCALED };

static HWND   g_dlg;
static bool   g_dark;
static HBRUSH g_back;
static HFONT  g_bold;
static HHOOK  g_hook;                     // while a shortcut is being chosen
static UINT   g_held;                     // then, the modifiers that are down
static DWORD  g_keys;                     // and the last combination, as it is saved

static HWND Item(int id) { return GetDlgItem(g_dlg, id); }
static bool Tell() {                      // false: the shortcut is of another program
    DWORD_PTR ours = TRUE;
    return !SendMessageTimeoutW(FindWindowW(APP, nullptr), WM_RELOAD, 0, 0, SMTO_ABORTIFHUNG, 2000, &ours) || ours;
}

// ---------------------------------------------------------------- Start with Windows
static bool RunCommand(wchar_t (&cmd)[MAX_PATH + 2]) {       // "C:\...\DesktopKangaroo.exe", next to this program
    wchar_t path[MAX_PATH];
    DWORD n = GetModuleFileNameW(nullptr, path, MAX_PATH);
    while (n && path[n - 1] != L'\\') n--;
    path[n] = 0;
    if (!n || n + lstrlenW(APP L".exe") >= MAX_PATH) return false;
    wsprintfW(cmd, L"\"%s" APP L".exe\"", path);
    return true;
}
static bool AutostartOn() {
    wchar_t want[MAX_PATH + 2], have[MAX_PATH + 2];
    DWORD cb = sizeof have;
    if (!RunCommand(want) || RegGetValueW(HKEY_CURRENT_USER, kRunKey, APP, RRF_RT_REG_SZ, nullptr, have, &cb)
        || lstrcmpiW(want, have)) return false;
    BYTE approved[12] = {};               // odd first byte: switched off in Task Manager or in Windows Settings
    cb = sizeof approved;
    RegGetValueW(HKEY_CURRENT_USER, kApprovedKey, APP, RRF_RT_REG_BINARY, nullptr, approved, &cb);
    return !(approved[0] & 1);
}
static void SetAutostart(bool on) {
    wchar_t cmd[MAX_PATH + 2];
    RegDeleteKeyValueW(HKEY_CURRENT_USER, kApprovedKey, APP);
    if (!on) RegDeleteKeyValueW(HKEY_CURRENT_USER, kRunKey, APP);
    else if (RunCommand(cmd))
        RegSetKeyValueW(HKEY_CURRENT_USER, kRunKey, APP, REG_SZ, cmd, (lstrlenW(cmd) + 1) * sizeof *cmd);
}

// ---------------------------------------------------------------- Shortcut
static void ShowKeys(DWORD keys) {
    wchar_t text[160] = L"", name[64];
    LoadStringW(nullptr, IDS_SHIFT, name, 64);
    const struct { UINT mod; const wchar_t* name; } mods[] = {{MOD_WIN, L"Win"}, {MOD_CONTROL, L"Ctrl"}, {MOD_ALT, L"Alt"}, {MOD_SHIFT, name}};
    for (const auto& m : mods) if (HIWORD(keys) & m.mod) { lstrcatW(text, m.name); lstrcatW(text, L" + "); }
    if (LOWORD(keys)) {
        const UINT key = LOWORD(keys), scan = MapVirtualKeyW(key, MAPVK_VK_TO_VSC_EX);
        // The arrows and their neighbours: Windows gives the scan code of those of the number pad
        const bool extended = scan & 0xFF00 || (key >= VK_PRIOR && key <= VK_DOWN) || key == VK_INSERT || key == VK_DELETE;
        const bool more = key >= VK_F13 && key <= VK_F24;    // of some keyboards, and without a name
        if (!GetKeyNameTextW((scan & 0xFF) << 16 | (extended ? KF_EXTENDED << 16 : 0), name, 64))
            wsprintfW(name, more ? L"F%d" : L"#%d", more ? key - VK_F1 + 1 : key);
        lstrcatW(text, name);
    } else if (!keys) LoadStringW(nullptr, IDS_PRESS, text, 160);
    SetDlgItemTextW(g_dlg, IDC_SHORTCUT, text);
}
static void ShowNote(UINT id) {           // 0: none
    wchar_t text[64] = L"";
    if (id) LoadStringW(nullptr, id, text, 64);
    SetDlgItemTextW(g_dlg, IDC_NOTE, text);
}
static UINT Modifier(DWORD key) {
    switch (key) {
    case VK_LWIN:     case VK_RWIN:     return MOD_WIN;
    case VK_LCONTROL: case VK_RCONTROL: return MOD_CONTROL;
    case VK_LMENU:    case VK_RMENU:    return MOD_ALT;
    case VK_LSHIFT:   case VK_RSHIFT:   return MOD_SHIFT;
    }
    return 0;
}
// Nobody else hears the keys meanwhile: else the ones with the Windows key would do what they do now. The combination is taken when its
// key is released, or the repetitions of a long press would go to the window.
static LRESULT CALLBACK OnKey(int code, WPARAM wp, LPARAM lp) {
    const DWORD key = code == HC_ACTION ? reinterpret_cast<const KBDLLHOOKSTRUCT*>(lp)->vkCode : 0;
    const bool down = wp == WM_KEYDOWN || wp == WM_SYSKEYDOWN;
    const UINT mod = Modifier(key);
    if (code != HC_ACTION || (!down && (mod ? !(g_held & mod) : key != LOWORD(g_keys))))         // released, but it was down before
        return CallNextHookEx(nullptr, code, wp, lp);
    if (mod) {
        g_held = down ? g_held | mod : g_held & ~mod;
        PostMessageW(g_dlg, WM_KEYS, MAKELONG(0, g_held), 0);
    } else if (down) PostMessageW(g_dlg, WM_KEYS, g_keys = MAKELONG(key, g_held), 0);
    else PostMessageW(g_dlg, WM_CHOSEN, g_keys, 0);
    return 1;
}
static void EndKeys(UINT note) {
    if (!g_hook) return;
    UnhookWindowsHookEx(g_hook);
    g_hook = nullptr;
    ShowKeys(RegRead(kAppKey, kShortcutVal, kShortcut));
    ShowNote(note);
}
static void BeginKeys() {
    if (g_hook) { EndKeys(0); return; }   // pressed again
    g_held = g_keys = 0;
    g_hook = SetWindowsHookExW(WH_KEYBOARD_LL, OnKey, GetModuleHandleW(nullptr), 0);
    if (!g_hook) return;
    ShowKeys(0);
    ShowNote(IDS_CANCEL);
}
static void Chosen(DWORD keys) {
    if (!g_hook) return;
    if (keys == VK_ESCAPE) { EndKeys(0); return; }
    if (!(HIWORD(keys) & (MOD_WIN | MOD_CONTROL | MOD_ALT))) { ShowKeys(0); return; }            // a key alone is for writing
    const DWORD was = RegRead(kAppKey, kShortcutVal, kShortcut);
    RegWrite(kAppKey, kShortcutVal, keys);
    const bool ours = Tell();
    if (!ours) {
        RegWrite(kAppKey, kShortcutVal, was);
        Tell();
    }
    EndKeys(ours ? 0 : IDS_TAKEN);
}

// ---------------------------------------------------------------- Values -> controls
static const struct { int id; const wchar_t* val; DWORD def; } kChecks[] = {
    {IDC_EDGE, kEdgeVal, 1}, {IDC_DRAG, kDragVal, 1}, {IDC_ALWAYS, kAlwaysVal, 0}, {IDC_NAMES, kNamesVal, 1}, {IDC_ARROWS, kArrowsVal, 0},
    {IDC_INSIDE, kInsideVal, 1}, {IDC_PLAYER, kPlayerVal, 1}, {IDC_SPOTIFY, kSpotifyVal, 1}};
static const struct { int id; const wchar_t* val; DWORD def; int text, count; DWORD values[5]; } kLists[] = {
    {IDC_ICONS, kSizeVal, 48, IDS_SIZES, 4, {36, 48, 64, 96}},
    {IDC_GLASS, kGlassVal, FROSTED, IDS_GLASSES, 3, {FROSTED, DARK, CLEAR}},
    {IDC_TINT, kTintVal, 0, IDS_TINTS, 5, {0, RGB(8, 28, 48), RGB(38, 16, 46), RGB(8, 40, 24), RGB(44, 24, 8)}}};      // little light: names are white
static void AddText(int list, UINT id) {
    wchar_t text[64];
    LoadStringW(nullptr, id, text, 64);
    SendDlgItemMessageW(g_dlg, list, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(text));
}
struct Silent { wchar_t id[300], name[300]; };               // a program that the user has hidden from the strip
static bool SilentAt(HKEY key, DWORD i, Silent& s) {
    DWORD n = ARRAYSIZE(s.id), cb = sizeof s.name;
    return !RegEnumValueW(key, i, s.id, &n, nullptr, nullptr, reinterpret_cast<BYTE*>(s.name), &cb);
}
static void ShowAll() {
    CheckDlgButton(g_dlg, IDC_AUTOSTART, AutostartOn());
    for (const auto& c : kChecks) CheckDlgButton(g_dlg, c.id, RegRead(kAppKey, c.val, c.def) != 0);
    for (const auto& l : kLists) {        // with Ctrl and the wheel, the drawer may have another size
        const int i = static_cast<int>(std::find(l.values, l.values + l.count, RegRead(kAppKey, l.val, l.def)) - l.values);
        SendDlgItemMessageW(g_dlg, l.id, CB_DELETESTRING, l.count, 0);
        if (i == l.count) AddText(l.id, IDS_CUSTOM);
        SendDlgItemMessageW(g_dlg, l.id, CB_SETCURSEL, i, 0);
    }
    HKEY key = nullptr;
    Silent s;
    RegOpenKeyExW(HKEY_CURRENT_USER, kSilentKey, 0, KEY_READ, &key);
    EnableWindow(Item(IDC_SILENT), key && SilentAt(key, 0, s));
    RegCloseKey(key);
    EnableWindow(Item(IDC_DRAG), IsDlgButtonChecked(g_dlg, IDC_EDGE) && !IsDlgButtonChecked(g_dlg, IDC_ALWAYS));    // it is already in "always"
    EnableWindow(Item(IDC_ALWAYS), IsDlgButtonChecked(g_dlg, IDC_EDGE));
    EnableWindow(Item(IDC_SPOTIFY), IsDlgButtonChecked(g_dlg, IDC_PLAYER));
    if (!g_hook) ShowKeys(RegRead(kAppKey, kShortcutVal, kShortcut));
}

static void ChooseSilent() {              // the one that is chosen in the menu is shown again
    HKEY key = nullptr;
    Silent s;
    RECT r;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kSilentKey, 0, KEY_READ | KEY_WRITE, &key)) return;
    const HMENU menu = CreatePopupMenu();
    for (DWORD i = 0; SilentAt(key, i, s); i++) AppendMenuW(menu, MF_CHECKED, i + 1, s.name);
    GetWindowRect(Item(IDC_SILENT), &r);
    ColourMenus();
    const DWORD chosen = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_NONOTIFY, r.left, r.bottom, 0, g_dlg, nullptr);
    if (chosen && SilentAt(key, chosen - 1, s)) RegDeleteValueW(key, s.id);
    DestroyMenu(menu);
    RegCloseKey(key);
    if (!chosen) return;
    Tell();
    ShowAll();
}

// ---------------------------------------------------------------- Look
static void Fonts() {                     // the dialog manager scales the font; the headings need it in bold
    LOGFONTW f;
    GetObjectW(reinterpret_cast<HFONT>(SendMessageW(g_dlg, WM_GETFONT, 0, 0)), sizeof f, &f);
    f.lfWeight = FW_SEMIBOLD;
    const HFONT old = g_bold;
    g_bold = CreateFontIndirectW(&f);
    for (int id = IDC_HEADING; id < IDC_HEADING + 4; id++)
        SendDlgItemMessageW(g_dlg, id, WM_SETFONT, reinterpret_cast<WPARAM>(g_bold), TRUE);
    if (old) DeleteObject(old);
}
static void Theme() {
    g_dark = Dark();
    // Undocumented, like every dark mode for native controls: if an ordinal goes missing, they just stay light.
    const HMODULE ux = GetModuleHandleW(L"uxtheme.dll");
    if (auto mode = reinterpret_cast<int(WINAPI*)(int)>(reinterpret_cast<void*>(GetProcAddress(ux, MAKEINTRESOURCEA(135)))))
        mode(1 /*AllowDark*/);
    const auto allow = reinterpret_cast<bool(WINAPI*)(HWND, bool)>(reinterpret_cast<void*>(
        GetProcAddress(ux, MAKEINTRESOURCEA(133))));
    const BOOL title = g_dark;
    DwmSetWindowAttribute(g_dlg, DWMWA_USE_IMMERSIVE_DARK_MODE, &title, sizeof title);
    for (HWND c = GetWindow(g_dlg, GW_CHILD); c; c = GetWindow(c, GW_HWNDNEXT)) {
        if (allow) allow(c, g_dark);
        COMBOBOXINFO list = {};
        list.cbSize = sizeof list;
        const bool combo = GetComboBoxInfo(c, &list);
        for (const HWND part : {c, list.hwndList}) if (part) SetWindowTheme(part, !g_dark ? nullptr : combo && part == c ? L"DarkMode_CFD" : L"DarkMode_Explorer", nullptr);
    }
    RedrawWindow(g_dlg, nullptr, nullptr, RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN | RDW_FRAME);
}
// The dark theme of a check box still writes its text in black.
static LRESULT DrawCheck(const NMCUSTOMDRAW* cd) {
    const HWND h = cd->hdr.hwndFrom;
    const int dpi = GetDpiForWindow(h);
    const HTHEME theme = OpenThemeData(h, L"Button");
    if (!theme) return CDRF_DODEFAULT;
    RECT r = cd->rc;
    FillRect(cd->hdc, &r, g_back);
    SIZE s = {};
    GetThemePartSize(theme, cd->hdc, BP_CHECKBOX, CBS_UNCHECKEDNORMAL, nullptr, TS_DRAW, &s);
    RECT box = {r.left, (r.top + r.bottom - s.cy) / 2, r.left + s.cx, 0};
    box.bottom = box.top + s.cy;
    const int state = !IsWindowEnabled(h) ? 3 : cd->uItemState & CDIS_SELECTED ? 2 : cd->uItemState & CDIS_HOT ? 1 : 0;
    DrawThemeBackground(theme, cd->hdc, BP_CHECKBOX, state + (IsDlgButtonChecked(g_dlg, GetDlgCtrlID(h))
                        ? CBS_CHECKEDNORMAL : CBS_UNCHECKEDNORMAL), &box, nullptr);
    CloseThemeData(theme);
    wchar_t text[128];
    GetWindowTextW(h, text, 128);
    r.left = box.right + MulDiv(4, dpi, 96);
    SetBkMode(cd->hdc, TRANSPARENT);
    SetTextColor(cd->hdc, state == 3 ? kDarkFaint : kDarkText);
    const LRESULT ui = SendMessageW(h, WM_QUERYUISTATE, 0, 0);
    DrawTextW(cd->hdc, text, -1, &r, DT_SINGLELINE | DT_VCENTER | (ui & UISF_HIDEACCEL ? DT_HIDEPREFIX : 0));
    if (GetFocus() == h && !(ui & UISF_HIDEFOCUS)) {
        SetBkColor(cd->hdc, kDarkBack);
        DrawTextW(cd->hdc, text, -1, &r, DT_SINGLELINE | DT_VCENTER | DT_CALCRECT);
        OffsetRect(&r, 0, (cd->rc.bottom - cd->rc.top - (r.bottom - r.top)) / 2);
        InflateRect(&r, MulDiv(2, dpi, 96), 0);
        DrawFocusRect(cd->hdc, &r);
    }
    return CDRF_SKIPDEFAULT;
}

// ---------------------------------------------------------------- Dialog
static void OnCommand(int id, int code) {
    if (id == IDCANCEL) DestroyWindow(g_dlg);
    else if (id == IDC_AUTOSTART) SetAutostart(IsDlgButtonChecked(g_dlg, id));
    else if (id == IDC_SHORTCUT && code == BN_CLICKED) BeginKeys();
    else if (id == IDC_SHORTCUT && code == BN_KILLFOCUS) EndKeys(0);
    else if (id == IDC_SILENT) ChooseSilent();
    else for (const auto& l : kLists) if (id == l.id && code == CBN_SELCHANGE) {
        const int i = static_cast<int>(SendDlgItemMessageW(g_dlg, id, CB_GETCURSEL, 0, 0));
        if (i < 0 || i >= l.count) return;
        RegWrite(kAppKey, l.val, l.values[i]);
        Tell();
        ShowAll();
    }
    for (const auto& c : kChecks) if (id == c.id) {
        RegWrite(kAppKey, c.val, IsDlgButtonChecked(g_dlg, id));
        Tell();
        ShowAll();
    }
}
static void Centre() {                    // where the mouse is, like the drawer: a game may be running on the other monitor
    POINT p; GetCursorPos(&p);
    MONITORINFO mi = {};
    mi.cbSize = sizeof mi;
    GetMonitorInfoW(MonitorFromPoint(p, MONITOR_DEFAULTTONEAREST), &mi);
    const RECT& a = mi.rcWork;
    SetWindowPos(g_dlg, nullptr, a.left, a.top, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);       // it takes that scale
    RECT r; GetWindowRect(g_dlg, &r);
    SetWindowPos(g_dlg, nullptr, (a.left + a.right - (r.right - r.left)) / 2, (a.top + a.bottom - (r.bottom - r.top)) / 2, 0, 0,
                 SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
}
static INT_PTR CALLBACK DlgProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_INITDIALOG:
        g_dlg = h;
        Centre();
        Fonts();
        for (const auto& l : kLists) for (int i = 0; i < l.count; i++) AddText(l.id, l.text + i);
        ShowAll();
        ShowNote(Tell() ? 0 : IDS_TAKEN);
        Theme();
        return TRUE;
    case WM_COMMAND:
        OnCommand(LOWORD(wp), HIWORD(wp));
        return TRUE;
    case WM_KEYS:
        if (g_hook) ShowKeys(static_cast<DWORD>(wp));
        return TRUE;
    case WM_CHOSEN:
        Chosen(static_cast<DWORD>(wp));
        return TRUE;
    case WM_NOTIFY: {
        const auto* nm = reinterpret_cast<const NMHDR*>(lp);
        if (!g_dark || nm->code != NM_CUSTOMDRAW || nm->idFrom < IDC_AUTOSTART || nm->idFrom > IDC_SPOTIFY) return FALSE;
        const auto* cd = reinterpret_cast<const NMCUSTOMDRAW*>(lp);
        SetWindowLongPtrW(h, DWLP_MSGRESULT, cd->dwDrawStage == CDDS_PREPAINT ? DrawCheck(cd) : CDRF_DODEFAULT);
        return TRUE;
    }
    case WM_CTLCOLORLISTBOX:
    case WM_CTLCOLORSTATIC:
    case WM_CTLCOLORDLG:
    case WM_CTLCOLORBTN: {
        const int id = msg == WM_CTLCOLORSTATIC ? GetDlgCtrlID(reinterpret_cast<HWND>(lp)) : 0;
        if (!g_dark) return FALSE;
        SetTextColor(reinterpret_cast<HDC>(wp), id == IDC_NOTE || id == IDC_FAINT ? kDarkFaint : kDarkText);
        SetBkColor(reinterpret_cast<HDC>(wp), kDarkBack);
        return reinterpret_cast<INT_PTR>(g_back);
    }
    case WM_ACTIVATE:                     // Windows can also change whether it starts with it
        if (LOWORD(wp)) ShowAll();
        else EndKeys(0);
        return FALSE;
    case WM_DPICHANGED:
        PostMessageW(h, WM_SCALED, 0, 0); // after the dialog manager has scaled the window
        return FALSE;
    case WM_SCALED:
        Fonts();
        return TRUE;
    case WM_SETTINGCHANGE:
    case WM_SYSCOLORCHANGE:
        if (g_dark != Dark()) Theme();
        return TRUE;
    case WM_DESTROY:
        EndKeys(0);
        PostQuitMessage(0);
        return TRUE;
    }
    return FALSE;
}

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, PWSTR, int show) {
    if (HWND w = FindWindowW(kSettingsClass, nullptr)) {
        ShowWindow(w, SW_RESTORE);
        SetForegroundWindow(w);
        return 0;
    }
    const INITCOMMONCONTROLSEX icc = {sizeof icc, ICC_STANDARD_CLASSES};
    InitCommonControlsEx(&icc);
    g_back = CreateSolidBrush(kDarkBack);
    WNDCLASSW wc = {};
    wc.lpfnWndProc = DefDlgProcW; wc.cbWndExtra = DLGWINDOWEXTRA; wc.hInstance = inst;
    wc.hIcon = LoadIconW(inst, MAKEINTRESOURCEW(IDI_APP));
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = kSettingsClass;
    RegisterClassW(&wc);
    if (!CreateDialogParamW(inst, MAKEINTRESOURCEW(IDD_SETTINGS), nullptr, DlgProc, 0)) return 1;
    ShowWindow(g_dlg, show);
    MSG m;
    while (GetMessageW(&m, nullptr, 0, 0) > 0)
        if (!IsDialogMessageW(g_dlg, &m)) { TranslateMessage(&m); DispatchMessageW(&m); }
    return 0;
}
