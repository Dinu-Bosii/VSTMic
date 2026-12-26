# VSTMic architecture

The tray supervisor starts the window and the engine. The engine starts one worker process per active VST3 instance. The UI can be rebuilt independently of the DSP code.

```text
VSTMic.exe
├── VSTMic.UI.exe
└── VSTMic.Engine.exe
    └── VSTMic.Plugin.exe × active VST3 instances
```

## Runtime

- **src/ui** contains the native WinUI 3 window, XAML layout, and settings editor. CMake generates C++/WinRT bindings and embeds the XAML at build time. When the window is hidden to the tray or minimized to the taskbar, the UI slows its 80 ms refresh timer to 2 seconds and trims its working set (`SetProcessWorkingSetSize`). When the status-bar metrics mode is active, `ProcessMetrics` ([metrics.hpp](../src/ui/metrics.hpp)) samples process-tree CPU and memory on the UI thread every 1.5 seconds.
- **src/tray** contains the Win32 supervisor. It monitors the engine's heartbeat, handles device changes, emits deduplicated device-unavailability tray notifications ([alerts.hpp](../src/tray/include/tray/alerts.hpp), clicking opens Settings), and owns the engine's job object. Shell helpers (clipboard, notifications, startup registration) live in [shell.hpp](../src/tray/include/tray/shell.hpp).
- **src/audio** handles buffering, packet transport and delay compensation. **src/platform** owns Windows endpoint discovery, shared-mode WASAPI streams and priority scheduling. The engine requests 48 kHz stereo float, averages channels and duplicates mono to stereo. Capture reserves dry audio in the playback buffer first. Only timely DSP results replace those samples. Global bypass selects dry samples at render time. The initial queue target is 30 ms. Capture packets and render blocks can have different sizes and counts.
- **src/engine** owns the audio loop and plugin supervision. A missing or unresponsive effect is bypassed, so some audio may be less processed. A late reply is discarded. Workers start in the background. Startup failure, worker exit, or a persistent stall triggers independent retries with increasing delays capped at five minutes. `Worker` extends its hang cutoff from 100 ms to 5 seconds while opening or closing a native VST3 editor and for 5 seconds afterward (`editorBusy` and `editorActivity` in `Channel::Block`), while still detecting worker crashes immediately. Workers share a nominal 16 ms deadline from queue submission, including time spent waiting for the DSP thread. On a primed 30 ms queue with 10 ms packets, the next render typically leaves 20 ms of queued audio. The deadline reserves roughly 4 ms of that margin. Windows rounds waits to whole milliseconds and scheduling can delay wakeups. Device packet sizes vary. VSTMic estimates plugin delay in memory to align bypass and recovery. Compensation supports up to 250 ms per plugin and 500 ms across the chain. `DelayProbe` uses exponential retry backoff from 1 second to 15 seconds when an observation is inconclusive. A parameter edit invalidates the measurement even if the plugin reports no latency change. The previous delay stays in use during recalibration. Silent, gated, or heavily transformed audio can prevent a reliable estimate.
- **src/plugin** hosts one stereo VST3 effect per worker. The host uses the first audio effect in each module with its most recent saved state when available. Modules must support 64-bit Windows, stereo float processing and 48 kHz. Unsupported modules are bypassed.
- **tests** contains synthetic tests and the opt-in cable check.

## Source boundaries

[CMake targets](../src/CMakeLists.txt) export module-specific include directories. For example, include `dsp/dsp.hpp` through `vstmic_dsp`. Avoid global source include paths. The Steinberg loader uses C++17 for compatibility. Application code uses C++20.

| Responsibility | Entry point | Change here when |
| --- | --- | --- |
| Configuration | [settings.cpp](../src/config/settings.cpp) | Changing JSON, legacy import, validation or backup recovery |
| Parameters | [parameters.hpp](../src/config/include/config/parameters.hpp) | Changing defaults, bounds, labels or steps shared by the UI and serializer |
| Built-in DSP | [dsp.hpp](../src/dsp/include/dsp/dsp.hpp) | Changing filters or compressor maths |
| Effect construction | [factory.hpp](../src/engine/include/engine/factory.hpp) | Creating a processor from a saved stage |
| Engine | [chain.hpp](../src/engine/include/engine/chain.hpp) and [transport.hpp](../src/engine/include/engine/transport.hpp) | Changing DSP sequencing or the I/O handoff |
| Devices | [devices.hpp](../src/platform/include/platform/windows/devices.hpp) | Changing endpoint discovery or feedback detection |
| Control protocol | [control.hpp](../src/ipc/include/ipc/control.hpp) and [client.hpp](../src/ipc/include/ipc/client.hpp) | Changing commands, engine status or meters |
| Worker protocol | [channel.hpp](../src/ipc/include/ipc/channel.hpp) | Changing request and reply events or audio blocks |
| Plugin state | [snapshot.hpp](../src/plugin/include/plugin/snapshot.hpp) and [snapshot_format.hpp](../src/config/include/config/snapshot_format.hpp) | Changing processor and controller snapshots or the shared `VMS1`/`VMS2` header and checksum |
| Shared Win32 helpers | [winutil.hpp](../src/ipc/include/ipc/winutil.hpp) and [messages.hpp](../src/ipc/include/ipc/messages.hpp) | Changing executable path and GUID helpers or cross-process window and message constants |
| Settings window | [settings_view.hpp](../src/ui/settings_view.hpp) and [metrics.hpp](../src/ui/metrics.hpp) | Coordinating routing, effect rows, live controls, save behavior, and status-bar metrics sampling |

The DSP target consumes parameter definitions without linking the JSON implementation. The UI and tray enumerate endpoints independently of stream creation. The UI reads and writes live controls through EngineClient. Keep mapping layouts compatible across all executables and deploy the binaries together.

Construct processors before streaming. Keep file access, JSON, plugin loading and UI work off the audio path. Gain changes take effect live. Saving a routing or effect change requests an engine restart.

## Live edits and persistence

The UI publishes numeric built-in settings through the v4 control mapping. Each slot has a version and an engine generation. The DSP thread skips partial, invalid, or stale edits without waiting. The edited processor crossfades over one packet. The compressor retains its envelope. The first 256 positions support live updates. Later positions require a restart.

The tray increments the generation before resuming the suspended engine. After requesting a routing restart, the UI waits for the generation to change before sending further parameters. `SharedWord` reads use acquire-only loads (`ReadAcquire`) instead of atomic RMW instructions. Routing-change detection compares the structural session key directly rather than round-tripping JSON.

The v4 control mapping includes a per-slot `enabled` flag so toggling any stage on or off takes effect live without restarting `VSTMic.Engine.exe` or reloading other VST3 workers. Built-in stages crossfade over one packet. VST3 stages use a hybrid warm-standby lifecycle: stages started disabled remain unloaded; toggling an active stage off bypasses it immediately, drops its latency contribution to zero, and keeps its worker warm in memory for 20 seconds (paused/resetting while its native editor window is visible) before gracefully shutting it down in the background. Any parameter edits made in an open editor while disabled are flushed with a silent processing call on shutdown before saving `PluginState/<id>.bin`.

Disk writes use the existing validated replacement and backup path on the UI side. Imported VST3 snapshots are staged in memory when devices are not yet selected or during recovery, and written when the session is committed. Recovery requires explicit confirmation. Preview uses the same controls without saving.
