# VSTMic

Windows 11 x64 tray utility with selectable WASAPI endpoints and an ordered chain of built-in effects and VST3 modules. New chains include only the built-in high-pass filter, high shelf and compressor. Use **+ Add effect** to choose VST3 modules. Existing explicit chains are preserved. Legacy files without a chain import built-in settings only.

See the [reliability audit](AUDIT.md).

## Start the tray app

Pause previous host and any other host sending to the same cable. Double-click **build/windows/bin/Release/VSTMic.exe** or run the following from the project directory in PowerShell.

    .\build\windows\bin\Release\VSTMic.exe

This starts live processing. Select **CABLE Output (VB-Audio Virtual Cable)** as the mic in the receiving app. Keep all four VSTMic executables, VSTMic.json and Microsoft.WindowsAppRuntime.Bootstrap.dll together. The settings window uses the x64 Windows App Runtime 1.7.

Left-click the tray microphone or run VSTMic.exe again to open the WinUI settings window. If settings stays unresponsive, opening it again offers to restart just the settings process. Confirming discards unsaved edits. If the tray itself freezes, launch VSTMic.exe again. A confirmed supervisor restart interrupts audio, loses unsaved edits and starts muted. Right-click for quick controls. The menu shows a snapshot of recent peak levels. The tray icon and status bar use green for live audio, blue for startup or testing, amber for a restart, mute or bypass, and red for a disconnected device or engine error. The status bar identifies which device is missing.

- **Mute microphone** silences VSTMic's output. This does not mute other programs sending to the same cable.
- **Bypass all effects** sends dry audio while keeping the effects running. Mute takes precedence.
- **Restart audio and reload settings** restarts the engine and retries unavailable plugins.
- **Quit VSTMic** removes the icon and closes the engine and workers. Mute and bypass reset on a fresh launch.

Transient engine failures retry with delays up to one minute. Use the tray restart command to retry immediately. The supervisor waits for the selected endpoints and watches for Windows device notifications. Unplugging the mic leaves the tray running. A reconnect should restore routing with the same mute and bypass flags. No startup registration or change to Windows audio defaults is made.

For tray-only launch use **VSTMic.exe --background**. This option does not register sign-in startup. To preview the window without capturing audio, quit VSTMic first and use **VSTMic.exe --preview**. Preview closes after 30 seconds. Save changes still saves the configuration.

## Adjust the sound

The device sliders adjust live application gain from -60 to +18 dB in half-decibel steps. Zero is unity. Use Save changes to persist the levels. Gain-only changes do not restart an active engine. Positive gain can clip. Windows device volume stays unchanged.

The IN and OUT bars show peaks after the corresponding gain. Each row measures that stage's output every 80 ms. Pending rows have not been applied yet. Moving a row keeps it linked to its running instance until Save changes. Fault indicates an effect bypassed due to a processing failure. Mute silences the output but keeps the input meter working.

Use **… → Open plugin settings** on an active VST3 row to show its native editor. Editor changes are live for the current plugin instance. VSTMic automatically saves the plugin's processor and controller data after edits, on closing its editor, and on normal shutdown after use. This requires the plugin to support the VST3 state interfaces. Each instance has its own binary snapshot in PluginState next to the executable. New snapshots include a checksum. The previous revision is kept as a .bin.bak file and is tried automatically if the primary fails. Keep this folder together with VSTMic.json when moving the app. Adjust settings opens built-in controls with direct numeric entry without spinner popups.

Select an input and output in **Routing**. **Refresh devices** rescans connected endpoints. Changes take effect on Save changes. The tray waits for a missing selection instead of switching devices. Use headphones when testing a physical output to avoid acoustic feedback.

Use **+ Add effect** to search built-in effects and installed VST3 modules, or browse for a .vst3 file. Choosing an effect appends it. Drag the six-dot handle to reorder. Click the round button to enable or bypass the effect. Orange means enabled. The **…** menu also offers settings and removal. An empty chain passes audio through unchanged. Mute and bypass take effect immediately. **Save changes** saves the effect settings and briefly restarts audio. The caption minimize button hides the window in the tray and preserves pending edits. Taskbar minimization keeps the window on the taskbar. Closing the main window quits VSTMic, including the engine. Save changes turns orange when host settings differ from the saved configuration. Plugin editor changes save separately.

The first save migrates legacy settings into **VSTMic.json** next to the executable. It stores input and output endpoint IDs and an ordered chain array. Each entry has a type (highpass, shelf, compressor or vst3), an enabled flag, and either the module path or individual built-in parameters. The following ranges apply to each matching built-in stage.

| Key | Starting value | Accepted values |
| --- | ---: | --- |
| highPassHz | 80 | 0 to 500 Hz, 0 disables |
| shelfHz | 7500 | 1000 to 20000 Hz |
| shelfDb | -3 | -18 to 0 dB, 0 disables |
| thresholdDb | -18 | -60 to 0 dBFS |
| ratio | 3 | 1 to 20, 1 disables compression |
| attackMs | 10 | 0.1 to 200 ms |
| releaseMs | 120 | 5 to 2000 ms |
| makeupDb | 0 | -24 to 18 dB |

Missing keys use defaults. Invalid settings prevent automatic routing. Review the previous configuration offered in the settings window and select **Save changes** to activate it. If no valid backup exists, the window offers defaults. Check output levels after increasing makeup gain. There is no final limiter.

## Build and test

Install Git, CMake 3.28 or later, and Visual Studio 2022 Build Tools with Desktop development with C++ and the Windows SDK. Quit VSTMic before rebuilding. Run from the repository root in PowerShell.

    cmake --preset windows
    cmake --build --preset release
    ctest --preset release

The first configure downloads pinned Windows App SDK and WebView2 metadata packages from NuGet and the Steinberg VST3 SDK into the ignored build tree. To reuse the Steinberg dependency with an existing checkout and its submodules, pass -DFETCHCONTENT_SOURCE_DIR_STEINBERG=C:/path/to/vst3sdk to the configure command. Run `build/windows/bin/Release/dsp_test.exe --soak 60` for one minute of paced synthetic audio through the saved chain using fresh workers. It opens no audio devices, ignores saved plugin snapshots and reports DSP deadlines, bypass counts and playback losses. The duration is in seconds, up to 259200. Silence is allowed because a gate may reject the synthetic input.

CTest runs buffer, pipeline, DSP, settings and worker recovery checks without microphone access or installed plugins.

## Test hardware separately

Quit the tray app first. Run these commands in PowerShell.

    $bin = ".\build\windows\bin\Release"
    $mic = "Example microphone"
    & "$bin\VSTMic.Engine.exe" --list
    & "$bin\VSTMic.Engine.exe" --probe $mic

The probe runs the chain for five seconds and sends silence to the cable. Speak while testing. Check for input and output peaks above zero and no dropped frames, bypasses or underruns. No audio is saved. Use --stress for 30 seconds. A muted mic or quiet room can fail the signal check. Use VSTMic.exe --test for an automatic tray and child-process smoke test with silent output.

For a separate cable check, close calls using CABLE Output first. The following test sends a quiet one-second 997 Hz tone to CABLE Input and measures it on CABLE Output.

    & "$bin\cable_test.exe"

For continuous console routing use --chain instead of --probe. For unprocessed audio use --route. Both transmit live mic audio to the selected output until Ctrl+C.

## Implementation and limits

- **src/ui** contains the native WinUI 3 window, XAML layout and settings editor. CMake generates C++/WinRT bindings and embeds the XAML at build time.
- **src/tray** contains the Win32 supervisor. It monitors the engine's heartbeat, handles device changes, and owns the engine's job object.
- **src/audio** contains shared-mode WASAPI endpoints, scheduling, mono buffering with clock correction and built-in effects. The engine requests 48 kHz stereo float, averages channels and duplicates mono to stereo. Capture reserves dry audio in the playback buffer first. Only timely DSP results replace those samples. Global bypass selects dry samples at render time. The initial queue target is 30 ms. Capture packets and render blocks can have different sizes and counts.
- **src/engine** owns the audio loop and plugin supervision. A missing or unresponsive effect is bypassed, so some audio may be less processed. A late reply is discarded. Workers start in the background. Startup failure, worker exit or a persistent stall triggers independent retries with increasing delays capped at five minutes. Workers share a 10 ms wait budget per DSP packet. VSTMic estimates plugin delay in memory to align bypass and recovery. Compensation supports up to 250 ms per plugin and 500 ms across the chain. Estimates can be unreliable for effects that substantially change the signal.
- **src/plugin** hosts one stereo VST3 effect per worker. The host uses the first audio effect in each module with its most recent saved state when available. Modules must support 64-bit Windows, stereo float processing and 48 kHz. Unsupported modules are bypassed.
- **tests** contains synthetic tests and the opt-in cable check.
- **cmake** pins the SDK. VSTMic uses C++20 with a C++17 compatibility target for the SDK loader.

Automatic sign-in registration remains planned. See [PROJECT.md](PROJECT.md). Reported plugin latency excludes device and queue delays. Buffer counters measure the internal queue only.



