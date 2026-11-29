# FrameLabs 2 Pro

FrameLabs 2 Pro is the Pro branch of the FrameLabs 2 structural sandbox. The web simulation currently retains its JavaScript physics and rendering systems, while the experimental Windows desktop shell hosts the interface through Microsoft Edge WebView2.

## Run in a browser

Serve the repository over HTTP/HTTPS (for example, GitHub Pages or `python -m http.server`) and open `index.html`. Do not use `file://` when testing workers or WebGPU.

## Windows desktop build

The Windows x64 desktop application embeds the existing web interface in a native Win32 window using Microsoft Edge WebView2. The WebView2 Runtime must be installed on the computer.

The GitHub Actions workflow builds a portable ZIP containing `FrameLabs2Pro.exe` and its required `assets/` folder. Extract the ZIP and keep the folder structure intact.

## FLUS — FrameLabs Update Service

FLUS is embedded in `FrameLabs2Pro.exe`; there is no separate updater application. On startup, it checks the latest GitHub Release for this repository. When a newer version is available, the app offers to download it.

Before installation, FLUS verifies the complete portable package with its published SHA-256 checksum. It then starts a temporary copy of the same executable in updater-helper mode, waits for the game to close, stages the new executable and web assets, and restarts the updated application. Existing files are backed up during replacement so the helper can restore them if installation fails.

New Windows releases are published automatically when changes reach `main`, and manually pushed `v*` tags can also publish a release. FLUS uses those GitHub Releases as its update source. Updates replace the application executable and its `assets/` directory; keep saved files outside that directory.

## Native migration

This is an incremental desktop transition, not yet a native C++ physics engine. Simulation calculations still run in JavaScript on the user's hardware. Native computation can be introduced system by system without replacing the web interface.
