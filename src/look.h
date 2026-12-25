// What the windows of the drawer look like: glass, like the Start menu, with white names, like the desktop. Or the colours of high contrast.
#pragma once
#include "common.h"
#include <commctrl.h>
#include <dwmapi.h>
#include <uxtheme.h>
#include <vsstyle.h>
#include <string>

// Of dwmapi.h, which is older here
enum : DWORD { kDarkFrame = 20, kCorners = 33, kBackdropType = 38 };
enum { kRound = 2 /*DWMWCP_ROUND*/, kNoBackdrop = 1 /*DWMSBT_NONE*/, kMica = 2 /*DWMSBT_MAINWINDOW*/, kAcrylic = 3 /*DWMSBT_TRANSIENTWINDOW*/ };

// What was chosen in the settings, and the colour that it has, or 0
inline DWORD g_glass, g_tint;
inline void ReadLook() {
    g_glass = RegRead(kAppKey, kGlassVal, FROSTED);
    g_tint = RegRead(kAppKey, kTintVal, 0) & 0xFFFFFF;
}
// What GDI paints has no opacity: black is glass, and another colour is added to what is seen through it
inline COLORREF BackColour() { return HighContrast() ? GetSysColor(COLOR_WINDOW) : g_tint; }
inline COLORREF TextColour() { return HighContrast() ? GetSysColor(COLOR_WINDOWTEXT) : RGB(255, 255, 255); }
inline void Glass(HWND h) {
    const bool glass = !HighContrast();
    const MARGINS frame = {glass ? -1 : 0, 0, 0, 0};
    const int backdrop = !glass || g_glass == CLEAR ? kNoBackdrop : g_glass == DARK ? kMica : kAcrylic, corners = kRound;
    const BOOL dark = TRUE;
    DwmExtendFrameIntoClientArea(h, &frame);
    DwmSetWindowAttribute(h, kBackdropType, &backdrop, sizeof backdrop);
    DwmSetWindowAttribute(h, kCorners, &corners, sizeof corners);
    DwmSetWindowAttribute(h, kDarkFrame, &dark, sizeof dark);
}
inline void Cloak(HWND h, BOOL on) { DwmSetWindowAttribute(h, DWMWA_CLOAK, &on, sizeof on); }
inline void Fill(HDC dc, const RECT& r, COLORREF colour) {
    SetDCBrushColor(dc, colour);
    FillRect(dc, &r, static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
}
// The background of a button or a row, with the light that the icons have: 0, LISS_HOT or LISS_SELECTED. Then the colour is that of its text.
inline void Light(HDC dc, const RECT& r, int state) {
    const bool glass = !HighContrast();
    Fill(dc, r, state && !glass ? GetSysColor(COLOR_HIGHLIGHT) : BackColour());
    if (state && glass) {
        const HTHEME look = OpenThemeData(nullptr, L"Desktop::ListView");
        DrawThemeBackground(look, dc, LVP_LISTITEM, state, &r, nullptr);
        CloseThemeData(look);
    }
    SetTextColor(dc, state && !glass ? GetSysColor(COLOR_HIGHLIGHTTEXT) : TextColour());
    SetBkMode(dc, TRANSPARENT);
}
inline COLORREF SoftColour() { return HighContrast() ? GetSysColor(COLOR_WINDOWTEXT) : RGB(160, 160, 160); }
inline COLORREF FaintColour() { return HighContrast() ? GetSysColor(COLOR_GRAYTEXT) : RGB(96, 96, 96); }
inline void AlwaysTip(HWND tips) {        // also when the window is not the active one, as when the mouse opens the drawer
    SetWindowLongW(tips, GWL_STYLE, GetWindowLongW(tips, GWL_STYLE) | TTS_ALWAYSTIP | TTS_NOPREFIX);
}
// A toolbar whose buttons are painted by its parent. tips: TBSTYLE_TOOLTIPS to show their names, or 0.
inline HWND MakeToolbar(HWND parent, DWORD tips) {
    const HWND bar = CreateWindowExW(0, TOOLBARCLASSNAMEW, nullptr, WS_CHILD | WS_VISIBLE | CCS_NODIVIDER | CCS_NORESIZE | CCS_NOPARENTALIGN |
                                     TBSTYLE_FLAT | TBSTYLE_LIST | tips, 0, 0, 0, 0, parent, nullptr, nullptr, nullptr);
    SendMessageW(bar, TB_BUTTONSTRUCTSIZE, sizeof(TBBUTTON), 0);
    SendMessageW(bar, TB_SETEXTENDEDSTYLE, 0, TBSTYLE_EX_MIXEDBUTTONS | TBSTYLE_EX_DOUBLEBUFFER);
    SendMessageW(bar, TB_SETBITMAPSIZE, 0, 0);
    SendMessageW(bar, TB_SETPADDING, 0, 0);                  // else they would not be as small as with small icons
    if (const HWND names = reinterpret_cast<HWND>(SendMessageW(bar, TB_GETTOOLTIPS, 0, 0))) {
        AlwaysTip(names);
        if (Dark()) SetWindowTheme(names, L"DarkMode_Explorer", nullptr);
    }
    return bar;
}
inline void AddButton(HWND bar, int id, BYTE state, BYTE style) {             // its number is that of its name
    wchar_t text[64];
    LoadStringW(nullptr, id, text, 64);
    const TBBUTTON button = {I_IMAGENONE, id, state, style, {}, 0, reinterpret_cast<INT_PTR>(text)};
    SendMessageW(bar, TB_ADDBUTTONSW, 1, reinterpret_cast<LPARAM>(&button));
}
inline void Name(HWND bar, int id, std::wstring text) {      // what its tip and the screen readers say
    TBBUTTONINFOW b = {};
    b.cbSize = sizeof b; b.dwMask = TBIF_TEXT; b.pszText = &text[0];
    SendMessageW(bar, TB_SETBUTTONINFOW, id, reinterpret_cast<LPARAM>(&b));
}
inline HFONT GlyphFont(int size) {
    return CreateFontW(-size, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                       ANTIALIASED_QUALITY, DEFAULT_PITCH, L"Segoe Fluent Icons");
}
