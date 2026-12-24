#pragma once
#include <windows.h>
#include <string>

// What a folder has, in a list that drops from the drawer: the last downloads or screenshots, from a button, or one of its folders
namespace Downloads {
enum Kind { FILES, SHOTS, FOLDER };
inline HWND g_wnd;                        // while it is open
void Open(HWND bar, UINT button, std::wstring folder, Kind kind, LONG x = 0);  // the folder, with a final backslash. FOLDER: under its icon, at x
void Close();
bool Loose();                             // that of a folder goes when the pointer goes, unless something is being done in it
const std::wstring& Where();              // the folder that was opened
std::wstring Pointed();                   // the file that has the light, for a quick look, or nothing
void Came(const std::wstring& name);      // a file is being moved to the downloads: for their list it is the last one
void LookForNew(HWND h, UINT msg);        // h gets msg, with TRUE in wParam if something has come since their list was last seen
bool Mine(const MSG& m);                  // a message for it, that the drawer must not take for its own. The keys that it wants are done
}
