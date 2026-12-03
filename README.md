# Sideswipe

<img src="res/sideswipe.png" width="88" align="right" alt="Sideswipe icon">

**macOS-style touchpad swipes for Windows.** Swipe three fingers to slide between your apps, and two fingers to go back and forward in folders.

One small file (about 145 KB). Nothing to install, around 2 MB of memory, and it does no work at all unless your fingers are on the touchpad.

<p align="center"><img src="docs/swipe.svg" width="720" alt="Three fingers swipe sideways on the touchpad; the app on screen slides away and the next one glides in."></p>

## How to use it

1. **Download** `Sideswipe.exe` from the [latest release](../../releases/latest) and put it anywhere you like.
2. **Turn off Windows' own three-finger swipe** so the two don't fight:
   Settings → Bluetooth & devices → Touchpad → Three-finger gestures → Swipes → **Nothing**
3. **Run it.** The first time, it asks whether to start automatically when you sign in. After that it lives in the system tray, next to the clock.

Then:

- **Three fingers, left or right:** the screen follows your fingers. Let go past halfway, or with a quick flick, and it glides to the next app. Let go early and it springs back.
- **Two fingers, sideways, in a folder:** pull right to go back, left to go forward. An arrow slides in from the edge; when it turns blue, let go.

Too twitchy, or too much travel? Right-click the tray icon and choose **Settings…** to adjust the sensitivity of each gesture. Running `Sideswipe.exe` again while it is already running opens the same window.

<p align="center"><img src="docs/folders.svg" width="720" alt="Two fingers pull sideways in a folder window; an arrow slides in, turns blue, and the folder goes back, then forward."></p>

Windows may show a "Windows protected your PC" notice the first time, because the file is not code-signed. Choose **More info → Run anyway**.

**Requirements:** Windows 10 or 11 and a precision touchpad (most modern laptops have one).

## How switching works

- **Pages like macOS Spaces.** Every maximized (or fullscreen) window is a page of its own. All your smaller windows share a single **Desktop** page, shown together over the wallpaper, so ten small windows don't mean ten swipes.
- **Stable, circular order.** The Desktop comes first, then maximized apps by launch time, and the end wraps round to the start. The order doesn't shuffle as you switch, unlike Alt+Tab.
- **Continuous.** Keep dragging to pass several pages in one gesture, or put your fingers back down mid-glide to grab the strip and change your mind.

## The tray menu

| Item | What it does |
|---|---|
| **Settings…** | Two sliders: how sensitive the three-finger swipe is, and how sensitive the two-finger one is. Higher means less finger travel. Changes apply straight away. |
| **Start at sign-in** | Start Sideswipe automatically when you sign in to Windows. |
| **Two-finger back and forward in folders** | Switch the File Explorer gesture on or off. |
| **Pause** | Ignore all swipes until you un-pause. |
| **Touchpad settings…** | Open the Windows touchpad settings page. |
| **Exit** | Quit Sideswipe. |

## Uninstall

Untick **Start at sign-in**, choose **Exit**, and delete the file. Or run `Sideswipe.exe --uninstall` first, which removes the two small registry entries Sideswipe keeps (the start-at-sign-in entry and its settings under `HKCU\Software\Sideswipe`). Nothing else is ever written to your computer.

## Good to know

- **Landing on the Desktop page minimizes your maximized windows.** That is the only way Windows can show small windows over the wallpaper. Sideswipe remembers which ones it minimized: they keep their pages and come back when you swipe to them. If you quit Sideswipe while on the Desktop page, they simply stay minimized in the taskbar.
- **A small window on top of a maximized app** slides away with that page. When you swipe back it is behind the app again; it lives on the Desktop page.
- **Snapped windows count as small**, so they share the Desktop page.
- **Windows you minimized yourself are skipped**, as are windows on other monitors. The swipe moves through the pages of the monitor that has the focused window.
- **Two-finger swipes also scroll.** Sideswipe can watch the touchpad but not block it, so a folder view wide enough to scroll sideways will scroll a little while you pull.
- **Apps running as administrator** can't be given focus by Sideswipe, a Windows restriction.
- **Touchpads differ.** Manufacturers report finger data slightly differently, so some touchpads may need tweaks. Reports with your laptop model are welcome.

## Tuning

Sensitivity is set in **Settings…**. The rest of the feel comes from a few constants in the source, expressed as fractions of the touchpad's width so they behave the same on different hardware.

| Constant | File | What it does |
|---|---|---|
| `PAD_FRACTION_PER_PAGE` | `src/gesture.h` | How far across the touchpad three fingers travel to move one full page, at the middle sensitivity setting. |
| `FLICK_VELOCITY` | `src/gesture.h` | How fast a release has to be to count as a flick, which switches even after a short swipe. |
| `SPRING_STIFFNESS` | `src/gesture.h` | How quickly the glide settles after you let go. |
| `SWIPE_LEFT_IS_NEXT` | `src/gesture.h` | Set to `0` if left and right feel backwards. |
| `NAV_PAD_FRACTION` | `src/nav.h` | How far two fingers must pull before letting go navigates, at the middle sensitivity setting. |
| `DESKTOP_PAGE` | `src/winlist.h` | Set to `0` to swipe between maximized windows only and leave the rest alone. |
| `SHOW_DESKTOP_BACKDROP` | `src/overlay.h` | Set to `0` for a plain dark backdrop behind the sliding windows. |

## Building from source

Sideswipe is plain C against the Windows API, with no libraries. The build script uses [Zig](https://ziglang.org) as the C compiler, because it is a single download that needs no setup:

```bash
winget install zig.zig
```

```bash
powershell -File build.ps1
```

This builds `dist\Sideswipe.exe` and runs the tests. Pushing a tag such as `v0.1.0` to GitHub builds the same file and attaches it to a release (see `.github/workflows/release.yml`).

## How it works

| File | Job |
|---|---|
| `src/touch.c` | Registers for raw touchpad input and reads each finger's position from the HID reports. |
| `src/gesture.c` | Turns three-finger travel into a position along a strip of pages; picks the resting page from position and speed on release, and glides there with a spring. |
| `src/strip.c` | Groups windows into pages: one per screen-filling window, plus the Desktop page. |
| `src/winlist.c` | Finds the windows on the current monitor, gives a page focus, parks and restores maximized windows. |
| `src/overlay.c` | Covers the work area during a swipe and draws live DWM thumbnails of the two pages in view, over a thumbnail of the desktop. |
| `src/nav.c` | Recognises the two-finger sideways pull. |
| `src/badge.c` | Draws the arrow and sends File Explorer the same back/forward message a mouse's side buttons send. |
| `src/startup.c` | The start-at-sign-in entry and saved settings. |
| `src/settings.c` | The Settings window. |
| `src/main.c` | Hidden window, message loop, tray icon, and a display-synced clock for the glide. |

The real window switch happens the moment you let go, hidden under the overlay; when the glide ends the overlay disappears and the real windows are already in the same spot. `gesture.c`, `strip.c` and `nav.c` make no Windows calls and are covered by `tests/tests.c`.

## Credits

Sideswipe began as a rewrite of [Gestura](https://github.com/h-sidali/gestura) by h-sidali.

## License

MIT. See [LICENSE](LICENSE).
