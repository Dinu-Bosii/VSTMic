# VSTMic

VSTMic is a Windows 11 x64 tray app that processes microphone audio in real time. Start with the built-in high-pass filter, high shelf and compressor, or add your own VST3 effects.

VSTMic offers a native Windows alternative to JUCE-based hosts for everyday microphone use. Tray controls, per-effect meters and automatic plugin recovery help keep calls and recordings running without a full audio workstation.

## Choose where to send the audio

VSTMic sends processed audio to a Windows playback device. It doesn't install a virtual microphone.

- **For calls, streaming or recording**, use a virtual audio cable or an audio interface with loopback. Select its playback device as VSTMic's **Output**, then select the corresponding recording device as the microphone in the receiving app.
- **For listening to your processed mic**, select headphones as VSTMic's **Output**. Start at a low volume and avoid speakers near the microphone to prevent feedback.

A virtual cable may label its playback side **Input** and its recording side **Output**. Check the names in Windows sound settings.

## Start the tray app

If you're starting from source, [build VSTMic](#build-and-test) first. The settings window requires the x64 Windows App Runtime 1.7. Keep the four VSTMic executables, `VSTMic.json` and `Microsoft.WindowsAppRuntime.Bootstrap.dll` together.

1. Launch `VSTMic.exe`. From the repository root, run `.\build\windows\bin\Release\VSTMic.exe` in PowerShell. On first launch, audio waits for you to select both devices. Later launches start processing when both saved devices are available.
2. Under **Audio routing**, select your microphone as **Input** and choose the **Output** for your setup. If either shows **Unavailable**, choose a connected device or use **Refresh devices** after connecting it.
3. Wait for **Saving changes…** to clear. Speak into the microphone and check the input and output meters.
4. If you're sending audio to another app, check its microphone meter too. If you hear duplicate audio, check whether another app is sending the same mic to that destination.

## Tray controls and recovery

Left-click the tray chain icon or run VSTMic.exe again to open the WinUI settings window. If settings stays unresponsive, opening it again offers to restart just the settings process. Confirming discards unsaved edits. If the tray itself freezes, launch VSTMic.exe again. A confirmed supervisor restart interrupts audio, loses unsaved edits and starts muted. Right-click for quick controls. The menu shows a snapshot of recent peak levels. The tray icon and status bar use green for live audio, blue for startup or testing, amber for a restart, mute or bypass, and red for a disconnected device or engine error. The status bar identifies which device is missing.

- **Mute microphone** silences VSTMic's output. This does not mute other programs using the same output device.
- **Bypass all effects** sends dry audio while keeping the effects running. Mute takes precedence.
- **Restart audio and reload settings** restarts the engine and retries unavailable plugins.
- **Quit VSTMic** removes the icon and closes the engine and workers. Mute and bypass reset on a fresh launch.

Transient engine failures retry with delays up to one minute. Use the tray restart command to retry immediately. The supervisor waits for the selected endpoints and watches for Windows device notifications. Unplugging the mic leaves the tray running. A reconnect should restore routing with the same mute and bypass flags. VSTMic leaves Windows audio defaults unchanged.

Right-click the tray icon and open **Audio diagnostics**. Reopen the menu to refresh. **Copy diagnostics report** copies the displayed snapshot and, when available, the previous engine session with audio. The report uses chain positions instead of names and excludes audio, paths and device identifiers. Restarting the tray clears its history.

- **Dry fallback frames** count frames played without a ready DSP result. Queue rejections, late results and overflow help explain losses. These counts can overlap. An output underrun means the internal playback buffer ran short.
- **Stage** numbers count from the top of the saved chain, including disabled rows. Each enabled VST3 stage shows alignment delay (48 frames per millisecond) and whether it was measured. This excludes device and queue delays.
- **Offline** includes initial loading and recovery. **No DSP budget** means the shared deadline had already elapsed. **Reply pending** means a worker had not responded in time. **Worker failure** counts failed processing attempts that triggered recovery. Counts are blocks, not seconds or crash counts.

Choose **Start in tray at sign-in** to register the current executable for your Windows account. After moving the folder, use **Update sign-in registration to this copy**. Choose **Remove sign-in registration** to opt out. The option is disabled for an unsupported path or a conflicting startup entry. Windows Startup Apps can override this registration.

For tray-only launch use **VSTMic.exe --background**. This option does not register sign-in startup. To preview the window without capturing audio, quit VSTMic first and use **VSTMic.exe --preview**. Preview closes after 30 seconds. Preview edits are temporary.

## Adjust the sound

The device sliders adjust live application gain from -60 to +18 dB in half-decibel steps. Double-click a slider to reset to zero (unity gain). The segmented meter above each slider shows signal level, with a peak marker held for 800 ms. Hover over the meter for the precise dBFS reading. The orange value below the slider shows gain in dB. Gain-only changes do not restart an active engine. Positive gain can clip. Windows device volume stays unchanged.

The input and output meters show peaks after the corresponding gain. Each row measures that stage's output every 80 ms. Pending rows have not been applied yet. Moving a row keeps it linked to its running instance until the edit saves. Fault indicates an effect bypassed due to a processing failure. Mute silences the output but keeps the input meter working.

Use **… → Open plugin settings** on an active VST3 row to show its native editor. Editor changes are live for the current plugin instance. VSTMic automatically saves the plugin's processor and controller data after edits, on closing its editor, and on normal shutdown after use. This requires the plugin to support the VST3 state interfaces. Each instance has its own binary snapshot in PluginState next to the executable. New snapshots include a checksum. The previous revision is kept as a .bin.bak file and is tried automatically if the primary fails. Keep this folder together with VSTMic.json when moving the app. Adjust settings opens built-in controls with direct numeric entry without spinner popups.

Use **+ Add effect** to search built-in effects and installed VST3 modules, or browse for a .vst3 file. Choosing an effect appends it. Drag the six-dot handle to reorder. Click the round button to enable or bypass the effect. Orange means enabled. The **…** menu also offers settings and removal. An empty chain passes audio through unchanged. Mute and bypass take effect immediately. Use **Rescan plugins** in the picker after installing an effect. For a missing module, choose **Locate missing plugin** on its row and select the same filename to keep the instance ID. The caption minimize button hides the window in the tray and preserves pending edits. Taskbar minimization keeps the window on the taskbar. Closing the main window quits VSTMic, including the engine. Plugin editor changes save separately.

Valid edits save automatically about 700 ms after the last change. The input and output gains and numeric settings for built-in effects update live. Changes to devices, effect order, individual power switches or the set of effects briefly restart audio. If a save fails, correct the problem and select **Retry save**. The device lists refresh automatically after Windows reports a change. VSTMic waits for missing devices instead of switching to a different endpoint.

The tray menu also offers **Refresh audio devices** and **Global shortcuts for this session**. Turn shortcuts on to use Ctrl+Alt+Shift+M for mute, Ctrl+Alt+Shift+B for bypass and Ctrl+Alt+Shift+V to open VSTMic. If any shortcut is taken, the app leaves all three unregistered. They start disabled on each launch.

## Configuration

If an older configuration lacks a signal chain, VSTMic imports its built-in effect values and asks you to choose both devices. Saving writes the new configuration to **VSTMic.json** next to the executable. It stores input and output endpoint IDs and an ordered chain array. Each entry has a type (highpass, shelf, compressor or vst3), an enabled flag, and either the module path or individual built-in parameters. The following ranges apply to each matching built-in stage.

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

Missing keys use defaults. Invalid settings prevent automatic routing. Review the previous configuration offered in the settings window and select **Save recovery** to activate it. If no valid backup exists, the window offers defaults. Check output levels after increasing makeup gain. There is no final limiter.

## Build and test

Install Git, CMake 3.28 or later, and Visual Studio 2022 Build Tools with Desktop development with C++ and the Windows SDK. Quit VSTMic before rebuilding. Run from the repository root in PowerShell.

    cmake --preset windows
    cmake --build --preset release
    ctest --preset release

The first configure downloads pinned Windows App SDK and WebView2 metadata packages from NuGet and the Steinberg VST3 SDK into the ignored build tree. To reuse the Steinberg dependency with an existing checkout and its submodules, pass -DFETCHCONTENT_SOURCE_DIR_STEINBERG=C:/path/to/vst3sdk to the configure command. Run `build/windows/bin/Release/dsp_test.exe --soak 60` for one minute of paced synthetic audio through the saved chain using fresh workers. It opens no audio devices, ignores saved plugin snapshots and reports DSP deadlines, bypass counts and playback losses. The duration is in seconds, up to 259200. Silence is allowed because a gate may reject the synthetic input.

CTest runs buffer, pipeline, DSP, settings and worker recovery checks without microphone access or installed plugins.

See [testing](docs/testing.md) for the suite structure and opt-in hardware checks.

## Portable build

After a Release build with the default SDK checkout, run `./scripts/package.ps1` to create `build/VSTMic-windows-x64.zip`. Extract into a fresh writable folder and run `VSTMic.exe`. The archive contains clean defaults. Extracting over an existing copy can overwrite its settings. Install the x64 Windows App Runtime 1.7 and Visual C++ x64 runtime separately.

The Windows workflow builds and packages the same files on pushes and pull requests. Run the full suite locally for the WinUI check, which the hosted job excludes.

## Acknowledgements

VSTMic was developed with OpenAI Codex for implementation and Google Antigravity for independent code review.

## License

VSTMic is available under the [MIT License](LICENSE). Third-party dependencies and plugins retain their own licenses.

## Current limits

Reported plugin latency excludes device and queue delays. Buffer counters measure the internal queue only. See [architecture](docs/architecture.md) for audio timing and plugin requirements.

See the [requirements](docs/requirements.md) and [reliability audit](docs/reliability.md) for project goals and verification results.
