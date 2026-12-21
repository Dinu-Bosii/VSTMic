# Test suite audit, 2026-12-21

Scope covers the CTest targets, manual checks and overnight runner at `cbcdaf6`. The review used the [pstack criteria](../AGENTS.md#pstack-review-criteria). No application or test code changed.

## Follow-up verification

After strengthening the tests, all ten Release checks passed. Each of the eight experiments below ran in a separate include root with its own clean baseline. Every baseline passed and every injected fault failed its target. In table order the failure codes were 7, 7, 9, 10, 10, 6, 1 and 14. These results cover the selected faults only.

The recovery suite now exercises queued audio at a simulated render sink, including mute, stop, probe, test mode and failed buffer acquisition. It checks both channels during recovery. The chain test checks downstream processing after a missing plugin. Additional checks cover malformed settings, preserved invalid files, status messages, peak timing and serialized effect order.

Remaining gaps include real pointer input, hardware mute, snapshot restoration after a worker crash and speech audibility. The manual editor and snapshot targets built but were not run. The findings below describe the original audit.

## What passed with broken code

All 10 Release tests passed with `ctest --preset release`. The following experiments used Clang C++20 and disposable header copies under `build`. Each unmodified unit executable passed before its header changed. Antigravity reviewed the test sources against all eight criteria. Codex verified findings against production code and ran the tests. Seven of the eight targeted faults escaped detection. This sample is too small and selective to estimate suite-wide coverage. Each row represents a separate run of the named test only.

| Production change | Test | Exit | Interpretation |
| --- | --- | --- | --- |
| Skip the receive callback for every packet with a nonzero start in `Pipeline::drain` | `audio.pipeline` | 0 | The stale-reply check passes without receiving either reply. |
| Store zero for every packet start in `Pipeline::submit` | `audio.pipeline` | 0 | An incorrect position can still be old enough for the ring to reject. |
| Write NaN to every left sample in `Gain::apply` | `audio.dsp` | 0 | A NaN error never compares greater than the tolerance. |
| Skip output writes when the ring is unprimed | `audio.buffer` | 0 | The checked sample already contains zero. |
| Return immediately for a requested gain of 0 dB | `audio.dsp` | 0 | The checked sample already contains the expected value. |
| Process only the left channel in the biquad loop | `audio.dsp` | 0 | The filter test sends silence on the right. |
| Use only the left channel to detect compressor peaks | `audio.dsp` | 0 | The left channel always dominates the fixture. |
| Write zero to both channels during submission | `audio.pipeline` | 5 | The concurrent sample-order check caught this fault. Keep it. |

To repeat, copy the affected header under a temporary include root, preserving its `audio/` or `dsp/` path. Compile `tests/unit/pipeline.cpp`, `tests/unit/buffer.cpp` or `tests/unit/dsp.cpp` with that root first, followed by `src/config/include`, `src/audio/include` and `src/dsp/include`. Run the executable before and after each change. Restore the original copy between experiments.

## Highest priority

1. **Verify stale replies actually arrive.** In `tests/unit/pipeline.cpp:29–40`, the test ignores submission results and only records successful ring writes. Require two accepted packets, capacity rejection, exactly two callbacks at the original positions and rejection of both writes. Add a timely nonzero-position reply that must reach playback. This distinguishes correct rejection from a broken callback.
2. **Reject nonfinite output explicitly.** In `tests/unit/dsp.cpp:43–45`, require finite samples in both channels before comparing the ramp against independently calculated amplitudes. Review the same comparison pattern in `tests/reliability/recovery.cpp:109–137` and `tests/manual/state.cpp:63`. The overnight harness already checks finite output.
3. **Prove mute at the output boundary.** `checkRouting` in `tests/reliability/recovery.cpp:89–115` unmutes before rendering and checks one previously muted sample. `engine.chain` checks DSP mute and `ipc.client` checks displayed levels. None exercises the silent release in `src/engine/main.cpp:57–59`. Queue nonzero audio before muting and verify that the sink receives silence during both normal and fallback playback. Keep the existing unmute check.

4. **Replace prefilled answers.** In `tests/unit/buffer.cpp`, prefill the render destination with a nonzero sentinel and check both channels throughout the silent tail. In `tests/unit/dsp.cpp:41–45`, the second call reuses already attenuated samples. Feed fresh unit samples and check the first ramp step, the unity endpoint and a subsequent packet. Repeat filter measurements with right-only input and use a right-dominant compressor peak.

## Other findings

- **Settings validation.** `tests/integration/config.cpp` exercises malformed legacy settings but misses unknown stage types, invalid plugin IDs and out-of-range gain. It deletes the `.invalid` file without verifying its contents. Assert that the malformed original survives and the valid backup remains readable.
- **Status and diagnostics.** `tests/unit/status.cpp` checks the progress classifier for stalled capture and fallback, but never checks their visible status. Cover both messages. The report checks depend on exact padding. Check label and value pairs without coupling to spaces.

- **Fixture self-check.** In `checkDelay` in `tests/reliability/recovery.cpp:118–140`, the fixture preloads delayed data for 18,000 frames. The three mix calls cover only frames 0 through 15,999. The final comparison checks 2,000 untouched frames against the same formula used to fill them. Limit the assertion to processed frames or run the remaining frames through the mixer. Use distinguishable wet and dry signals after recovery so permanent bypass can fail. The earlier alignment and transition checks remain useful.
- **Missing plugin.** `tests/integration/chain.cpp:43–51` feeds the same buffer through eight muted calls and then reuses that silent buffer and checks offline counters. Refill the input before each muted call so a one-block mute cannot pass. Keep the counter check. Add a fresh nonzero signal and a working downstream effect to prove that useful audio survives a failed stage. The mock sibling test exercises separate workers.
- **UI coupling.** `tests/integration/ui.hpp:29–63,70–86` writes the peak expiry field, compares brush objects and sets drag internals. A broken pointer handler could pass. Drive a drag through the UI boundary and check the serialized stage order. Verify peak expiry against controlled elapsed time and rendered state. Keep the routing and save-button checks.
- **Overnight meaning.** `tests/integration/soak.hpp:166–179` allows silence with synthetic input. A gate can legitimately reject the signal. Keep that run for continuity and pair it with known passing speech for audibility. A successful timing run alone cannot establish that the microphone is usable.
- **Manual checks.** `tests/manual/editor.cpp:14–20` accepts a single visible poll despite polling for 100. Define whether sustained visibility matters, then enforce that duration or stop at the first successful observation. `tests/manual/cable.cpp` checks a specific cable with a tone. It does not exercise the host chain. The snapshot test leaves temporary files under `PluginState`. It reloads a real controller, but has no automated equivalent for restoring edited settings after a worker crash.

## Checks worth keeping

`audio.buffer` checks actual rendered samples and underruns. `config.settings` corrupts a temporary file and checks recovery from a known previous revision. `tray.relaunch` verifies the child process outcome after accepting and declining replacement. `audio.status` exercises cross-process updates and retry boundaries. `ipc.client` checks values across the mapping. Preserve these distinct behaviours. Keep exact wording and colour assertions in one place when the client and status tests overlap.

The audit ran no live microphone, cable, real editor, plugin snapshot or extended soak tests. The hosted workflow excludes `ui.settings`. Routine local CTest covers it. The next regression work should make the seven missed faults fail and keep the baseline green.
