# Mouse Position

<img src="assets/icon.png" width="96" align="right" alt="icon">

A tiny Windows tray app that shows the live mouse position (screen pixels),
with multi-monitor support.

## Features

- Live `X` / `Y` readout, updated every 10 ms, double-buffered (no flicker)
- Dark UI, always on top, single instance
- Lives in the system tray (left-click = open, right-click = Show / Exit)
- **Run at Windows startup** checkbox (starts hidden in the tray with `--tray`)
- **Opens on the 2nd monitor** (first non-primary monitor), centered; falls back to the primary if there is only one
- **Refresh this monitor** checkbox (saved between runs):
  - the window is pinned to the 2nd monitor and cannot be dragged off it
  - X/Y only update while the cursor is on monitor 2, 3, 4 ... (the 1st / primary monitor is excluded)
- **Minimize / X / Win+D hide the app completely**, but it keeps running: hidden mode is an invisible,
  click-through, 1-pixel window on the 2nd monitor with the tracking timer still ticking.
  Quit only through the tray menu -> Exit.

## Build

Needs `mingw-w64` (any Linux/macOS box, or MSYS2 on Windows).

```sh
sudo apt install gcc-mingw-w64-x86-64
make            # -> MousePosition.exe  (~80 KB, static, no runtime needed)
```

GitHub Actions builds it on every push; tag `v*` to attach the exe to a release.

## Settings

| Where | Key | Meaning |
|---|---|---|
| `HKCU\Software\MousePosition` | `RefreshThisMonitor` (DWORD) | state of the "Refresh this monitor" checkbox |
| `HKCU\Software\Microsoft\Windows\CurrentVersion\Run` | `MousePosition` | set when "Run at Windows startup" is ticked; value is `"<exe path>" --tray` |

## Repo layout

```
src/main.c        whole app (~450 lines of Win32 C)
src/app.rc        icon + version resource
assets/app.ico    multi-size icon (16-256 px), built from assets/icon.png
docs/TEARDOWN.md  how the original exe was taken apart and how this one works
```

See [docs/TEARDOWN.md](docs/TEARDOWN.md) for the teardown.

## License

[Creative Commons Attribution 4.0 International (CC BY 4.0)](https://creativecommons.org/licenses/by/4.0/) -
full text in [LICENSE](LICENSE). You may share and adapt this work, including commercially, as long as you give
appropriate credit, link to the license, and indicate if you made changes.
