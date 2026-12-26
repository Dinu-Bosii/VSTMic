# VSTMic

[![Build](https://github.com/Dinu-Bosii/VSTMic/actions/workflows/windows.yml/badge.svg)](https://github.com/Dinu-Bosii/VSTMic/actions/workflows/windows.yml)
[![License: MIT](https://img.shields.io/badge/License-MIT-blue.svg)](LICENSE)

Real-time Windows 11 x64 microphone processor with a native WinUI 3 interface, built-in EQ and compression, and isolated VST3 plugin hosting.

![VSTMic settings window](assets/screenshot.png)

## Quick start

Download `VSTMic-Setup-x64.exe` (installer, no admin required) or `VSTMic-windows-x64.zip` (portable) from [Releases](https://github.com/Dinu-Bosii/VSTMic/releases).

VSTMic requires the x64 **Windows App Runtime 1.7** and **Visual C++ x64** runtime:

```powershell
winget install Microsoft.WindowsAppRuntime.1.7 Microsoft.VCRedist.2015+.x64
```

1. Launch `VSTMic.exe` (or `VSTMic.exe --background` for tray-only startup).
2. Select your microphone as **Input** and a playback destination as **Output**.
   - **Calls, streaming, or recording.** Select a virtual audio cable (such as VB-Audio Virtual Cable) or a loopback playback device as **Output**, then pick its matching recording device in your receiving app. VSTMic does not install a virtual microphone.
   - **Monitoring.** Select headphones as **Output**. Keep speakers away from the microphone to prevent feedback.
3. Speak into the microphone and check the input and output meters.

GitHub Releases are currently unsigned. If Windows SmartScreen prompts on `VSTMic-Setup-x64.exe`, select **More info** and then **Run anyway**. If Windows Smart App Control blocks unsigned executables, build VSTMic from source using the commands below.

## Key behaviors

- **Isolated VST3 workers.** Each plugin runs in its own `VSTMic.Plugin.exe` process. If a plugin crashes or stalls, VSTMic bypasses only that stage, keeps the microphone and remaining effects running, and reloads the plugin with its saved state in the background.
- **Live edits and per-stage toggles.** Gain sliders (double-click to reset to 0 dB), built-in effect parameters, and per-stage power toggles update live without restarting audio. Click a built-in row to expand or hide its controls. Toggling an active VST3 stage off bypasses it immediately, drops its latency contribution to zero, and keeps its worker warm for 20 seconds (paused while its editor window is open) before closing it in the background. Stages saved as disabled stay unloaded at startup.
- **Chain management and presets.** Use **+ Add Plugin** to add built-in effects or VST3 plugins, drag handles to reorder rows, and each row's menu to open plugin settings, run **Reset to defaults** (per instance, without affecting duplicate instances of the same plugin), or **Remove**. Use the chain menu to export or import `.vstmic.json` presets with embedded plugin states while keeping your local device selections.
- **Live status bar.** Click `WASAPI / 48 kHz / Stereo` in the bottom right to toggle estimated processing latency, CPU usage, and memory across all VSTMic processes. Hover the readout for a process breakdown.
- **Tray, alerts, and recovery.** Clicking the caption minimize button hides VSTMic to the tray while audio keeps running. Closing the main window quits VSTMic and releases all devices. When a selected input or output device disconnects, VSTMic pauses audio, shows a tray notification that opens Settings when clicked, preserves mute and bypass state, and reconnects when the device returns without switching microphones.
- **Preview mode.** Quit VSTMic and run `VSTMic.exe --preview` to inspect the window without opening audio devices or saving edits.
- **Version check.** Run `VSTMic.exe --version` or `VSTMic.Engine.exe --version` to print the installed version. It also appears in the tray menu, diagnostics report, status-bar tooltip, and Explorer file properties.

## Troubleshooting

- **Windows blocks the installer.** Releases are unsigned. Select **More info** and **Run anyway** on SmartScreen, or build from source if Smart App Control blocks unsigned binaries.
- **Receiving app hears no audio.** VSTMic does not install a virtual microphone. Select a virtual audio cable or loopback playback device as **Output**, then choose its matching recording device in your call or recording app.
- **Plugin shows `Fault` or `Loading`.** Open **Audio diagnostics** from the tray menu to check per-stage bypass counts. VSTMic requires 64-bit Windows VST3 plugins that support 48 kHz stereo float audio. If a plugin moved on disk, use **Locate missing plugin…** from its row menu.
- **Invalid or corrupted settings.** VSTMic preserves the malformed file as `VSTMic.json.invalid` and prompts you to review and save the last valid backup (`VSTMic.json.bak`).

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

- [Architecture](docs/architecture.md), covering the process model, audio timing, and IPC protocol.
- [Requirements](docs/requirements.md), covering product goals and the v1.0 roadmap.
- [Testing](docs/testing.md), covering automated tests, the offline soak, and hardware checks.
- [Reliability audit](docs/reliability.md), covering dated synthetic and hardware verification results.

## Acknowledgements

Developed with OpenAI Codex and Google Antigravity.

## License

[MIT License](LICENSE). Third-party dependencies and plugins retain their own licenses.
