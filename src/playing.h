// What the programs are playing, as they tell it to Windows. Another thread asks, because a program may take its time to answer.
#pragma once
#include <windows.h>
#include <string>

namespace Playing {
enum { NOTHING, ONE, ALL };               // what is repeated
struct Now {
    int count = 0, at = 0;                // how many programs there are, and which is this one. If none, there is nothing else
    std::wstring id, app, title, artist;  // what Windows calls the program, and its name
    HBITMAP art = nullptr;                // premultiplied
    bool same = false;                    // the title, the artist and the art are those of before, and are not here
    bool playing = false, able = false;   // able: to be paused, or to go on
    bool next = false, previous = false, seek = false, sound = false, mute = false;
    bool shuffles = false, shuffled = false, repeats = false;                // it lets others change that, and how it is
    int repeat = NOTHING;
    LONGLONG start = 0, end = 0, position = 0, told = 0;    // in 100 ns. told: when it was there
    double rate = 1;
    int volume = 0, step = 1;             // 0 to 100, and what it goes by
    Now() = default;
    Now(const Now&) = delete;
    Now& operator=(const Now&) = delete;
    ~Now() { if (art) DeleteObject(art); }
};
enum What { TOGGLE, PREVIOUS, NEXT, SEEK, VOLUME, MUTE, SHOW, PICK, SHUFFLE, REPEAT };
void Start(HWND h, UINT msg, SIZE art);   // at every change h gets msg, with a Now in lParam that is for it to delete. art: the biggest
void Stop();                              // and then there are no more
void Do(What what, LONGLONG value = 0);   // SEEK: where; VOLUME: 0 to 100; MUTE: 0 or 1; PICK: which program, or -1: the list of those that
                                          // are not shown has changed; SHUFFLE: 0 or 1; REPEAT: what
}
