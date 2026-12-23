// What is playing, in a strip under the drawer and as wide as it: the art, the title, the buttons, the time and the volume of that program.
#pragma once
#include <windows.h>

namespace Player {
inline HWND g_wnd;                        // while the drawer is used. It is only seen if something plays or is paused
void Open(HWND drawer);                   // or, if it is open, back in its place over the windows
void Close();
void Follow();                            // the drawer may have moved
bool Focus();                             // to the first of its buttons. false: it is not seen
bool Mine(const MSG& m);                  // it was for the strip, and it is done
}
