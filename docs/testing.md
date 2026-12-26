# Testing VSTMic

See the [test suite audit](test-audit.md) for known gaps and fault injection results.

Run commands from the repository root. See [build instructions](../README.md#build-and-test).

```powershell
ctest --preset release
```

| Directory | Coverage |
| --- | --- |
| unit | Buffer, pipeline, DSP and status logic |
| integration | Signal chain, configuration recovery, private IPC mapping and WinUI controls |
| reliability | Worker failure and supervisor relaunch |
| manual | Cable, VST3 editor and plugin state checks |

The `ctest --preset release` suite runs 10 tests (`audio.buffer`, `plugin.recovery`, `engine.chain`, `audio.pipeline`, `ui.settings`, `tray.relaunch`, `audio.status`, `audio.dsp`, `config.settings`, and `ipc.client`). These cover `.vstmic.json` preset validation, deferred preset snapshot staging, per-instance reset, footer metrics, device-unavailability alert deduplication, live stage toggling, and 20-second hybrid warm standby.

The UI test executable loads a fixed session. The production window excludes the assertions. The IPC test creates its own mapping. Automated checks do not stream from the microphone. The [offline soak](../README.md#build-and-test) uses synthetic samples with the saved chain. Neither validates the physical devices or sleep and resume behaviour.

## Overnight run

Use PowerShell 7 on Windows. Save the desired chain in the Release app, quit the app to avoid competing plugin instances, connect AC power and check the lid power policy. Closing the lid is fine if Windows stays awake.

```powershell
pwsh -NoProfile -File .\scripts\overnight.ps1
```

The runner copies the saved chain, enabled VST3 snapshots and test binaries into a private folder for each run. Missing snapshots stop the test. Workers use only the copies. Input is synthetic tone and noise, with no microphone capture or playback. The monitor removes the private folder on normal completion or cancellation. A forced shutdown can leave copies behind. Keep run folders local because logs can contain paths.

The default run lasts eight hours and samples resources approximately every 30 seconds. For a short trial append `-Seconds 60 -Interval 5`. Wait for RUNNING and note the printed results folder. The hidden monitor runs independently of the terminal. Locking Windows and turning off the display are fine. The monitor requests that Windows prevent idle sleep while it runs. Manual sleep, signing out or restarting can invalidate or interrupt the test.

Each run has a folder under `build/soaks/`. To cancel, create an empty file named `STOP` without an extension in that run's folder. Cancellation ends the test early and can leave the audio log incomplete.

| File | Contents |
| --- | --- |
| status.txt | Start time, run state and final outcome. A stale RUNNING entry after a reboot means the run was interrupted. |
| diagnostics.csv | Cumulative counters sampled about once per second by a separate thread. Stage numbers follow saved chain positions. Stage 0 indicates no plugin data yet. Transport totals repeat across plugin rows. |
| audio.log | Worker startup messages and final DSP, queue and bypass totals |
| resources.csv | Process IDs, start times, private memory, handles, threads and CPU as a percentage of machine capacity. The first CPU sample for each process is blank. |
| audio.err and monitor.err | Diagnostic errors from the test and monitor |

Use audio.log for final totals. Per-stage counters in diagnostics.csv update every 80 ms and may omit the last partial interval. Compare adjacent rows for the same stage to locate the first increase in bypasses or fallback. Do not sum cumulative counts. For runs over 24 hours watch for unsigned 32-bit counter rollover. A measured flag of 0 means the delay is unconfirmed.

Check the audio report even after PASS. Resource samples can miss short-lived workers. Worker PID changes and repeated startup messages can help identify restarts. The report measures the synthetic host and its workers, excluding the tray, UI and hardware.

## Interpret the offline soak

Run `build/windows/bin/Release/dsp_test.exe --soak 60` for one minute. Use 28800 seconds for eight hours on a machine that will stay awake. Each second submits 100 packets of synthetic stereo audio. If a synthetic wakeup is a full 10 ms period or more late, the harness records the real lag and rebases subsequent 10 ms deadlines on the actual wake to avoid synthetic catch-up bursts while still submitting all packets. The workers load the selected modules without saved snapshots. The timing window starts after the initialization wait.

DSP time measures the chain call. Submit-to-processed time also includes waiting for the DSP thread. Both report p50, p95, p99 and p99.9 rounded up to 0.1 ms, with a final bucket above 100 ms. The raw maximum and count over 10 ms expose rare stalls that percentiles can hide. These measurements exclude device latency and playback buffering.

A plugin bypass retains audio from earlier stages. A dry fallback uses the unprocessed playback buffer. The report counts bypassed packets by reason for each affected plugin.

| Reason | Meaning |
| --- | --- |
| Offline | No worker available at dispatch |
| No budget | Worker online but the shared packet deadline had already elapsed |
| Reply pending | A worker reply was outstanding at bypass, possibly from an earlier packet |
| Worker failure | A terminal error triggered worker replacement, including an invalid sample or persistent hang |

Treat a nonzero exit as a failed check. A packet over 10 ms alone does not fail the run. The harness drains outstanding DSP results at the end without playing out the remaining queue. It permits silence, so a pass alone cannot verify audible quality.

## Measure delay with saved plugin settings

Use a private working folder with copies of `dsp_test.exe`, `VSTMic.Plugin.exe`, `VSTMic.json` and the matching `PluginState` folder. Use binaries from the same build. Provide up to 60 seconds of mono 48 kHz little-endian 32-bit floating-point speech without a file header. Synthetic speech works well for voice gates.

```powershell
.\dsp_test.exe --speech 60 speech.raw
```

This mode repeats the clip for the requested duration, carries over the configured gains and restores the copied snapshots. Missing snapshots, a final state warning or a silent render fail the check. Compare the reported and measured alignment in frames. At 48 kHz, divide frames by 48 for milliseconds. Unconfirmed means the signal did not yield a confident measurement. The 10 ms statistic tracks the packet interval. The worker deadline is nominally 16 ms from submission. Neither is the plugin's lookahead.

## Test hardware separately

Select and save both devices in VSTMic, then quit the tray app. In PowerShell, list the devices and enter the exact microphone name shown after `Capture:`.

    $bin = ".\build\windows\bin\Release"
    & "$bin\VSTMic.Engine.exe" --list
    $mic = Read-Host "Capture device name"
    & "$bin\VSTMic.Engine.exe" --probe $mic

The probe runs the chain for five seconds and sends silence to the saved output. Speak while testing. Check for input and output peaks above zero and no dropped frames, bypasses or underruns. No audio is saved. Use --stress for 30 seconds. A muted mic or quiet room can fail the signal check. Use VSTMic.exe --test for an automatic tray and child-process smoke test with silent output.

The optional cable check specifically requires VB-Audio Virtual Cable with its standard device names. Skip it for other setups. Close calls using CABLE Output first. The following test sends a quiet one-second 997 Hz tone to CABLE Input and measures it on CABLE Output.

    & "$bin\cable_test.exe"
    & "$bin\cable_test.exe" --latency

Pass `--latency` to measure raw WASAPI shared-mode round-trip latency across five pulse trials.

## Reproducible performance benchmark

Run `pwsh -NoProfile -File .\scripts\benchmark.ps1` to measure built-in and saved-chain DSP timing in isolated temporary copies. Add `-IncludeCable` for WASAPI cable latency and `-SampleLive` (optionally with `-SkipSoak -WarmupSeconds 16 -LiveSeconds 15`) while `VSTMic.exe` is running to measure median/max CPU, private memory, working set, handles, and threads across `VSTMic.exe`, `VSTMic.UI.exe`, `VSTMic.Engine.exe`, and each `VSTMic.Plugin.exe`.

For continuous console routing use --chain instead of --probe. For unprocessed audio use --route. Both transmit live mic audio to the selected output until Ctrl+C.

## Checking tray diagnostics

1. While streaming, open **Audio diagnostics** from the tray. Check that the enabled VST3 positions match the saved chain, counting disabled rows. Reopen after a few seconds and check for increasing block counts.
2. Select **Copy diagnostics report** and paste into a local editor. Check that the snapshot contains no endpoint names, plugin names, file paths or audio. The action replaces the clipboard.
3. When safe to interrupt audio, restart the engine from the tray. Check that the new counters start fresh and the copied report retains the previous streaming session. Quit the tray and relaunch to verify the history is gone.
4. Compare a rising fallback count with queue rejections, late DSP results and underruns. A plugin can bypass a block without causing a transport fallback. A bypass during initial load alone does not establish a plugin crash.
