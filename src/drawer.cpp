// DesktopKangaroo drawer: the shell's own view of the desktop, in a panel at the top of a monitor. It is kept ready, hidden
// and trimmed between uses. While it runs, the desktop hides its icons with the option that Windows has for that.
#include "common.h"
#include "downloads.h"
#include "look.h"
#include "pictures.h"
#include "player.h"
#include "resource.h"
#include <windowsx.h>
#include <exdisp.h>
#include <shdispid.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <shobjidl.h>
#include <algorithm>
#include <memory>
#include <string>
#include <vector>

constexpr UINT kTickMs  = 100;            // while it is open: how often it looks at the pointer
constexpr UINT kAwayMs  = 300;            // how long the pointer must be out to close it
constexpr UINT kRestMs  = 20000;          // the shell goes on touching memory for some seconds after closing, and again when
constexpr UINT kSleepMs = 90000;          // it ends its idle threads: give it back after each
constexpr int  kMaxMoves = 300;           // to a monitor with another scale: then another drawer takes its place. See Place()
constexpr LONG kMaxRows = 2;              // the rest scrolls
constexpr int  kLeast = 560;              // its width: with few icons there is still room to drop something, and for the strip under it
constexpr int  kButtons = 2;              // at each side: the lists at the left, and what is of the drawer at the right
constexpr UINT kOverMs = 400;             // how long the pointer rests on a folder to see what it has

constexpr wchar_t kOrderVal[] = L"Order";
constexpr wchar_t kSystemIconsKey[] = EXPLORER_KEY L"\\HideDesktopIcons\\NewStartPanel";
constexpr wchar_t kRunOnceKey[]     = L"Software\\Microsoft\\Windows\\CurrentVersion\\RunOnce";

enum : UINT_PTR { TM_START = 1, TM_RECHECK, TM_TICK, TM_REST, TM_SLEEP };
enum : UINT { WM_LISTED = WM_APP + 100, WM_CHANGED, WM_RENAME, WM_NEWS };

struct CoFree { void operator()(void* p) const { CoTaskMemFree(p); } };
using Keys = std::vector<std::wstring>;
struct Item {
    std::unique_ptr<ITEMID_CHILD, CoFree> id;
    std::wstring key;                     // see Key()
    POINT at;
};

static HWND g_wnd, g_resident, g_view, g_list, g_bar, g_right;
static HWND g_front;                      // who had the focus when it was opened
static IShellFolder* g_desk;
static IShellView*   g_shellView;
static IFolderView2* g_folderView;
static std::wstring  g_dirs[2];           // the desktop folders, the user's and the public one, with a final backslash
static Keys g_order;                      // as the user left it. What is gone keeps its place until the drawer closes
static Keys g_shown;                      // what the view has
static Keys g_new;                        // what has come since it was last opened
static Keys g_extra;                      // what the real desktop shows and is not in those folders, like the Recycle Bin
static int  g_iconSize;
static RECT g_monitor;                    // where it is open, or was
static POINT g_at;                        // the point of it where it was opened: with the pin, the monitor may go away and come back
static POINT g_margin;                    // of the list, at the left and at the top. For the view it always begins at the corner
static COLORREF g_back, g_text;
static HFONT g_glyphs;                    // for the buttons
static bool g_dark;                       // the menus and the tips
static bool g_arrows;                     // on the shortcuts, as Windows puts them
static bool g_player;                     // the strip of what is playing
static bool g_names = true;               // under the icons
static bool g_inside;                     // what a folder has is seen when the pointer rests on it
static bool g_news;                       // something has come to the downloads since their list was seen
static bool g_themed;                     // everything has its colours
static bool g_theming;                    // Theme() is changing the scroll bar of the list, and not its icons
static enum { LISTING, LISTED, SETTLED } g_state;            // LISTING: the view is being filled and not everything is there
static bool g_dragged;                    // something is being dragged from the view
static bool g_changed;                    // something may have changed: a WM_CHANGED is on its way
static bool g_placing;                    // ApplyOrder() is moving the icons, and not the view
static bool g_busy;                       // it is, or was: see Busy(). What changes meanwhile is looked at when it is over
static bool g_open;                       // someone is using it: Tick() runs
static int  g_pinned;                     // when nobody uses it, it does not hide: PINNED_BEHIND the windows, on the desktop, or PINNED_ABOVE
static bool g_always;                     // the edge opens it over the windows too
static bool g_forced;                     // it has been brought over a window: there the pin is to leave it above
static HWINEVENTHOOK g_fronts;            // while it is pinned above
static bool g_dropped;                    // the list of a button was open when it was pressed. Now it has closed by itself
static bool g_over;                       // told to end
static int g_moves;                       // from one scale to another
static int  g_opener;                     // an Opener, until the pointer comes to the panel. Then, -1
static UINT g_away;                       // milliseconds that the pointer has been out

static void Changed() { if (!g_changed && !g_placing) g_changed = PostMessageW(g_wnd, WM_CHANGED, 0, 0); }
static void RestLater(UINT ms) { SetTimer(g_wnd, TM_REST, ms, nullptr); SetTimer(g_wnd, TM_SLEEP, kSleepMs, nullptr); }
static void Wake();
static bool Ours(HWND h) { return GetWindowThreadProcessId(h, nullptr) == GetCurrentThreadId(); }
static bool Raised() { return GetWindowLongW(g_wnd, GWL_EXSTYLE) & WS_EX_TOPMOST; }      // always, but when it is behind the windows

// ---------------------------------------------------------------- What the desktop holds
static std::wstring KnownFolder(REFKNOWNFOLDERID id) {
    PWSTR dir = nullptr;
    std::wstring path;
    if (SUCCEEDED(SHGetKnownFolderPath(id, KF_FLAG_DONT_VERIFY, nullptr, &dir))) path = dir;
    CoTaskMemFree(dir);
    if (!path.empty() && path.back() != L'\\') path += L'\\';
    return path;
}
static bool IsIn(const std::wstring& path, const std::wstring& dir) {
    return !dir.empty() && !StrCmpNIW(path.c_str(), dir.c_str(), static_cast<int>(dir.size()));
}
static std::wstring Path(PCUITEMID_CHILD id) {
    STRRET s;
    wchar_t* text = nullptr;
    if (FAILED(g_desk->GetDisplayNameOf(id, SHGDN_FORPARSING, &s)) || FAILED(StrRetToStrW(&s, id, &text))) return {};
    std::wstring path = text;
    CoTaskMemFree(text);
    return path;
}
// The name of an item in the saved order. The user's desktop folder may move, to OneDrive for example: it is left out.
static std::wstring Key(const std::wstring& path) { return IsIn(path, g_dirs[0]) ? path.substr(g_dirs[0].size()) : path; }
static std::wstring Whole(const std::wstring& key) { return key[0] == L':' || key.find(L'\\') != key.npos ? key : g_dirs[0] + key; }
static bool Has(const Keys& all, const std::wstring& key) { return std::find(all.begin(), all.end(), key) != all.end(); }
static Keys Without(const Keys& all, const Keys& some) {
    Keys rest;
    for (const std::wstring& key : all) if (!Has(some, key)) rest.push_back(key);
    return rest;
}
static Keys Common(const Keys& all, const Keys& some) { return Without(all, Without(all, some)); }     // in the order of the first

static std::vector<Item> Items(IFolderView2* view) {
    int n = 0;
    view->ItemCount(SVGIO_ALLVIEW, &n);
    std::vector<Item> items;
    for (int i = 0; i < n; i++) {
        PITEMID_CHILD id = nullptr;
        if (FAILED(view->Item(i, &id))) continue;
        Item item = {std::unique_ptr<ITEMID_CHILD, CoFree>(id), Key(Path(id)), {}};
        view->GetItemPosition(id, &item.at);
        if (!item.key.empty()) items.push_back(std::move(item));
    }
    return items;
}

// The order of the items, which the shell does not keep here
static void LoadOrder() {
    DWORD cb = 0;
    if (RegGetValueW(HKEY_CURRENT_USER, kAppKey, kOrderVal, RRF_RT_REG_MULTI_SZ, nullptr, nullptr, &cb)) return;
    std::wstring all(cb / sizeof(wchar_t), 0);
    if (RegGetValueW(HKEY_CURRENT_USER, kAppKey, kOrderVal, RRF_RT_REG_MULTI_SZ, nullptr, &all[0], &cb)) return;
    for (const wchar_t* p = all.c_str(); *p; p += lstrlenW(p) + 1) g_order.push_back(p);
}
static void WriteOrder() {
    if (g_over) return;                   // it only waits for a copy to end: the order is now of the next drawer
    std::wstring all;
    for (const std::wstring& key : g_order) all += key + L'\0';
    all += L'\0';
    RegSetKeyValueW(HKEY_CURRENT_USER, kAppKey, kOrderVal, REG_MULTI_SZ, all.data(),
                    static_cast<DWORD>(all.size() * sizeof(wchar_t)));
}

// The view that shows the icons in Explorer, or null if there is no Explorer or it is still starting.
static IFolderView2* RealDesktop() {
    if (!FindWindowW(L"Progman", nullptr)) return nullptr;
    IShellWindows* windows = nullptr; IDispatch* desk = nullptr; IServiceProvider* provider = nullptr;
    IShellBrowser* browser = nullptr; IShellView* shellView = nullptr; IFolderView2* view = nullptr;
    VARIANT where = {}, none = {};
    where.vt = VT_I4; where.lVal = CSIDL_DESKTOP;
    long hwnd;
    if (SUCCEEDED(CoCreateInstance(CLSID_ShellWindows, nullptr, CLSCTX_ALL, IID_PPV_ARGS(&windows))) &&
        windows->FindWindowSW(&where, &none, SWC_DESKTOP, &hwnd, SWFO_NEEDDISPATCH, &desk) == S_OK &&
        SUCCEEDED(desk->QueryInterface(IID_PPV_ARGS(&provider))) &&
        SUCCEEDED(provider->QueryService(SID_STopLevelBrowser, IID_PPV_ARGS(&browser))) &&
        SUCCEEDED(browser->QueryActiveShellView(&shellView)))
        shellView->QueryInterface(IID_PPV_ARGS(&view));
    for (IUnknown* u : std::initializer_list<IUnknown*>{windows, desk, provider, browser, shellView}) if (u) u->Release();
    return view;
}

// The shell's desktop folder has more than the desktop shows. Of what is not in the two folders, only what Explorer shows
// counts: it knows the choices of the user and the policies. Returns true if that has changed.
static bool AskRealDesktop(IFolderView2* real) {
    std::vector<Item> items = Items(real);
    Keys extra;
    for (const Item& i : items) if (i.key == Path(i.id.get()) && !IsIn(i.key, g_dirs[1])) extra.push_back(i.key);
    if (g_order.empty()) {                // the first time, as they were: by columns
        POINT cell = {100, 100};
        real->GetSpacing(&cell);
        std::stable_sort(items.begin(), items.end(), [&](const Item& a, const Item& b) {
            const LONG x = a.at.x / cell.x, y = b.at.x / cell.x;
            return x != y ? x < y : a.at.y < b.at.y;
        });
        for (const Item& i : items) g_order.push_back(i.key);
        WriteOrder();
    }
    std::swap(extra, g_extra);
    return extra != g_extra;
}
static bool SystemIconsChosen() {         // since the last time, in Settings
    static FILETIME last;
    FILETIME now = {};
    HKEY key;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kSystemIconsKey, 0, KEY_QUERY_VALUE, &key)) return false;
    RegQueryInfoKeyW(key, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, &now);
    RegCloseKey(key);
    const bool changed = CompareFileTime(&now, &last);
    last = now;
    return changed;
}
static void Recheck() {
    if (IFolderView2* real = RealDesktop()) {
        if (AskRealDesktop(real)) g_shellView->Refresh();
        real->Release();
    }
}
// Windows loses some notices when many files change at once, and the view would never know: when a folder has changed since it was
// last right, what the view has is compared with what is there. In another thread, because the disk may be asleep.
static DWORD WINAPI Compare(void* keys) {
    static FILETIME right[2];
    const std::unique_ptr<Keys> shown(static_cast<Keys*>(keys));
    for (int i = 0; i < 2; i++) {
        WIN32_FILE_ATTRIBUTE_DATA dir = {};
        GetFileAttributesExW(g_dirs[i].c_str(), GetFileExInfoStandard, &dir);
        if (!CompareFileTime(&dir.ftLastWriteTime, &right[i])) continue;
        WIN32_FIND_DATAW f;
        const HANDLE find = FindFirstFileW((g_dirs[i] + L'*').c_str(), &f);
        if (find == INVALID_HANDLE_VALUE) continue;
        bool same = true;
        ptrdiff_t there = 0;
        do {
            const bool has = Has(*shown, Key(g_dirs[i] + f.cFileName));
            there += has;
            same &= has || f.dwFileAttributes & FILE_ATTRIBUTE_HIDDEN || !f.cFileName[wcsspn(f.cFileName, L".")];
        } while (FindNextFileW(find, &f));
        FindClose(find);
        const auto inside = [&](const std::wstring& key) { return IsIn(Whole(key), g_dirs[i]); };
        if (same && there == std::count_if(shown->begin(), shown->end(), inside)) right[i] = dir.ftLastWriteTime;
        else SHChangeNotify(SHCNE_UPDATEDIR, SHCNF_PATHW | SHCNF_FLUSHNOWAIT, g_dirs[i].c_str(), nullptr);
    }
    return 0;
}
static void CompareFolders() { QueueUserWorkItem(Compare, new Keys(g_shown), WT_EXECUTELONGFUNCTION); }

// ---------------------------------------------------------------- Icons of the real desktop
// The option is "Show desktop icons" of the menu of the desktop: Explorer keeps every icon in its place.
static void WriteWayBack() {              // for when nobody is left to show them: at the next sign-in Windows runs this once
    wchar_t exe[MAX_PATH], cmd[MAX_PATH + 32];
    GetModuleFileNameW(nullptr, exe, MAX_PATH);
    wsprintfW(cmd, L"\"%s\" --restore", exe);
    RegSetKeyValueW(HKEY_CURRENT_USER, kRunOnceKey, APP, REG_SZ, cmd, (lstrlenW(cmd) + 1) * sizeof(wchar_t));
    RegWrite(kAppKey, kHiddenVal, 1);
}
// At the sign-in Windows may start the program and --restore at the same time. Without turns, one would show the icons that the other
// has just hidden, and forget that they have to be shown again.
struct Turn {
    const HANDLE mutex = CreateMutexW(nullptr, FALSE, L"Local\\" APP L".Icons");
    Turn() { WaitForSingleObject(mutex, 5000); }
    ~Turn() { ReleaseMutex(mutex); CloseHandle(mutex); }
};
static void HideIcons() {
    const Turn turn;
    IFolderView2* real = RealDesktop();
    DWORD flags = 0;
    if (!real) return;
    if (SUCCEEDED(real->GetCurrentFolderFlags(&flags)) && (!(flags & FWF_NOICONS) || RegRead(kAppKey, kHiddenVal, 0))) {
        WriteWayBack();
        real->SetCurrentFolderFlags(FWF_NOICONS, FWF_NOICONS);
    }                                     // else the user had them hidden: they stay that way at the end too
    real->Release();
}
static void ShowIcons() {
    if (!RegRead(kAppKey, kHiddenVal, 0)) return;
    if (IFolderView2* real = RealDesktop()) {
        real->SetCurrentFolderFlags(FWF_NOICONS, 0);
        real->Release();
    } else ShowIconsByMenu();             // COM does not find the desktop at the end of a session, nor for half a minute after a crash of Explorer
    for (int i = 0; i < 25 && IconsOff(); i++) Sleep(20);
    if (IconsOff() || Leaving()) return WriteWayBack();      // to make sure at the next sign-in
    RegDeleteKeyValueW(HKEY_CURRENT_USER, kAppKey, kHiddenVal);
    RegDeleteKeyValueW(HKEY_CURRENT_USER, kRunOnceKey, APP);
}

// ---------------------------------------------------------------- Order of the items in the view
static bool ByHand() {                    // or by a column, from "Sort by" in the menu until ApplyOrder() or a drag
    int columns = 0;
    g_folderView->GetSortColumnCount(&columns);
    return !columns;
}
static Keys Seen() {                      // in the order in which they are seen
    std::vector<Item> items = Items(g_folderView);
    std::stable_sort(items.begin(), items.end(), [](const Item& a, const Item& b) {
        return a.at.y != b.at.y ? a.at.y < b.at.y : a.at.x < b.at.x;
    });
    Keys keys;
    for (Item& i : items) keys.push_back(std::move(i.key));
    return keys;
}
static void SetOrder(Keys order) {
    if (order == g_order) return;
    g_order = std::move(order);
    WriteOrder();
}
static std::wstring KeyAt(int i) {
    PITEMID_CHILD id = nullptr;
    if (FAILED(g_folderView->Item(i, &id))) return {};
    const std::wstring key = Key(Path(id));
    CoTaskMemFree(id);
    return key;
}
static Keys Selected() {
    Keys keys;
    for (int i = -1; (i = ListView_GetNextItem(g_list, i, LVNI_SELECTED)) >= 0;) keys.push_back(KeyAt(i));
    return keys;
}
static void ApplyOrder() {                // what is new goes last
    std::vector<Item> items = Items(g_folderView);
    std::vector<std::pair<size_t, PCUITEMID_CHILD>> ranked;
    for (const Item& i : items)
        ranked.push_back({std::find(g_order.begin(), g_order.end(), i.key) - g_order.begin(), i.id.get()});
    std::stable_sort(ranked.begin(), ranked.end(), [](auto& a, auto& b) { return a.first < b.first; });
    POINT cell = {100, 100};
    g_folderView->GetSpacing(&cell);
    RECT r;
    GetClientRect(g_list, &r);
    const LONG columns = std::max(1L, r.right / cell.x);
    std::vector<PCUITEMID_CHILD> ids;
    std::vector<POINT> places;
    for (auto& i : ranked) {
        const LONG n = static_cast<LONG>(ids.size());
        ids.push_back(i.second);
        places.push_back({n % columns * cell.x, n / columns * cell.y});
    }
    if (ids.empty()) return;
    POINT first = {};
    g_placing = true;
    constexpr UINT how = SVSI_POSITIONITEM | SVSI_NOSTATECHANGE;             // what is chosen stays chosen
    if (!ByHand()) g_folderView->SelectAndPositionItems(1, &ids.back(), &first, how);        // it is by hand once one moves
    g_folderView->SelectAndPositionItems(static_cast<UINT>(ids.size()), ids.data(), places.data(), how);
    g_placing = false;
}
// The view has just put something where the user left it: what was dragged inside, or what was dropped from outside and has come.
// Its number counts and not what is beside it, because the view may have gone back to its own order right before.
// shortcut: then what was dropped may end one place to the left, ask the view for the drop point if that is ever noticed.
static void Moved() {
    if (g_state != SETTLED || !ByHand()) return;
    const Keys now = Seen(), moved = g_dragged ? Selected() : g_new;
    Keys order = Without(g_order, moved), seen = Common(order, now);
    for (size_t i = 0; i < now.size(); i++) {
        if (Has(order, now[i])) continue;
        order.insert(i ? std::find(order.begin(), order.end(), seen[i - 1]) + 1 : order.begin(), now[i]);
        seen.insert(seen.begin() + i, now[i]);
    }
    SetOrder(std::move(order));
}
// After a change. The list inside the view has an order of its own and goes back to it now and then, so the saved one rules.
// What is gone keeps its place there, because many programs save a file by deleting it and renaming another.
static void KeepOrder() {
    if (g_state != SETTLED) return;
    g_dragged = false;
    const Keys now = Seen(), saved = g_order, gone = Without(g_shown, now), fresh = Without(now, g_order);
    if (gone.size() == fresh.size())      // renamed
        for (size_t i = 0; i < gone.size(); i++) g_order.insert(std::find(g_order.begin(), g_order.end(), gone[i]), fresh[i]);
    else for (Keys* list : {&g_order, &g_new}) list->insert(list->end(), fresh.begin(), fresh.end());
    if (now != Common(g_order, now)) ApplyOrder();
    g_shown = now;
    if (g_order != saved) WriteOrder();
}
// The view closes the box of a rename when an icon moves, and what was written is lost, or it becomes the name half written.
// It opens another box or not. So what is written is kept, and Rename() puts it back.
static HWND g_box;
static std::wstring g_renamed;            // the item
static wchar_t g_name[MAX_PATH];          // what was written
static DWORD g_caret;
static void Rename() {
    if (!ListView_GetEditControl(g_list) && !g_renamed.empty())
        for (int i = ListView_GetItemCount(g_list); i--;) if (KeyAt(i) == g_renamed) ListView_EditLabel(g_list, i);
    const HWND box = ListView_GetEditControl(g_list);
    if (box == g_box) return;
    if (*g_name) {                        // now that it can be seen: before, the list does not take it for a change
        SetWindowTextW(box, g_name);
        SendMessageW(box, EM_SETSEL, g_caret, g_caret);
    }
    g_box = box;                          // from now on, what changes in it is what the user writes
}
static LRESULT CALLBACK OnWindow(int code, WPARAM wp, LPARAM lp) {         // the shell asks for light menus before each of them
    if (code == HCBT_CREATEWND && GetClassLongPtrW(reinterpret_cast<HWND>(wp), GCW_ATOM) == 32768) ColourMenus();
    return CallNextHookEx(nullptr, code, wp, lp);
}
static LRESULT CALLBACK ViewProc(HWND h, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR, DWORD_PTR) {
    const UINT code = msg == WM_NOTIFY ? reinterpret_cast<NMHDR*>(lp)->code : 0;
    const bool later = code == LVN_BEGINLABELEDITW && g_placing;           // not at each step: Rename() opens it after the last one
    bool byView = false;                  // and not by the user, with a key, a click or by going to another window
    if (code == LVN_ENDLABELEDITW) {
        byView = g_open && GetFocus() == ListView_GetEditControl(g_list);
        for (const int key : {VK_RETURN, VK_TAB, VK_ESCAPE, VK_LBUTTON, VK_RBUTTON}) byView = byView && GetKeyState(key) >= 0;
        byView = byView || g_placing;
        if (byView) reinterpret_cast<NMLVDISPINFOW*>(lp)->item.pszText = nullptr;          // nothing to rename
        else g_renamed.clear();
    }
    if (code == LVN_GETINFOTIPW) {
        const bool covers = Pictures::g_wnd || ListView_GetEditControl(g_list);                 // it would hide the new name, or the image
        const NMLVGETINFOTIPW& tip = *reinterpret_cast<NMLVGETINFOTIPW*>(lp);
        if (!g_names || covers || Downloads::Loose()) {      // the name, or nothing over what the folder has
            *tip.pszText = 0;
            if (!g_names && !covers) ListView_GetItemText(g_list, tip.iItem, 0, tip.pszText, tip.cchTextMax);
            return 0;
        }
    }
    const LRESULT result = later ? TRUE : DefSubclassProc(h, msg, wp, lp);
    if (code == LVN_GETDISPINFOW) {       // without the arrow of the shortcuts, the other marks, as those of OneDrive, are seen
        static const UINT arrow = INDEXTOOVERLAYMASK(SHGetIconOverlayIndexW(nullptr, IDO_SHGIOI_LINK));
        LVITEMW& item = reinterpret_cast<NMLVDISPINFOW*>(lp)->item;
        if (!g_arrows && item.mask & LVIF_STATE && (item.state & LVIS_OVERLAYMASK) == arrow) item.state &= ~LVIS_OVERLAYMASK;
    }
    if ((msg == WM_INITMENU || msg == WM_INITMENUPOPUP) && g_dark) {       // the shell gives its menus a light background
        static HBRUSH back;
        MENUINFO info = {};
        info.cbSize = sizeof info; info.fMask = MIM_BACKGROUND;
        if (msg == WM_INITMENU) {         // the first one. When it is closed, the shell deletes the brush that it finds in it
            GetMenuInfo(reinterpret_cast<HMENU>(wp), &info);
            back = DeleteObject(info.hbrBack) ? CreateSolidBrush(RGB(44, 44, 44)) : nullptr;
        }
        info.hbrBack = back;
        SetMenuInfo(reinterpret_cast<HMENU>(wp), &info);
    }
    const bool opens = later || (code == LVN_BEGINLABELEDITW && !result);
    if (opens) {
        Wake();
        const std::wstring key = KeyAt(reinterpret_cast<NMLVDISPINFOW*>(lp)->item.iItem);
        if (key != g_renamed) *g_name = 0;
        g_renamed = key;
    }
    if (opens || byView) PostMessageW(g_wnd, WM_RENAME, 0, 0);
    return byView ? FALSE : result;
}
static LRESULT CALLBACK ListProc(HWND h, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR, DWORD_PTR) {
    // The view does not tell when it goes back to its own order, but before that it always stops the drawing of the list.
    if (msg == WM_SETREDRAW && !wp) Changed();
    if (msg == WM_THEMECHANGED) {
        if (g_theming) return 0;
        g_themed = false;                 // the user has changed something in Windows: all again when it opens, or now if it is pinned
        Changed();
    }
    // The view leaves its window inactive while something is dragged from it: Esc would close the drawer and not cancel the drag.
    if (msg == WM_LBUTTONDOWN || msg == WM_RBUTTONDOWN) SetForegroundWindow(g_wnd);
    if (msg == WM_COMMAND && HIWORD(wp) == EN_CHANGE && reinterpret_cast<HWND>(lp) == g_box) {
        GetWindowTextW(g_box, g_name, MAX_PATH);
        SendMessageW(g_box, EM_GETSEL, 0, reinterpret_cast<LPARAM>(&g_caret));
    }
    if (msg == WM_CTLCOLOREDIT && !HighContrast()) {         // the box to rename
        static const HBRUSH box = CreateSolidBrush(RGB(48, 48, 48));
        SetTextColor(reinterpret_cast<HDC>(wp), g_text);
        SetBkColor(reinterpret_cast<HDC>(wp), RGB(48, 48, 48));
        return reinterpret_cast<LRESULT>(box);
    }
    const LRESULT result = DefSubclassProc(h, msg, wp, lp);
    if (msg == WM_NCCALCSIZE) {
        RECT* client = reinterpret_cast<RECT*>(lp);
        client->left += g_margin.x;
        client->top += g_margin.y;
    } else if (msg == WM_NCHITTEST && (result == HTNOWHERE || result == HTBORDER)) {
        return HTCLIENT;                  // the margins are like any other empty part
    } else if (msg == WM_NCPAINT) {
        RECT all;
        GetWindowRect(h, &all);
        const HDC dc = GetWindowDC(h);
        for (const RECT& r : {RECT{0, 0, g_margin.x, all.bottom - all.top}, RECT{0, 0, all.right - all.left, g_margin.y}})
            Fill(dc, r, g_back);
        ReleaseDC(h, dc);
    }
    return result;
}

// ---------------------------------------------------------------- What the view asks of the window that holds it
static struct Host : IShellBrowser, IServiceProvider, ICommDlgBrowser2, IDispatch {
    STDMETHODIMP QueryInterface(REFIID id, void** out) override {
        if (id == IID_IUnknown || id == IID_IOleWindow || id == IID_IShellBrowser) *out = static_cast<IShellBrowser*>(this);
        else if (id == IID_IServiceProvider) *out = static_cast<IServiceProvider*>(this);
        else if (id == IID_ICommDlgBrowser || id == IID_ICommDlgBrowser2) *out = static_cast<ICommDlgBrowser2*>(this);
        else if (id == IID_IDispatch || id == DIID_DShellFolderViewEvents) *out = static_cast<IDispatch*>(this);
        else *out = nullptr;
        return *out ? S_OK : E_NOINTERFACE;
    }
    STDMETHODIMP_(ULONG) AddRef() override { return 1; }
    STDMETHODIMP_(ULONG) Release() override { return 1; }
    STDMETHODIMP QueryService(REFGUID service, REFIID id, void** out) override {
        if (service == SID_SShellBrowser || service == SID_STopLevelBrowser) return QueryInterface(id, out);
        *out = nullptr;
        return E_NOINTERFACE;
    }

    // IShellBrowser
    STDMETHODIMP GetWindow(HWND* h) override { *h = g_wnd; return S_OK; }
    STDMETHODIMP QueryActiveShellView(IShellView** v) override {
        *v = g_shellView;
        if (!g_shellView) return E_FAIL;
        g_shellView->AddRef();
        return S_OK;
    }
    STDMETHODIMP BrowseObject(PCUIDLIST_RELATIVE id, UINT) override {     // a folder: in a window of its own, as on the desktop
        if (!id) return E_NOTIMPL;
        SHELLEXECUTEINFOW s = {};
        s.cbSize = sizeof s; s.fMask = SEE_MASK_IDLIST; s.nShow = SW_SHOWNORMAL;
        s.lpIDList = const_cast<ITEMIDLIST*>(static_cast<const ITEMIDLIST*>(id));
        ShellExecuteExW(&s);
        PostMessageW(g_wnd, WM_CLOSE, 0, 0);
        return S_OK;
    }
    STDMETHODIMP GetViewStateStream(DWORD, IStream** s) override { *s = nullptr; return E_FAIL; }
    STDMETHODIMP OnViewWindowActive(IShellView*) override { return S_OK; }
    STDMETHODIMP ContextSensitiveHelp(BOOL) override { return E_NOTIMPL; }
    STDMETHODIMP InsertMenusSB(HMENU, LPOLEMENUGROUPWIDTHS) override { return E_NOTIMPL; }
    STDMETHODIMP SetMenuSB(HMENU, HOLEMENU, HWND) override { return E_NOTIMPL; }
    STDMETHODIMP RemoveMenusSB(HMENU) override { return E_NOTIMPL; }
    STDMETHODIMP SetStatusTextSB(LPCWSTR) override { return E_NOTIMPL; }
    STDMETHODIMP EnableModelessSB(BOOL) override { return E_NOTIMPL; }
    STDMETHODIMP TranslateAcceleratorSB(LPMSG, WORD) override { return E_NOTIMPL; }
    STDMETHODIMP GetControlWindow(UINT, HWND*) override { return E_NOTIMPL; }
    STDMETHODIMP SendControlMsg(UINT, UINT, WPARAM, LPARAM, LRESULT*) override { return E_NOTIMPL; }
    STDMETHODIMP SetToolbarItems(LPTBBUTTONSB, UINT, UINT) override { return E_NOTIMPL; }

    // ICommDlgBrowser2
    STDMETHODIMP IncludeObject(IShellView*, PCUITEMID_CHILD id) override {
        const std::wstring path = Path(id);
        return IsIn(path, g_dirs[0]) || IsIn(path, g_dirs[1]) || Has(g_extra, path) ? S_OK : S_FALSE;
    }
    STDMETHODIMP OnDefaultCommand(IShellView*) override {    // something is going to be opened
        PostMessageW(g_wnd, WM_CLOSE, 0, 0);
        return S_FALSE;                   // the view does it
    }
    STDMETHODIMP OnStateChange(IShellView*, ULONG) override { return S_OK; }
    STDMETHODIMP Notify(IShellView*, DWORD) override { return S_OK; }
    STDMETHODIMP GetDefaultMenuText(IShellView*, LPWSTR, int) override { return S_FALSE; }
    STDMETHODIMP GetViewFlags(DWORD* flags) override { *flags = CDB2GVF_NOSELECTVERB; return S_OK; }

    // Events of the view
    STDMETHODIMP GetTypeInfoCount(UINT* n) override { *n = 0; return S_OK; }
    STDMETHODIMP GetTypeInfo(UINT, LCID, ITypeInfo**) override { return E_NOTIMPL; }
    STDMETHODIMP GetIDsOfNames(REFIID, LPOLESTR*, UINT, LCID, DISPID*) override { return E_NOTIMPL; }
    STDMETHODIMP Invoke(DISPID id, REFIID, LCID, WORD, DISPPARAMS*, VARIANT*, EXCEPINFO*, UINT*) override {
        switch (id) {
        case DISPID_BEGINDRAG:
            g_dragged = true;
            if (Downloads::Loose()) Downloads::Close();      // what is dragged may go to what is under it
            break;
        case DISPID_ORDERCHANGED: if (!g_placing) Moved(); break;              // not told when the view goes back to its own order
        case DISPID_INITIALENUMERATIONDONE: g_state = LISTING; break;          // despite its name, it comes first
        case DISPID_FILELISTENUMDONE: g_state = LISTED; PostMessageW(g_wnd, WM_LISTED, 0, 0); break;
        case DISPID_CONTENTSCHANGED:
        case DISPID_SORTDONE: Changed();
        }
        return S_OK;
    }
} g_host;

// ---------------------------------------------------------------- View
static void Theme() {
    const bool glass = !HighContrast(), darkMenus = Dark();
    const COLORREF back = BackColour(), text = TextColour();
    if (g_themed && back == g_back && text == g_text && darkMenus == g_dark) return;
    g_back = back; g_text = text; g_dark = darkMenus;
    Glass(g_wnd);
    IVisualProperties* look = nullptr;    // the view forgets what is set in its list, but not what is set here
    if (SUCCEEDED(g_shellView->QueryInterface(IID_PPV_ARGS(&look)))) {
        look->SetTheme(glass ? L"Desktop" : L"Explorer", nullptr);
        look->SetColor(VPCF_BACKGROUND, back);
        look->SetColor(VPCF_TEXTBACKGROUND, back);
        look->SetColor(VPCF_TEXT, text);
        look->Release();
    }
    if (glass) {                          // that theme has no dark scroll bar. If the list does not hear of this one, its icons keep that
        g_theming = true;
        SetWindowTheme(g_list, L"DarkMode_Explorer", nullptr);
        g_theming = false;
    }
    const auto tips = [](HWND bar) { return reinterpret_cast<HWND>(SendMessageW(bar, TB_GETTOOLTIPS, 0, 0)); };
    for (const HWND h : {ListView_GetToolTips(g_list), tips(g_bar), tips(g_right)}) SetWindowTheme(h, g_dark ? L"DarkMode_Explorer" : nullptr, nullptr);
    if (!g_names) AlwaysTip(ListView_GetToolTips(g_list));                 // only the tips say them
    for (const HWND bar : {g_bar, g_right}) InvalidateRect(bar, nullptr, TRUE);
    g_themed = true;
}
// What is dropped on the button of the downloads is moved there, by the shell: as when it is dropped on that folder
static struct : IDropTarget {
    IDropTarget* folder;                  // while something is over the buttons
    IDropTargetHelper* picture;           // of what is being dragged
    std::vector<std::wstring> files;
    DWORD can;

    // Windows would copy what comes from another disk. Ctrl, Shift and Alt still choose, and what is not a file goes as always
    DWORD Keys(DWORD keys) const {
        return !files.empty() && can & DROPEFFECT_MOVE && !(keys & (MK_CONTROL | MK_SHIFT | MK_ALT)) ? keys | MK_SHIFT : keys;
    }
    static bool Over(POINTL at) {
        POINT p = {at.x, at.y};
        ScreenToClient(g_bar, &p);
        return SendMessageW(g_bar, TB_HITTEST, 0, reinterpret_cast<LPARAM>(&p)) == SendMessageW(g_bar, TB_COMMANDTOINDEX, IDS_DOWNLOADS, 0);
    }
    void Lit(DWORD effect) { SendMessageW(g_bar, TB_MARKBUTTON, IDS_DOWNLOADS, effect != DROPEFFECT_NONE); }
    void End() {
        if (folder) folder->Release();
        if (picture) picture->Release();
        folder = nullptr;
        picture = nullptr;
        Lit(DROPEFFECT_NONE);
    }
    STDMETHODIMP QueryInterface(REFIID id, void** out) override {
        *out = id == IID_IUnknown || id == IID_IDropTarget ? this : nullptr;
        return *out ? S_OK : E_NOINTERFACE;
    }
    STDMETHODIMP_(ULONG) AddRef() override { return 1; }
    STDMETHODIMP_(ULONG) Release() override { return 1; }
    STDMETHODIMP DragEnter(IDataObject* data, DWORD keys, POINTL at, DWORD* effect) override {
        End();
        can = *effect;
        files.clear();
        FORMATETC format = {CF_HDROP, nullptr, DVASPECT_CONTENT, -1, TYMED_HGLOBAL};
        STGMEDIUM medium;
        if (SUCCEEDED(data->GetData(&format, &medium))) {
            wchar_t path[MAX_PATH];
            const HDROP drop = static_cast<HDROP>(medium.hGlobal);
            for (UINT i = 0; DragQueryFileW(drop, i, path, MAX_PATH); i++) files.push_back(path);
            ReleaseStgMedium(&medium);
        }
        const std::wstring to = KnownFolder(FOLDERID_Downloads);
        PIDLIST_ABSOLUTE id = nullptr;
        IShellFolder* downloads = nullptr;
        const bool there = !files.empty() && !lstrcmpiW(files[0].substr(0, files[0].rfind(L'\\') + 1).c_str(), to.c_str());
        if (!there && SUCCEEDED(SHParseDisplayName(to.c_str(), nullptr, &id, 0, nullptr))) SHBindToObject(nullptr, id, nullptr, IID_PPV_ARGS(&downloads));
        CoTaskMemFree(id);
        if (downloads) {
            downloads->CreateViewObject(g_wnd, IID_PPV_ARGS(&folder));
            downloads->Release();
        }
        if (!folder || FAILED(folder->DragEnter(data, Keys(keys), at, effect)) || !Over(at)) *effect = DROPEFFECT_NONE;
        POINT p = {at.x, at.y};
        if (SUCCEEDED(CoCreateInstance(CLSID_DragDropHelper, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&picture))))
            picture->DragEnter(g_bar, data, &p, *effect);
        Lit(*effect);
        return S_OK;
    }
    STDMETHODIMP DragOver(DWORD keys, POINTL at, DWORD* effect) override {
        if (!folder || FAILED(folder->DragOver(Keys(keys), at, effect)) || !Over(at)) *effect = DROPEFFECT_NONE;
        POINT p = {at.x, at.y};
        if (picture) picture->DragOver(&p, *effect);
        Lit(*effect);
        return S_OK;
    }
    STDMETHODIMP DragLeave() override {
        if (folder) folder->DragLeave();
        if (picture) picture->DragLeave();
        End();
        return S_OK;
    }
    STDMETHODIMP Drop(IDataObject* data, DWORD keys, POINTL at, DWORD* effect) override {
        POINT p = {at.x, at.y};
        if (picture) picture->Drop(data, &p, *effect);
        if (folder) for (const std::wstring& file : files) Downloads::Came(PathFindFileNameW(file.c_str()));
        if (!folder || FAILED(folder->Drop(data, Keys(keys), at, effect))) *effect = DROPEFFECT_NONE;
        End();
        return S_OK;
    }
} g_toDownloads;
static void MakeBars() {
    g_bar = MakeToolbar(g_wnd, TBSTYLE_TOOLTIPS);
    AddButton(g_bar, IDS_DOWNLOADS, TBSTATE_WRAP | TBSTATE_ENABLED, BTNS_BUTTON);
    AddButton(g_bar, IDS_SHOTS, TBSTATE_WRAP | TBSTATE_ENABLED, BTNS_BUTTON);
    g_right = MakeToolbar(g_wnd, TBSTYLE_TOOLTIPS);
    AddButton(g_right, IDS_PIN, TBSTATE_WRAP | TBSTATE_ENABLED, BTNS_CHECK);
    AddButton(g_right, IDS_SETTINGS, TBSTATE_WRAP | TBSTATE_ENABLED, BTNS_BUTTON);
    RegisterDragDrop(g_bar, &g_toDownloads);
}
static bool IsBar(HWND h) { return h && (h == g_bar || h == g_right); }
static void SetNews(bool news) {
    if (news == g_news) return;
    g_news = news;
    wchar_t text[64];
    LoadStringW(nullptr, news ? IDS_NEWS : IDS_DOWNLOADS, text, 64);
    Name(g_bar, IDS_DOWNLOADS, text);
    InvalidateRect(g_bar, nullptr, TRUE);
}
static LRESULT DrawButton(const NMCUSTOMDRAW& d) {
    if (d.dwDrawStage != CDDS_ITEMPREPAINT) return CDRF_NOTIFYITEMDRAW;
    const bool on = d.uItemState & (CDIS_CHECKED | CDIS_MARKED);             // marked: something is going to be dropped on it
    RECT r = d.rc;
    Light(d.hdc, r, on ? LISS_SELECTED : d.uItemState & CDIS_HOT ? LISS_HOT : 0);
    SelectObject(d.hdc, g_glyphs);
    for (const wchar_t* glyph = d.dwItemSpec == IDS_DOWNLOADS ? L"\uE896" : d.dwItemSpec == IDS_SHOTS ? L"\uE722" : d.dwItemSpec == IDS_SETTINGS ? L"\uE713" :
                                on ? L"\uE718\uE841" : L"\uE718"; *glyph; glyph++)                 // a pin, and what fills it
        DrawTextW(d.hdc, glyph, 1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_NOCLIP);
    if (d.dwItemSpec == IDS_DOWNLOADS && g_news) {           // a dot in its corner
        const HFONT dot = GlyphFont((r.bottom - r.top) * 2 / 5);
        const HGDIOBJ was = SelectObject(d.hdc, dot);
        SetTextColor(d.hdc, HighContrast() ? GetSysColor(COLOR_HOTLIGHT) : RGB(76, 194, 255));
        DrawTextW(d.hdc, L"\uEA3B", 1, &r, DT_RIGHT | DT_TOP | DT_SINGLELINE | DT_NOPREFIX | DT_NOCLIP);
        SelectObject(d.hdc, was);
        DeleteObject(dot);
    }
    return CDRF_SKIPDEFAULT;
}
static bool MakeView() {
    IDispatch* events = nullptr;
    IConnectionPointContainer* container = nullptr;
    IConnectionPoint* point = nullptr;
    const FOLDERSETTINGS look = {FVM_ICON, FWF_AUTOARRANGE | FWF_NOCLIENTEDGE | FWF_NOCOLUMNHEADER | (g_names ? 0U : FWF_HIDEFILENAMES)};
    RECT r;
    DWORD cookie;
    GetClientRect(g_wnd, &r);
    const bool ok = SUCCEEDED(g_desk->CreateViewObject(g_wnd, IID_PPV_ARGS(&g_shellView))) &&
                    SUCCEEDED(g_shellView->CreateViewWindow(nullptr, &look, &g_host, &r, &g_view)) &&
                    SUCCEEDED(g_shellView->QueryInterface(IID_PPV_ARGS(&g_folderView))) &&
                    SUCCEEDED(g_shellView->GetItemObject(SVGIO_BACKGROUND, IID_PPV_ARGS(&events))) &&
                    SUCCEEDED(events->QueryInterface(IID_PPV_ARGS(&container))) &&
                    SUCCEEDED(container->FindConnectionPoint(DIID_DShellFolderViewEvents, &point)) &&
                    SUCCEEDED(point->Advise(static_cast<IDispatch*>(&g_host), &cookie));
    for (IUnknown* u : std::initializer_list<IUnknown*>{events, container, point}) if (u) u->Release();
    g_list = FindWindowExW(g_view, nullptr, L"SysListView32", nullptr);
    if (!ok || !g_list) return false;
    SetWindowSubclass(g_list, ListProc, 1, 0);
    SetWindowSubclass(g_view, ViewProc, 1, 0);
    g_folderView->SetViewModeAndIconSize(FVM_ICON, g_iconSize);
    g_shellView->UIActivate(SVUIA_ACTIVATE_NOFOCUS);
    MakeBars();
    Theme();
    return true;
}
static void Tidy() {                      // the menu of the view offers more, but here there are only icons without gaps
    FOLDERVIEWMODE mode;
    int size;
    DWORD flags = 0;
    if (FAILED(g_folderView->GetViewModeAndIconSize(&mode, &size))) return;
    g_folderView->GetCurrentFolderFlags(&flags);
    const bool icons = mode == FVM_ICON || mode == FVM_SMALLICON;
    const int wanted = icons ? std::max(size, kMinIcon) : g_iconSize;
    if (wanted != g_iconSize) RegWrite(kAppKey, kSizeVal, g_iconSize = wanted);
    if (mode == FVM_ICON && size == wanted && flags & FWF_AUTOARRANGE) return;
    g_folderView->SetCurrentFolderFlags(FWF_AUTOARRANGE, FWF_AUTOARRANGE);
    g_folderView->SetViewModeAndIconSize(FVM_ICON, g_iconSize);
    ApplyOrder();
}
static void Unfold(int i) {               // what a folder has, under its icon
    const std::wstring path = i < 0 ? L"" : Whole(KeyAt(i)) + L'\\';
    const DWORD is = i < 0 ? INVALID_FILE_ATTRIBUTES : GetFileAttributesW(path.c_str());
    const bool folder = is != INVALID_FILE_ATTRIBUTES && is & FILE_ATTRIBUTE_DIRECTORY;
    if (Downloads::g_wnd && folder && Downloads::Where() == path) return;
    Downloads::Close();
    RECT r;
    if (!folder || !ListView_GetItemRect(g_list, i, &r, LVIR_ICON)) return;
    MapWindowPoints(g_list, nullptr, reinterpret_cast<POINT*>(&r), 2);
    Downloads::Open(g_bar, 0, path, Downloads::FOLDER, r.left);
}
static void NewFolder() {                 // Ctrl+Shift+N
    IContextMenu* menu = nullptr;
    if (FAILED(g_shellView->GetItemObject(SVGIO_BACKGROUND, IID_PPV_ARGS(&menu)))) return;
    IObjectWithSite* site = nullptr;      // to be able to start the rename
    if (SUCCEEDED(menu->QueryInterface(IID_PPV_ARGS(&site)))) site->SetSite(g_shellView);
    const HMENU items = CreatePopupMenu();
    CMINVOKECOMMANDINFO command = {};
    command.cbSize = sizeof command; command.hwnd = g_wnd;
    command.lpVerb = CMDSTR_NEWFOLDERA; command.nShow = SW_SHOWNORMAL;
    if (SUCCEEDED(menu->QueryContextMenu(items, 0, 1, 0x7FFF, CMF_NORMAL))) menu->InvokeCommand(&command);
    DestroyMenu(items);
    if (site) { site->SetSite(nullptr); site->Release(); }
    menu->Release();
}

// ---------------------------------------------------------------- Open and close
static void Trim() { SetProcessWorkingSetSize(GetCurrentProcess(), static_cast<SIZE_T>(-1), static_cast<SIZE_T>(-1)); }
static bool Busy() {                      // a menu, a rename, a drag or a question
    GUITHREADINFO t = {};
    t.cbSize = sizeof t;
    GetGUIThreadInfo(GetCurrentThreadId(), &t);
    return t.flags & (GUI_INMENUMODE | GUI_POPUPMENUMODE) || t.hwndCapture || ListView_GetEditControl(g_list) ||
           !IsWindowEnabled(g_wnd) || GetAsyncKeyState(VK_LBUTTON) < 0 || GetAsyncKeyState(VK_RBUTTON) < 0;
}
static void Place(bool opening) {         // at the top of the monitor, as big as it needs
    static POINT was;
    static LONG above;
    POINT cell = {100, 100};
    int n = 0;
    // First of all in its monitor: there the view takes the scale of that one. Each time Windows leaves behind some pictures, 36 KB
    if (MonitorFromWindow(g_wnd, MONITOR_DEFAULTTONULL) != MonitorFromRect(&g_monitor, MONITOR_DEFAULTTONEAREST)) {
        const UINT scale = GetDpiForWindow(g_wnd);
        SetWindowPos(g_wnd, nullptr, g_monitor.left, g_monitor.top, 1, 1, SWP_NOZORDER | SWP_NOACTIVATE);
        if (GetDpiForWindow(g_wnd) != scale) {
            g_moves++;
            SendMessageW(g_list, WM_SETREDRAW, TRUE, 0);     // the view would wait a quarter of a second to paint again
        }
    }
    g_folderView->GetSpacing(&cell);
    g_folderView->ItemCount(SVGIO_ALLVIEW, &n);
    const LONG screen = g_monitor.right - g_monitor.left, gap = cell.x / 9;
    const LONG side = g_names ? cell.x / 2 : MulDiv(g_iconSize, GetDpiForWindow(g_wnd), 96);                // the buttons are there
    const LONG columns = std::max(1L, (screen - 2 * side - 2 * gap) / cell.x), rows = (n + columns - 1) / columns;
    const LONG fit = std::clamp((g_monitor.bottom - g_monitor.top - 3 * gap) / cell.y, 1L, kMaxRows);       // the biggest icons
    const bool scrolls = rows > fit;

    // What is centred are the boxes of the icons, with their names. The view leaves a few pixels of its own before the first one. The
    // boxes that fit are enough to know how they are: with a thousand icons, asking for all would delay the opening.
    RECT box = {0, 0, cell.x, cell.y / 2};
    LONG low = 0;
    std::vector<LONG> heights;
    for (LONG i = std::min<LONG>(n, fit * columns); i--;) {
        if (!ListView_GetItemRect(g_list, i, &box, LVIR_SELECTBOUNDS)) continue;
        heights.push_back(box.bottom - box.top);
        low = std::max(low, box.bottom);
    }
    if (heights.empty()) heights.push_back(box.bottom);
    const auto inside = [](LONG at, LONG size) { return (at + size / 2) % size - size / 2; };        // of its cell, wherever that is
    const LONG left = inside(box.left, cell.x), first = inside(box.top + GetScrollPos(g_list, SB_VERT), cell.y);
    // Names have one line or two. There is as much space above as under what most of them have, and there the others have their second
    // line. While it is open nothing moves: the name of the chosen icon is seen whole, with all its lines.
    std::nth_element(heights.begin(), heights.begin() + heights.size() / 2, heights.end());
    const LONG usual = heights[heights.size() / 2];
    if (opening || cell.x != was.x || cell.y != was.y) above = gap + *std::max_element(heights.begin(), heights.end()) - usual;
    was = cell;

    const LONG across = std::clamp<LONG>(n, 1, columns);
    const LONG width = std::max(across * cell.x + 2 * side, std::min<LONG>(MulDiv(kLeast, GetDpiForWindow(g_wnd), 96), columns * cell.x + 2 * side));
    LONG height = 2 * above + (std::clamp(rows, 1L, fit) - 1) * cell.y + usual;
    // A name may be longer now than when it opened. At the opening the icons are still in the rows that they had in the other monitor.
    if (!opening && !scrolls) height = std::max(height, above + low - first + gap);
    const LONG top = above - first;
    const POINT margin = {(width - (across - 1) * cell.x - (box.right - box.left)) / 2 - left, scrolls ? 0 : top};
    const bool changed = g_margin.x != margin.x || g_margin.y != margin.y;
    g_margin = margin;
    // With nothing to scroll, the view goes on beyond the panel, out of sight. Else a very long name brings scroll bars, and what is
    // new has to go to another row until the panel is wider. When it scrolls, the space above and under is not of the list: it takes
    // its whole window for what is seen, and the last names would be cut.
    if (scrolls) SetWindowPos(g_view, nullptr, 0, top, width, height - top - gap, SWP_NOZORDER | SWP_NOACTIVATE);
    else SetWindowPos(g_view, nullptr, 0, 0, columns * cell.x + side + margin.x, g_monitor.bottom - g_monitor.top, SWP_NOZORDER | SWP_NOACTIVATE);
    if (changed) SetWindowPos(g_list, nullptr, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
    // The buttons, in the middle of the space at each side. Together they are not higher than an icon.
    static LONG had;
    const LONG button = std::min(side / 2, usual / kButtons), bar = scrolls ? GetSystemMetricsForDpi(SM_CXVSCROLL, GetDpiForWindow(g_wnd)) : 0;
    if (button != had) {
        if (g_glyphs) DeleteObject(g_glyphs);
        g_glyphs = GlyphFont(button * 3 / 5);
        for (const HWND h : {g_bar, g_right}) SendMessageW(h, TB_SETBUTTONSIZE, 0, MAKELPARAM(button, button));
        had = button;
    }
    for (const HWND h : {g_bar, g_right})
        SetWindowPos(h, HWND_TOP, h == g_bar ? (side - button) / 2 : width - side + (side - bar - button) / 2, (height - kButtons * button) / 2,
                     button, kButtons * button, SWP_NOACTIVATE);
    SetWindowPos(g_wnd, nullptr, g_monitor.left + (screen - width) / 2, g_monitor.top + gap, width, height, SWP_NOZORDER | SWP_NOACTIVATE);
    Player::Follow();
}
static void Paint() { RedrawWindow(g_wnd, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN | RDW_UPDATENOW); }

static void TellPin() { PostMessageW(g_resident, WM_PIN, g_pinned, MAKELPARAM(g_at.x, g_at.y)); }      // which puts it on the desktop
static void Shut() {
    if (!g_open) return;
    Pictures::Close();
    Downloads::Close();
    Player::Close();
    g_open = false;
    KillTimer(g_wnd, TM_TICK);
    RestLater(kRestMs);
    if (!Raised()) { Trim(); return; }    // it was behind the windows: like the desktop, it stays as it is
    EndMenu();                            // the shortcut works with a menu open too
    UnregisterHotKey(g_wnd, 1);
    if (GetForegroundWindow() == g_wnd) SetForegroundWindow(g_front);      // if it was the desktop, Windows would bring the taskbar out
    if (g_pinned) {
        if (g_pinned == PINNED_BEHIND) {
            g_forced = false;
            SetWindowPos(g_wnd, HWND_NOTOPMOST, 0, 0, 0, 0, kOrderOnly);
        }
        TellPin();
    } else {
        ShowWindow(g_wnd, SW_HIDE);
        SendMessageW(g_wnd, WM_NCACTIVATE, TRUE, 0);         // if it still had the focus, now it is inactive: see there
        Cloak(g_wnd, TRUE);
    }
    ListView_SetItemState(g_list, -1, 0, LVIS_SELECTED | LVIS_FOCUSED);
    SendMessageW(g_list, WM_VSCROLL, SB_TOP, 0);             // the first rows are what is seen when it opens
    KeepOrder();
    if (g_state == SETTLED) {             // what is gone is forgotten. Not if only the view has not been told that it is back
        Keys order;
        for (const std::wstring& key : g_order) if (Has(g_shown, key) || PathFileExistsW(Whole(key).c_str())) order.push_back(key);
        SetOrder(std::move(order));
    }
    g_renamed.clear();
    if (!ByHand()) ApplyOrder();          // the user has sorted: from now on what is new goes last
    Trim();
}
static void ShutNow() {                   // not by the user: a name half written must not become the name of the file
    ListView_CancelEditLabel(g_list);
    Shut();
}
// Another window that is always on top, as those of some games, goes over the drawer when it comes to the front.
static void CALLBACK OnFront(HWINEVENTHOOK, DWORD, HWND, LONG, LONG, DWORD, DWORD) {
    if (IsWindowEnabled(g_wnd)) SetWindowPos(g_wnd, HWND_TOPMOST, 0, 0, 0, 0, kOrderOnly);          // not over its own questions
}
static void Pin(int how) {
    g_pinned = how;
    SendMessageW(g_right, TB_CHECKBUTTON, IDS_PIN, how != 0);
    if (g_fronts) UnhookWinEvent(g_fronts);
    g_fronts = how != PINNED_ABOVE ? nullptr : SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND, nullptr, OnFront, 0, 0,
                                                               WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
    if (how) return;
    SetWindowPos(g_wnd, HWND_TOPMOST, 0, 0, 0, 0, kOrderOnly);         // open like any other time
    TellPin();
}
static void LookAgain() {                 // for what the view has not been told, and for new downloads
    Downloads::LookForNew(g_wnd, WM_NEWS);
    if (SystemIconsChosen()) Recheck();
    CompareFolders();
}
// Is there a window where the drawer is going to be? WindowFromPoint leaves out those that nobody sees and let the mouse through: some
// programs have one as big as the screen.
static bool OverWindow() {
    RECT r;
    GetWindowRect(g_wnd, &r);
    const DWORD desktop = GetWindowThreadProcessId(GetShellWindow(), nullptr);
    for (LONG x = r.left; x < r.right; x += 32) for (const LONG y : {r.top, r.bottom - 1}) {
        const HWND h = GetAncestor(WindowFromPoint({x, y}), GA_ROOT);
        if (h && h != g_wnd && GetWindowThreadProcessId(h, nullptr) != desktop) return true;
    }
    return false;
}
static void Open(int how, POINT at) {
    const bool there = PtInRect(&g_monitor, at);
    if (how == BY_KEYS && g_pinned == PINNED_ABOVE) { Wake(); Pin(0); }    // and now it closes
    if (g_open && Raised()) {
        if (how == BY_KEYS) { Shut(); return; }              // the shortcut opens and closes
        if (there || Busy()) return;
    }
    if (g_pinned && !there && how < BY_KEYS) return;         // it does not leave its monitor
    if (Raised()) Shut();                 // the pointer went along the edge to another monitor
    if (KnownFolder(FOLDERID_Desktop) != g_dirs[0]) {             // moved, to OneDrive for example: this view shows the old one
        PostMessageW(g_resident, WM_RENEW, 0, 0);
        return;
    }
    if (!g_pinned) g_at = at;
    if (how >= PINNED_BEHIND) Pin(how);
    MONITORINFO mi = {};
    mi.cbSize = sizeof mi;
    GetMonitorInfoW(MonitorFromPoint(g_at, MONITOR_DEFAULTTONEAREST), &mi);
    g_monitor = mi.rcMonitor;
    g_open = true;
    if (const HWND front = GetForegroundWindow(); !Ours(front)) g_front = front;
    g_new.clear();
    g_opener = how;
    g_away = 0;
    Theme();
    // Complete and painted before it is seen
    Place(true);
    g_forced = how == PINNED_ABOVE || (how != PINNED_BEHIND && (how != BY_MOUSE || g_always) && OverWindow());
    SetWindowPos(g_wnd, how == PINNED_BEHIND ? HWND_BOTTOM : HWND_TOPMOST, 0, 0, 0, 0, kOrderOnly | SWP_SHOWWINDOW);
    if (how == PINNED_BEHIND) TellPin();
    Paint();
    GdiFlush();
    Cloak(g_wnd, FALSE);
    SendMessageW(g_list, WM_CHANGEUISTATE, MAKEWPARAM(UIS_SET, UISF_HIDEFOCUS), 0);          // no dotted rectangle until a key moves it
    if (how == BY_KEYS) { SetForegroundWindow(g_wnd); SetFocus(g_list); }
    if (how == BY_MOUSE) RegisterHotKey(g_wnd, 1, MOD_NOREPEAT, VK_ESCAPE);          // it does not have the focus
    SetTimer(g_wnd, TM_TICK, kTickMs, nullptr);
    LookAgain();
    if (g_player && how < PINNED_BEHIND) Player::Open(g_wnd);            // else nobody has come yet
}
static void Wake() {                      // pinned, it only works while it is used or something changes
    if (!g_pinned) return;
    if (!g_open || !Raised()) g_away = 0;
    if (g_open) return;
    g_open = true;
    if (const HWND front = GetForegroundWindow(); !Ours(front)) g_front = front;
    g_new.clear();
    Theme();
    SetTimer(g_wnd, TM_TICK, kTickMs, nullptr);
}
// Only while it is open. No message tells that the pointer left during a drag, in a menu or over the scroll bar.
static void Tick() {
    if (Busy()) { g_busy = true; g_away = 0; return; }
    if (g_busy) KeepOrder();
    g_busy = false;
    Tidy();
    if (g_state == SETTLED) Place(false); // not while it lists everything again: it would be seen empty, and small
    POINT p; GetCursorPos(&p);
    RECT r; GetWindowRect(g_wnd, &r);
    r.top = g_monitor.top;                // the gap above is not outside
    static UINT rests;
    if (!g_inside || (Downloads::g_wnd && !Downloads::Loose()) || WindowFromPoint(p) != g_list) rests = 0;
    else {
        static int over;
        LVHITTESTINFO hit = {};
        hit.pt = p;
        ScreenToClient(g_list, &hit.pt);
        const int i = ListView_HitTest(g_list, &hit);
        rests = i == over ? rests + kTickMs : 0;
        over = i;
        if (i >= 0 && rests == kOverMs) Unfold(i);
    }
    bool inside = false;
    for (const HWND h : {Player::g_wnd, Downloads::Loose() ? Downloads::g_wnd : nullptr, Pictures::g_wnd}) {
        RECT under;
        if (!h || !IsWindowVisible(h) || !GetWindowRect(h, &under)) continue;
        inside |= PtInRect(&under, p) != FALSE;
        r.bottom = std::max(r.bottom, under.top);            // nor the gap between them
    }
    inside |= PtInRect(&r, p) != FALSE;
    if (inside) g_opener = -1;
    // Until the pointer comes, it waits: while it has the focus, or while the pointer is beside it, on its way from the edge. Over a
    // window it has to be coming: it may be there for a tab.
    static LONG was;
    const LONG beside = std::max(r.left - p.x, p.x - r.right);
    const bool comes = g_opener != BY_MOUSE || !g_forced || beside < was || p.y == g_monitor.top;
    was = beside;
    const bool waits = g_opener == BY_KEYS ? Ours(GetForegroundWindow())
                                           : g_opener >= 0 && comes && PtInRect(&g_monitor, p) && p.y < r.bottom;
    // Behind the windows it only counts what comes to it: see Wake(). Or that the pointer rests there, while the strip is seen
    if ((Downloads::g_wnd && !Downloads::Loose()) || (Raised() ? inside || waits : IsWindowVisible(Player::g_wnd) && Ours(WindowFromPoint(p)))) g_away = 0;
    else if ((g_away += kTickMs) >= kAwayMs) Shut();
}

static void Prepare() {                   // cloaked: it reads the icons now, and not when it is opened
    Place(true);
    ShowWindow(g_wnd, SW_SHOWNOACTIVATE);
    Paint();
    RestLater(1500);
}
static void Reload() {                    // what was chosen in the settings
    g_arrows = RegRead(kAppKey, kArrowsVal, 0);
    g_player = RegRead(kAppKey, kPlayerVal, 1);
    g_always = RegRead(kAppKey, kAlwaysVal, 0);
    g_inside = RegRead(kAppKey, kInsideVal, 1);
    const int size = std::clamp<int>(RegRead(kAppKey, kSizeVal, g_iconSize), kMinIcon, 256);
    const bool names = RegRead(kAppKey, kNamesVal, 1);
    if (!g_list) g_names = names;
    else if (names != g_names) PostMessageW(g_resident, WM_RENEW, 0, 0);          // the view does not put its icons well after that
    ReadLook();
    Player::Close();                      // it comes back as soon as the drawer is used
    if (!g_list) return;
    g_themed = false;
    Theme();
    if (size != g_iconSize) {
        g_iconSize = size;
        g_folderView->SetViewModeAndIconSize(FVM_ICON, size);
        ApplyOrder();
        if (!g_open && !g_pinned && g_state == SETTLED) Prepare();
    }
    InvalidateRect(g_list, nullptr, TRUE);
    Wake();
}

// ---------------------------------------------------------------- Life cycle
// What is opened here inherits the environment of this process. Explorer calls this too when an installer changes the PATH.
static void RenewEnvironment() {
    void* block;
    if (void* f = reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"shell32.dll"), "RegenerateUserEnvironment")))
        reinterpret_cast<BOOL(WINAPI*)(void**, BOOL)>(f)(&block, TRUE);
}
static void Start() {
    static int tries;
    KillTimer(g_wnd, TM_START);
    IFolderView2* real = RealDesktop();
    if (!real) {                          // Explorer is starting. After a minute, without haste
        SetTimer(g_wnd, TM_START, ++tries < 120 ? 500 : 5000, nullptr);
        return;
    }
    g_dirs[0] = KnownFolder(FOLDERID_Desktop);
    g_dirs[1] = KnownFolder(FOLDERID_PublicDesktop);
    FOLDERVIEWMODE mode;
    real->GetViewModeAndIconSize(&mode, &g_iconSize);
    g_iconSize = std::clamp<int>(RegRead(kAppKey, kSizeVal, g_iconSize), kMinIcon, 256);
    RegWrite(kAppKey, kSizeVal, g_iconSize);                 // the first time, that of the desktop. The settings show it
    LoadOrder();
    SystemIconsChosen();
    AskRealDesktop(real);
    real->Release();
    if (!MakeView()) TerminateProcess(GetCurrentProcess(), 1);            // the resident tries again
}
static void Listed() {                    // at the start, after every refresh and when the user sorts or groups with the menu
    static bool ready, keep = true, again;
    if (g_state == LISTING) return;       // once more
    g_state = SETTLED;
    PROPERTYKEY group = {};
    BOOL up;
    g_folderView->GetGroupBy(&group, &up);
    if (group.fmtid != GUID_NULL) {       // here there are no groups. This makes it list everything again
        keep = true;
        g_folderView->SetGroupBy(PROPERTYKEY{}, TRUE);
        return;
    }
    const Keys now = Seen();
    if (keep || ByHand()) ApplyOrder();
    else if (now == Common(g_order, now) && !again) {        // after an order by hand, the view may do nothing until it is refreshed
        again = true;
        g_shellView->Refresh();
        return;
    } else SetOrder(now);
    keep = again = false;
    ListView_SetItemState(g_list, -1, 0, LVIS_SELECTED | LVIS_FOCUSED);
    Wake();
    if (g_open) return;
    Prepare();
    if (ready) return;
    ready = true;
    HideIcons();
    PostMessageW(g_resident, WM_READY, 0, reinterpret_cast<LPARAM>(g_wnd));
    SetTimer(g_wnd, TM_RECHECK, 5000, nullptr);              // a new Explorer may have been still listing its icons
}

static LRESULT CALLBACK WndProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_NCACTIVATE:                   // glass is only for active windows, and this one opens without the focus
        return DefWindowProcW(h, msg, TRUE, lp);
    case WM_OPEN:
        Open(static_cast<int>(wp), {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)});
        return 0;
    case WM_HOTKEY:                       // Esc
    case WM_CLOSE:                        // something was opened, or Alt+F4
        Shut();
        return 0;
    case WM_DISPLAYCHANGE:
        ShutNow();
        if (g_pinned) Open(g_pinned, g_at);
        return 0;
    case WM_WINDOWPOSCHANGING: {          // behind the windows it is like the desktop: a click does not bring it over them. Only we do
        UINT& flags = reinterpret_cast<WINDOWPOS*>(lp)->flags;
        if (!Raised() && !(flags & SWP_NOOWNERZORDER)) flags |= SWP_NOZORDER;
        break;
    }
    case WM_COMMAND:
        if (!IsBar(reinterpret_cast<HWND>(lp))) break;
        Wake();                           // a screen reader presses it without the mouse or the keys
        if (LOWORD(wp) == IDS_SETTINGS) {
            Shut();
            OpenSettings();
            return 0;
        }
        if (LOWORD(wp) == IDS_PIN) Pin(g_forced && g_pinned != PINNED_ABOVE ? PINNED_ABOVE : g_pinned ? 0 : PINNED_BEHIND);
        else {
            const bool shots = LOWORD(wp) == IDS_SHOTS, open = g_dropped || SendMessageW(g_bar, TB_ISBUTTONCHECKED, LOWORD(wp), 0);
            Downloads::Close();
            if (!shots) SetNews(false);
            if (!open) Downloads::Open(g_bar, LOWORD(wp), KnownFolder(shots ? FOLDERID_Screenshots : FOLDERID_Downloads), shots ? Downloads::SHOTS : Downloads::FILES);
        }
        g_dropped = false;
        return 0;
    case WM_NOTIFY:
        if (!IsBar(reinterpret_cast<NMHDR*>(lp)->hwndFrom)) break;
        if (reinterpret_cast<NMHDR*>(lp)->code == NM_CUSTOMDRAW) return DrawButton(*reinterpret_cast<NMCUSTOMDRAW*>(lp));
        if (reinterpret_cast<NMHDR*>(lp)->code == NM_LDOWN)
            g_dropped = SendMessageW(g_bar, TB_ISBUTTONCHECKED, reinterpret_cast<NMMOUSE*>(lp)->dwItemSpec, 0) > 0;
        break;
    case WM_NEWS:
        SetNews(wp && !Downloads::g_wnd);
        return 0;
    case WM_RELOAD:
        Reload();
        return 0;
    case WM_LISTED:
        Listed();
        return 0;
    case WM_RENAME:
        Rename();
        return 0;
    case WM_CHANGED:
        g_changed = false;
        Wake();
        if (!g_open) RestLater(kRestMs);
        if (g_open && Busy() && !ListView_GetEditControl(g_list)) g_busy = true;                 // when it is over: see Tick()
        else KeepOrder();
        return 0;
    case WM_TIMER:
        if (wp == TM_TICK) { Tick(); return 0; }
        KillTimer(h, wp);
        if (wp == TM_START) Start();
        else if (wp == TM_RECHECK) { Recheck(); CompareFolders(); }
        else if (!g_open) {
            if (!g_pinned) ShowWindow(h, SW_HIDE);
            Trim();
            if (wp == TM_SLEEP && !g_pinned && g_moves >= kMaxMoves) { g_moves = 0; PostMessageW(g_resident, WM_RENEW, 0, 0); }
        }
        return 0;
    case WM_ACTIVATE:
        if (LOWORD(wp) != WA_INACTIVE) UnregisterHotKey(h, 1);            // from now on it hears Esc by itself
        break;
    case WM_SETFOCUS:
        SetFocus(g_list);
        return 0;
    case WM_ERASEBKGND: {                 // above and under a view that scrolls
        RECT r;
        GetClientRect(h, &r);
        Fill(reinterpret_cast<HDC>(wp), r, g_back);
        return 1;
    }
    case WM_MOUSEWHEEL: {                 // there too, and over the buttons, the wheel is for the list. What it does not use comes here as well
        POINT p = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        RECT r = {};
        GetWindowRect(g_view, &r);
        ScreenToClient(h, &p);
        if (ChildWindowFromPoint(h, p) != g_view) SendMessageW(g_list, msg, wp, MAKELPARAM(r.left, r.top));
        return 0;
    }
    case WM_SETTINGCHANGE:                // the options of Explorer. Not the colours: Open() looks at them
        if (lp && !lstrcmpiW(reinterpret_cast<const wchar_t*>(lp), L"Environment")) RenewEnvironment();
        else if (g_view && !(lp && !lstrcmpiW(reinterpret_cast<const wchar_t*>(lp), L"ImmersiveColorSet")))
            SendMessageW(g_view, msg, wp, lp);
        break;
    case WM_END:
        if (wp) ShowIcons();
        g_pinned = 0;
        ShutNow();
        ShowWindow(h, SW_HIDE);           // if it was behind the windows
        g_over = true;                    // not WM_QUIT: it would cancel what is being done, as a copy that is asking something
        return 0;
    case WM_ENDSESSION:                   // from Windows and from the resident
        if (!wp || g_leaving) return 0;
        g_leaving = true;
        PostMessageW(g_resident, WM_ENDSESSION, TRUE, 0);    // else it might start another drawer
        ShutNow();
        // COM cannot call Explorer from inside a sent message: another thread does it.
        if (const HANDLE t = CreateThread(nullptr, 0, [](void*) -> DWORD {
                CoInitializeEx(nullptr, COINIT_MULTITHREADED);
                ShowIcons();
                return 0;
            }, nullptr, 0, nullptr)) WaitForSingleObject(t, 3000);
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(h, msg, wp, lp);
}

// The space bar shows the chosen image, of the icons or of the open list, and takes it away. Any other key or a press does that too
static bool LookCloser(const MSG& m) {
    const bool key = m.message == WM_KEYDOWN || m.message == WM_SYSKEYDOWN, seen = Pictures::g_wnd;
    if (!key && m.message != WM_LBUTTONDOWN && m.message != WM_RBUTTONDOWN) return false;
    SendMessageW(ListView_GetToolTips(g_list), TTM_POP, 0, 0);
    Pictures::Close();
    if (seen) return key && (m.wParam == VK_SPACE || m.wParam == VK_ESCAPE);
    if (!key || m.wParam != VK_SPACE) return false;
    std::wstring image = Downloads::Pointed();
    if (const int i = ListView_GetNextItem(g_list, -1, LVNI_SELECTED); image.empty() && i >= 0 && GetFocus() == g_list) image = Whole(KeyAt(i));
    if (!Pictures::IsOne(image)) return false;
    Pictures::Look(g_wnd, image);
    return true;
}
int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, PWSTR args, int) {
    OleInitialize(nullptr);
    if (wcsstr(args, L"--restore")) {     // both programs died with the icons hidden, or the session ended
        for (int i = 0; i < 20 && RegRead(kAppKey, kHiddenVal, 0); i++) {
            if (i) Sleep(500);            // at the sign-in there may be no desktop yet
            const Turn turn;
            if (FindWindowW(APP, nullptr)) {                 // they are running, and Windows has just used up the note
                WriteWayBack();
                break;
            }
            ShowIcons();
        }
        return 0;
    }
    if (wcsstr(args, L"--again")) {       // an installer had closed us to change a file in use: the menu loads some of other programs
        wchar_t exe[MAX_PATH];
        GetModuleFileNameW(nullptr, exe, MAX_PATH);
        if (wchar_t* end = StrStrW(exe, L".Drawer.exe")) lstrcpyW(end, L".exe");
        ShellExecuteW(nullptr, nullptr, exe, L"--again", nullptr, SW_SHOWNORMAL);
        return 0;
    }
    g_resident = FindWindowW(APP, nullptr);
    DWORD pid = 0;
    GetWindowThreadProcessId(g_resident, &pid);
    const HANDLE resident = OpenProcess(SYNCHRONIZE, FALSE, pid);
    if (!resident) return 0;              // started by hand: the program is the other one
    RegisterApplicationRestart(L"--again", RESTART_NO_CRASH | RESTART_NO_HANG | RESTART_NO_REBOOT);
    RenewEnvironment();

    // Copies and other work of the shell run in threads that hold this reference: it cannot end before them.
    LONG references = 0;
    IUnknown* self = nullptr;
    if (SUCCEEDED(SHCreateThreadRef(&references, &self))) { SHSetThreadRef(self); SHSetInstanceExplorer(self); }

    WNDCLASSW wc = {};
    wc.lpfnWndProc = WndProc; wc.hInstance = inst; wc.lpszClassName = APP L".Drawer";
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    RegisterClassW(&wc);
    g_monitor = {0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN)};
    g_wnd = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_TOPMOST, wc.lpszClassName, APP, WS_POPUP | WS_CLIPCHILDREN, 0, 0,
                            g_monitor.right, g_monitor.bottom, nullptr, nullptr, inst, nullptr);
    if (!g_wnd) return 1;
    Reload();
    SendMessageW(g_wnd, WM_NCACTIVATE, TRUE, 0);
    HANDLE wait;
    RegisterWaitForSingleObject(&wait, resident, [](void*, BOOLEAN) { PostMessageW(g_wnd, WM_END, TRUE, 0); }, nullptr,
                                INFINITE, WT_EXECUTEONLYONCE);
    SetWindowsHookExW(WH_CBT, OnWindow, nullptr, GetCurrentThreadId());
    Cloak(g_wnd, TRUE);
    if (FAILED(SHGetDesktopFolder(&g_desk))) return 1;
    Start();

    MSG m;
    while (!g_over && GetMessageW(&m, nullptr, 0, 0) > 0) {
        if (LookCloser(m) || Downloads::Mine(m) || Player::Mine(m)) continue;
        if ((m.message >= WM_KEYFIRST && m.message <= WM_KEYLAST) || (m.message >= WM_MOUSEFIRST && m.message <= WM_MOUSELAST)) {
            const bool slept = !g_open;
            Wake();
            if (slept && g_open) LookAgain();
            if (g_open && g_player && !Player::g_wnd) Player::Open(g_wnd);
        }
        if (m.message == WM_KEYDOWN && !ListView_GetEditControl(g_list)) {
            if (m.wParam == VK_TAB) {
                if (!IsBar(GetFocus())) SetFocus(g_bar);
                else if (GetFocus() == g_bar) SetFocus(g_right);
                else if (!Player::Focus()) SetFocus(g_list);
                continue;
            }
            if (m.wParam == VK_ESCAPE && Downloads::g_wnd) { Downloads::Close(); continue; }       // that of a folder
            if (m.wParam == VK_ESCAPE) { Shut(); continue; }                       // what the view leaves to its window
            if (m.wParam == VK_F5) { g_shellView->Refresh(); continue; }
            if (m.wParam == 'N' && GetKeyState(VK_CONTROL) < 0 && GetKeyState(VK_SHIFT) < 0) { NewFolder(); continue; }
        }
        if (g_shellView && !IsBar(GetFocus()) && g_shellView->TranslateAcceleratorW(&m) == S_OK) continue;
        TranslateMessage(&m);
        DispatchMessageW(&m);
    }

    OleFlushClipboard();                  // what was copied here can still be pasted, and does not hold a reference
    SHSetInstanceExplorer(nullptr);
    SHSetThreadRef(nullptr);
    if (self) self->Release();
    while (references > 0 && GetMessageW(&m, nullptr, 0, 0) != -1) { TranslateMessage(&m); DispatchMessageW(&m); }
    // Else the next drawer may not be told of the changes in the folders, and the programs that hold menus of others would
    // wait some minutes for this one.
    if (g_shellView) g_shellView->DestroyViewWindow();
    OleUninitialize();
    TerminateProcess(GetCurrentProcess(), 0);                // a normal end may last for ever: it kills the other threads, and then some
    return 0;                                                // library of the shell waits for them while it is unloaded
}
