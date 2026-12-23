#pragma once
#include <windows.h>
#include <string>

// The last downloads, in a list that drops from a button of the drawer
namespace Downloads {
    inline HWND g_wnd;                    // while it is open
    void Open(HWND bar, UINT button, std::wstring folder);   // the folder, with a final backslash
    void Close();
    void Came(const std::wstring& name);  // a file is being moved there: for the list it is the last one
    bool Mine(const MSG& m);              // a message for it, that the drawer must not take for its own. The keys that it wants are done
}
