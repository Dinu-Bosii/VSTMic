# VSTMic product requirements

VSTMic is a lightweight microphone processor for Windows 11. It offers an alternative to JUCE-based VST hosts for people who want a native interface, quick tray controls and a microphone that keeps working when a plugin fails.

These are design goals. See the [README](../README.md) for available features, the [architecture](architecture.md) for implementation details and the [audit](reliability.md) for verification results.

## Routing and effects

- Let people choose a capture device and a playback destination. Require an explicit selection on first use. Never switch to a different microphone automatically.
- Support headphones, virtual audio cables and interfaces with loopback through Windows audio endpoints. Keep self-monitoring opt-in.
- Start with a high-pass filter, high shelf and compressor. Allow any stage to be added, moved, disabled or removed. Load third-party VST3 effects only when selected.
- Save one configuration with the device IDs, ordered chain and bypass settings. Keep separate plugin snapshots for each instance. Offer recovery from a valid backup.
- Show levels and clipping at the input, output and each effect. Identify unavailable devices and failed plugins.

## Window and lifecycle

- Preserve native title-bar controls, window dragging, maximize and Snap Layouts. Send the window to the tray only when the caption minimize button is clicked.
- Continue processing while hidden. Restore the existing window on relaunch. Closing the window or choosing Quit ends processing and releases the devices and workers.
- Keep mute independent of bypass and preserve both during reconnection. Avoid changing Windows audio defaults.
- Support an optional sign-in launch that starts hidden and waits for the selected devices.

## Reliability checks

| Scenario | Expected behavior |
| --- | --- |
| Launch again while hidden | Restore and focus the existing window without starting another audio stream. |
| Existing instance hangs | Detect an unresponsive instance within a bounded time and offer recovery. Never silently reject the launch. |
| Plugin crashes during scanning or loading | Identify the suspect plugin, skip it on recovery, and allow a deliberate retry. Preserve its saved settings. |
| A running plugin crashes or hangs | Automatically bypass only that effect. Keep the mic and remaining effects working, preserve mute, and show the fault in the tray. Try reloading the saved plugin state in the background. Restore the effect only after a successful test. If retries fail, leave it bypassed and offer manual retry. |
| Microphone disconnects or Windows resumes | Show device status and reconnect when the selected device returns. Avoid silently switching microphones. |
| Windows Explorer restarts | Restore the tray icon without interrupting processing. |
| Quit and immediately relaunch | Open normally with the saved chain and no leftover process holding the device. |

## Diagnostics

Expose queue losses, fallback frames, underruns, per-plugin bypass reasons and measured or unconfirmed alignment delay. Keep a shareable snapshot of the last streaming session across engine restarts. Keep identifiers, audio and plugin state out of reports. Never block playback to format or copy them.

## Roadmap (v1.0 scope)

As of 22 December 2026, tray diagnostics, live built-in effect edits, automatic saves, UI alignment refinements, the symmetric interlocking chain icon/header, and the Inno Setup installer are implemented. The [eight-hour synthetic soak](reliability.md#2026-12-22--eight-hour-synthetic-soak) and [live hardware continuity checks](reliability.md#2026-12-22--live-hardware-continuity-verification) passed. Windows CI builds Release, runs tests except the interactive WinUI settings test (which passes locally), and publishes both `VSTMic-Setup-x64.exe` and `VSTMic-windows-x64.zip` with SHA-256 checksums.

Planned implementation order for v1.0:

1. **Performance benchmarking.** Establish reproducible baseline measurements for latency, CPU, and memory across the supervisor, UI, engine, and plugin workers.
2. **Configuration import and export.** Export and import built-in effect parameters and per-instance VST3 states. Preserve local device selections by default, handle missing plugins gracefully, allow rollback on import failure, and exclude personal identifiers and machine-specific paths.
3. **Reset defaults per effect instance.** Add a per-row reset-to-defaults action for built-in effects and VST3 plugins (defined for VST3 as a freshly initialized instance's state). Preserve chain position, enabled state, and instance identity so duplicate plugins reset independently.
4. **Live latency, CPU, and memory readout.** Toggle the status bar area currently showing `WASAPI / 48 kHz / Stereo` by clicking (persisted preference, with hover for details). Distinguish estimated processing latency from measured end-to-end latency, aggregate CPU and memory across supervisor, UI, engine, and plugin workers, and sample at a low frequency off the audio thread.
5. **Documentation.** Update installation, usage, troubleshooting, and architecture documentation before v1.0.
6. **Optional extended hardware soak.** Measure long-running memory stability and performance on real devices.

## Performance validation

Measure latency, CPU, memory and dropouts with representative effects and endpoints, both visible and minimized. Test hot-plugging, sleep and resume on real devices. Use the [testing guide](testing.md) to distinguish synthetic checks from hardware results.
