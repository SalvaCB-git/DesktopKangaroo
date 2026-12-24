// The last downloads, in a list that drops from a button of the drawer. It is made when it opens, and nothing of it is left when it closes.
// The menu, the drag and the new names are of the shell. Nothing here moves, deletes or renames a file unless the user does it.
#include "downloads.h"
#include "look.h"
#include "resource.h"
#include <windowsx.h>
#include <commoncontrols.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <algorithm>
#include <vector>

namespace Downloads {
constexpr int  kStep = 5;                 // how many are seen, and how many more each time
constexpr int  kPad = 4, kFoot = 36;      // around everything, and how high the buttons are
constexpr UINT kLaterMs = 200;            // several changes together are one
enum : UINT { WM_ACT = WM_APP + 1, WM_NOTICE };
constexpr wchar_t kCameKey[] = L"Software\\" APP L"\\Came";
enum Act { OPEN, DRAG, MENU, RENAME };    // posted by the list, which may be gone when they end
enum : UINT_PTR { TM_FILL = 1, TM_CLOSE };

struct File {
    std::wstring name;
    ULONGLONG when;                       // it came, or it was finished
    std::wstring shown;                   // the name as Explorer shows it. It and the icon are asked when the row is seen
    int icon;
    bool cut;                             // its name does not fit
};
static std::vector<File> g_files;         // the newest first
static std::wstring g_dir, g_typed;       // a name that has just been written
static IShellFolder* g_folder;
static IContextMenu3* g_menu;             // the one that is open: it draws some of its items
static HWND g_list, g_foot, g_bar;
static UINT g_button;
static HFONT g_font;
static ULONG g_watch;
static int g_rows;                        // that the user wants to see
static int g_high;                        // a row. Only a list that is not empty knows it
static bool g_held;                       // a menu, a drag or a question of ours: it does not close, though another window is the active one
static bool g_naming;                     // the user has asked for a new name. A slow click also asks for it, and here it does not count
static bool g_stale;                      // something has changed: List() is going to run
static bool g_done;                       // something has been opened: the second click of who clicks twice must not go to what is under it

static int Px(int n) { return MulDiv(n, GetDpiForWindow(GetParent(g_bar)), 96); }            // the scale of the monitor
static std::wstring Text(UINT id) { wchar_t s[64]; return {s, static_cast<size_t>(LoadStringW(nullptr, id, s, 64))}; }
static int Chosen() { return ListView_GetNextItem(g_list, -1, LVNI_SELECTED); }
static void Choose(int i) {
    if (i == Chosen()) return;
    ListView_SetItemState(g_list, -1, 0, LVIS_SELECTED);
    if (i >= 0) ListView_SetItemState(g_list, i, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
}

// ---------------------------------------------------------------- What there is
static ULONGLONG Number(FILETIME t) { return static_cast<ULONGLONG>(t.dwHighDateTime) << 32 | t.dwLowDateTime; }
static ULONGLONG Now() { FILETIME t; GetSystemTimeAsFileTime(&t); return Number(t); }
constexpr ULONGLONG kMinute = 600000000, kDay = kMinute * 60 * 24;
// A file that is moved keeps its dates, so when it came is written apart
static void Write(const std::wstring& name, ULONGLONG when) {
    RegSetKeyValueW(HKEY_CURRENT_USER, kCameKey, name.c_str(), REG_QWORD, &when, sizeof when);
}
void Came(const std::wstring& name) { Write(name, Now()); }
static void ReadCame() {
    HKEY key;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kCameKey, 0, KEY_READ | KEY_SET_VALUE, &key)) return;
    std::vector<std::wstring> gone;
    wchar_t name[MAX_PATH];
    ULONGLONG when;
    for (DWORD i = 0, n = MAX_PATH, cb = sizeof when; !RegEnumValueW(key, i, name, &n, nullptr, nullptr, reinterpret_cast<BYTE*>(&when), &cb);
         i++, n = MAX_PATH, cb = sizeof when) {
        const auto f = std::find_if(g_files.begin(), g_files.end(), [&](const File& f) { return f.name == name; });
        if (f != g_files.end()) f->when = std::max(f->when, when);
        else if (when + kDay < Now()) gone.push_back(name);  // before, it may be still coming
    }
    for (const std::wstring& n : gone) RegDeleteValueW(key, n.c_str());
    RegCloseKey(key);
}
static std::wstring When(ULONGLONG when) {
    FILETIME now, at = {static_cast<DWORD>(when), static_cast<DWORD>(when >> 32)};
    GetSystemTimeAsFileTime(&now);
    const ULONGLONG minutes = Number(now) > when ? (Number(now) - when) / kMinute : 0;
    SYSTEMTIME day[2];
    ULONGLONG number[2];
    for (const int i : {0, 1}) {          // the days of the calendar, here
        SYSTEMTIME utc;
        FILETIME local;
        FileTimeToSystemTime(i ? &now : &at, &utc);
        SystemTimeToTzSpecificLocalTime(nullptr, &utc, &day[i]);
        SystemTimeToFileTime(&day[i], &local);
        number[i] = Number(local) / kDay;
    }
    const ULONGLONG days = number[1] > number[0] ? number[1] - number[0] : 0;
    wchar_t text[80];
    if (minutes < 1) return Text(IDS_NOW);
    if (minutes < 60 || !days) {
        wsprintfW(text, Text(minutes < 60 ? IDS_MINUTES : IDS_HOURS).c_str(), static_cast<int>(minutes < 60 ? minutes : minutes / 60));
        return text;
    }
    if (days == 1) return Text(IDS_YESTERDAY);
    GetDateFormatEx(Text(IDS_LOCALE).c_str(), 0, &day[0], days < 7 ? L"dddd" : Text(day[0].wYear == day[1].wYear ? IDS_DAY : IDS_DATE).c_str(),
                    text, 80, nullptr);
    return text;
}
static File& Seen(int i) {
    File& f = g_files[i];
    if (f.shown.empty()) {
        SHFILEINFOW info = {};
        SHGetFileInfoW((g_dir + f.name).c_str(), 0, &info, sizeof info, SHGFI_SYSICONINDEX | SHGFI_DISPLAYNAME);
        f.icon = info.iIcon;
        f.shown = *info.szDisplayName ? info.szDisplayName : f.name;
    }
    return f;
}
static void Place();
// shortcut: a folder in a network that does not answer would stop the drawer meanwhile, list it in another thread if that is ever noticed.
static void List() {
    const int was = Chosen();
    const std::wstring chosen = was >= 0 ? g_files[was].name : L"";
    g_stale = false;
    g_files.clear();
    WIN32_FIND_DATAW f;
    const HANDLE find = FindFirstFileExW((g_dir + L"*").c_str(), FindExInfoBasic, &f, FindExSearchNameMatch, nullptr, FIND_FIRST_EX_LARGE_FETCH);
    if (find != INVALID_HANDLE_VALUE) {
        do {
            const bool folder = f.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY;
            if (f.dwFileAttributes & FILE_ATTRIBUTE_HIDDEN || !lstrcmpW(f.cFileName, L".") || !lstrcmpW(f.cFileName, L"..")) continue;
            // Half downloaded. Firefox also keeps the final name with an empty file.
            if (!folder && ((!f.nFileSizeHigh && !f.nFileSizeLow) ||
                            PathMatchSpecW(f.cFileName, L"*.crdownload;*.part;*.partial;*.opdownload;*.download;*.tmp"))) continue;
            // A copy keeps the date of its last change, and a long download is made long before it ends: the later of both
            g_files.push_back({f.cFileName, std::max(Number(f.ftCreationTime), Number(f.ftLastWriteTime)), {}, 0, false});
        } while (FindNextFileW(find, &f));
        FindClose(find);
    }
    ReadCame();
    std::sort(g_files.begin(), g_files.end(), [](const File& a, const File& b) { return a.when != b.when ? a.when > b.when : a.name < b.name; });
    ListView_SetItemState(g_list, -1, 0, LVIS_SELECTED);
    ListView_SetItemCountEx(g_list, static_cast<int>(g_files.size()), LVSICF_NOSCROLL);
    for (size_t i = 0; i < g_files.size() && !chosen.empty(); i++) if (g_files[i].name == chosen) Choose(static_cast<int>(i));
    Place();
    InvalidateRect(g_list, nullptr, TRUE);
}

// ---------------------------------------------------------------- Look
static void More() {                      // is there something else to see?
    const bool more = ListView_GetTopIndex(g_list) + ListView_GetCountPerPage(g_list) < static_cast<int>(g_files.size());
    SendMessageW(g_foot, TB_ENABLEBUTTON, IDS_MORE, more);
}
static void Place() {                     // under the drawer, as high as its rows
    RECT r, row = {LVIR_BOUNDS, 0, 0, 0};
    GetWindowRect(GetParent(g_bar), &r);
    MONITORINFO mi = {};
    mi.cbSize = sizeof mi;
    GetMonitorInfoW(MonitorFromWindow(GetParent(g_bar), MONITOR_DEFAULTTONEAREST), &mi);
    if (SendMessageW(g_list, LVM_GETITEMRECT, 0, reinterpret_cast<LPARAM>(&row)) && row.bottom > row.top) g_high = row.bottom - row.top;
    const int pad = Px(kPad), foot = Px(kFoot), width = Px(340), top = r.bottom + Px(8), rest = 3 * pad + foot;
    const int most = std::max(1, static_cast<int>(mi.rcWork.bottom - top - rest - pad) / g_high);
    const int rows = std::clamp(std::min(g_rows, static_cast<int>(g_files.size())), 1, most);
    // Its scroll bar is left out, beyond the edge: Windows paints it black over the glass, and here it is the wheel that scrolls
    SetWindowPos(g_list, nullptr, pad, pad, width - pad + GetSystemMetricsForDpi(SM_CXVSCROLL, GetDpiForWindow(g_wnd)), rows * g_high,
                 SWP_NOZORDER | SWP_NOACTIVATE);
    ListView_SetColumnWidth(g_list, 0, width - 2 * pad);
    SendMessageW(g_foot, TB_SETBUTTONSIZE, 0, MAKELPARAM(width / 2 - pad, foot));
    SetWindowPos(g_foot, nullptr, pad, rows * g_high + 2 * pad, 2 * (width / 2 - pad), foot, SWP_NOZORDER | SWP_NOACTIVATE);
    SetWindowPos(g_wnd, nullptr, r.left, top, width, rows * g_high + rest, SWP_NOZORDER | SWP_NOACTIVATE);
    More();
}
static LRESULT DrawRow(const NMCUSTOMDRAW& d) {
    RECT r;
    if (d.dwDrawStage == CDDS_PREPAINT && g_files.empty()) {
        GetClientRect(g_list, &r);
        r.right = ListView_GetColumnWidth(g_list, 0);
        Light(d.hdc, r, 0);
        SelectObject(d.hdc, g_font);
        DrawTextW(d.hdc, Text(IDS_EMPTY).c_str(), -1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
        return CDRF_SKIPDEFAULT;
    }
    if (d.dwDrawStage != CDDS_ITEMPREPAINT) return CDRF_NOTIFYITEMDRAW;
    const int i = static_cast<int>(d.dwItemSpec);
    r.left = LVIR_BOUNDS;
    if (i >= static_cast<int>(g_files.size()) || !SendMessageW(g_list, LVM_GETITEMRECT, i, reinterpret_cast<LPARAM>(&r))) return CDRF_SKIPDEFAULT;
    File& f = Seen(i);
    Light(d.hdc, r, i == Chosen() ? LISS_HOT : 0);
    // Windows keeps these icons in the size of the main monitor
    IImageList* icons = nullptr;
    const int size = Px(32);
    if (SUCCEEDED(SHGetImageList(size > GetSystemMetrics(SM_CXICON) ? SHIL_EXTRALARGE : SHIL_LARGE, IID_PPV_ARGS(&icons)))) {
        IMAGELISTDRAWPARAMS icon = {};
        icon.cbSize = sizeof icon; icon.himl = IImageListToHIMAGELIST(icons); icon.i = f.icon; icon.hdcDst = d.hdc;
        icon.x = r.left + Px(8); icon.y = (r.top + r.bottom - size) / 2; icon.cx = icon.cy = size;
        icon.rgbBk = icon.rgbFg = CLR_NONE; icon.fStyle = ILD_TRANSPARENT | ILD_SCALE;
        icons->Draw(&icon);
        icons->Release();
    }
    if (i == Chosen() && ListView_GetEditControl(g_list)) return CDRF_SKIPDEFAULT;           // its name is in the box
    const HGDIOBJ font = SelectObject(d.hdc, g_font);
    TEXTMETRICW t;
    GetTextMetricsW(d.hdc, &t);
    r.left += Px(18) + size;
    r.right -= Px(8);
    r.top = (r.top + r.bottom) / 2 - t.tmHeight;
    constexpr UINT how = DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS;
    RECT whole = r;
    DrawTextW(d.hdc, f.shown.c_str(), -1, &whole, DT_SINGLELINE | DT_NOPREFIX | DT_CALCRECT);
    f.cut = whole.right > r.right;
    DrawTextW(d.hdc, f.shown.c_str(), -1, &r, how);
    r.top += t.tmHeight;
    if (!HighContrast()) SetTextColor(d.hdc, SoftColour());
    DrawTextW(d.hdc, When(f.when).c_str(), -1, &r, how);
    SelectObject(d.hdc, font);
    return CDRF_SKIPDEFAULT;
}
static LRESULT DrawFoot(const NMCUSTOMDRAW& d) {
    if (d.dwDrawStage != CDDS_ITEMPREPAINT) return CDRF_NOTIFYITEMDRAW;
    RECT r = d.rc;
    Light(d.hdc, r, d.uItemState & CDIS_HOT ? LISS_HOT : 0);
    if (d.uItemState & CDIS_DISABLED) SetTextColor(d.hdc, FaintColour());
    SelectObject(d.hdc, g_font);
    DrawTextW(d.hdc, Text(static_cast<UINT>(d.dwItemSpec)).c_str(), -1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    return CDRF_SKIPDEFAULT;
}

// ---------------------------------------------------------------- What the user does
static PITEMID_CHILD Child(int i) {
    PIDLIST_RELATIVE id = nullptr;
    if (g_folder) g_folder->ParseDisplayName(nullptr, nullptr, &g_files[i].name[0], nullptr, &id, nullptr);
    return static_cast<PITEMID_CHILD>(id);
}
static void Execute(const std::wstring& path) {              // like the icons: the drawer closes too, unless it is pinned
    PIDLIST_ABSOLUTE id = nullptr;        // by its name, in place of a folder Windows would open the program called the same beside it
    SHParseDisplayName(path.c_str(), nullptr, &id, 0, nullptr);
    SHELLEXECUTEINFOW s = {};
    s.cbSize = sizeof s; s.fMask = id ? SEE_MASK_IDLIST : 0; s.hwnd = GetParent(g_bar); s.lpIDList = id; s.lpFile = path.c_str(); s.lpDirectory = g_dir.c_str(); s.nShow = SW_SHOWNORMAL;
    g_done = true;
    SetTimer(g_wnd, TM_CLOSE, GetDoubleClickTime(), nullptr);
    ShellExecuteExW(&s);
    CoTaskMemFree(id);
}
static void Drag(PCUITEMID_CHILD id) {
    IDataObject* data = nullptr;
    DWORD effect;                         // what the other one says that it has done. It never makes us delete the file
    if (FAILED(g_folder->GetUIObjectOf(g_wnd, 1, &id, IID_IDataObject, nullptr, reinterpret_cast<void**>(&data)))) return;
    SHDoDragDrop(g_wnd, data, nullptr, DROPEFFECT_COPY | DROPEFFECT_MOVE | DROPEFFECT_LINK, &effect);
    data->Release();
}
static void Menu(int i, PCUITEMID_CHILD id) {
    IContextMenu* menu = nullptr;
    const HWND drawer = GetParent(g_bar); // its questions are of the drawer, which waits for them
    if (FAILED(g_folder->GetUIObjectOf(drawer, 1, &id, IID_IContextMenu, nullptr, reinterpret_cast<void**>(&menu)))) return;
    POINT p;
    RECT r = {LVIR_BOUNDS, 0, 0, 0};
    GetCursorPos(&p);
    SendMessageW(g_list, LVM_GETITEMRECT, i, reinterpret_cast<LPARAM>(&r));
    MapWindowPoints(g_list, nullptr, reinterpret_cast<POINT*>(&r), 2);
    if (!PtInRect(&r, p)) p = {(r.left + r.right) / 2, (r.top + r.bottom) / 2};              // asked with the keyboard
    const HMENU items = CreatePopupMenu();
    const UINT flags = CMF_NORMAL | CMF_ITEMMENU | CMF_CANRENAME | (GetKeyState(VK_SHIFT) < 0 ? CMF_EXTENDEDVERBS : 0);
    if (SUCCEEDED(menu->QueryContextMenu(items, 0, 1, 0x7FFF, flags))) {
        menu->QueryInterface(IID_PPV_ARGS(&g_menu));
        const UINT command = TrackPopupMenuEx(items, TPM_RETURNCMD | TPM_RIGHTBUTTON, p.x, p.y, g_wnd, nullptr);
        if (g_menu) g_menu->Release();
        g_menu = nullptr;
        wchar_t verb[64] = L"";
        if (command) menu->GetCommandString(command - 1, GCS_VERBW, nullptr, reinterpret_cast<char*>(verb), 64);
        if (!lstrcmpiW(verb, L"rename")) {
            if (g_wnd) PostMessageW(g_wnd, WM_ACT, RENAME, i);
        } else if (command) {
            CMINVOKECOMMANDINFOEX c = {};
            c.cbSize = sizeof c; c.fMask = CMIC_MASK_UNICODE | CMIC_MASK_PTINVOKE; c.hwnd = drawer; c.nShow = SW_SHOWNORMAL; c.ptInvoke = p;
            c.lpVerb = MAKEINTRESOURCEA(command - 1); c.lpVerbW = MAKEINTRESOURCEW(command - 1);
            menu->InvokeCommand(reinterpret_cast<CMINVOKECOMMANDINFO*>(&c));
        }
    }
    DestroyMenu(items);
    menu->Release();
}
static void Rename(int i, PCUITEMID_CHILD id, const std::wstring& name) {
    if (name.empty()) {
        g_naming = true;
        SetFocus(g_list);
        const HWND box = ListView_EditLabel(g_list, i);
        SendMessageW(box, EM_SETSEL, 0, PathFindExtensionW(g_files[i].shown.c_str()) - g_files[i].shown.c_str());
        g_naming = false;
        return;
    }
    ULONGLONG when;
    DWORD cb = sizeof when;
    const bool came = !RegGetValueW(HKEY_CURRENT_USER, kCameKey, g_files[i].name.c_str(), RRF_RT_REG_QWORD, nullptr, &when, &cb);
    IShellFolder* folder = g_folder;      // it asks and complains by itself, and the list may be closed meanwhile
    PITEMID_CHILD renamed = nullptr;
    STRRET text;
    wchar_t path[MAX_PATH];
    folder->SetNameOf(GetParent(g_bar), id, name.c_str(), SHGDN_INFOLDER | SHGDN_FOREDITING, &renamed);
    if (came && renamed && SUCCEEDED(folder->GetDisplayNameOf(renamed, SHGDN_FORPARSING, &text)) && SUCCEEDED(StrRetToBufW(&text, renamed, path, MAX_PATH)))
        Write(PathFindFileNameW(path), when);
    CoTaskMemFree(renamed);
}
static void Do(Act what, int i) {
    const std::wstring typed = std::move(g_typed);
    g_typed.clear();
    if (g_done || i < 0 || i >= static_cast<int>(g_files.size())) return;
    if (what == OPEN) { Execute(g_dir + g_files[i].name); return; }
    const PITEMID_CHILD id = Child(i);
    if (!id) return;
    const HWND h = g_wnd;
    IShellFolder* folder = g_folder;      // it may be closed meanwhile
    folder->AddRef();
    g_held = true;
    if (what == DRAG) Drag(id);
    else if (what == MENU) Menu(i, id);
    else Rename(i, id, typed);
    g_held = false;
    folder->Release();
    CoTaskMemFree(id);
    if (h == g_wnd && GetForegroundWindow() != h) PostMessageW(h, WM_CLOSE, 0, 0);           // the user is now somewhere else
}

// ---------------------------------------------------------------- Windows
static LRESULT CALLBACK ListProc(HWND h, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR, DWORD_PTR) {
    if (msg == WM_CTLCOLOREDIT && !HighContrast()) {         // the box to rename
        SetTextColor(reinterpret_cast<HDC>(wp), TextColour());
        SetBkColor(reinterpret_cast<HDC>(wp), RGB(48, 48, 48));
        SetDCBrushColor(reinterpret_cast<HDC>(wp), RGB(48, 48, 48));
        return reinterpret_cast<LRESULT>(GetStockObject(DC_BRUSH));
    }
    const LRESULT result = DefSubclassProc(h, msg, wp, lp);
    if (msg != WM_MOUSEMOVE && msg != WM_MOUSEWHEEL && msg != WM_MOUSELEAVE) return result;
    if (g_held || ListView_GetEditControl(h)) return result;
    // As in a menu, there is only one row with light: that of the pointer, or that of the keys if they are used later
    if (msg == WM_MOUSELEAVE) Choose(-1);
    else {
        static POINT last;
        POINT p;
        GetCursorPos(&p);
        if (msg == WM_MOUSEMOVE && p.x == last.x && p.y == last.y) return result;
        last = p;
        LVHITTESTINFO hit = {};
        hit.pt = p;
        ScreenToClient(h, &hit.pt);
        Choose(ListView_HitTest(h, &hit));
        TRACKMOUSEEVENT leave = {sizeof leave, TME_LEAVE, h, 0};
        TrackMouseEvent(&leave);
    }
    return result;
}
static LRESULT OnList(NMHDR* n) {
    const int i = reinterpret_cast<NMLISTVIEW*>(n)->iItem;
    switch (n->code) {
    case NM_CUSTOMDRAW: return DrawRow(*reinterpret_cast<NMCUSTOMDRAW*>(n));
    case LVN_GETINFOTIPW: {
        const NMLVGETINFOTIPW& tip = *reinterpret_cast<NMLVGETINFOTIPW*>(n);
        lstrcpynW(tip.pszText, tip.iItem < static_cast<int>(g_files.size()) && g_files[tip.iItem].cut ? g_files[tip.iItem].shown.c_str() : L"", tip.cchTextMax);
        return 0;
    }
    case LVN_GETDISPINFOW: {              // for the box to rename and the screen readers
        LVITEMW& item = reinterpret_cast<NMLVDISPINFOW*>(n)->item;
        if (item.mask & LVIF_TEXT && item.iItem < static_cast<int>(g_files.size())) lstrcpynW(item.pszText, Seen(item.iItem).shown.c_str(), item.cchTextMax);
        return 0;
    }
    case LVN_ODFINDITEMW: return -1;      // a letter does not look for a name
    case LVN_ENDSCROLL: More(); return 0;
    case NM_CLICK: if (g_typed.empty()) PostMessageW(g_wnd, WM_ACT, OPEN, i); return 0;      // else it was to end the name
    case NM_RETURN: PostMessageW(g_wnd, WM_ACT, OPEN, Chosen()); return 0;
    case LVN_BEGINDRAG: PostMessageW(g_wnd, WM_ACT, DRAG, i); return 0;
    case LVN_BEGINLABELEDITW: return !g_naming;
    case LVN_ENDLABELEDITW:
        if (const wchar_t* name = reinterpret_cast<NMLVDISPINFOW*>(n)->item.pszText) {
            g_typed = name;
            if (!g_typed.empty()) PostMessageW(g_wnd, WM_ACT, RENAME, reinterpret_cast<NMLVDISPINFOW*>(n)->item.iItem);
        }
        return FALSE;                     // the folder tells the new name
    }
    return 0;
}
static LRESULT CALLBACK WndProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_NCACTIVATE:                   // glass is only for active windows
        return DefWindowProcW(h, msg, TRUE, lp);
    case WM_ACTIVATE:
        if (LOWORD(wp) == WA_INACTIVE && !g_held && !g_done) PostMessageW(h, WM_CLOSE, 0, 0);
        break;
    case WM_CLOSE:
        if (g_typed.empty()) Close();
        else PostMessageW(h, WM_CLOSE, 0, 0);                // first the new name, which is on its way
        return 0;
    case WM_SETFOCUS:
        SetFocus(g_list);
        return 0;
    case WM_ERASEBKGND: {
        RECT r;
        GetClientRect(h, &r);
        Fill(reinterpret_cast<HDC>(wp), r, BackColour());
        r.bottom -= Px(kPad) + Px(kFoot) + Px(kPad) / 2;                // a line between the rows and the buttons
        r.top = r.bottom - 1;
        Fill(reinterpret_cast<HDC>(wp), r, FaintColour());
        return 1;
    }
    case WM_NOTIFY: {
        NMHDR* n = reinterpret_cast<NMHDR*>(lp);
        if (n->hwndFrom == g_list) return OnList(n);
        if (n->hwndFrom == g_foot && n->code == NM_CUSTOMDRAW) return DrawFoot(*reinterpret_cast<NMCUSTOMDRAW*>(lp));
        break;
    }
    case WM_COMMAND:
        if (LOWORD(wp) == IDS_FOLDER && !g_done) Execute(g_dir);
        if (LOWORD(wp) == IDS_MORE) {
            const int seen = ListView_GetCountPerPage(g_list);
            g_rows = seen + kStep;
            Place();
            if (ListView_GetCountPerPage(g_list) == seen) {  // there is no more room
                RECT r = {LVIR_BOUNDS, 0, 0, 0};
                SendMessageW(g_list, LVM_GETITEMRECT, 0, reinterpret_cast<LPARAM>(&r));
                ListView_Scroll(g_list, 0, kStep * (r.bottom - r.top));
                More();
            }
        }
        return 0;
    case WM_CONTEXTMENU:
        PostMessageW(h, WM_ACT, MENU, Chosen());
        return 0;
    case WM_ACT:
        Do(static_cast<Act>(wp), static_cast<int>(lp));
        return 0;
    case WM_NOTICE: {                     // something has changed in the folder
        LONG event;
        PIDLIST_ABSOLUTE* ids;
        if (const HANDLE lock = SHChangeNotification_Lock(reinterpret_cast<HANDLE>(wp), static_cast<DWORD>(lp), &ids, &event))
            SHChangeNotification_Unlock(lock);
        if (!g_stale) g_stale = SetTimer(h, TM_FILL, kLaterMs, nullptr);
        return 0;
    }
    case WM_TIMER:
        if (wp == TM_FILL && (g_held || ListView_GetEditControl(g_list))) return 0;          // later: what is held is a place in the list
        KillTimer(h, wp);
        if (wp == TM_FILL) { List(); return 0; }
        PostMessageW(GetParent(g_bar), WM_CLOSE, 0, 0);
        Close();
        return 0;
    case WM_MOUSEWHEEL: {                 // over the buttons too, the wheel is for the list. What it does not use comes here as well
        POINT p = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        ScreenToClient(h, &p);
        if (ChildWindowFromPoint(h, p) == g_list) return 0;
        RECT r;
        GetWindowRect(g_list, &r);
        SendMessageW(g_list, msg, wp, MAKELPARAM(r.left, r.top));
        return 0;
    }
    case WM_INITMENUPOPUP: case WM_DRAWITEM: case WM_MEASUREITEM: case WM_MENUCHAR: {
        LRESULT result = 0;
        if (g_menu && SUCCEEDED(g_menu->HandleMenuMsg2(msg, wp, lp, &result))) return result;
        break;
    }
    case WM_DESTROY:
        SHChangeNotifyDeregister(g_watch);
        if (g_folder) g_folder->Release();
        g_folder = nullptr;
        g_wnd = nullptr;
        SendMessageW(g_bar, TB_CHECKBUTTON, g_button, FALSE);
        return 0;
    case WM_NCDESTROY:                    // the list is no more
        std::vector<File>().swap(g_files);
        DeleteObject(g_font);
        break;
    }
    return DefWindowProcW(h, msg, wp, lp);
}

void Close() {
    if (!g_wnd) return;
    if (g_menu) EndMenu();
    if (GetForegroundWindow() == g_wnd) SetForegroundWindow(GetParent(g_bar));
    DestroyWindow(g_wnd);
}
bool Mine(const MSG& m) {
    if (!g_wnd || (m.hwnd != g_wnd && !IsChild(g_wnd, m.hwnd))) return false;
    MSG key = m;
    const bool ours = m.message == WM_KEYDOWN && !ListView_GetEditControl(g_list);
    if (ours && m.wParam == VK_ESCAPE) Close();
    else if (ours && m.wParam == VK_TAB) SetFocus(GetFocus() == g_foot ? g_list : g_foot);
    else { TranslateMessage(&key); DispatchMessageW(&key); }
    return true;
}
void Open(HWND bar, UINT button, std::wstring folder) {
    const HWND drawer = GetParent(bar);
    const HINSTANCE inst = GetModuleHandleW(nullptr);
    const bool keys = GetFocus() == bar;
    RECT at;
    GetWindowRect(drawer, &at);
    g_bar = bar; g_button = button; g_dir = std::move(folder); g_rows = kStep; g_watch = 0; g_done = g_naming = g_stale = false;
    g_typed.clear();
    WNDCLASSW wc = {};
    wc.lpfnWndProc = WndProc; wc.hInstance = inst; wc.lpszClassName = APP L".Downloads"; wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    RegisterClassW(&wc);
    g_wnd = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_TOPMOST, wc.lpszClassName, Text(IDS_DOWNLOADS).c_str(), WS_POPUP | WS_CLIPCHILDREN,
                            at.left, at.top, 1, 1, drawer, nullptr, inst, nullptr);            // from the first moment in its monitor, for the scale
    if (!g_wnd) return;
    SendMessageW(g_wnd, WM_NCACTIVATE, TRUE, 0);
    Cloak(g_wnd, TRUE);
    Glass(g_wnd);
    NONCLIENTMETRICSW m = {};
    m.cbSize = sizeof m;
    SystemParametersInfoForDpi(SPI_GETNONCLIENTMETRICS, sizeof m, &m, 0, GetDpiForWindow(drawer));
    g_font = CreateFontIndirectW(&m.lfMessageFont);
    g_list = CreateWindowExW(0, WC_LISTVIEWW, Text(IDS_DOWNLOADS).c_str(), WS_CHILD | WS_VISIBLE | LVS_REPORT | LVS_NOCOLUMNHEADER | LVS_OWNERDATA |
                             LVS_SINGLESEL | LVS_SHOWSELALWAYS | LVS_EDITLABELS, 0, 0, 0, 0, g_wnd, nullptr, inst, nullptr);
    ListView_SetExtendedListViewStyle(g_list, LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER | LVS_EX_INFOTIP);
    ListView_SetImageList(g_list, ImageList_Create(Px(12 + 32), Px(48), ILC_COLOR, 1, 0), LVSIL_SMALL);      // the height of the rows, and the place of the names
    ListView_SetBkColor(g_list, BackColour());
    if (!HighContrast()) SetWindowTheme(g_list, L"DarkMode_Explorer", nullptr);
    if (Dark()) SetWindowTheme(ListView_GetToolTips(g_list), L"DarkMode_Explorer", nullptr);
    SendMessageW(g_list, WM_SETFONT, reinterpret_cast<WPARAM>(g_font), FALSE);
    LVCOLUMNW column = {};
    ListView_InsertColumn(g_list, 0, &column);
    SetWindowSubclass(g_list, ListProc, 1, 0);
    g_high = Px(48);
    g_foot = MakeToolbar(g_wnd, 0);
    AddButton(g_foot, IDS_MORE, TBSTATE_ENABLED, BTNS_BUTTON);
    AddButton(g_foot, IDS_FOLDER, TBSTATE_ENABLED, BTNS_BUTTON);

    PIDLIST_ABSOLUTE id = nullptr;
    if (SUCCEEDED(SHParseDisplayName(g_dir.c_str(), nullptr, &id, 0, nullptr))) {
        SHBindToObject(nullptr, id, nullptr, IID_PPV_ARGS(&g_folder));
        const SHChangeNotifyEntry entry = {id, FALSE};
        g_watch = SHChangeNotifyRegister(g_wnd, SHCNRF_InterruptLevel | SHCNRF_ShellLevel | SHCNRF_NewDelivery, SHCNE_CREATE | SHCNE_DELETE |
                                         SHCNE_MKDIR | SHCNE_RMDIR | SHCNE_RENAMEITEM | SHCNE_RENAMEFOLDER | SHCNE_UPDATEITEM | SHCNE_UPDATEDIR, WM_NOTICE, 1, &entry);
        CoTaskMemFree(id);
    }
    List();
    if (keys) Choose(0);
    SendMessageW(g_bar, TB_CHECKBUTTON, g_button, TRUE);
    // Complete and painted before it is seen
    ShowWindow(g_wnd, SW_SHOWNOACTIVATE);
    RedrawWindow(g_wnd, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN | RDW_UPDATENOW);
    GdiFlush();
    Cloak(g_wnd, FALSE);
    SetForegroundWindow(g_wnd);
    SetFocus(g_list);
}
}
