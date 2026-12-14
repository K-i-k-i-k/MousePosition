# Teardown

Two parts: what the **original** `MousePosition_1_.exe` was, and how this repo's rebuild works.

## 1. The original exe

| | |
|---|---|
| Format | PE32+ (x86-64), Windows GUI subsystem |
| Size | 79,872 bytes, 7 sections (`.text .rdata .buildid .data .pdata .tls .reloc`) |
| Toolchain | mingw-w64 C runtime (strings like "Mingw-w64 runtime failure"), linker version 14.0 |
| Language / UI | plain Win32 API, no framework, no .NET, no Qt |
| Resources | **none**: no icon, no manifest, no version info (hence the generic icon) |
| Imports | `USER32` (32 funcs), `GDI32` (12), `ADVAPI32` (5 registry funcs), `SHELL32` (`Shell_NotifyIconW` only), `KERNEL32`, UCRT `api-ms-win-crt-*` |
| Source | not available; recovered from strings, imports and disassembly |

### Behavior recovered from the binary

- **Single instance**: named mutex `MousePosition_SingleInstance`. A second launch finds the window of class
  `MousePosWnd` and posts it a private "show yourself" message (`WM_APP + 2`, 0x8002), then exits.
- **Window**: client area 340 x 190, title `Mouse Position`, style caption + system menu + minimize box,
  `WS_EX_TOPMOST`. Created via `AdjustWindowRectEx` so the client size is exact.
- **Polling**: `SetTimer(id=1, 10 ms)`; each tick calls `GetCursorPos`, compares with the last position and only
  calls `InvalidateRect` when it changed.
- **Painting**: classic double buffering (`CreateCompatibleDC` + `CreateCompatibleBitmap` -> `BitBlt`).
  Dark theme: background RGB(24,24,28), text RGB(210,210,220), label RGB(150,150,160),
  X RGB(80,220,140) green, Y RGB(90,170,255) blue. Fonts: Consolas 40 px bold for X/Y, 16 px for the label.
  Strings: `LIVE MOUSE POSITION (screen pixels)`, `X: %d`, `Y: %d`.
- **Tray**: `Shell_NotifyIconW` icon (stock application icon, `LoadIcon(0x7F00)`), tooltip
  `Mouse Position (click to open)`, callback message `WM_APP + 1` (0x8001). Re-adds itself when Explorer restarts
  (`RegisterWindowMessage("TaskbarCreated")`). Context menu: **Show** (id 0xC9, default item) / **Exit** (id 0xCA).
- **Hide behavior**: minimize (`SC_MINIMIZE` = 0xF020) hides the window and kills the timer, so nothing runs
  while it is in the tray.
- **Startup**: child `BUTTON` checkbox `Run at Windows startup` (control id 0x64) writes
  `HKCU\Software\Microsoft\Windows\CurrentVersion\Run\MousePosition = "<exe path>" --tray`.
  The `--tray` command-line flag (found with `wcsstr`) starts it hidden.

### What the original did *not* have

No icon resource, no multi-monitor logic (it only reads global screen coordinates), no persisted settings other
than the Run key, no background work while hidden.

## 2. The rebuild (this repo)

The original could not be patched cleanly (no resource section, no spare room for a new control or code), so the
app was re-implemented from the recovered behavior in `src/main.c` (single file, ~450 lines) and then extended.
Window class, mutex name and strings were renamed (`MousePosWndV2`, `MousePosition_v2_SingleInstance`) so the new
build never collides with an old copy; at startup it asks any old instance to exit.

### Changes versus the original

| Feature | How it works |
|---|---|
| Icon | `assets/app.ico` (16-256 px PNG-in-ICO) compiled in by `windres` as resource 1; used for exe, window, tray |
| Opens on 2nd monitor | `EnumDisplayMonitors` -> first monitor without `MONITORINFOF_PRIMARY`; window is centered in its work area before first show (and re-centered right after) |
| Refresh this monitor | New checkbox, id 0x65, saved to `HKCU\Software\MousePosition\RefreshThisMonitor`. When on: `WM_MOVING` clamps the window to the 2nd monitor, and `pollCursor` only accepts positions where `MonitorFromPoint(p)` is a **non-primary** monitor (2nd, 3rd, 4th ...). Otherwise it shows a "paused" message |
| Minimize = fully hidden | `SC_MINIMIZE`, `WM_CLOSE` and `WM_SIZE(SIZE_MINIMIZED)` (Win+D) all call `hideToTray()` |
| Keeps working while hidden | `ghostOn()`: instead of `SW_HIDE` leaving nothing alive, the window gets `WS_EX_LAYERED|TRANSPARENT|NOACTIVATE|TOOLWINDOW`, alpha 1/255, a 1x1 window region, and is parked at the 2nd monitor's corner. It is still a shown window, the 20 ms timer never stops, and `g_shown` stays current. `ghostOff()` reverses all of it on Show |
| Only Exit quits | tray menu -> Exit calls `DestroyWindow`; the timer is killed only in `WM_DESTROY` |

### Code map (`src/main.c`)

```
monitor helpers   enumProc, getTargetMonitor, getMonRect, centerOnMonitor, clampToMonitor, pointOnTarget
settings          startupEnabled/setStartup (Run key), load/saveLockSetting (app key)
tray              trayAdd / trayRemove
tracking          timerInterval, startTimer, pollCursor
visibility        showMain, ghostOn/ghostOff, hideToTray, enterMini/exitMini (legacy compact mode, now unused)
painting          paint()  - double-buffered
wndProc           WM_CREATE, WM_PAINT, WM_TIMER, WM_COMMAND, WM_TRAY, WM_MOVING, WM_SIZE, WM_SYSCOMMAND ...
wWinMain          mutex + old-instance shutdown, class registration, window creation, message loop
```

### Known limits

- "2nd monitor" means the first monitor Windows does not flag as primary, not "the monitor to the right".
- The app is DPI-unaware (like the original), so Windows may bitmap-scale it on high-DPI displays.
- The exe is not code-signed, so SmartScreen may warn on first run.
- `enterMini`/`exitMini` are leftovers from an earlier iteration and can be deleted.
