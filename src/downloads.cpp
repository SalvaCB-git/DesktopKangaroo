// The list of what a folder has. It is made when it opens, and nothing of it is left when it closes.
// The menu, the drag and the new names are of the shell. Nothing here moves, deletes or renames a file unless the user does it.
#include "downloads.h"
#include "look.h"
#include "pictures.h"
#include "resource.h"
#include <windowsx.h>
#include <commoncontrols.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <algorithm>
#include <memory>
#include <vector>

namespace Downloads {
constexpr int  kStep = 5;                 // how many are seen, and how many more each time
constexpr int  kInside = 8;               // how many of a folder: the rest, with the wheel
constexpr int  kPad = 4, kFoot = 36;      // around everything, and how high the buttons are
constexpr UINT kLaterMs = 200;            // several changes together are one
enum : UINT { WM_ACT = WM_APP + 1, WM_NOTICE, WM_PICTURE };
constexpr wchar_t kCameKey[] = L"Software\\" APP L"\\Came", kSeenVal[] = L"DownloadsSeen";      // when the list was last seen
enum Act { OPEN, DRAG, MENU, RENAME };    // posted by the list, which may be gone when they end
enum : UINT_PTR { TM_FILL = 1, TM_CLOSE };

struct File {
    std::wstring name;
    ULONGLONG when;                       // it came, or it was finished
    std::wstring shown;                   // the name as Explorer shows it. It and the icon are asked when the row is seen
    int icon;
    bool cut;                             // its name does not fit
    bool folder;
    bool asked;                           // its picture, that comes later
    HBITMAP picture;
};
struct Asked {
    HWND h;
    std::wstring path;
    SIZE most;
    HBITMAP picture;
    ~Asked() { if (picture) DeleteObject(picture); }
};
static Kind g_kind;
static std::vector<File> g_files;         // the newest first. Of a folder, by name
static std::wstring g_dir, g_home;        // where it is, and where it began: it does not go out of there
static std::wstring g_find;               // what the user writes: only the names that have it are seen
static std::wstring g_typed;              // a name that has just been written
static LONG g_x;                          // of the icon of the folder
static DWORD g_went;                      // when it went to another folder
static IShellFolder* g_folder;
static IContextMenu3* g_menu;             // the one that is open: it draws some of its items
static HWND g_list, g_foot, g_bar;
static UINT g_button;
static HFONT g_font, g_glyphs;
static ULONG g_watch;
static int g_rows;                        // that the user wants to see
static int g_least;                       // of a folder: if the list became smaller, the pointer would be left out of it, and it would close
static int g_high;                        // a row. Only a list that is not empty knows it
static bool g_held;                       // a menu, a drag or a question of ours: it does not close, though another window is the active one
static bool g_naming;                     // the user has asked for a new name. A slow click also asks for it, and here it does not count
static bool g_stale;                      // something has changed: List() is going to run
static bool g_done;                       // something has been opened: the second click of who clicks twice must not go to what is under it

static int Px(int n) { return MulDiv(n, GetDpiForWindow(GetParent(g_bar)), 96); }            // the scale of the monitor
static std::wstring Text(UINT id) { wchar_t s[64]; return {s, static_cast<size_t>(LoadStringW(nullptr, id, s, 64))}; }
static SIZE Most() { return g_kind == SHOTS ? SIZE{Px(88), Px(50)} : g_kind == FILES ? SIZE{Px(32), Px(32)} : SIZE{Px(24), Px(24)}; }          // of an icon or a picture
static int RowHeight() { return Px(g_kind == SHOTS ? 66 : g_kind == FILES ? 48 : 38); }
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
        else if (g_find.empty() && when + kDay < Now()) gone.push_back(name);           // before, it may be still coming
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
// Neither hidden nor half downloaded. Firefox also keeps the final name with an empty file.
static bool Shown(const WIN32_FIND_DATAW& f, Kind kind) {
    const bool folder = f.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY;
    if (f.dwFileAttributes & FILE_ATTRIBUTE_HIDDEN || !lstrcmpW(f.cFileName, L".") || !lstrcmpW(f.cFileName, L"..")) return false;
    if (kind == SHOTS) return !folder && Pictures::IsOne(f.cFileName);
    return folder || kind == FOLDER || ((f.nFileSizeHigh || f.nFileSizeLow) &&
                                        !PathMatchSpecW(f.cFileName, L"*.crdownload;*.part;*.partial;*.opdownload;*.download;*.tmp"));
}
// A copy keeps the date of its last change, and a long download is made long before it ends: the later of both
static ULONGLONG Date(const WIN32_FIND_DATAW& f) { return std::max(Number(f.ftCreationTime), Number(f.ftLastWriteTime)); }
template <class F> static void Read(const std::wstring& dir, Kind kind, F&& each) {
    WIN32_FIND_DATAW f;
    const HANDLE find = FindFirstFileExW((dir + L"*").c_str(), FindExInfoBasic, &f, FindExSearchNameMatch, nullptr, FIND_FIRST_EX_LARGE_FETCH);
    if (find == INVALID_HANDLE_VALUE) return;
    do if (Shown(f, kind)) each(f); while (FindNextFileW(find, &f));
    FindClose(find);
}
static void ListSeen() {
    const ULONGLONG now = Now();
    RegSetKeyValueW(HKEY_CURRENT_USER, kAppKey, kSeenVal, REG_QWORD, &now, sizeof now);
}
// The names are only read if the folder has changed since then. In another thread, because the disk may be asleep.
void LookForNew(HWND h, UINT msg) {
    struct Question { HWND h; UINT msg; std::wstring folder; };
    PWSTR dir = nullptr;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Downloads, KF_FLAG_DONT_VERIFY, nullptr, &dir)))
        QueueUserWorkItem([](void* p) -> DWORD {
            static ULONGLONG read, newest;        // how the folder was when its names were read, and the last thing that it had
            const std::unique_ptr<Question> q(static_cast<Question*>(p));
            WIN32_FILE_ATTRIBUTE_DATA folder = {};
            ULONGLONG seen = 0;
            DWORD cb = sizeof seen;
            GetFileAttributesExW(q->folder.c_str(), GetFileExInfoStandard, &folder);
            const ULONGLONG changed = Number(folder.ftLastWriteTime);
            if (RegGetValueW(HKEY_CURRENT_USER, kAppKey, kSeenVal, RRF_RT_REG_QWORD, nullptr, &seen, &cb)) { ListSeen(); seen = changed; }      // the first time
            if (changed > seen && changed != read) {
                ULONGLONG last = 0;
                Read(q->folder, FILES, [&](const WIN32_FIND_DATAW& f) { last = std::max(last, Date(f)); });
                newest = last;
                read = changed;
            }
            PostMessageW(q->h, q->msg, changed > seen && newest > seen, 0);
            return 0;
        }, new Question{h, msg, std::wstring(dir) + L'\\'}, WT_EXECUTELONGFUNCTION);
    CoTaskMemFree(dir);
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
static void AskPicture(File& f) {         // the first time Windows has to read the whole file
    f.asked = true;
    QueueUserWorkItem([](void* p) -> DWORD {
        std::unique_ptr<Asked> a(static_cast<Asked*>(p));
        CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        a->picture = Pictures::Small(a->path, a->most);
        CoUninitialize();
        if (a->picture && PostMessageW(a->h, WM_PICTURE, 0, reinterpret_cast<LPARAM>(a.get()))) a.release();
        return 0;
    }, new Asked{g_wnd, g_dir + f.name, Most(), nullptr}, WT_EXECUTELONGFUNCTION);
}
static void Place();
// shortcut: a folder in a network that does not answer would stop the drawer meanwhile, list it in another thread if that is ever noticed.
static void List() {
    const int was = Chosen();
    const std::wstring chosen = was >= 0 ? g_files[was].name : L"";
    g_stale = false;
    std::vector<File> before;
    before.swap(g_files);
    Read(g_dir, g_kind, [](const WIN32_FIND_DATAW& f) {
        if (g_find.empty() || FindNLSStringEx(LOCALE_NAME_USER_DEFAULT, FIND_FROMSTART | LINGUISTIC_IGNORECASE | LINGUISTIC_IGNOREDIACRITIC, f.cFileName, -1,
                                              g_find.c_str(), static_cast<int>(g_find.size()), nullptr, nullptr, nullptr, 0) >= 0)
            g_files.push_back({f.cFileName, Date(f), {}, 0, false, (f.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0, false, nullptr});
    });
    if (g_kind == FILES) ReadCame();
    std::sort(g_files.begin(), g_files.end(), [](const File& a, const File& b) {
        if (g_kind == FOLDER) return a.folder != b.folder ? a.folder : StrCmpLogicalW(a.name.c_str(), b.name.c_str()) < 0;
        return a.when != b.when ? a.when > b.when : a.name < b.name;
    });
    for (File& b : before) if (b.asked) { // it stays, or it would be seen without its picture for a moment
        const auto f = std::find_if(g_files.begin(), g_files.end(), [&](const File& f) { return f.name == b.name && f.when == b.when; });
        if (f != g_files.end()) *f = std::move(b);
        else DeleteObject(b.picture);
    }
    ListView_SetItemState(g_list, -1, 0, LVIS_SELECTED);
    ListView_SetItemCountEx(g_list, static_cast<int>(g_files.size()), LVSICF_NOSCROLL);
    for (size_t i = 0; i < g_files.size() && !chosen.empty(); i++) if (g_files[i].name == chosen) Choose(static_cast<int>(i));
    Place();
    InvalidateRect(g_list, nullptr, TRUE);
}

// ---------------------------------------------------------------- Look
static void More() {                      // is there something else to see?
    const bool more = g_kind == FOLDER || ListView_GetTopIndex(g_list) + ListView_GetCountPerPage(g_list) < static_cast<int>(g_files.size());
    SendMessageW(g_foot, TB_ENABLEBUTTON, IDS_MORE, more);
}
static bool Alone() { return !g_find.empty() || (g_kind == FOLDER && g_dir == g_home); }                       // there is only one button
static void Place() {                     // under the drawer, as high as its rows
    RECT r, row = {LVIR_BOUNDS, 0, 0, 0};
    GetWindowRect(GetParent(g_bar), &r);
    MONITORINFO mi = {};
    mi.cbSize = sizeof mi;
    GetMonitorInfoW(MonitorFromWindow(GetParent(g_bar), MONITOR_DEFAULTTONEAREST), &mi);
    if (SendMessageW(g_list, LVM_GETITEMRECT, 0, reinterpret_cast<LPARAM>(&row)) && row.bottom > row.top) g_high = row.bottom - row.top;
    const int pad = Px(kPad), foot = Px(kFoot), width = Px(340), top = r.bottom + Px(8), rest = 3 * pad + foot;
    const int most = std::max(1, static_cast<int>(mi.rcWork.bottom - top - rest - pad) / g_high);
    const int rows = std::clamp(std::max(g_least, std::min(g_rows, static_cast<int>(g_files.size()))), 1, most);
    if (g_kind == FOLDER) g_least = rows;
    // Its scroll bar is left out, beyond the edge: Windows paints it black over the glass, and here it is the wheel that scrolls
    SetWindowPos(g_list, nullptr, pad, pad, width - pad + GetSystemMetricsForDpi(SM_CXVSCROLL, GetDpiForWindow(g_wnd)), rows * g_high,
                 SWP_NOZORDER | SWP_NOACTIVATE);
    ListView_SetColumnWidth(g_list, 0, width - 2 * pad);
    SendMessageW(g_foot, TB_HIDEBUTTON, IDS_MORE, Alone());
    SendMessageW(g_foot, TB_SETBUTTONSIZE, 0, MAKELPARAM((width / 2 - pad) * (Alone() ? 2 : 1), foot));
    SetWindowPos(g_foot, nullptr, pad, rows * g_high + 2 * pad, 2 * (width / 2 - pad), foot, SWP_NOZORDER | SWP_NOACTIVATE);
    const LONG left = g_kind == FOLDER ? std::clamp(g_x, r.left, std::max(r.left, r.right - width)) : r.left;
    SetWindowPos(g_wnd, nullptr, left, top, width, rows * g_high + rest, SWP_NOZORDER | SWP_NOACTIVATE);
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
    if (d.dwDrawStage == CDDS_POSTPAINT) {                   // Windows draws the edge of its column where there are no rows
        RECT last = {LVIR_BOUNDS, 0, 0, 0};
        GetClientRect(g_list, &r);
        SendMessageW(g_list, LVM_GETITEMRECT, g_files.size() - 1, reinterpret_cast<LPARAM>(&last));
        r.top = last.bottom;
        if (r.top < r.bottom) Fill(d.hdc, r, BackColour());
        return CDRF_DODEFAULT;
    }
    if (d.dwDrawStage != CDDS_ITEMPREPAINT) return CDRF_NOTIFYITEMDRAW | CDRF_NOTIFYPOSTPAINT;
    const int i = static_cast<int>(d.dwItemSpec);
    r.left = LVIR_BOUNDS;
    if (i >= static_cast<int>(g_files.size()) || !SendMessageW(g_list, LVM_GETITEMRECT, i, reinterpret_cast<LPARAM>(&r))) return CDRF_SKIPDEFAULT;
    File& f = Seen(i);
    Light(d.hdc, r, i == Chosen() ? LISS_HOT : 0);
    const SIZE most = Most();
    if (g_kind != FOLDER && !f.asked && Pictures::IsOne(f.name)) AskPicture(f);
    // Windows keeps these icons in the size of the main monitor
    IImageList* icons = nullptr;
    const int size = std::min<int>(most.cy, Px(32));
    BITMAP b = {};
    if (f.picture && GetObjectW(f.picture, sizeof b, &b)) {
        const HDC from = CreateCompatibleDC(d.hdc);
        const HGDIOBJ was = SelectObject(from, f.picture);
        GdiAlphaBlend(d.hdc, r.left + Px(8) + (most.cx - b.bmWidth) / 2, (r.top + r.bottom - b.bmHeight) / 2, b.bmWidth, b.bmHeight, from, 0, 0, b.bmWidth, b.bmHeight,
                      {AC_SRC_OVER, 0, 255, AC_SRC_ALPHA});
        SelectObject(from, was);
        DeleteDC(from);
    } else if (SUCCEEDED(SHGetImageList(size > GetSystemMetrics(SM_CXICON) ? SHIL_EXTRALARGE : SHIL_LARGE, IID_PPV_ARGS(&icons)))) {
        IMAGELISTDRAWPARAMS icon = {};
        icon.cbSize = sizeof icon; icon.himl = IImageListToHIMAGELIST(icons); icon.i = f.icon; icon.hdcDst = d.hdc;
        icon.x = r.left + Px(8) + (most.cx - size) / 2; icon.y = (r.top + r.bottom - size) / 2; icon.cx = icon.cy = size;
        icon.rgbBk = icon.rgbFg = CLR_NONE; icon.fStyle = ILD_TRANSPARENT | ILD_SCALE;
        icons->Draw(&icon);
        icons->Release();
    }
    if (i == Chosen() && ListView_GetEditControl(g_list)) return CDRF_SKIPDEFAULT;           // its name is in the box
    const HGDIOBJ font = SelectObject(d.hdc, g_font);
    TEXTMETRICW t;
    GetTextMetricsW(d.hdc, &t);
    r.left += Px(18) + most.cx;
    r.right -= Px(8);
    if (g_kind == FOLDER) {               // only the name, and that a folder can be opened here
        if (f.folder) {
            SelectObject(d.hdc, g_glyphs);
            DrawTextW(d.hdc, L"\uE76C", 1, &r, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
            SelectObject(d.hdc, g_font);
            r.right -= Px(20);
        }
        r.top = (r.top + r.bottom - t.tmHeight) / 2;
    } else r.top = (r.top + r.bottom) / 2 - t.tmHeight;
    constexpr UINT how = DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS;
    RECT whole = r;
    DrawTextW(d.hdc, f.shown.c_str(), -1, &whole, DT_SINGLELINE | DT_NOPREFIX | DT_CALCRECT);
    f.cut = whole.right > r.right;
    DrawTextW(d.hdc, f.shown.c_str(), -1, &r, how);
    r.top += t.tmHeight;
    if (!HighContrast()) SetTextColor(d.hdc, SoftColour());
    if (g_kind != FOLDER) DrawTextW(d.hdc, When(f.when).c_str(), -1, &r, how);
    SelectObject(d.hdc, font);
    return CDRF_SKIPDEFAULT;
}
static LRESULT DrawFoot(const NMCUSTOMDRAW& d) {
    if (d.dwDrawStage != CDDS_ITEMPREPAINT) return CDRF_NOTIFYITEMDRAW;
    RECT r = d.rc;
    wchar_t text[MAX_PATH] = L"";
    TBBUTTONINFOW button = {};
    button.cbSize = sizeof button; button.dwMask = TBIF_TEXT; button.pszText = text; button.cchText = MAX_PATH;
    SendMessageW(g_foot, TB_GETBUTTONINFOW, d.dwItemSpec, reinterpret_cast<LPARAM>(&button));
    Light(d.hdc, r, d.uItemState & CDIS_HOT && g_find.empty() ? LISS_HOT : 0);
    if (!g_find.empty()) {                // what is looked for, in the place of the buttons, and how many there are
        InflateRect(&r, -Px(10), 0);
        SetTextColor(d.hdc, SoftColour());
        SelectObject(d.hdc, g_glyphs);
        DrawTextW(d.hdc, L"\uE721", 1, &r, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        SelectObject(d.hdc, g_font);
        DrawTextW(d.hdc, std::to_wstring(g_files.size()).c_str(), -1, &r, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
        r.left += Px(22);
        r.right -= Px(40);
        SetTextColor(d.hdc, TextColour());
        DrawTextW(d.hdc, g_find.c_str(), -1, &r, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
        return CDRF_SKIPDEFAULT;
    }
    if (d.uItemState & CDIS_DISABLED) SetTextColor(d.hdc, FaintColour());
    if (g_kind == FOLDER && d.dwItemSpec == IDS_MORE) {      // back to the one that has it
        RECT back = {r.left + Px(10), r.top, r.right, r.bottom};
        SelectObject(d.hdc, g_glyphs);
        DrawTextW(d.hdc, L"\uE76B", 1, &back, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        r.left += Px(24);
        r.right -= Px(10);
    }
    SelectObject(d.hdc, g_font);
    DrawTextW(d.hdc, text, -1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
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
static void Watch() {
    if (g_watch) SHChangeNotifyDeregister(g_watch);
    if (g_folder) g_folder->Release();
    g_folder = nullptr;
    g_watch = 0;
    PIDLIST_ABSOLUTE id = nullptr;
    if (SUCCEEDED(SHParseDisplayName(g_dir.c_str(), nullptr, &id, 0, nullptr))) {
        SHBindToObject(nullptr, id, nullptr, IID_PPV_ARGS(&g_folder));
        const SHChangeNotifyEntry entry = {id, FALSE};
        g_watch = SHChangeNotifyRegister(g_wnd, SHCNRF_InterruptLevel | SHCNRF_ShellLevel | SHCNRF_NewDelivery, SHCNE_CREATE | SHCNE_DELETE |
                                         SHCNE_MKDIR | SHCNE_RMDIR | SHCNE_RENAMEITEM | SHCNE_RENAMEFOLDER | SHCNE_UPDATEITEM | SHCNE_UPDATEDIR, WM_NOTICE, 1, &entry);
        CoTaskMemFree(id);
    }
    SendMessageW(g_foot, TB_ENABLEBUTTON, IDS_FOLDER, g_folder != nullptr);                  // Windows makes that of the screenshots with the first one
}
static void Look(const std::wstring& find) {                 // for the names that have it, or for all
    g_find = find;
    Name(g_foot, IDS_FOLDER, find.empty() ? Text(IDS_FOLDER) : find);
    List();
    Choose(find.empty() || g_files.empty() ? -1 : 0);        // Enter opens the first one
    InvalidateRect(g_foot, nullptr, TRUE);
}
static void Go(const std::wstring& dir) { // to a folder that is inside, or back
    g_dir = dir;
    g_went = GetTickCount();
    if (dir != g_home) {
        const std::wstring here = dir.substr(0, dir.size() - 1);
        Name(g_foot, IDS_MORE, here.substr(here.rfind(L'\\') + 1));
    }
    Watch();
    Look(L"");
    ListView_EnsureVisible(g_list, 0, FALSE);
}
static void Do(Act what, int i) {
    const std::wstring typed = std::move(g_typed);
    g_typed.clear();
    if (g_done || i < 0 || i >= static_cast<int>(g_files.size())) return;
    if (what == OPEN && g_kind == FOLDER && g_files[i].folder) { Go(g_dir + g_files[i].name + L'\\'); return; }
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
    if (h == g_wnd && g_kind != FOLDER && GetForegroundWindow() != h) PostMessageW(h, WM_CLOSE, 0, 0);           // the user is now somewhere else
}

// ---------------------------------------------------------------- Windows
static LRESULT CALLBACK ListProc(HWND h, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR, DWORD_PTR) {
    if (msg == WM_CTLCOLOREDIT && !HighContrast()) {         // the box to rename
        SetTextColor(reinterpret_cast<HDC>(wp), TextColour());
        SetBkColor(reinterpret_cast<HDC>(wp), RGB(48, 48, 48));
        SetDCBrushColor(reinterpret_cast<HDC>(wp), RGB(48, 48, 48));
        return reinterpret_cast<LRESULT>(GetStockObject(DC_BRUSH));
    }
    if (msg == WM_CHAR && (wp >= L' ' || wp == VK_BACK)) {   // what is written looks for a name. 127: Ctrl + Backspace
        const std::wstring less = wp == 127 || g_find.empty() ? L"" : g_find.substr(0, g_find.size() - 1);
        if (wp == VK_BACK || wp == 127) { if (!g_find.empty()) Look(less); }
        else if (wp != L' ' || !g_find.empty()) Look(g_find + static_cast<wchar_t>(wp));
        return 0;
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
    case LVN_ODFINDITEMW: return -1;      // the list itself does not look for a name: see WM_CHAR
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
        if (reinterpret_cast<HWND>(lp) != g_foot) break;     // the box of a new name tells its things here too
        if (LOWORD(wp) == IDS_FOLDER) {   // the second click of who clicks twice to go back would be here
            if (!g_done && g_find.empty() && GetTickCount() - g_went > GetDoubleClickTime()) Execute(g_dir);
        } else if (g_kind == FOLDER) Go(g_dir.substr(0, g_dir.rfind(L'\\', g_dir.size() - 2) + 1));
        else {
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
    case WM_PICTURE: {
        const std::unique_ptr<Asked> a(reinterpret_cast<Asked*>(lp));
        const auto f = std::find_if(g_files.begin(), g_files.end(), [&](const File& f) { return f.asked && !f.picture && g_dir + f.name == a->path; });
        if (f == g_files.end()) return 0;
        std::swap(f->picture, a->picture);
        const int i = static_cast<int>(f - g_files.begin());
        ListView_RedrawItems(g_list, i, i);
        return 0;
    }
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
        for (MSG m; PeekMessageW(&m, h, WM_PICTURE, WM_PICTURE, PM_REMOVE);) delete reinterpret_cast<Asked*>(m.lParam);
        if (g_kind == FILES) ListSeen();  // and what has come meanwhile
        SHChangeNotifyDeregister(g_watch);
        if (g_folder) g_folder->Release();
        g_folder = nullptr;
        g_wnd = nullptr;
        SendMessageW(g_bar, TB_CHECKBUTTON, g_button, FALSE);
        return 0;
    case WM_NCDESTROY:                    // the list is no more
        for (const File& f : g_files) if (f.picture) DeleteObject(f.picture);
        std::vector<File>().swap(g_files);
        DeleteObject(g_font);
        DeleteObject(g_glyphs);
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
    if (ours && m.wParam == VK_ESCAPE && !g_find.empty()) Look(L"");
    else if (ours && m.wParam == VK_ESCAPE) Close();
    else if (ours && m.wParam == VK_TAB) SetFocus(GetFocus() == g_foot ? g_list : g_foot);
    else { TranslateMessage(&key); DispatchMessageW(&key); }
    return true;
}
bool Loose() { return g_wnd && g_kind == FOLDER && !g_held && !g_done && !ListView_GetEditControl(g_list); }
const std::wstring& Where() { return g_home; }
std::wstring Pointed() {
    const int i = g_wnd && g_find.empty() && !g_held && GetFocus() != g_foot && !ListView_GetEditControl(g_list) ? Chosen() : -1;
    return i >= 0 && Pictures::IsOne(g_files[i].name) ? g_dir + g_files[i].name : L"";
}
void Open(HWND bar, UINT button, std::wstring folder, Kind kind, LONG x) {
    const HWND drawer = GetParent(bar);
    const HINSTANCE inst = GetModuleHandleW(nullptr);
    const bool keys = GetFocus() == bar;
    RECT at;
    GetWindowRect(drawer, &at);
    g_bar = bar; g_button = button; g_kind = kind; g_x = x; g_dir = g_home = std::move(folder);
    g_rows = kind == FOLDER ? kInside : kStep;
    g_least = 0; g_watch = 0; g_went = 0; g_done = g_naming = g_stale = false;
    g_typed.clear();
    g_find.clear();
    const std::wstring here = g_dir.substr(0, g_dir.size() - 1), name = button ? Text(button) : here.substr(here.rfind(L'\\') + 1);
    WNDCLASSW wc = {};
    wc.style = CS_VREDRAW;                // the line over the buttons moves with the height
    wc.lpfnWndProc = WndProc; wc.hInstance = inst; wc.lpszClassName = APP L".Downloads"; wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    RegisterClassW(&wc);
    g_wnd = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_TOPMOST, wc.lpszClassName, name.c_str(), WS_POPUP | WS_CLIPCHILDREN,
                            at.left, at.top, 1, 1, drawer, nullptr, inst, nullptr);            // from the first moment in its monitor, for the scale
    if (!g_wnd) return;
    SendMessageW(g_wnd, WM_NCACTIVATE, TRUE, 0);
    Cloak(g_wnd, TRUE);
    Glass(g_wnd);
    NONCLIENTMETRICSW m = {};
    m.cbSize = sizeof m;
    SystemParametersInfoForDpi(SPI_GETNONCLIENTMETRICS, sizeof m, &m, 0, GetDpiForWindow(drawer));
    g_font = CreateFontIndirectW(&m.lfMessageFont);
    g_glyphs = GlyphFont(Px(12));
    g_list = CreateWindowExW(0, WC_LISTVIEWW, name.c_str(), WS_CHILD | WS_VISIBLE | LVS_REPORT | LVS_NOCOLUMNHEADER | LVS_OWNERDATA |
                             LVS_SINGLESEL | LVS_SHOWSELALWAYS | LVS_EDITLABELS, 0, 0, 0, 0, g_wnd, nullptr, inst, nullptr);
    ListView_SetExtendedListViewStyle(g_list, LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER | LVS_EX_INFOTIP);
    ListView_SetImageList(g_list, ImageList_Create(Px(12) + Most().cx, RowHeight(), ILC_COLOR, 1, 0), LVSIL_SMALL);      // the height of the rows, and the place of the names
    ListView_SetBkColor(g_list, BackColour());
    if (!HighContrast()) SetWindowTheme(g_list, L"DarkMode_Explorer", nullptr);
    AlwaysTip(ListView_GetToolTips(g_list));                 // what a folder has does not take the keys
    SetWindowPos(ListView_GetToolTips(g_list), HWND_TOPMOST, 0, 0, 0, 0, kOrderOnly);           // else it would be under this window
    if (Dark()) SetWindowTheme(ListView_GetToolTips(g_list), L"DarkMode_Explorer", nullptr);
    SendMessageW(g_list, WM_SETFONT, reinterpret_cast<WPARAM>(g_font), FALSE);
    LVCOLUMNW column = {};
    ListView_InsertColumn(g_list, 0, &column);
    SetWindowSubclass(g_list, ListProc, 1, 0);
    g_high = RowHeight();
    g_foot = MakeToolbar(g_wnd, 0);
    AddButton(g_foot, IDS_MORE, TBSTATE_ENABLED, BTNS_BUTTON);
    AddButton(g_foot, IDS_FOLDER, TBSTATE_ENABLED, BTNS_BUTTON);

    Watch();
    List();
    if (keys && kind != FOLDER) Choose(0);
    SendMessageW(g_bar, TB_CHECKBUTTON, g_button, TRUE);
    // Complete and painted before it is seen
    ShowWindow(g_wnd, SW_SHOWNOACTIVATE);
    RedrawWindow(g_wnd, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN | RDW_UPDATENOW);
    GdiFlush();
    Cloak(g_wnd, FALSE);
    if (kind == FOLDER) return;           // the keys are still for the icons
    if (kind == FILES) ListSeen();
    SetForegroundWindow(g_wnd);
    SetFocus(g_list);
}
}
