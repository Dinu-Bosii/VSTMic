# VSTMic

[![Build](https://github.com/Dinu-Bosii/VSTMic/actions/workflows/windows.yml/badge.svg)](https://github.com/Dinu-Bosii/VSTMic/actions/workflows/windows.yml)
[![License: MIT](https://img.shields.io/badge/License-MIT-blue.svg)](LICENSE)

Real-time Windows 11 x64 microphone processor with a native WinUI 3 interface, built-in EQ/compression, and isolated VST3 plugin hosting.

![VSTMic settings window](assets/screenshot.png)

## Quick start

Download `VSTMic-Setup-x64.exe` (installer, no admin required) or `VSTMic-windows-x64.zip` (portable) from [Releases](https://github.com/Dinu-Bosii/VSTMic/releases).

VSTMic requires the x64 **Windows App Runtime 1.7** and **Visual C++ x64** runtime:

```powershell
winget install Microsoft.WindowsAppRuntime.1.7 Microsoft.VCRedist.2015+.x64
```

1. Launch `VSTMic.exe` (or `VSTMic.exe --background` for tray-only startup).
2. Select your microphone as **Input** and a playback destination as **Output**:
   - **Calls, streaming, or recording:** select a virtual audio cable (e.g. VB-Audio Virtual Cable) or loopback playback device as Output, then pick its matching recording device in your receiving app. VSTMic does not install a virtual microphone.
   - **Monitoring:** select headphones as Output. Avoid speakers near the microphone to prevent feedback.
3. Speak into the microphone and check the input and output meters.

## Key behaviors

- **Isolated VST3 workers:** Each VST3 plugin runs in its own `VSTMic.Plugin.exe` process. If a plugin crashes or stalls, VSTMic bypasses only that stage, keeps the microphone and remaining effects running, and reloads the plugin with its saved state in the background.
- **Live edits and autosave:** Gain sliders (double-click to reset to 0 dB) and built-in effect parameters update live without restarting audio. Click a built-in effect row to show or hide its controls. Valid edits save automatically to `VSTMic.json` next to the executable; per-instance VST3 snapshots are stored in `PluginState` with `.bin.bak` rollback.
- **Tray and window lifecycle:** Clicking the caption minimize button hides VSTMic to the tray while audio keeps running. Closing the main window quits the app and releases audio devices. Right-click the tray icon for quick controls, sign-in startup, optional session global shortcuts (`Ctrl+Alt+Shift+M/B/V`), and **Audio diagnostics** (shareable report without device names, paths, or audio).
- **Device recovery:** VSTMic watches Windows device changes, preserves mute/bypass state across disconnects and sleep/resume, and never silently substitutes a different microphone.
- **Preview mode:** Quit VSTMic and run `VSTMic.exe --preview` to inspect the UI without opening audio devices or saving edits.

## Build and test

Requires Git, CMake 3.28+, and Visual Studio 2022 Build Tools (Desktop development with C++ and Windows SDK). Quit VSTMic before rebuilding.

```powershell
cmake --preset windows
cmake --build --preset release
ctest --preset release
```

To reuse an existing Steinberg VST3 SDK checkout, pass `-DFETCHCONTENT_SOURCE_DIR_STEINBERG=C:/path/to/vst3sdk` to `cmake --preset windows`.

To create a portable archive (`build/VSTMic-windows-x64.zip`) with clean defaults:

```powershell
./scripts/package.ps1
```

## Documentation

- [Architecture](docs/architecture.md) — process model, audio timing, and IPC protocol
- [Requirements](docs/requirements.md) — product goals and roadmap
- [Testing](docs/testing.md) — automated tests, offline soak, and hardware checks
- [Reliability audit](docs/reliability.md) — dated synthetic and hardware verification results

## Acknowledgements

Developed with OpenAI Codex and Google Antigravity.

## License

[MIT License](LICENSE). Third-party dependencies and plugins retain their own licenses.
