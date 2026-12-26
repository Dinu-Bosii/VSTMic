# Working on VSTMic

VSTMic is an always-running Windows 11 x64 microphone processor. Prioritize a usable microphone, graceful recovery and low latency ahead of new features and cosmetic changes. Fix the underlying failure and add a regression check where practical.

Prefer the smallest clear implementation that meets current requirements. Reuse existing code and remove redundant logic before adding abstractions or dependencies. Preserve reliability safeguards and meaningful tests.

Start with [README](README.md) and [architecture](docs/architecture.md). Consult [requirements](docs/requirements.md) for user intent, [reliability](docs/reliability.md) for dated evidence and [testing](docs/testing.md) for verification. Distinguish proposals and historical findings from current behaviour. Check the source before claiming support.

## Product decisions

- Keep device names, plugin choices and personal identifiers out of tracked defaults and examples. Keep one persistent configuration. Preserve device selections, stage order, disabled stages, stable plugin instance IDs and per-instance snapshots across edits and recovery.
- Let users select both endpoints. Never silently substitute another microphone or enable self-monitoring by default.
- Start new chains with built-in high-pass, high shelf and compressor effects only. Keep third-party plugins optional, removable and reorderable.
- Keep audio running while hidden. Only an explicit click on the caption minimize button sends the window to the tray. Preserve normal taskbar behaviour. Closing the main window quits the app. Relaunching should restore access to the controls.
- Preserve the native WinUI 3 design, seamless title bar, charcoal and orange palette, aligned square segmented dBFS meters, drag handles and per-effect menus. Show one actionable status with a colour indicator. Autosave valid edits. Keep explicit approval for recovery and offer a retry after save failures.

## Architecture and reliability

- Use C++20, MSVC and CMake. Link specific module targets and keep include paths scoped. Follow existing project conventions. Keep Steinberg hosting in the isolated worker and WinUI dependencies in the UI.
- Keep platform-independent effects in src/dsp, buffering and timing in src/audio, and Windows endpoints and scheduling in src/platform. The engine owns orchestration and processor construction. The tray supervises process lifetime and device recovery.
- Keep settings models, validation, migration, serialization and safe replacement in src/config. Preserve valid backups. Keep plugin binary snapshots separate. Never overwrite local settings or plugin state with test fixtures.
- Put shared contracts in src/ipc. Use EngineClient for UI controls and meter reads. Coordinate protocol changes across every process. Keep routing, rack, meters and settings coordination separate in src/ui.
- Preserve the 48 kHz float path and dry-audio fallback. Keep allocations, disk access, plugin loading and unbounded waits off the real-time path. Keep worker waits bounded by the shared packet budget. Discard late results and preserve mute during fallback.
- A failed plugin should bypass independently while the rest of the chain continues. Preserve independent retries with backoff and state restoration. Check transitions for delay changes and audible glitches. Never infer uninterrupted audio from a responsive UI.

## pstack review criteria

Use the relevant pstack skills below for implementation and review. Give independent reviewers the same criteria. If a skill is unavailable, follow the summary here.

- `principle-test-behavior-not-implementation` — Drive the public interface and derive expected results independently from the requirement. Ask which broken behaviour would fail the test and whether an internal refactor would leave it passing. Avoid checking a fixture against itself or computing the expected answer with the code under test.
- `principle-fix-root-causes` — Reproduce the failure, trace it to its source and verify the fix with the same case.
- `principle-subtract-before-you-add` — Remove redundant checks and unused helpers before adding another abstraction. Preserve distinct failure cases.
- `principle-boundary-discipline` — Validate external input where it enters. Test malformed settings, worker replies and device failures at those boundaries. Keep core logic independent of Windows adapters.
- `principle-prove-it-works` — Check the actual result. Report what ran, what failed and what remains unverified.
- `principle-encode-lessons-in-structure` — Turn recurring mistakes into regression tests, build checks or constraints that prevent recurrence.
- `technical-writing` — Separate tutorials, procedures, reference and explanation. Use exact commands, paths and observable outcomes.
- `unslop` — Cut filler, invented terminology and unsupported claims from documentation, reports and commit messages.

## Verification and delivery

For code changes, use Antigravity (`agy`) as the independent reviewer and tester. Choose one available model for each task unless the user specifies a preference.

- Trivial tasks — Claude Sonnet 5.5 or Gemini Helium at Low or Medium effort.
- Other routine tasks — Gemini Helium at Low or Medium effort.
- Non-trivial tasks — Gemini Neon Medium.
- Deep dives — Claude Opus 5.5 Medium or Gemini Neon Medium.

Use `agy models` to check availability. Pass the selected ID with `--model` and match `--effort` to its suffix. Examples include `claude-sonnet-5-5-low`, `claude-sonnet-5-5-medium`, `claude-opus-5-5-medium`, `gemini-helium-low`, `gemini-helium-medium` and `gemini-4-neon-medium`. Use higher effort only when the user explicitly requests it.

Provide only the relevant diff and test material. Exclude local settings, plugin snapshots and credentials. If Antigravity cannot run the tests, run them locally and report who performed each check. If review is unavailable, disclose the gap. Do not substitute Codex subagents unless requested. When Codex is requested for reviews, use Astra 6.3 at Low or Medium reasoning effort based on task complexity. The implementer handles fixes. The reviewer rechecks the fixes and reports findings, test results and any gaps. Combine these roles only when saving tokens is an explicit requirement.

Run from the repository root in PowerShell. A running app may lock executables. When stopping VSTMic processes for a rebuild, filter by `ExecutablePath` so only processes running from `build\windows\` are stopped — never stop a globally installed copy (e.g. under `%LOCALAPPDATA%\VSTMic`). Use a separate build directory if needed. Confirm permission before interrupting live microphone processing unless already authorized for that update.

```powershell
cmake --preset windows
cmake --build --preset release
ctest --preset release
```

- Keep deterministic tests in tests/unit, integration checks in tests/integration and failure scenarios in tests/reliability. Keep hardware and plugin-specific checks in tests/manual. Use temporary files and private IPC mappings.
- For timing or pipeline changes, run `build/windows/bin/Release/dsp_test.exe --soak 60` when appropriate. This loads the saved chain with synthetic input and fresh workers. Report deadline misses, bypasses, fallback frames, drops and underruns even when the command succeeds.
- For visual changes, inspect `build/windows/bin/Release/VSTMic.exe --preview` with audio disabled. Use the actual app for authorized hardware checks. Keep live audio and opt-in cable tests out of routine CTest runs.
- Record reliability changes, remaining gaps and verification evidence in docs/reliability.md. Update affected documentation as implementation changes. Distinguish automated, synthetic and hardware results. State what remains unverified.
- Review the diff, run `git diff --check` and make focused local commits for completed work. Preserve unrelated edits and exclude build output, personal settings, plugin state and local tool metadata. Report the commit and relevant test results.
