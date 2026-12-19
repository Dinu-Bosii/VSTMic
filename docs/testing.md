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
