# Reliability audit · 16 December 2026

The findings below describe the initial audit. Later sections record fixes and remaining gaps. Plugin A and plugin B refer to two optional test effects. Keep the mic working when effects fail. Minimise should preserve audio. Closing the main window intentionally quits. Third-party plugins are opt-in.

| Priority | Baseline finding | Evidence | Acceptance check |
| --- | --- | --- | --- |
| Critical | Serial 20 ms worker waits can exhaust the 30 ms render target. Global bypass also waits. | src/engine/include/engine/effect.hpp and src/engine/main.cpp | Stall two workers and saturate the DSP queue. Render current dry audio, preserve mute and discard stale replies. |
| Critical | Render heartbeat can progress while capture or DSP has stopped. | src/tray/main.cpp, Tray::tick | Stall each independently. Detect missing packets without treating quiet input as failure. |
| Critical | A device enumeration exception can exit the supervisor. | src/tray/main.cpp, refresh and dispatch | Inject transient errors and missed notifications. Recover the selected endpoints without quitting. |
| Critical | Bypass changes the signal timeline. Plugin delay is only logged. | src/plugin/main.cpp and src/engine/include/engine/effect.hpp | Measure actual delay, align transitions and check speech for gaps and repeats. |
| High | Serial startup blocks routing. Initial load failure and exhausted retries leave effects offline. | src/engine/include/engine/effect.hpp | Start dry, retry independently with capped backoff and verify sustained recovery. |
| High | Lost device notifications, sleep, UI hangs and engine retry exhaustion can require intervention. | src/tray/main.cpp | Exercise resume, audio service restart, UI hangs and reconnect cycles. |
| High | Save failures can go unnoticed. Partial snapshots can replace complete ones. No rollback. | src/plugin/include/plugin/snapshot.hpp, src/plugin/include/plugin/editor.hpp and src/ui/main.cpp | Simulate failed writes, incompatible snapshots and crash recovery. Preserve a verified previous revision. |
| High | Control synchronization and long-term stability need validation. | src/ipc/include/ipc/control.hpp and tests/ | Stress concurrent controls, allocation behavior and resource use for 24–72 hours. |

## Baseline verification

Six offline checks passed. The mock worker recovery test passed 20 further runs. Two installed VST3s ran in dedicated workers and each restored one edited parameter in a fresh instance. Reported delay differed from synthetic signal alignment. These checks did not verify live crash continuity, complete state recovery, hardware reconnection, sleep or sustained operation.

## First remediation pass · 17 December 2026

- **Verified offline** — dry playback through queue exhaustion and ring wrap, stale result rejection, forced DSP delay with two mock workers, asynchronous startup cancellation, independent retry, and capture/DSP progress classification. All six tests passed. The recovery test passed five additional consecutive runs.
- **Implemented, pending hardware validation** — device enumeration retry, periodic disconnected endpoint checks, capture stall restart and automatic resume handling.
- **Pending live validation** — test alignment across bypass and restart on continuous speech. Test live capture, mute, endpoint churn and sleep before unattended use.
- **Still open** — coherent multi-field reads and long-duration qualification.

## Plugin state recovery

New snapshots include an integrity checksum. Legacy snapshots remain readable. A successful replacement retains one previous revision. A damaged primary can fall back to that revision without overwriting it on the next save. A failed restore disables writes for that instance. Losing a previously saved processor or controller stream rejects the new save. The tray and status bar surface backup use and persistence errors.

Plugin snapshot tests used two disposable plugin instances. Both restored an edited controller parameter after checksum corruption of the primary file. Both rejected restoration and further writes after the backup was also corrupted. This did not test a power interruption or every plugin parameter.

## Host configuration recovery

Host saves also validate the staged JSON and retain the previous parseable revision as VSTMic.json.bak. An unreadable primary blocks engine startup. The settings window offers the backup for review, or defaults if neither parses. Save changes explicitly approves the routing. A malformed original is preserved as VSTMic.json.invalid. The backup is validated for format only. An isolated preview with malformed JSON displayed the backup's −5 dB input gain, a review prompt and an enabled Save changes button. Runtime rollback after a failed device or chain change remains open.

## Settings window recovery

Opening an existing window checks its message pump with a bounded wait. A second check follows after two seconds, with a longer grace period during startup. If both fail, the user may discard pending edits and restart the UI. A final check avoids replacing a recovered window. The engine is independent. Verified in an isolated preview with a deliberately unresponsive mock UI. After confirmation the supervisor stayed alive and launched a replacement. No audio engine ran in this test. If the supervisor itself stalls, an interactive relaunch checks responsiveness twice and verifies the owner and executable path. The default response is to leave the existing instance alone. Only explicit confirmation and a final failed check permit termination. A replacement starts muted. Unattended background launches cannot force takeover. The tray.relaunch test passed with disposable processes for normal forwarding, declining recovery and confirming replacement. The test did not interrupt a real audio session.

## Meter publication

Fixed an unreachable interval reset after latency reporting. The DSP regression test now verifies that the first 80 ms peak is held through seven subsequent 10 ms packets, then cleared at the next publication.

## Paced offline runs

The opt-in DSP test generates 480-frame packets at 10 ms intervals, using fresh plugin instances without loading user snapshots. Both initial one-minute runs completed 6,000 packets without queue loss, underruns, ring overflow or nonfinite samples. Both failed the stricter zero-fallback check.

| Run | Peak DSP time | Plugin A / Plugin B bypasses | Dry fallback | Expired frames |
| --- | ---: | ---: | ---: | ---: |
| 1 | 22.79 ms | 0 / 3 | 480 frames | 480 |
| 2 | 7.30 ms | 0 / 0 | 1,440 frames | 1,440 |
| 3 (instrumented) | 7.10 ms | 0 / 0 | 0 frames | 0 |

A fast DSP callback alone does not ensure timely delivery. The harness now matches the engine's I/O thread priority and measures input wakeup lag, queue wait and total processing time. It keeps the original fixed timeline, so a scheduling stall can result in several closely spaced submissions. The third run completed all 6,000 packets with no loss or fallback. Peak input lag was 3.25 ms, queue wait 0.48 ms and submission to completion 7.12 ms. This single run does not explain the earlier misses. Live WASAPI and long-duration results are still required.

## Shared controls

The tray, engine and UI use aligned Windows interlocked operations for each mapped control, progress counter and meter. Mute and bypass toggle atomically across processes. The status test exercised the real mapping from two processes over ten consecutive runs. Each run verified 200,002 counter increments and the final parity of both toggles. This guarantees individual word updates. A full multi-field snapshot can still span two audio packets.

## Engine retries

Transient engine exits, startup failures and stalled streams retry indefinitely. Deadlines increase from 1.5 s to 60 s and reset after one minute of stream progress. An explicit restart or reconnect clears the delay. Invalid settings and duplicate engines remain distinct from runtime errors. Offline tests exercise eight failures, boundary timestamps and reset. Windows service interruption and real device churn still need live validation.

## Delay compensation

Each VST3 retains up to 250 ms of stereo input for local failure bypass. The worker manager compares two adjacent 2,048-frame windows against the input history. A match needs correlation of at least 0.40 in both windows, agreement within four frames and a 0.03 margin over peaks more than eight frames away. Inconclusive observations now retry after one second of processing. Data stays in memory. Until a match, the reported delay is used within that limit. Longer delays default to zero. A replacement must refill its delay before a 5 ms fade into processed audio. A failed stage decays its last boundary offset over the same interval.

The render ring tracks aggregate latency per completed packet. Missing packets use the last valid delay. Global bypass and return to processed audio fade over 5 ms while both signals exist. Emergency fallback selects dry immediately. The cumulative limit is 500 ms. Synthetic checks cover delay detection, silent input, re-entry and missing results. Delay estimates can be ambiguous for periodic or heavily transformed input. A VST3 latency-change request pauses that worker at a block boundary. Its controller thread reactivates the component and queries latency. New worker generations and changed latency revisions restart calibration and discard obsolete measurements. The engine retains the existing fallback while the worker is busy. The mock worker changed delay by 120 frames and the test checked the transition at the boundary, during refill and after the fade. A separate disposable test invoked the callback and successfully reactivated Plugin A and Plugin B. Neither plugin was observed initiating a live latency change.

Run `recovery_test.exe --measure "<absolute module path>"` in the Release folder for three synthetic observations in a fresh worker. Plugin A measured 1,694 frames on all three despite reporting 3,262. Plugin B reported zero and all three observations were inconclusive. The engine retains the reported value until a confident match. Neither result verifies audible recovery on live speech.

## Architecture refactor · 19 December 2026

All seven baseline tests passed before the refactor. The reorganized Release suite passed all ten checks, including independent configuration, UI and IPC tests. See [architecture](architecture.md) and [testing](testing.md).

A 60-second synthetic run through the saved chain processed 6,000 packets per plugin with Plugin A and Plugin B. No plugin bypasses, fallback frames, expired results, queue losses, underruns, drops or nonfinite samples occurred. One DSP packet exceeded 10 ms, peaking at 19.06 ms. The longest interval from submission to completion was 19.15 ms. The run did not measure physical device latency, sleep recovery or long-term stability.

## Phase 1 reliability and performance · 19 December 2026

The release harness exercised the saved chain using 480-frame packets, fresh workers for plugins A and B and synthetic input. Each run submitted 6,000 packets over 60 seconds. The [testing guide](testing.md) defines the counters and measurement boundaries.

| Run | DSP p50 / p95 / p99 / p99.9 (ms) | DSP peak (ms) | Packets over 10 ms | Plugin A / Plugin B bypasses | Result |
| --- | --- | ---: | ---: | ---: | --- |
| Baseline with external process sampling | unavailable | 10.73 | 2 | 0 / 3 | Failed |
| Percentile measurements | 2.9 / 4.5 / 4.9 / 5.3 | 8.12 | 0 | 0 / 0 | Passed |
| Final with bypass reasons | 2.8 / 4.3 / 4.7 / 5.2 | 8.31 | 0 | 0 / 0 | Passed |

The baseline processed every packet without dry fallback, queue loss, expired results, underruns, drops or nonfinite output. Three Plugin B bypasses still failed the run. The old counters cannot attribute those to the worker or the shared deadline. No scheduling or buffer changes were made.

### Resource sample

On a test system with 12 logical processors, external samples five seconds apart covered about 50 seconds including worker initialization. Average CPU as a share of machine capacity was 0.14% for the harness and 0.82% and 2.17% for the two workers. Private allocations at the last sample were 2.31, 2.55 and 86.59 MiB respectively. The larger worker grew from 35.82 MiB during startup. Both worker handle counts were stable at 160 and 191 over the final 40 seconds. These figures exclude the tray, UI and WASAPI. This short sample cannot establish leak freedom or idle host cost.

### Verification and remaining work

Independent review and Release CTest passed all ten tests. The recovery test injected a delayed reply, exit, hang and nonfinite final sample into one simulated worker. It checked unchanged input on failure, increasing retry waits through the five-second delay and successful processing by a second worker during recovery. The soak uses fixed-size timing histograms and a 64-bit invalid-sample count on Windows x64.

Both instrumented runs had zero playback losses, fallback frames and nonfinite samples. Peak submit-to-processed times were 8.14 and 8.33 ms. The two clean runs do not establish a performance improvement or resolve the intermittent bypass. Next, collect a longer trace with bypass reasons and resource samples. Live device reconnection, sleep and resume, end-to-end latency and listening checks remain outstanding.

## Overnight launcher trial · 19 December 2026

Independent review verified the [detached launcher](testing.md#overnight-run) with 15 seconds of synthetic processing and three-second resource sampling. The CSV captured the host and both workers. Plugin A and Plugin B each processed 1,500 packets without bypasses. One DSP packet exceeded 10 ms (16.27 ms peak). Playback had no fallback, expiration, loss, underruns, drops or invalid samples. A separate STOP trial cancelled the run and released the test and worker processes. The Windows wake request succeeded. Actual overnight wakefulness and long-term stability remain unverified.

## First-run device selection

New and legacy configurations without a saved route require explicit input and output selection. All ten automated tests passed. Isolated checks verified that the engine reports missing setup and that the tray smoke test exits promptly. These checks did not open an audio stream.

## Alignment and queue timing · 20 December 2026

A prior eight-hour synthetic run completed 2,880,000 packets with no queue loss, underruns or dry fallback. It failed the zero-bypass criterion. Of 122 stage bypasses, 103 occurred after the shared 10 ms budget ran out and 19 while replies were pending. These totals cannot identify the cause of the upstream stalls.

The engine now timestamps packets on submission and shares a nominal 16 ms deadline across plugins. Queue time consumes this budget. The buffer target remains 30 ms. The 10 ms counter still tracks the synthetic packet cadence. Parameter edits invalidate calibration even when a plugin does not signal a change. The previous tap stays active while the engine measures again. Deploy the engine and worker together because their shared block layout changed.

With synthetic speech at 48 kHz, plugin A reported 3,262 frames and measured 1,694. Plugin B reported zero with both configurations. It measured about 960 frames with its defaults and 3,360 with 50 ms of lookahead enabled. Isolated observations sometimes failed confidence checks. These are configuration-specific results, not constants for the engine.

An independent 60-second run with copies of both snapshots measured 1,694 and 3,360 frames in the full chain. All 6,000 packets passed both stages. DSP median was 2.3 ms, p99 was 4.4 ms and one packet exceeded 10 ms with a peak of 11.84 ms. Submission to processing completion peaked at 11.85 ms. No bypasses, dry fallback, expirations, queue losses, underruns, drops or nonfinite samples occurred.

The final Release build passed all ten automated tests, including a simulated parameter edit that changes measured delay from 120 frames to zero without changing the reported value. A separate 60-second default-state tone and noise soak processed 6,000 packets per plugin with zero bypasses, deadlines over 10 ms, fallback, expiration, queue loss, underruns, drops or invalid samples. Peak DSP was 6.08 ms. Neither delay was confirmed with this signal. The short runs do not establish overnight reliability, audible transition quality or end-to-end hardware latency.

## 2026-12-20 — Tray diagnostics

The v2 control mapping adds transport and per-stage counters. The I/O thread publishes queue rejections and rejected late results on failure. Overflow totals and DSP stage statistics update at the 80 ms meter cadence. The tray formats reports on demand and retains the previous streaming snapshot in memory when replacing an engine. Update all executables together.

Each counter is atomic. A snapshot can span adjacent packets, a stalled worker can leave stale values and the last partial interval can be missing after a crash. Counts are unsigned 32-bit totals. A frame counter incrementing continuously at 48 kHz wraps after about 24.9 hours. Counts describe the internal transport, not physical endpoint losses.

All ten Release tests passed, including missing-plugin offline counts at the saved index, late packet rejection, underruns, report rendering and reset. Two synthetic 60-second runs each processed 6,000 blocks per plugin. Neither run had processing times over 10 ms, bypasses, fallback, expired frames, queue losses, underruns, drops or invalid samples. Final DSP median was 2.3 ms, p99 was 4.2 ms and maximum was 6.37 ms. Neither plugin delay was confirmed with the synthetic signal. These tests used default plugin state and no hardware. Live tray navigation, clipboard transfer and report retention during device churn still require the manual checks in testing.md.

## 2026-12-21 — Regression checks

The [test audit follow-up](test-audit.md#follow-up-verification) records eight detected mutations and the remaining hardware gaps. Antigravity reviewed the changes using Gemini Neon Medium. Codex ran Release CTest and the isolated fault injections.

A 60-second synthetic preflight processed 6,000 packets per plugin. One DSP call exceeded 10 ms. Maximum DSP time was 16.86 ms. There were no bypasses, fallback frames, expired results, queue losses, underruns, drops or invalid samples. Both delays remained unconfirmed. This run used default plugin state and overlapped local build work.

## 2026-12-21 — Live settings and automatic saves

All ten local Release tests passed. The chain test covers partial, stale and invalid parameter updates and a compressor gain transition. The UI test exercises live filter edits through a private mapping, a restart during an edit, delayed saving, closing with a pending edit, recovery approval, preview isolation and a failed save. A separate preview left the saved JSON unchanged. Antigravity reviewed the changes and rechecked the restart and autosave fixes.

Two 60-second synthetic runs each processed 6,000 blocks per plugin. The first failed with one call over 10 ms (21.72 ms peak), 480 expired frames and 480 dry fallback frames. The repeat passed with a 4.82 ms peak and no late or fallback frames. Both runs had zero plugin bypasses, queue losses, underruns, drops and invalid samples. Neither confirmed plugin delay. The original timing spike remains unexplained. Hardware hot-plug, audible transitions, global shortcut conflicts and plugin relocation still need interactive verification.

## 2026-12-22 — Synthetic soak pacing

The failed overnight run recorded a maximum wakeup delay of 74.324 ms, 8 expired blocks and 1 rejected submission. The counters cannot establish the exact sequence or the cause of the delay. In a controlled synthetic replay, a 78.86 ms input delay reproduced 9 fallback blocks without plugin bypass. A rebased synthetic trial with an 86.68 ms delay had zero fallback, though the wall-clock gap remains.

`tests/integration/soak.hpp` now rebases future 10 ms deadlines on the actual wake when a wakeup is a full period (10 ms) or more late, preserves normal cadence under smaller jitter, records real lateness before rebasing and retains all packets, DSP budgets and failure criteria. `tests/integration/chain.cpp` adds a deterministic simulated-time check covering stall rebasing, the following deadline, normal jitter and late reporting. Production code is unchanged. Live hardware scheduling remains unverified.

All 10 Release tests passed. A repeat with an injected stall recorded one late wakeup at 84.82 ms. Both plugins processed all 300 packets without bypass, fallback or queue loss. The 60-second synthetic preflight processed 6,000 packets with a peak DSP time of 8.69 ms and no deadline misses, fallback, expired frames, queue loss, underruns, drops or invalid samples.

## 2026-12-22 — Eight-hour synthetic soak

Run `20261222-012058-20800` passed from 01:20:59 to 09:21:11 UTC on revision `543c9d0`. Both enabled plugins processed all 2,880,000 packets with zero bypasses. The harness recorded no fallback frames, expired frames, queue losses, underruns, drops or nonfinite samples.

| Timing | Median | p99 | p99.9 | Maximum |
| --- | ---: | ---: | ---: | ---: |
| DSP processing | 2.0 ms | 4.2 ms | 5.8 ms | 16.04 ms |
| Submission through processing | 2.0 ms | 4.2 ms | 5.9 ms | 16.05 ms |

176 DSP calls exceeded the 10 ms packet period. No input wakeup or DSP queue wait exceeded 10 ms. The longest wakeup delay was 7.45 ms, so the overnight run did not exercise the new stall handling. The injected replay above covers that case. One plugin’s alignment delay remained unconfirmed.

The test used synthetic input and copies of saved plugin snapshots. These timings exclude physical devices and do not establish end-to-end microphone latency or audible continuity.

## 2026-12-22 — Live hardware continuity verification

Hardware checks ran on Windows 11 with a physical USB microphone, headphones output, VB-Audio Virtual Cable and the saved chain (built-in high-pass, Plugin A, Plugin B, high shelf, compressor).

- **Virtual cable baseline (`cable_test.exe`)** — Passed (`997 Hz` return amplitude `0.003638`, `46,560` received frames).
- **Live engine probes (`--probe` 5 s and `--stress` 30 s)** — Both passed with silent output: `499` and `2,999` blocks respectively, `0` dry fallback frames, `0` DSP queue drops, `0` expired frames, `0` underruns, `0` dropped frames and `0` plugin bypasses. Both plugins measured alignment delay (`1,694` and `3,360` frames).
- **Interactive live audio** — Live built-in effect edits, microphone disconnect/reconnect, and Windows sleep/resume all recovered audio automatically.
- **Live plugin worker crash** — Terminating Plugin A's worker process while streaming kept the microphone and Plugin B running with `0` dry fallback frames, `0` queue rejections, `0` late DSP frames and `0` output underruns across `9,412` captured blocks (`1` worker failure, `1,045` offline blocks during reload, automatic recovery with `1,694` frames re-measured).
- **UI fix** — Fixed VST3 rows showing `Loading` while waiting on a disconnected microphone; `Loading` now appears only when the engine is actively starting or restarting. All 10 Release CTest checks passed.

## 2026-12-24 — Performance benchmark baseline

Reproducible baseline collected via `pwsh -NoProfile -File .\scripts\benchmark.ps1` on Windows 11 (12 logical processors, Release revision `0a81bb7`).

### DSP processing & WASAPI cable latency

- **Built-in defaults only (HPF + high shelf + compressor, 30 s, 3,000 packets):** DSP `p50/p95/p99/p99.9 = 0.1 / 0.1 / 0.1 / 0.1 ms` (max `0.10 ms`); submit-to-processed `0.1 / 0.1 / 0.1 / 0.3 ms` (max `0.67 ms`); `0` fallback, `0` expired, `0` queue loss, `0` underruns, `0` drops.
- **Saved chain with Plugin A and Plugin B (fresh workers, default plugin state, 30 s, 3,000 packets):** DSP `p50/p95/p99/p99.9 = 2.4 / 3.5 / 4.2 / 5.3 ms` (max `15.73 ms`, 1 packet > 10 ms); submit-to-processed `2.4 / 3.5 / 4.2 / 5.4 ms` (max `15.83 ms`); `0` plugin bypasses, `0` fallback, `0` underruns.
- **Raw WASAPI VB-Audio Virtual Cable round-trip (`cable_test.exe --latency`, n = 4):** median `124.84 ms` (range `115.48–125.77 ms`), `1,056`-frame (`22 ms`) capture and render buffers.

### Live process-tree CPU and memory (16 s warmup, 15 s steady-state sample, 1 s cadence)

| Mode | Process | Median CPU (% of machine) | Max CPU (%) | Median Private (MiB) | Median Working Set (MiB) | Handles | Threads |
| --- | --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Tray-only (`--background`) | `VSTMic.exe` | 0.00 | 0.00 | 2.07 | 13.81 | 192 | 6 |
| Tray-only (`--background`) | `VSTMic.Engine.exe` | 0.00 | 0.26 | 3.01 | 12.98 | 219 | 8 |
| Tray-only (`--background`) | `VSTMic.Plugin.exe` (Plugin A) | 1.42 | 1.66 | 86.64 | 95.40 | 185 | 6 |
| Tray-only (`--background`) | `VSTMic.Plugin.exe` (Plugin B) | 0.77 | 1.02 | 2.64 | 16.81 | 154 | 3 |
| **Tray-only total** | **4 processes** | **2.18** | **2.44** | **94.36** | **138.99** | **750** | **23** |
| UI visible | `VSTMic.exe` | 0.00 | 0.00 | 2.05 | 13.81 | 193 | 6 |
| UI visible | `VSTMic.Engine.exe` | 0.13 | 0.13 | 3.00 | 12.98 | 219 | 8 |
| UI visible | `VSTMic.Plugin.exe` (Plugin A) | 1.28 | 1.41 | 86.27 | 95.04 | 185 | 6 |
| UI visible | `VSTMic.Plugin.exe` (Plugin B) | 0.77 | 1.16 | 2.64 | 16.81 | 154 | 3 |
| UI visible | `VSTMic.UI.exe` | 0.64 | 0.88 | 92.93 | 106.76 | 1004 | 55 |
| **UI visible total** | **5 processes** | **2.70** | **3.34** | **186.90** | **245.39** | **1755** | **78** |

**Limiter & notes:** In tray-only mode, VSTMic host overhead (`VSTMic.exe` + `VSTMic.Engine.exe`) is under `0.15%` CPU and `5.1 MiB` private memory; over 94% of memory and CPU belongs to the third-party neural plugins. Opening the WinUI 3 settings window adds ~`0.6%` CPU and ~`93 MiB` private memory (released when running tray-only). Single-run baseline on one machine; multi-hour hardware memory-leak stability remains in the optional extended hardware soak.

## 2026-12-26 — Code review refactor and optimization pass

Applied fixes, performance optimizations, and deduplication across `src/`:

- **Bug fix (deferred preset snapshot persistence):** `SettingsView::importConfig()` now stages imported VST3 snapshots in memory (`pendingStates`) when devices are not yet selected or during recovery, and `commit()` writes them to `PluginState/<id>.bin` (removing written files on failure so retry remains intact). Removed duplicate `rack.onResetPlugin` wiring in `importConfig()`.
- **Shared-memory reads:** Replaced `InterlockedCompareExchange(&bits, 0, 0)` with acquire-only `ReadAcquire(&bits)` in `SharedWord::operator T()` (`src/ipc/include/ipc/control.hpp`) and read-only `Worker` metadata accessors (`src/engine/include/engine/effect.hpp`).
- **Config & UI performance:** Replaced JSON round-trip validation in `serializeSettings()` with direct `validateSession()`, replaced JSON-serialized `routingKey()` with structural `RoutingKey` comparison, measured the meter `L"-"` width once in `StageMeter::addScale()`, cached UI brushes and `editorEnabled` state in `Rack`, avoided `std::filesystem::path` allocations in `ProcessMetrics::sample()`, computed `DelayProbe` prefix sums once per `measure()`, and paired stereo state in registers in `Biquad::apply()`.
- **Deduplication:** Extracted `src/config/include/config/snapshot_format.hpp` (`VMS1`/`VMS2` header and FNV-1a checksum) and `src/ipc/include/ipc/winutil.hpp` (`executableDir()` and `newGuidString()`).

### Verification

- **Release build:** Succeeded cleanly (`cmake --build --preset release`).
- **CTest (`ctest --preset release --output-on-failure`):** `10/10` passed in `11.52 s`, including `config.settings` and `ui.settings` (with a new regression test verifying deferred preset snapshot staging and persistence on commit).
- **60-second synthetic soak (`dsp_test.exe --soak 60`, saved chain with fresh workers):** Exited `1` due to a single transient stall in Plugin B:
  - Packets `6000/6000`; `DSP >10ms`: `1` (max `20.31 ms`); `DSP queue waits >10ms`: `1` (max `10.13 ms`); `Input wakeups >10ms late`: `0` (max `1.16 ms`); max submit-to-processed `20.42 ms`.
  - Fallback frames: `480`; expired: `480`; queue loss: `0`; underruns: `0`; drops: `0`; nonfinite samples: `0`.
  - `DSP ms (p50/p95/p99/p99.9)`: `2.7 / 4.2 / 5.0 / 5.8`; `Submit to processed ms`: `2.7 / 4.2 / 5.0 / 5.8`.
  - Plugin A: `6000` processed, `0` bypassed. Plugin B: `5997` processed, `3` bypassed (`0` offline, `0` no budget, `3` reply pending, `0` worker failure).
- **Unverified:** Live hardware check with physical endpoints and a repeat soak to confirm whether the single 20.31 ms stall in Plugin B was transient OS/plugin jitter.

### Follow-up: IPC constants, tray cleanup, and device-unavailability alerts

- **IPC constants:** Centralized `trayWindowClass`, `settingsWindowProp`, `restartAudioMessage`, `openEditorMessage`, and `discardEditorStateMessage` in `src/ipc/include/ipc/messages.hpp` across tray, UI, `EngineClient`, and plugin editor.
- **Tray cleanup:** Extracted `src/tray/include/tray/shell.hpp` (clipboard, balloon notifications, startup registry helpers), replaced 128 KB stack buffers in `src/tray/include/tray/relaunch.hpp` with `executablePath()` and a heap buffer.
- **Device-unavailability alerts:** Added `src/tray/include/tray/alerts.hpp` (`DeviceAlert`) with per-phase deduplication and click-to-open-settings (`NIN_BALLOONUSERCLICK`) in `src/tray/main.cpp`. Added deterministic `DeviceAlert` unit checks in `tests/unit/status.cpp`.

### Follow-up: Live stage toggles and 20-second hybrid warm standby

- **Protocol & lifecycle:** Bumped control mapping to `.v4` with per-slot `enabled` flag (`src/ipc/include/ipc/control.hpp`, `client.hpp`). Stages started disabled remain unloaded; disabling an active VST3 bypasses it immediately, drops its latency contribution to `0`, and keeps its worker warm for `20 s` (paused/resetting while its native editor window is visible) before shutting down gracefully in the background. `src/plugin/main.cpp` flushes queued editor parameter changes with a 64-frame silent `process()` call on graceful shutdown.
- **Independent reviews:**
  - **Claude Opus 5.5 (Low)** (`agy`) caught a lost-wake race on rapid disable → re-enable (`WaitResult::resume`), duplicated built-in toggle code (`processBuiltin()`), oversized packet fallthrough, stale `editorHwnd` while warm, and `return` vs `continue` in `SettingsView::publish()`. All fixed, plus a back-to-back disable → re-enable regression test in `tests/reliability/recovery.cpp`.
  - **Codex** (`codex exec review --uncommitted`, `gpt-6.1-sol`, medium effort) caught a P2 bug where editing a disabled built-in effect, autosaving, and then re-enabling it left the engine using stale parameters. Fixed by republishing built-in parameters before enabling in `SettingsView::publish()` and reading/resetting state on re-enable in `SignalChain::processBuiltin()`, plus polling pending replies while warm and unconditionally transferring queued editor changes on graceful shutdown. Regression tests added in `tests/integration/ui.hpp` and `tests/integration/chain.cpp`.
- **Unverified:** Live hardware check with third-party VST3 plugins (editor-visible countdown pause, audible continuity during toggle, and shutdown parameter flush on a real split processor/controller plugin).
