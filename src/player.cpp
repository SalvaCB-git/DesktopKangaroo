// What is playing, in a strip under the drawer. It is made when the drawer opens, and nothing of it is left when it closes.
#include "player.h"
#include "look.h"
#include "playing.h"
#include "resource.h"
#include <windowsx.h>
#include <shlwapi.h>
#include <algorithm>
#include <cmath>
#include <memory>
#include <string>

namespace Player {
using namespace Playing;
constexpr UINT WM_NOW = WM_APP + 1;
constexpr int  kPad = 10, kSide = 48;     // around everything, and the art. The rest is as high as it
constexpr int  kKey = 36, kLine = 18;     // the buttons, and the line of the time
constexpr int  kGap = 16, kBar = 170;     // between the three parts, and the bar of the time
constexpr int  kLeast = 64, kMost = 140;  // of the title: the strip is as wide as it needs
constexpr int  kInset = 24;               // it is always narrower than the drawer, by this at each side
constexpr int  kStep = 5;                 // of the wheel, in the volume, if the program does not have a bigger one
constexpr LONGLONG kSecond = 10000000;
constexpr int  kDots = 100;               // the numbers of the buttons that change of program begin here

static HWND g_title, g_keys, g_time, g_mute, g_volume, g_dots;            // from left to right, but for the time, that is under the buttons
static HFONT g_font, g_bold, g_glyphs, g_small;
static std::unique_ptr<Now> g_now;
static RECT g_place;                      // of the drawer, when it was put under it
static int g_beside;                      // the bar of the time, for its numbers

static int Px(int n) { return MulDiv(n, GetDpiForWindow(g_wnd), 96); }
static std::wstring Text(UINT id) { wchar_t s[64]; return {s, static_cast<size_t>(LoadStringW(nullptr, id, s, 64))}; }
static LONGLONG Length() {                // 0: it does not say, as what is live. Some pages say then 2^32 seconds
    const LONGLONG t = g_now->end - g_now->start;
    return t < 1000 * 3600 * kSecond ? t : 0;
}
static bool Jumps() { return !g_now->next && !g_now->previous && g_now->seek && Length() > 0; }          // a video alone: 10 seconds back and forward
static LONGLONG Position() {              // now. The programs only tell it from time to time
    LONGLONG at = g_now->position, now;
    GetSystemTimeAsFileTime(reinterpret_cast<FILETIME*>(&now));
    if (g_now->playing && g_now->told > 0) at += static_cast<LONGLONG>((now - g_now->told) * g_now->rate);
    return std::clamp(at, g_now->start, std::max(g_now->start, g_now->end)) - g_now->start;
}
static void Seek(LONGLONG at) {           // it is seen at once, and not when the program answers
    at = std::clamp(at, 0LL, Length()) + g_now->start;
    g_now->position = at;
    GetSystemTimeAsFileTime(reinterpret_cast<FILETIME*>(&g_now->told));
    Do(SEEK, at);
}

// ---------------------------------------------------------------- The two bars: controls of Windows, for the keys and the screen readers, but for how they look
static std::wstring Clock(LONGLONG t) {
    const int s = static_cast<int>(t / kSecond);
    wchar_t text[32];
    if (Length() < 3600 * kSecond) wsprintfW(text, L"%d:%02d", s / 60, s % 60);
    else wsprintfW(text, L"%d:%02d:%02d", s / 3600, s / 60 % 60, s % 60);
    return text;
}
static RECT Bar(HWND h) {                 // what is filled. The numbers are beside that of the time
    RECT r;
    GetClientRect(h, &r);
    InflateRect(&r, -(h == g_time ? g_beside : Px(6)), 0);
    return r;
}
static void Pill(RGBQUAD* bits, int line, const RECT& r, COLORREF c) {        // with round ends, and smooth
    const float radius = (r.bottom - r.top) / 2.f;
    for (LONG y = r.top; y < r.bottom; y++) for (LONG x = r.left; x < r.right; x++) {
        const float dx = std::max(0.f, radius - std::min(x + .5f - r.left, r.right - x - .5f)), dy = y + .5f - r.top - radius;
        const float in = std::clamp(radius + .5f - std::sqrt(dx * dx + dy * dy), 0.f, 1.f);
        RGBQUAD& p = bits[y * line + x];
        const auto mix = [in](BYTE under, BYTE over) { return static_cast<BYTE>(under + (over - under) * in + .5f); };
        p.rgbRed = mix(p.rgbRed, GetRValue(c)); p.rgbGreen = mix(p.rgbGreen, GetGValue(c)); p.rgbBlue = mix(p.rgbBlue, GetBValue(c));
    }
}
static void DrawBar(HWND h) {
    PAINTSTRUCT ps;
    InvalidateRect(h, nullptr, FALSE);    // all of it: the control only asks for where its own thumb would be
    const HDC screen = BeginPaint(h, &ps);
    HDC dc;
    RECT all;
    RGBQUAD* bits;
    int line;
    GetClientRect(h, &all);
    if (const HPAINTBUFFER buffer = BeginBufferedPaint(screen, &all, BPBF_TOPDOWNDIB, nullptr, &dc)) {
        Fill(dc, all, BackColour());
        const RECT bar = Bar(h);
        if (h == g_time) {
            RECT from = all, to = all;
            from.right = bar.left - Px(8); to.left = bar.right + Px(8);
            SelectObject(dc, g_font);
            SetBkMode(dc, TRANSPARENT);
            SetTextColor(dc, SoftColour());
            DrawTextW(dc, Clock(SendMessageW(h, TBM_GETPOS, 0, 0) * kSecond).c_str(), -1, &from, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
            DrawTextW(dc, Clock(Length()).c_str(), -1, &to, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        }
        GdiFlush();
        GetBufferedPaintBits(buffer, &bits, &line);
        POINT p;
        GetCursorPos(&p);
        const bool used = GetCapture() == h || GetFocus() == h || WindowFromPoint(p) == h, off = h == g_volume && g_now->mute;
        const LONG thick = Px(4), knob = Px(used ? 14 : 10), middle = all.bottom / 2, most = std::max<LONG>(1, SendMessageW(h, TBM_GETRANGEMAX, 0, 0));
        const LONG at = bar.left + MulDiv(bar.right - bar.left, SendMessageW(h, TBM_GETPOS, 0, 0), most);
        Pill(bits, line, {bar.left, middle - thick / 2, bar.right, middle - thick / 2 + thick}, FaintColour());
        if (at - bar.left >= thick && (h == g_time || g_now->sound)) Pill(bits, line, {bar.left, middle - thick / 2, at, middle - thick / 2 + thick}, off ? SoftColour() : TextColour());
        if (IsWindowEnabled(h)) Pill(bits, line, {at - knob / 2, middle - knob / 2, at - knob / 2 + knob, middle - knob / 2 + knob}, off ? SoftColour() : TextColour());
        EndBufferedPaint(buffer, TRUE);
    }
    EndPaint(h, &ps);
}
static void Tick() {                      // once a second while it plays, when the number changes
    KillTimer(g_wnd, 1);
    if (Length() <= 0) return;
    const LONGLONG at = Position();
    if (GetCapture() != g_time) SendMessageW(g_time, TBM_SETPOS, TRUE, at / kSecond);
    if (g_now->playing && g_now->rate > 0 && at < Length())
        SetTimer(g_wnd, 1, static_cast<UINT>(std::clamp((kSecond - at % kSecond) / g_now->rate, 0., 1. * kSecond) / 10000) + 15, nullptr);
}
static void Moved(HWND h) {               // by the user
    int at = static_cast<int>(SendMessageW(h, TBM_GETPOS, 0, 0));
    if (h == g_time) { Seek(at * kSecond); Tick(); return; }
    at = (at + g_now->step / 2) / g_now->step * g_now->step;
    SendMessageW(h, TBM_SETPOS, TRUE, at);
    if (at == g_now->volume && !g_now->mute) return;
    g_now->volume = at;
    if (at) g_now->mute = false;
    Do(VOLUME, at);
    InvalidateRect(g_mute, nullptr, FALSE);
}
static void SetVolume(int n) {
    SendMessageW(g_volume, TBM_SETPOS, TRUE, std::clamp(n, 0, 100));
    Moved(g_volume);
}
static void Place();
static LRESULT CALLBACK BarProc(HWND h, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR, DWORD_PTR) {
    switch (msg) {
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: DrawBar(h); return 0;
    case WM_LBUTTONDOWN: SetCapture(h); [[fallthrough]];     // it goes to the pointer, not a page towards it
    case WM_MOUSEMOVE: {
        const RECT bar = Bar(h);
        TRACKMOUSEEVENT leave = {sizeof leave, TME_LEAVE, h, 0};
        TrackMouseEvent(&leave);
        InvalidateRect(h, nullptr, FALSE);
        if (GetCapture() != h) return 0;
        const LONG wide = std::max(1L, bar.right - bar.left), most = static_cast<LONG>(SendMessageW(h, TBM_GETRANGEMAX, 0, 0));
        SendMessageW(h, TBM_SETPOS, TRUE, MulDiv(std::clamp<LONG>(GET_X_LPARAM(lp) - bar.left, 0, wide), most, wide));
        if (h == g_volume) Moved(h);
        return 0;
    }
    case WM_LBUTTONUP:                    // a song is not heard while the time is dragged: only where it is left
        if (GetCapture() != h) return 0;
        ReleaseCapture();
        if (h == g_time) Moved(h);
        Place();
        return 0;
    case WM_CAPTURECHANGED: case WM_MOUSELEAVE:
        InvalidateRect(h, nullptr, FALSE);
        return 0;
    case WM_MOUSEWHEEL:
        return SendMessageW(g_wnd, msg, wp, lp);
    }
    return DefSubclassProc(h, msg, wp, lp);
}

// ---------------------------------------------------------------- The rest
static HWND MakeBar(int name, int page) {
    const HWND h = CreateWindowExW(0, TRACKBAR_CLASSW, Text(name).c_str(), WS_CHILD | WS_VISIBLE | TBS_NOTICKS, 0, 0, 0, 0, g_wnd, nullptr, nullptr, nullptr);
    SendMessageW(h, TBM_SETRANGEMAX, FALSE, 100);
    SendMessageW(h, TBM_SETLINESIZE, 0, kStep);
    SendMessageW(h, TBM_SETPAGESIZE, 0, page);
    SetWindowSubclass(h, BarProc, 1, 0);
    return h;
}
static void Glyph(HDC dc, HFONT font, const wchar_t* glyph, RECT r) {
    SelectObject(dc, font);
    DrawTextW(dc, glyph, 1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_NOCLIP);
}
static LRESULT DrawPart(const NMCUSTOMDRAW& d) {
    if (d.dwDrawStage != CDDS_ITEMPREPAINT) return CDRF_NOTIFYITEMDRAW;
    const HWND bar = d.hdr.hwndFrom;
    RECT r = d.rc;
    const bool dots = bar == g_dots, mode = d.dwItemSpec == IDS_SHUFFLE || d.dwItemSpec == IDS_REPEAT;
    Light(d.hdc, r, d.uItemState & CDIS_CHECKED ? LISS_SELECTED : d.uItemState & CDIS_HOT && !dots ? LISS_HOT : 0);
    if (mode && !(d.uItemState & CDIS_CHECKED) && !HighContrast()) SetTextColor(d.hdc, SoftColour());
    if (d.uItemState & CDIS_DISABLED || !IsWindowEnabled(bar)) SetTextColor(d.hdc, FaintColour());
    if (dots) Glyph(d.hdc, g_small, d.dwItemSpec == static_cast<DWORD_PTR>(kDots + g_now->at) || d.uItemState & CDIS_HOT ? L"\uEA3B" : L"\uEA3A", r);
    else if (bar == g_mute) Glyph(d.hdc, g_glyphs, g_now->mute || (g_now->sound && !g_now->volume) ? L"\uE74F" : g_now->volume < 34 ? L"\uE993" : g_now->volume < 67 ? L"\uE994" : L"\uE995", r);
    else if (mode) Glyph(d.hdc, g_glyphs, d.dwItemSpec == IDS_SHUFFLE ? L"\uE8B1" : g_now->repeat == ONE ? L"\uE8ED" : L"\uE8EE", r);
    else if (bar == g_keys) Glyph(d.hdc, g_glyphs, d.dwItemSpec == IDS_PLAY ? g_now->playing ? L"\uE769" : L"\uE768" :
                                  d.dwItemSpec == IDS_NEXT ? Jumps() ? L"\uEB9D" : L"\uE893" : Jumps() ? L"\uEB9E" : L"\uE892", r);
    else {                                // the art, the title and the artist
        InflateRect(&r, -Px(4), -Px(4));
        BITMAP art = {};
        GetObjectW(g_now->art, sizeof art, &art);
        if (g_now->art) {
            const HDC from = CreateCompatibleDC(d.hdc);
            const HGDIOBJ was = SelectObject(from, g_now->art);
            GdiAlphaBlend(d.hdc, r.left, r.top, art.bmWidth, art.bmHeight, from, 0, 0, art.bmWidth, art.bmHeight, {AC_SRC_OVER, 0, 255, AC_SRC_ALPHA});
            SelectObject(from, was);
            DeleteDC(from);
        } else {
            art.bmWidth = r.bottom - r.top;
            Glyph(d.hdc, g_glyphs, L"\uE8D6", {r.left, r.top, r.left + art.bmWidth, r.bottom});
        }
        r.left += art.bmWidth + Px(10);
        const UINT how = DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS;
        const std::wstring& under = g_now->artist.empty() ? g_now->app : g_now->artist;        // without a title, the program is the title
        const bool two = !g_now->title.empty();
        RECT up = r, down = r;
        if (two) up.bottom = down.top = (r.top + r.bottom) / 2;
        SelectObject(d.hdc, g_bold);
        DrawTextW(d.hdc, (two ? g_now->title : under).c_str(), -1, &up, how | (two ? DT_BOTTOM : DT_VCENTER));
        if (!HighContrast()) SetTextColor(d.hdc, SoftColour());
        SelectObject(d.hdc, g_font);
        if (two) DrawTextW(d.hdc, under.c_str(), -1, &down, how | DT_TOP);
    }
    return CDRF_SKIPDEFAULT;
}

static void Order() {                     // just over the drawer: it may be behind the windows, and under its list of downloads
    const HWND drawer = GetWindow(g_wnd, GW_OWNER);
    const bool top = GetWindowLongW(drawer, GWL_EXSTYLE) & WS_EX_TOPMOST;
    if (top) SetWindowPos(g_wnd, HWND_TOPMOST, 0, 0, 0, 0, kOrderOnly);
    HWND above = GetWindow(drawer, GW_HWNDPREV);
    if (above == g_wnd) above = GetWindow(g_wnd, GW_HWNDPREV);
    SetWindowPos(g_wnd, above ? above : HWND_TOP, 0, 0, 0, 0, kOrderOnly);
}
static int Wide(HFONT font, const std::wstring& text) {
    const HDC dc = GetDC(g_wnd);
    const HGDIOBJ was = SelectObject(dc, font);
    SIZE size = {};
    GetTextExtentPoint32W(dc, text.c_str(), static_cast<int>(text.size()), &size);
    SelectObject(dc, was);
    ReleaseDC(g_wnd, dc);
    return size.cx;
}
// As small as what it says, and in the middle of the drawer. What is at both sides of the buttons is always as wide, for them to be in the
// middle too: they do not move from under the pointer when the song changes
static void Place() {
    const LONG gap = g_place.top - [] { MONITORINFO mi = {}; mi.cbSize = sizeof mi; GetMonitorInfoW(MonitorFromRect(&g_place, MONITOR_DEFAULTTONEAREST), &mi); return mi.rcMonitor.top; }();
    const int pad = Px(kPad), side = Px(kSide), height = side + 2 * pad, room = g_place.right - g_place.left - 2 * (pad + Px(kGap) + Px(kInset)), art = side + Px(10);
    const bool line = Length() > 0, several = g_now->count > 1;
    const int keys = g_now->shuffles || g_now->repeats ? 5 : 3;
    const std::wstring& under = g_now->artist.empty() ? g_now->app : g_now->artist;
    const int text = std::max(Wide(g_bold, g_now->title.empty() ? under : g_now->title), Wide(g_font, under)) + Px(1);
    g_beside = Wide(g_font, Clock(Length())) + Px(8);
    int middle = line ? Px(kBar) + 2 * g_beside : keys * Px(kKey);
    const int wing = std::clamp(art + text, art + Px(kLeast), std::max(art + Px(kLeast), std::min(art + Px(kMost), (room - middle) / 2)));
    middle = std::min(middle, room - 2 * wing);
    const int width = middle + 2 * (wing + Px(kGap) + pad), left = (width - middle) / 2;
    const auto put = [](HWND h, int x, int y, int w, int high, bool seen = true) {
        SetWindowPos(h, nullptr, x, y, w, high, SWP_NOZORDER | SWP_NOACTIVATE | (seen ? SWP_SHOWWINDOW : SWP_HIDEWINDOW));
    };
    const auto size = [](HWND bar, int w, int h) { SendMessageW(bar, TB_SETBUTTONSIZE, 0, MAKELPARAM(w, h)); };
    const int key = Px(kKey), high = side - Px(kLine), top = line ? pad : (height - high) / 2;
    size(g_title, wing + Px(8), side + Px(8));
    put(g_title, pad - Px(4), pad - Px(4), wing + Px(8), side + Px(8));
    size(g_keys, key, high);
    for (const int id : {IDS_SHUFFLE, IDS_REPEAT}) SendMessageW(g_keys, TB_HIDEBUTTON, id, keys == 3);
    put(g_keys, (width - keys * key) / 2, top, keys * key, high);
    put(g_time, left, pad + high, middle, side - high, line);
    // The volume, at the right. If there are dots, over them
    const int icon = Px(28), bar = wing - icon, dot = Px(16), up = several ? pad : (height - high) / 2;
    size(g_mute, icon, high);
    put(g_mute, width - pad - wing, up, icon, high);
    put(g_volume, width - pad - bar, up, bar, high);
    size(g_dots, dot, side - high);
    put(g_dots, width - pad - (wing + g_now->count * dot) / 2, pad + high, g_now->count * dot, side - high, several);
    SetWindowPos(g_wnd, nullptr, (g_place.left + g_place.right - width) / 2, g_place.bottom + gap, width, height, SWP_NOZORDER | SWP_NOACTIVATE);
}
void Follow() {
    RECT r;
    if (!g_wnd || !GetWindowRect(GetWindow(g_wnd, GW_OWNER), &r) || EqualRect(&r, &g_place)) return;
    g_place = r;
    if (g_now) Place();
}
static void ShowModes() {
    Name(g_keys, IDS_REPEAT, Text(g_now->repeat == ONE ? IDS_REPEATONE : IDS_REPEAT));
    SendMessageW(g_keys, TB_ENABLEBUTTON, IDS_SHUFFLE, g_now->shuffles);
    SendMessageW(g_keys, TB_ENABLEBUTTON, IDS_REPEAT, g_now->repeats);
    SendMessageW(g_keys, TB_CHECKBUTTON, IDS_SHUFFLE, g_now->shuffled);
    SendMessageW(g_keys, TB_CHECKBUTTON, IDS_REPEAT, g_now->repeat != NOTHING);
}
static void Show(std::unique_ptr<Now> now) {
    if (now->same && g_now) {
        now->title.swap(g_now->title);
        now->artist.swap(g_now->artist);
        std::swap(now->art, g_now->art);
    }
    const int had = g_now ? g_now->count : 0;
    g_now = std::move(now);
    if (!g_now->count) { ShowWindow(g_wnd, SW_HIDE); KillTimer(g_wnd, 1); return; }
    const std::wstring& title = g_now->title.empty() ? g_now->app : g_now->title;
    SetWindowTextW(g_wnd, title.c_str());
    Name(g_title, IDS_PLAYING, g_now->artist.empty() ? title : title + L" \u00B7 " + g_now->artist);
    const bool jumps = Jumps();
    Name(g_keys, IDS_PREVIOUS, Text(jumps ? IDS_BACK : IDS_PREVIOUS));
    Name(g_keys, IDS_PLAY, Text(g_now->playing ? IDS_PAUSE : IDS_PLAY));
    Name(g_keys, IDS_NEXT, Text(jumps ? IDS_AHEAD : IDS_NEXT));
    Name(g_mute, IDS_MUTE, Text(g_now->mute ? IDS_UNMUTE : IDS_MUTE));
    SendMessageW(g_keys, TB_ENABLEBUTTON, IDS_PREVIOUS, jumps || g_now->previous);
    SendMessageW(g_keys, TB_ENABLEBUTTON, IDS_PLAY, g_now->able);
    SendMessageW(g_keys, TB_ENABLEBUTTON, IDS_NEXT, jumps || g_now->next);
    ShowModes();
    for (int i = had; i > g_now->count; i--) SendMessageW(g_dots, TB_DELETEBUTTON, i - 1, 0);
    for (int i = had; i < g_now->count; i++) {
        AddButton(g_dots, IDS_OTHER, TBSTATE_ENABLED, BTNS_BUTTON);
        SendMessageW(g_dots, TB_SETCMDID, i, kDots + i);
        wchar_t text[64];
        wsprintfW(text, Text(IDS_OTHER).c_str(), i + 1);
        Name(g_dots, kDots + i, text);
    }
    if (GetCapture() != g_time) SendMessageW(g_time, TBM_SETRANGEMAX, FALSE, static_cast<LPARAM>(std::max(1LL, Length() / kSecond)));
    if (GetCapture() != g_volume) SendMessageW(g_volume, TBM_SETPOS, FALSE, g_now->volume);
    SendMessageW(g_volume, TBM_SETLINESIZE, 0, std::max(kStep, g_now->step));
    EnableWindow(g_time, g_now->seek);
    EnableWindow(g_mute, g_now->sound);
    EnableWindow(g_volume, g_now->sound);
    Tick();
    if (GetCapture() != g_time && GetCapture() != g_volume) Place();         // else a bar would change under the pointer that drags it
    if (IsWindowVisible(g_wnd)) { RedrawWindow(g_wnd, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN); return; }
    // Complete and painted before it is seen
    Cloak(g_wnd, TRUE);
    Order();
    ShowWindow(g_wnd, SW_SHOWNOACTIVATE);
    RedrawWindow(g_wnd, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN | RDW_UPDATENOW);
    GdiFlush();
    Cloak(g_wnd, FALSE);
}

static LRESULT CALLBACK WndProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_NCACTIVATE:                   // glass is only for active windows, and this one is not
        return DefWindowProcW(h, msg, TRUE, lp);
    case WM_ERASEBKGND: {
        RECT r;
        GetClientRect(h, &r);
        Fill(reinterpret_cast<HDC>(wp), r, BackColour());
        return 1;
    }
    case WM_NOW:
        Show(std::unique_ptr<Now>(reinterpret_cast<Now*>(lp)));
        return 0;
    case WM_TIMER:
        Tick();
        return 0;
    case WM_NOTIFY:
        if (reinterpret_cast<NMHDR*>(lp)->code == NM_CUSTOMDRAW && reinterpret_cast<NMHDR*>(lp)->hwndFrom != g_time &&
            reinterpret_cast<NMHDR*>(lp)->hwndFrom != g_volume) return DrawPart(*reinterpret_cast<NMCUSTOMDRAW*>(lp));
        break;
    case WM_HSCROLL:                      // with the keys, or by a screen reader
        if (LOWORD(wp) != TB_ENDTRACK) Moved(reinterpret_cast<HWND>(lp));
        return 0;
    case WM_MOUSEWHEEL: {                 // around the volume
        static int rest;                  // some wheels turn by less than a step
        POINT p = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        RECT r;
        GetWindowRect(g_mute, &r);
        if (!g_now->sound || p.x < r.left) return 0;
        rest += GET_WHEEL_DELTA_WPARAM(wp) * std::max(kStep, g_now->step);
        const int by = rest / (WHEEL_DELTA * g_now->step) * g_now->step;
        rest -= by * WHEEL_DELTA;
        if (by) SetVolume(g_now->volume + by);
        return 0;
    }
    case WM_CONTEXTMENU: {                // not to see that program here any more. The settings bring it back
        wchar_t text[300];
        const std::wstring program = g_now->id, name = g_now->app;           // another may come while the menu is open
        POINT p = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        if (lp == -1) { RECT r; GetWindowRect(g_title, &r); p = {r.left, r.bottom}; }             // with the keys
        const HMENU menu = CreatePopupMenu();
        wnsprintfW(text, ARRAYSIZE(text), Text(IDS_HIDE).c_str(), name.c_str());
        AppendMenuW(menu, 0, 1, text);
        ColourMenus();
        SetForegroundWindow(GetWindow(h, GW_OWNER));
        if (TrackPopupMenu(menu, TPM_RETURNCMD | TPM_NONOTIFY | TPM_RIGHTBUTTON, p.x, p.y, 0, h, nullptr)) {
            RegSetKeyValueW(HKEY_CURRENT_USER, kSilentKey, program.c_str(), REG_SZ, name.c_str(), static_cast<DWORD>((name.size() + 1) * sizeof(wchar_t)));
            Do(PICK, -1);
        }
        DestroyMenu(menu);
        return 0;
    }
    case WM_COMMAND: {
        const int id = LOWORD(wp);
        if (id >= kDots) Do(PICK, id - kDots);
        else if (id == IDS_PLAY) Do(TOGGLE);
        else if (id == IDS_MUTE) {
            g_now->mute = !g_now->mute;
            Do(MUTE, g_now->mute);
            Name(g_mute, IDS_MUTE, Text(g_now->mute ? IDS_UNMUTE : IDS_MUTE));
            InvalidateRect(g_mute, nullptr, FALSE);
            InvalidateRect(g_volume, nullptr, FALSE);
        } else if (id == IDS_SHUFFLE || id == IDS_REPEAT) {   // seen at once, and not when the program answers
            if (id == IDS_SHUFFLE) Do(SHUFFLE, g_now->shuffled = !g_now->shuffled);
            else Do(REPEAT, g_now->repeat = g_now->repeat == NOTHING ? ALL : g_now->repeat == ALL ? ONE : NOTHING);
            ShowModes();
        } else if (id == IDS_PLAYING) {   // the drawer closes as when something is opened
            Do(SHOW);
            PostMessageW(GetWindow(h, GW_OWNER), WM_CLOSE, 0, 0);
        } else if (Jumps()) {
            Seek(Position() + (id == IDS_NEXT ? 10 : -10) * kSecond);
            Tick();
        } else Do(id == IDS_NEXT ? NEXT : PREVIOUS);
        return 0;
    }
    }
    return DefWindowProcW(h, msg, wp, lp);
}

void Open(HWND drawer) {
    if (g_wnd) { Order(); return; }
    const HINSTANCE inst = GetModuleHandleW(nullptr);
    RECT r;
    GetWindowRect(drawer, &r);
    WNDCLASSW wc = {};
    wc.lpfnWndProc = WndProc; wc.hInstance = inst; wc.lpszClassName = APP L".Player"; wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    RegisterClassW(&wc);
    g_wnd = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, wc.lpszClassName, Text(IDS_PLAYING).c_str(), WS_POPUP | WS_CLIPCHILDREN,
                            r.left, r.top, 1, 1, drawer, nullptr, inst, nullptr);              // from the first moment in its monitor, for the scale
    if (!g_wnd) return;
    g_place = r;
    SendMessageW(g_wnd, WM_NCACTIVATE, TRUE, 0);
    Glass(g_wnd);
    BufferedPaintInit();
    NONCLIENTMETRICSW m = {};
    m.cbSize = sizeof m;
    SystemParametersInfoForDpi(SPI_GETNONCLIENTMETRICS, sizeof m, &m, 0, GetDpiForWindow(g_wnd));
    g_font = CreateFontIndirectW(&m.lfMessageFont);
    m.lfMessageFont.lfWeight = FW_SEMIBOLD;
    g_bold = CreateFontIndirectW(&m.lfMessageFont);
    for (const auto& [font, size] : {std::pair(&g_glyphs, 16), std::pair(&g_small, 8)})
        *font = GlyphFont(Px(size));
    for (HWND* bar : {&g_title, &g_keys, &g_mute, &g_dots}) *bar = MakeToolbar(g_wnd, TBSTYLE_TOOLTIPS);
    AddButton(g_title, IDS_PLAYING, TBSTATE_ENABLED, BTNS_BUTTON);
    for (const int id : {IDS_SHUFFLE, IDS_PREVIOUS, IDS_PLAY, IDS_NEXT, IDS_REPEAT}) AddButton(g_keys, id, TBSTATE_ENABLED, BTNS_BUTTON);
    AddButton(g_mute, IDS_MUTE, TBSTATE_ENABLED, BTNS_BUTTON);
    g_time = MakeBar(IDS_TIME, 30);
    g_volume = MakeBar(IDS_VOLUME, 20);
    Start(g_wnd, WM_NOW, {Px(kSide), Px(kSide)});
}
void Close() {
    if (!g_wnd) return;
    Stop();
    MSG m;
    while (PeekMessageW(&m, g_wnd, WM_NOW, WM_NOW, PM_REMOVE)) delete reinterpret_cast<Now*>(m.lParam);
    if (GetForegroundWindow() == g_wnd) SetForegroundWindow(GetWindow(g_wnd, GW_OWNER));
    DestroyWindow(g_wnd);
    g_wnd = nullptr;
    g_now.reset();
    for (const HFONT font : {g_font, g_bold, g_glyphs, g_small}) DeleteObject(font);
    BufferedPaintUnInit();
}
static bool Go(int from, int step) {      // to the next one that can be used
    const HWND all[] = {g_title, g_keys, g_time, g_mute, g_volume, g_dots};
    for (int i = from + step; i >= 0 && i < static_cast<int>(ARRAYSIZE(all)); i += step)
        if (IsWindowVisible(all[i]) && IsWindowEnabled(all[i])) { SetFocus(all[i]); return true; }
    return false;
}
bool Focus() { return IsWindowVisible(g_wnd) && Go(-1, 1); }
bool Mine(const MSG& m) {
    if (!g_wnd || (m.hwnd != g_wnd && !IsChild(g_wnd, m.hwnd))) return false;
    const HWND drawer = GetWindow(g_wnd, GW_OWNER), all[] = {g_title, g_keys, g_time, g_mute, g_volume, g_dots};
    if (m.message == WM_KEYDOWN && m.wParam == VK_ESCAPE) PostMessageW(drawer, WM_CLOSE, 0, 0);
    else if (m.message == WM_KEYDOWN && m.wParam == VK_TAB) {
        if (!Go(static_cast<int>(std::find(all, all + ARRAYSIZE(all), m.hwnd) - all), GetKeyState(VK_SHIFT) < 0 ? -1 : 1)) SetFocus(drawer);
    } else {
        TranslateMessage(&m);
        DispatchMessageW(&m);
    }
    return true;
}
}
