<p align="center"><img src="docs/logo.png" width="160" alt="DesktopKangaroo"></p>

# DesktopKangaroo

*[Leer en español](README.es.md)*

An empty Windows 11 desktop, with everything that was on it in a drawer: take the mouse to the top edge of the screen and
your folders, files and shortcuts come down, like an auto-hidden taskbar does at the bottom.

<p align="center"><img src="docs/demo.gif" width="800" alt="The mouse goes to the top edge and a glass drawer opens, with the icons, what a folder has, an image up close, the last downloads and the song that is playing"></p>

**Your files are never moved, renamed or deleted.** Windows hides the icons with its own option, and the drawer is Explorer's
own view of the desktop: opening, dragging, the right-click menu, renaming, copying and deleting work as always. Close the
app and the desktop is as it was, with every icon in its place.

It is a small native program (C++ and Win32, no dependencies) that sleeps until it is needed:

| Drawer | Private memory | CPU |
|---|---|---|
| Closed | 3 MB | 0 % |
| Open | 7 MB | only while something changes |

<sub>Private working set of its two processes (committed memory when closed: 11 MB with one monitor, 25 with two of different scales), on Windows 11 25H2 with an i5-12600KF. It opens in less than 10 ms.</sub>

## Requirements

- Windows 11 24H2 or later, 64-bit (x64).
- **It has only been tested on 25H2 (build 26200).** It should work on 24H2, but nobody has checked.

## Download

Get it from [Releases](https://github.com/SalvaCB-git/DesktopKangaroo/releases):

- **`DesktopKangaroo-x.y.z-setup.exe`**: installer. It does not ask for administrator rights, starts with Windows, and is
  removed from *Settings > Apps > Installed apps*.
- **`DesktopKangaroo-x.y.z-portable.zip`**: extract it anywhere and run `DesktopKangaroo.exe`. It starts with Windows only
  if you tick the box in its settings.

The files have no digital signature, so Windows SmartScreen will show *"Windows protected your PC"* the first time.
If you trust this project, choose *More info > Run anyway*. Otherwise, you can [build it yourself](#building).

## How to use it

- **Open it** with the mouse at the top edge of any monitor, where the desktop itself is in sight. Over a window the edge
  does nothing, so it never gets in the way of tabs or title bars. **Win + Shift + D** opens it anywhere, also over a window.
  So does the edge while you are dragging a file.
- **Over the windows too**, if you choose *Always* in the settings: then the edge also opens it over a maximized window or a
  full-screen video. There it waits until the mouse has been still at the edge for a quarter of a second, and clicks go
  through to the window, so you can still use its tabs and buttons. It does not open while a game holds the mouse.
- **It closes** when the mouse leaves, with Esc, and after opening something. Never during a menu, a rename or a drag.
- **Order**: drag the icons to sort them, without gaps, like those of the taskbar. What is new goes last.
- **Look inside a folder**: rest the mouse on it for a moment and what it has comes down in a list. Click to open something,
  or to go into another folder.
- **Quick look**: choose an image and press Space to see it big. Space or Esc closes it.
- **Pin** (right side): the drawer stays on the desktop, behind the windows. If you had brought it over a window, it stays
  above everything until you press the shortcut again.
- **Downloads** (left side): the last things that came to that folder. Click to open, drag them anywhere, or show five more.
  Just type to look for a name. Drop a file on the button to move it there. A blue dot tells that something new has come.
- **Screenshots** (left side): the last ones, with what they look like.
- **Now playing**: a strip under the drawer with the song or video of any program that tells Windows about it, such as
  Spotify or a browser: previous, pause, next, position, and the volume of that program alone, and shuffle and repeat if it allows them. Click the
  title to go to it. Right-click the strip to stop showing that program.

## Settings

Press the gear in the drawer or the icon in the notification area. Everything applies at once.

| Setting | What it does |
|---|---|
| Start with Windows | Opens with your session |
| With the mouse, at the top edge of the desktop | Turn it off to use only the shortcut |
| Also over the windows, while a file is dragged | The edge opens the drawer over any window, only during that drag |
| Always, over windows and in full screen too | Off by default. The edge opens the drawer whatever is in front, except in games that hide the mouse or keep it to themselves |
| Shortcut | Click it and press another combination with Win, Ctrl or Alt |
| Icons, Glass, Colour | How big the icons are, and how the drawer looks |
| Show the names | Off, the drawer is much smaller, and the name appears when the mouse rests on an icon |
| Show the arrows of the shortcuts | Off by default. It only affects the drawer |
| Show what a folder has when the pointer rests on it | The list under the folder |
| Show what is playing, under it | The strip under the drawer |
| In Spotify, move its own volume bar | Spotify has a volume that Windows does not know. This moves it, in steps of 10 % and with about a second of delay. Off, or if the bar cannot be found, the volume mixer of Windows is used |
| Programs that are not shown | Those that you have hidden from the strip. Choose one to see it again |

The app is in English or Spanish, following the Windows display language.

## If something goes wrong

The app is two programs that watch each other: if the drawer dies, another one opens; if the other one dies, the drawer shows the
icons on the desktop and closes. If both died at once, the icons would come back at your next sign-in, or as soon as you bring
them back yourself: right-click the desktop, *View > Show desktop icons*.

## Updating and uninstalling

Install the new version over the old one; your settings and your order are kept. With the portable version, choose *Exit and
show the desktop icons* in the menu of the icon and extract the new files over the old ones.

To remove it, use *Settings > Apps > Installed apps*. With the portable version, untick *Start with Windows*, exit and delete the folder.

## Known limits

- The edge opens it only in monitors with nothing above them: with one monitor on top of another, use the shortcut in the
  lower one. Programs that move the pointer by themselves do not open it.
- With *Always*, a window that covers the whole screen and puts itself on top of everything when it was already in front may hide
  the edge until you change to another window.
- It holds up to two rows of icons; the rest scrolls.
- If you rename a file from another program while many others change, its icon may go to the last place.
- If your desktop is in a network folder that is not available when the app starts, the order may be lost.
- Do not run it as administrator: what you open from the drawer would run as administrator too.
- The search looks only at the names in the Downloads folder itself, not in the folders inside it.
- Images are shown small, or with Space, only if Windows can make a thumbnail of them.
- The strip shows only what programs tell Windows. All the tabs of a browser share one volume, and the volume appears once
  the program has made a sound.
- If the window of Spotify has not been seen since it started, its bar may not be found until you open it once.
- The right-click menu loads extensions of other programs, as Explorer does. A faulty one can close the drawer, which opens again by itself.

## Privacy

It never connects to the Internet. The order of your icons, by name, and the settings live in `HKCU\Software\DesktopKangaroo`,
and uninstalling deletes them. The portable version leaves that key behind: delete it if you do not come back.

## Building

With MinGW-w64 from [MSYS2](https://www.msys2.org/) (`pacman -S mingw-w64-x86_64-gcc`):

```bat
build.bat
```

`build.bat package` also makes the ZIP and, with [Inno Setup 6](https://jrsoftware.org/isinfo.php), the installer.
Pushing a `v1.2.3` tag makes GitHub Actions build both and publish a release; the tag must match `src/version.h`.

| File | Contents |
|---|---|
| `src/main.cpp` | The resident: the edge, the shortcut, the icon, and keeping the drawer alive |
| `src/drawer.cpp` | The drawer: hosts Explorer's view of the desktop, keeps the order and hides the icons |
| `src/downloads.cpp` | The list of the downloads, of the screenshots and of what a folder has |
| `src/pictures.cpp` | The thumbnails and the quick look |
| `src/player.cpp`, `src/playing.cpp` | The strip of what is playing, and what Windows tells about it |
| `src/settings.cpp` | The settings window, a separate program so that it uses no memory once closed |
| `src/common.h` | Names, messages and settings that they share |
| `installer/setup.iss` | Installer |

`DesktopKangaroo.exe --exit` closes everything and shows the icons again.

## License

[MIT](LICENSE)
