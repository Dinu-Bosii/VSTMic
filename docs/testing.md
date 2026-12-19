# Testing VSTMic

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

The UI test executable loads a fixed session. The production window excludes the assertions. The IPC test creates its own mapping. Automated checks do not stream from the microphone. The [offline soak](../README.md#build-and-test) uses synthetic samples with the saved chain. Neither validates the physical devices or sleep and resume behaviour.

## Interpret the offline soak

Run `build/windows/bin/Release/dsp_test.exe --soak 60` for one minute. Use 28800 seconds for eight hours on a machine that will stay awake. Each second submits 100 packets of synthetic stereo audio. The workers load the selected modules without saved snapshots. The timing window starts after the initialization wait.

DSP time measures the chain call. Submit-to-processed time also includes waiting for the DSP thread. Both report p50, p95, p99 and p99.9 rounded up to 0.1 ms, with a final bucket above 100 ms. The raw maximum and count over 10 ms expose rare stalls that percentiles can hide. These measurements exclude device latency and playback buffering.

A plugin bypass retains audio from earlier stages. A dry fallback uses the unprocessed playback buffer. The report counts bypassed packets by reason for each affected plugin.

| Reason | Meaning |
| --- | --- |
| Offline | No worker available at dispatch |
| No budget | Worker online but the shared packet deadline had already elapsed |
| Reply pending | A worker reply was outstanding at bypass, possibly from an earlier packet |
| Worker failure | A terminal error triggered worker replacement, including an invalid sample or persistent hang |

Treat a nonzero exit as a failed check. A packet over 10 ms alone does not fail the run. The harness drains outstanding DSP results at the end without playing out the remaining queue. It permits silence, so a pass alone cannot verify audible quality.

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
