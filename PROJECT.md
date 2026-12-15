# VSTMic project brief

VSTMic is a lightweight VST host for Windows 11. Its main job is to keep a microphone sounding the way the user configured it, even when the window is closed or a plugin fails.

## Why build it

VSTMic offers a native Windows alternative to JUCE-based hosts with tray controls and automatic recovery.

## Current microphone setup

The USB microphone USB condenser mic feeds VSTMic. Send processed audio to VB-Audio Virtual Cable's CABLE Input. Receiving apps select CABLE Output as their microphone.

Preserve the current previous host chain in this order.

| Stage | Current effect | Purpose |
| --- | --- | --- |
| 1 | previous host EQ Filter | High-pass filter |
| 2 | Effect A | Noise reduction |
| 3 | Effect B | Noise suppression |
| 4 | EQ Filter | Reduce hiss |
| 5 | previous host Compressor | Control vocal dynamics |

Proposed replacements for previous host effects are a built-in EQ usable twice with independent settings and a built-in compressor. Keep Effect A and Effect B as separate, independently bypassable stages. Both Effect A and Effect B are VST3. Record the current settings before migrating.

## Activation and tray behavior

The priority is automatic processing when the USB microphone is plugged in. Starting at Windows sign-in is also acceptable.

Proposed approach after initial setup with sign-in launch enabled

- Start hidden in the tray. If the selected mic is already connected and VB-Cable is ready, load the saved chain and begin processing.
- Otherwise, show which device is missing and wait for device notifications without running the audio stream.
- On unplug, stop streaming. On reconnect, resume automatically with the saved chain and previous mute state. Never substitute a different mic.
- Explicit Quit ends device monitoring until the next launch or sign-in.

## Core requirements

- Keep microphone processing responsive with low latency and modest CPU and memory use. Processing must continue when the interface is hidden.
- Use a native Windows 11 design with a seamless title bar integrated into the app header, similar to VS Code. Preserve standard window buttons, dragging, double-click to maximize, and Snap Layouts. Avoid the default JUCE look.
- Minimize to the system tray. Make it clear whether processing is active, stopped, or experiencing a problem.
- Make launching the app a reliable way to reach its controls, including when a copy is already running.
- Recover from failures without losing the user's working microphone setup or requiring Task Manager.

## Accepted architecture

- Target Windows 11 x64 with C++20 and MSVC. Use CMake for the native engine, MSBuild for WinUI 3 and Catch2 for the planned test suite.
- A lightweight Win32 tray supervisor owns single-instance activation, endpoint notifications, worker lifetime and restart policy. Use a Windows Job Object to clean up children on exit.
- A separate WinUI 3 and XAML process using the Windows App SDK can exit while hidden. Reopening the window must not interrupt audio.
- The engine owns event-driven shared-mode WASAPI capture and playback, clock drift compensation, built-in C++ DSP and bypass paths.
- Use the Steinberg VST3 SDK in isolated plugin workers. Exchange audio through shared memory with Windows events and bounded waits. Benchmark this before committing to latency targets.
- Persist one JSON configuration and binary plugin state separately.

Build in stages, beginning with passthrough, then VST3 loading, crash recovery, built-in DSP, the interface, Windows integration and performance testing.

## Proposed first version

1. Select the microphone and the destination for processed audio. Show input and output levels, clipping, and device status. Keep monitoring off by default. Allow temporary headphone monitoring during testing and turn it off when testing ends.
2. Build one ordered chain of effects. Add, reorder, bypass, remove, and open each plugin's editor. Support VST3 for Effect A and Effect B.
3. Keep one persistent configuration without a preset manager. Save device choices, effect order, bypass settings, and plugin state. Restore the last working setup on launch.
4. Send Minimize and Close to the tray by default. A tray click restores the window. Offer Open, Mute, Bypass effects, and Quit. Keep mute independent so bypass never unmutes the mic.
5. On Quit, release audio devices, stop helper processes, remove the tray icon, and exit fully.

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

## Engineering questions to test early

- Test the full USB microphone to VB-Cable route in a receiving app, including hot-plugging before and after sign-in.
- Evaluate isolated plugin scanning and per-plugin isolation with a timeout and bypass path so a plugin failure can leave recovery controls available. Measure the latency and resource cost.
- Measure end-to-end latency, CPU, memory, and dropouts with the actual chain, both visible and minimized. Set targets after establishing a baseline on the user's hardware.

## Questions for the user

- Which apps receive the processed mic?
- Should Close behave differently from Minimize?

