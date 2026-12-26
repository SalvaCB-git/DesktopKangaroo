// DesktopKangaroo resident: notices the pointer at the top edge of a monitor where the desktop is in sight, and the
// shortcut, and keeps the drawer alive. One thread and no polling: it sleeps until a message arrives or the drawer ends.
#include "common.h"
#include "resource.h"
#include <ole2.h>
#include <shellapi.h>
#include <initializer_list>

constexpr DWORD kSteadyMs = 60000;        // a drawer that lasted this long was working
constexpr UINT  kLookMs   = 20;           // while the pointer is at the edge of a window: how often it looks. In fact, each 31 ms: less than a click
constexpr int   kLooks    = 7;            // and how many times in a row the pointer has to be still

constexpr wchar_t kDrawer[]     = APP L".Drawer.exe";
constexpr wchar_t kMutex[]      = L"Local\\" APP;
constexpr wchar_t kStripClass[] = APP L".Strip";
enum : UINT { WM_TRAYICON = WM_APP + 100 };

static HWND   g_wnd;
static HWND   g_strips[16];               // the top row of pixels of each monitor, right above the desktop
static int    g_stripCount;
static UINT   g_scale;                    // of the primary monitor
static bool   g_touched;                  // the pointer is on a strip
static bool   g_edge;                     // it opens there
static bool   g_always;                   // over the windows too
static bool   g_letting;                  // the pointer has come to the edge, and the strips let it through to the window: see OnLook()
static int    g_still;                    // looks since it does not move. Less than 0: it does not open until the pointer leaves
static RECT   g_row;                      // the strip where it is
static bool   g_dragging;                 // from a program to another: see OnCapture()
static HANDLE g_process;                  // the drawer
static HWND   g_drawer;                   // its window, once it can be opened
static WPARAM g_pinned;                   // 0, or the Opener that puts a new drawer in its place
static LPARAM g_pinnedAt;
static HANDLE g_next;                     // the drawer that will take its place, while it starts
static int    g_wanted = -1;              // an Opener that came too early
static DWORD  g_born;
static bool   g_failed;                   // the drawer does not work: tell the user
static UINT   g_taskbarCreated;

// ---------------------------------------------------------------- Drawer
static void EndNext() {
    if (!g_next) return;
    TerminateProcess(g_next, 0);          // it was starting: it has nothing to finish
    CloseHandle(g_next);
    g_next = nullptr;
}
static void EndDrawer(BOOL showIcons) {
    if (g_drawer) PostMessageW(g_drawer, g_leaving ? UINT{WM_ENDSESSION} : WM_END, showIcons, 0);
    else if (g_process) TerminateProcess(g_process, 0);      // it was starting too
    g_drawer = nullptr;
}
static void Launch() {
    if (g_process) CloseHandle(g_process);
    g_process = Run(kDrawer, L"");
    g_born = GetTickCount();
    if (g_process) return;
    g_failed = true;
    DestroyWindow(g_wnd);
}
static void Renew() {                     // the old one is used until the new one is ready: a new Explorer may take half a minute to answer
    EndNext();
    g_next = Run(kDrawer, L"");
}
static void Open(int how) {
    if (!g_drawer) { g_wanted = how; return; }
    POINT p; GetCursorPos(&p);
    if (how == BY_KEYS) AllowSetForegroundWindow(GetProcessId(g_process));
    PostMessageW(g_drawer, WM_OPEN, how, MAKELPARAM(p.x, p.y));
}
static void ShowIconsAgain() {            // only if the drawer could not do it
    if (Leaving() || !RegRead(kAppKey, kHiddenVal, 0)) return;
    if (const HANDLE p = Run(kDrawer, L" --restore")) { WaitForSingleObject(p, 5000); CloseHandle(p); }
    else ShowIconsByMenu();               // the drawer is not there: an antivirus may have taken it away
}

// ---------------------------------------------------------------- Strips
static HWND Desktop() { return FindWindowW(L"Progman", nullptr); }
static bool IsStrip(HWND h) {
    for (int i = 0; i < g_stripCount; i++) if (g_strips[i] == h) return true;
    return false;
}

static bool Lifted() { return g_dragging || (g_always && !g_letting); }          // the strips are over all the windows
// Else, right above the desktop, wherever it is: under every window or, after Win+D, over them. The drawer too, if it is pinned there
// and nobody is using it.
static void Settle() {
    const HWND desk = Desktop();
    if (!desk || g_dragging) return;
    const int strips = Lifted() ? 0 : g_stripCount;          // those that belong there
    const HWND pinned = g_pinned && !(GetWindowLongW(g_drawer, GWL_EXSTYLE) & WS_EX_TOPMOST) ? g_drawer : nullptr;
    int there = 0;
    HWND above = GetWindow(desk, GW_HWNDPREV);
    for (; above && ((strips && IsStrip(above)) || above == pinned); above = GetWindow(above, GW_HWNDPREV)) there++;
    if (there == strips + !!pinned) return;
    for (int i = 0; i < strips; i++)
        SetWindowPos(g_strips[i], above ? above : HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    if (pinned) SetWindowPos(pinned, strips ? g_strips[0] : above ? above : HWND_TOP, 0, 0, 0, 0, kOrderOnly | SWP_ASYNCWINDOWPOS);
}
static void Lift() {                      // to where they have to be now
    for (int i = 0; i < g_stripCount; i++) SetWindowPos(g_strips[i], Lifted() ? HWND_TOPMOST : HWND_NOTOPMOST, 0, 0, 0, 0, kOrderOnly);
    Settle();
}
static void CALLBACK OnReorder(HWINEVENTHOOK, DWORD, HWND h, LONG, LONG, DWORD, DWORD) {
    if (h == GetDesktopWindow()) Settle();
}
static void FollowExplorer() {            // Win+D raises and lowers the desktop
    static HWINEVENTHOOK hook;
    if (hook) UnhookWinEvent(hook);
    DWORD pid = 0;
    GetWindowThreadProcessId(Desktop(), &pid);
    hook = !pid ? nullptr : SetWinEventHook(EVENT_OBJECT_REORDER, EVENT_OBJECT_REORDER, nullptr, OnReorder, pid, 0,
                                            WINEVENT_OUTOFCONTEXT);
}

// While something is dragged from a program to another, the strips are over all the windows: then nobody presses what is there. OLE takes
// the mouse with a window of its own, and Windows tells when. Else nothing is done, but for a glance at each press of a button.
// If it always opens, they are there all the time, and a window that is always on top could cover them when it comes to the front.
static void CALLBACK OnCapture(HWINEVENTHOOK, DWORD event, HWND h, LONG, LONG, DWORD, DWORD) {
    if (event < EVENT_SYSTEM_CAPTURESTART) {
        if (event == EVENT_SYSTEM_FOREGROUND && Lifted()) Lift();
        return;
    }
    wchar_t name[20] = L"";
    const bool dragging = event == EVENT_SYSTEM_CAPTURESTART && GetClassNameW(h, name, ARRAYSIZE(name)) && !lstrcmpW(name, L"CLIPBRDWNDCLASS");
    if (dragging == g_dragging) return;
    g_dragging = dragging;
    Lift();
}
static void WatchDrags(bool watch) {
    static HWINEVENTHOOK hook;
    if (hook) UnhookWinEvent(hook);
    hook = !watch ? nullptr : SetWinEventHook(g_always ? EVENT_SYSTEM_FOREGROUND : EVENT_SYSTEM_CAPTURESTART, EVENT_SYSTEM_CAPTUREEND, nullptr,
                                              OnCapture, 0, 0, WINEVENT_OUTOFCONTEXT);
}

// Is the desktop what is seen under the pointer, and does the pointer stop there?
static bool InSight() {
    if (!g_edge) return false;
    POINT p; GetCursorPos(&p);
    HWND h = WindowFromPoint(p);
    if (!IsStrip(h) || MonitorFromPoint({p.x, p.y - 1}, MONITOR_DEFAULTTONULL)) return false;     // on its way to a monitor above
    const HWND desk = Desktop();
    while ((h = GetWindow(h, GW_HWNDNEXT)) && h != desk) {
        RECT r;                           // a window sent to the bottom is under the strip, but the edge is still its own
        if (IsStrip(h) || !IsWindowVisible(h) || GetWindowLongW(h, GWL_EXSTYLE) & WS_EX_TRANSPARENT ||
            !GetWindowRect(h, &r) || !PtInRect(&r, p)) continue;
        Settle();
        return false;
    }
    return true;
}

// Over a window, the edge is also for what is there, as the tabs and the buttons of a maximized one. So the strips step aside as soon as
// the pointer comes, for the clicks to reach it, and the drawer only opens if the pointer rests there. When it leaves, they come back.
static bool Pressed() {                   // now, or since it was asked before if no other program has asked meanwhile
    int down = 0;
    for (const int button : {VK_LBUTTON, VK_RBUTTON, VK_MBUTTON}) down |= GetAsyncKeyState(button);
    return down;
}
static bool InGame() {                    // the pointer is of the game: it is hidden, or shut in its window, or the whole screen is its own
    CURSORINFO c = {};
    c.cbSize = sizeof c;
    RECT r;
    QUERY_USER_NOTIFICATION_STATE state;
    return (GetCursorInfo(&c) && !(c.flags & CURSOR_SHOWING)) ||
           (GetClipCursor(&r) && (r.right - r.left < GetSystemMetrics(SM_CXVIRTUALSCREEN) || r.bottom - r.top < GetSystemMetrics(SM_CYVIRTUALSCREEN))) ||
           (SUCCEEDED(SHQueryUserNotificationState(&state)) && state == QUNS_RUNNING_D3D_FULL_SCREEN);
}
static void CALLBACK OnLook(HWND h, UINT, UINT_PTR id, DWORD) {
    static LONG was;
    POINT p;
    if (!GetCursorPos(&p) || !PtInRect(&g_row, p)) {         // it fails while the PC is locked
        KillTimer(h, id);
        g_letting = false;
        Lift();
        return;
    }
    const bool moved = abs(p.x - was) > 5;                   // a hand that pushes up is never quite still
    was = p.x;
    if (Pressed()) g_still = -1;
    if (g_still < 0) return;
    g_still = moved ? 0 : g_still + 1;
    if (g_still < kLooks) return;
    g_still = -1;
    if (!InGame()) Open(BY_MOUSE);
}
static void LetThrough(HWND strip) {
    GetWindowRect(strip, &g_row);
    Pressed();                            // forgets those of before
    g_letting = true;
    Lift();
    SetTimer(g_wnd, 2, kLookMs, OnLook);
}

// Files dragged to the edge open the drawer too, and the drawer is where they are dropped.
static struct : IDropTarget {
    STDMETHODIMP QueryInterface(REFIID id, void** out) override {
        *out = id == IID_IUnknown || id == IID_IDropTarget ? this : nullptr;
        return *out ? S_OK : E_NOINTERFACE;
    }
    STDMETHODIMP_(ULONG) AddRef() override { return 1; }
    STDMETHODIMP_(ULONG) Release() override { return 1; }
    STDMETHODIMP DragEnter(IDataObject* data, DWORD, POINTL, DWORD* effect) override {
        FORMATETC files = {CF_HDROP, nullptr, DVASPECT_CONTENT, -1, TYMED_HGLOBAL};
        *effect = DROPEFFECT_NONE;
        if ((g_dragging && data->QueryGetData(&files) == S_OK) || InSight()) Open(BY_DRAG);
        return S_OK;
    }
    STDMETHODIMP DragOver(DWORD, POINTL, DWORD* effect) override { *effect = DROPEFFECT_NONE; return S_OK; }
    STDMETHODIMP DragLeave() override { return S_OK; }
    STDMETHODIMP Drop(IDataObject*, DWORD, POINTL, DWORD* effect) override { *effect = DROPEFFECT_NONE; return S_OK; }
} g_dropTarget;

static LRESULT CALLBACK StripProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_MOUSEMOVE:
        if (!g_touched) {
            g_touched = true;
            TRACKMOUSEEVENT t = {sizeof t, TME_LEAVE, h, 0};
            TrackMouseEvent(&t);
            INPUT_MESSAGE_SOURCE from = {};                  // of Windows itself when the pointer has not moved: a window that
            GetCurrentInputMessageSource(&from);             // covered the strip has been closed, and that is not a touch
            if (g_always) LetThrough(h);                     // before it looks at what is there
            g_still = from.originId != IMO_SYSTEM ? 0 : -1;
            if (!g_still && InSight()) { g_still = -1; Open(BY_MOUSE); }
        }
        return 0;
    case WM_MOUSELEAVE:
        g_touched = false;
        return 0;
    case WM_MOUSEACTIVATE:
        return MA_NOACTIVATE;
    }
    return DefWindowProcW(h, msg, wp, lp);
}
static void MakeStrips() {
    for (int i = 0; i < g_stripCount; i++) { RevokeDragDrop(g_strips[i]); DestroyWindow(g_strips[i]); }
    g_stripCount = 0;
    g_touched = false;
    EnumDisplayMonitors(nullptr, nullptr, [](HMONITOR, HDC, RECT* r, LPARAM) -> BOOL {
        const HWND h = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_NOREDIRECTIONBITMAP, kStripClass, L"",
                                       WS_POPUP, r->left, r->top, r->right - r->left, 1, nullptr, nullptr, nullptr, nullptr);
        if (!h) return TRUE;
        RegisterDragDrop(h, &g_dropTarget);
        SetWindowPos(h, HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
        g_strips[g_stripCount++] = h;
        if (!r->left && !r->top) g_scale = GetDpiForWindow(h);
        return g_stripCount < static_cast<int>(ARRAYSIZE(g_strips));
    }, 0);
    Lift();
    FollowExplorer();
}

// ---------------------------------------------------------------- Notification icon
static void TrayIcon(DWORD op) {          // NIM_MODIFY gives it the colour and the size that the taskbar has now
    const bool light = RegRead(L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize", L"SystemUsesLightTheme", 0);
    const int size = GetSystemMetricsForDpi(SM_CXSMICON, g_scale ? g_scale : 96);
    NOTIFYICONDATAW nid = {};
    nid.cbSize = sizeof nid; nid.hWnd = g_wnd; nid.uID = 1;
    nid.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
    nid.uCallbackMessage = WM_TRAYICON;
    nid.hIcon = static_cast<HICON>(LoadImageW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(IDI_TRAY + light), IMAGE_ICON, size, size, 0));
    lstrcpyW(nid.szTip, APP);
    Shell_NotifyIconW(op, &nid);
    DestroyIcon(nid.hIcon);               // the taskbar keeps its own copy
}
static void TrayMenu() {
    wchar_t text[64];
    const HMENU m = CreatePopupMenu();
    for (const UINT id : {IDS_SETTINGS, IDS_EXIT}) {
        LoadStringW(nullptr, id, text, 64);
        AppendMenuW(m, 0, id, text);
    }
    POINT p; GetCursorPos(&p);
    ColourMenus();
    SetForegroundWindow(g_wnd);
    const UINT cmd = TrackPopupMenu(m, TPM_RETURNCMD | TPM_NONOTIFY, p.x, p.y, 0, g_wnd, nullptr);
    DestroyMenu(m);
    if (cmd == IDS_SETTINGS) OpenSettings();
    if (cmd == IDS_EXIT) DestroyWindow(g_wnd);
}

// ---------------------------------------------------------------- Life cycle
static LRESULT CALLBACK WndProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_HOTKEY:
        Open(BY_KEYS);
        return 0;
    case WM_READY: {
        DWORD pid = 0;
        GetWindowThreadProcessId(reinterpret_cast<HWND>(lp), &pid);
        if (g_next && pid == GetProcessId(g_next)) {
            EndDrawer(FALSE);             // the new one has taken charge of the hidden icons
            CloseHandle(g_process);
            g_process = g_next;
            g_next = nullptr;
            g_born = GetTickCount();
        }
        if (pid != GetProcessId(g_process)) {                // one that has already been replaced, or that was opened by hand
            PostMessageW(reinterpret_cast<HWND>(lp), WM_END, FALSE, 0);
            return 0;
        }
        g_drawer = reinterpret_cast<HWND>(lp);
        PostMessageW(g_drawer, WM_RELOAD, 0, 0);             // the settings may have changed while it started
        Settle();                         // now there is an Explorer that answers: at the start it may be too busy, or not be there
        FollowExplorer();
        TrayIcon(NIM_ADD);
        if (g_pinned) PostMessageW(g_drawer, WM_OPEN, g_pinned, g_pinnedAt);
        if (g_wanted == BY_KEYS || (g_wanted == BY_MOUSE && g_touched)) Open(g_wanted);
        g_wanted = -1;
        SetProcessWorkingSetSize(GetCurrentProcess(), static_cast<SIZE_T>(-1), static_cast<SIZE_T>(-1));
        return 0;
    }
    case WM_PIN:
        g_pinned = wp;
        g_pinnedAt = lp;
        Settle();
        return 0;
    case WM_RELOAD: {
        const DWORD keys = RegRead(kAppKey, kShortcutVal, kShortcut);
        g_edge = RegRead(kAppKey, kEdgeVal, 1);
        g_always = g_edge && RegRead(kAppKey, kAlwaysVal, 0);
        WatchDrags(g_always || (g_edge && RegRead(kAppKey, kDragVal, 1)));
        Lift();
        if (g_drawer) PostMessageW(g_drawer, WM_RELOAD, 0, 0);
        UnregisterHotKey(h, 1);
        return RegisterHotKey(h, 1, HIWORD(keys) | MOD_NOREPEAT, LOWORD(keys));
    }
    case WM_TIMER:
        KillTimer(h, wp);
        [[fallthrough]];
    case WM_RENEW:
        Renew();
        return 0;
    case WM_DISPLAYCHANGE: {
        const UINT was = g_scale;
        MakeStrips();
        if (g_scale == was) return 0;
        TrayIcon(NIM_MODIFY);
        SetTimer(h, 1, 1000, nullptr);    // the drawer keeps the one that there was when it started
        return 0;
    }
    case WM_SETTINGCHANGE:
        if (lp && !lstrcmpW(reinterpret_cast<const wchar_t*>(lp), L"ImmersiveColorSet")) TrayIcon(NIM_MODIFY);
        return 0;
    case WM_TRAYICON:
        if (LOWORD(lp) == WM_LBUTTONUP) OpenSettings();
        else if (LOWORD(lp) == WM_RBUTTONUP) TrayMenu();
        return 0;
    case WM_ENDSESSION:                   // from Windows or from the drawer: whoever hears it first tells the other
        g_leaving = wp;
        if (wp) DestroyWindow(h);
        return 0;
    case WM_DESTROY:
        TrayIcon(NIM_DELETE);
        PostQuitMessage(0);
        return 0;
    }
    if (msg == g_taskbarCreated && msg) { // a new Explorer, which does not tell the old drawer about changes in the files
        MakeStrips();
        TrayIcon(NIM_ADD);
        SetTimer(h, 1, 1000, nullptr);
        return 0;
    }
    return DefWindowProcW(h, msg, wp, lp);    // WM_CLOSE ends up in WM_DESTROY
}

static bool CloseAndWait(const wchar_t* cls) {               // false if it is still running
    const HWND w = FindWindowW(cls, nullptr);
    if (!w) return true;
    DWORD pid; GetWindowThreadProcessId(w, &pid);
    const HANDLE p = OpenProcess(SYNCHRONIZE, FALSE, pid);
    PostMessageW(w, WM_CLOSE, 0, 0);
    if (!p) return true;
    const bool closed = WaitForSingleObject(p, 10000) == WAIT_OBJECT_0;
    CloseHandle(p);
    return closed;
}

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, PWSTR args, int) {
    if (wcsstr(args, L"--exit")) {        // used by the uninstaller
        if (!CloseAndWait(kSettingsClass) || !CloseAndWait(APP)) return 1;
        ShowIconsAgain();
        return 0;
    }
    if (FindWindowW(APP, nullptr)) {      // opened again by the user, who will want something. --again: by an installer
        if (!*args) OpenSettings();
        return 0;
    }
    const HANDLE mutex = CreateMutexW(nullptr, FALSE, kMutex);
    if (WaitForSingleObject(mutex, 5000) == WAIT_TIMEOUT) return 1;       // the previous one may be closing
    OleInitialize(nullptr);

    g_taskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");
    WNDCLASSW wc = {};
    wc.lpfnWndProc = WndProc; wc.hInstance = inst; wc.lpszClassName = APP;
    RegisterClassW(&wc);
    wc.lpfnWndProc = StripProc; wc.lpszClassName = kStripClass; wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    RegisterClassW(&wc);
    // Top-level window that is never shown: an HWND_MESSAGE one would not receive TaskbarCreated.
    g_wnd = CreateWindowExW(WS_EX_TOOLWINDOW, APP, APP, WS_POPUP, 0, 0, 0, 0, nullptr, nullptr, inst, nullptr);
    if (!g_wnd) return 1;
    SendMessageW(g_wnd, WM_RELOAD, 0, 0);
    MakeStrips();
    TrayIcon(NIM_ADD);
    Launch();

    int deaths = 0;
    for (MSG m = {}; m.message != WM_QUIT;) {
        const DWORD count = g_process ? 1 : 0;
        if (MsgWaitForMultipleObjects(count, &g_process, FALSE, INFINITE, QS_ALLINPUT) == WAIT_OBJECT_0 && count) {
            g_drawer = nullptr;           // the drawer has died: start another, unless none of them lasts or Windows is ending all
            deaths = GetTickCount() - g_born > kSteadyMs ? 1 : deaths + 1;
            if (deaths < 4 && !Leaving()) Launch();
            else {
                CloseHandle(g_process);
                g_process = nullptr;
                g_failed = !Leaving();
                DestroyWindow(g_wnd);
            }
        }
        while (m.message != WM_QUIT && PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&m);
    }

    EndNext();
    EndDrawer(TRUE);
    if (g_process) WaitForSingleObject(g_process, 3000);     // longer if it is copying something: it ends by itself
    ShowIconsAgain();
    ReleaseMutex(mutex);
    if (g_failed) {
        wchar_t text[256];
        LoadStringW(nullptr, IDS_FAILED, text, 256);
        MessageBoxW(nullptr, text, APP, MB_ICONWARNING);
    }
    return 0;
}
