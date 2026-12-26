#pragma once
#include "ipc/channel.hpp"
#include "ipc/winutil.hpp"
#include "audio/latency.hpp"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <filesystem>
#include <iostream>
#include <memory>
#include <thread>

namespace vstmic {
class Worker {
    static std::wstring uniqueName() {
        return L"Local\\VSTMic-{" + newGuidString() + L"}";
    }

    std::wstring name = uniqueName();
    Channel ipc{name, true};
    Handle job{CreateJobObjectW(nullptr, nullptr)};
    HANDLE process = nullptr;
    ULONGLONG pendingSince = 0;
    ULONGLONG editorGraceUntil = 0;
    LONG lastEditorActivity = 0;
    bool hung = false;

public:
    Worker(const std::wstring& plugin, const std::wstring& executable, std::wstring const& id = {}) {
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
        limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        if (!SetInformationJobObject(job.value, JobObjectExtendedLimitInformation, &limits, sizeof limits))
            throw std::runtime_error("Job setup failed");
        auto exe = executableDir() / executable;
        auto command = L"\"" + exe.wstring() + L"\" " + name + L" \"" + plugin + L"\"";
        if (!id.empty()) command += L" " + id;
        STARTUPINFOW startup{sizeof(STARTUPINFOW)};
        PROCESS_INFORMATION pi{};
        if (!CreateProcessW(exe.c_str(), command.data(), nullptr, nullptr, FALSE,
                            CREATE_SUSPENDED | CREATE_NO_WINDOW, nullptr, nullptr, &startup, &pi))
            throw std::runtime_error("Cannot launch plugin worker");
        Handle thread(pi.hThread);
        if (!AssignProcessToJobObject(job.value, pi.hProcess) || ResumeThread(thread.value) == DWORD(-1)) {
            TerminateProcess(pi.hProcess, 1);
            CloseHandle(pi.hProcess);
            throw std::runtime_error("Cannot supervise plugin worker");
        }
        process = pi.hProcess;
    }

    bool wait(DWORD timeout, HANDLE cancel = nullptr) {
        HANDLE events[]{ipc.ready.value, process, cancel};
        return WaitForMultipleObjects(cancel ? 3 : 2, events, FALSE, timeout) == WAIT_OBJECT_0;
    }

    bool pending() const { return pendingSince != 0; }

    bool processBlock(float* data, unsigned frames, DWORD timeout, HANDLE cancel = nullptr) {
        // Never overwrite shared input before its matching reply. A late reply
        // belongs to an already bypassed block and must never reach the cable.
        LONG activity = ReadAcquire(&ipc.block->editorActivity);
        if (activity != lastEditorActivity) {
            lastEditorActivity = activity;
            editorGraceUntil = GetTickCount64() + 5000;
        }
        const bool editorActive = ReadAcquire(&ipc.block->editorBusy) != 0 ||
                                  GetTickCount64() < editorGraceUntil;
        if (pendingSince) {
            if (!wait(0)) {
                const ULONGLONG hangLimit = editorActive ? 5000 : 100;
                if (GetTickCount64() - pendingSince >= hangLimit ||
                    WaitForSingleObject(process, 0) != WAIT_TIMEOUT) {
                    pendingSince = 0;
                    hung = true;
                }
                return false;
            }
            pendingSince = 0;
        }
        if (!frames || frames > Block::limit) return false;
        auto& b = *ipc.block;
        b.frames = frames;
        std::copy_n(data, frames * 2, b.input);
        if (!SetEvent(ipc.request.value)) return false;
        if (!wait(timeout, cancel)) {
            if (WaitForSingleObject(process, 0) == WAIT_TIMEOUT) pendingSince = GetTickCount64();
            return false;
        }
        for (unsigned i = 0; i < frames * 2; ++i)
            if (!std::isfinite(b.output[i])) return false;
        std::copy_n(b.output, frames * 2, data);
        return true;
    }

    LONG stateWarning() const { return ReadAcquire(&ipc.block->stateWarning); }
    LONG editor() const { return ipc.block->editor; }
    bool alive() const { return process && WaitForSingleObject(process, 0) == WAIT_TIMEOUT; }
    void pollPending() { if (pendingSince && wait(0)) pendingSince = 0; }
    DWORD pid() const { return process ? GetProcessId(process) : 0; }
    bool editorVisible() const {
        auto h = static_cast<HWND>(LongToHandle(editor()));
        return h && IsWindowVisible(h) != FALSE;
    }
    unsigned latency() const { return unsigned(ReadAcquire(&ipc.block->latency)); }
    unsigned parameterRevision() const { return unsigned(ReadAcquire(&ipc.block->parameterRevision)); }
    unsigned revision() const { return unsigned(ReadAcquire(&ipc.block->latencyRevision)); }

    ~Worker() {
        if (!pendingSince && !hung) {
            ipc.block->frames = 0;
            SetEvent(ipc.request.value);
            WaitForSingleObject(process, 500);
        }
        CloseHandle(process);
    }
};

// One audio caller borrows the worker. Only the management thread destroys it,
// after the audio caller has published the failure and stopped touching it.
class Effect {
    std::wstring path, executable, instance;
    std::unique_ptr<Worker> worker;
    std::atomic<bool> online{false};
    std::atomic<bool> initializing{false};
    std::atomic<bool> desiredEnabled{true};
    std::atomic<LONG> editorHwnd{0};
    std::atomic<DWORD> activeWorkerPid{0};
    const DWORD idleGraceMs;
    Handle failed{CreateEventW(nullptr, FALSE, FALSE, nullptr)};
    Handle cancel{CreateEventW(nullptr, TRUE, FALSE, nullptr)};
    Handle initialized{CreateEventW(nullptr, TRUE, FALSE, nullptr)};
    Handle observation{CreateEventW(nullptr, FALSE, FALSE, nullptr)};
    Handle stateChanged{CreateEventW(nullptr, FALSE, FALSE, nullptr)};
    std::unique_ptr<DelayProbe> probe = std::make_unique<DelayProbe>();
    std::unique_ptr<StageDelay> alignment = std::make_unique<StageDelay>();
    std::array<float, 2 * Block::limit> dry{};
    // Only the DSP thread applies calibration. The manager owns the probe
    // while measuring, then publishes its result for a packet boundary.
    std::atomic<bool> measuring{false};
    std::optional<unsigned> measured;
    bool awaiting = false, calibrated = false, newWorker = false;
    std::atomic<bool> resumedWarm{false};
    bool lastEnabled = true;
    unsigned parameterRevision = 0, revision = 0, generation = 0, observedGeneration = 0;
    unsigned cooldown = 0, retryDelay = 48000, delay = 0, previousReport = 0;
    std::jthread manager;

    void resetWorker() {
        editorHwnd.store(0);
        activeWorkerPid.store(0);
        worker.reset();
    }

    bool waitWhileDisabled() {
        HANDLE events[]{cancel.value, stateChanged.value};
        if (worker) {
            ULONGLONG idleSince = GetTickCount64();
            const DWORD pollMs = std::max<DWORD>(20, std::min<DWORD>(200, idleGraceMs / 4));
            for (;;) {
                auto result = WaitForMultipleObjects(2, events, FALSE, pollMs);
                if (result == WAIT_OBJECT_0) return false;
                if (desiredEnabled.load(std::memory_order_acquire)) return true;
                if (!worker->alive()) {
                    resetWorker();
                    break;
                }
                worker->pollPending();
                editorHwnd.store(worker->editor());
                if (worker->editorVisible()) {
                    idleSince = GetTickCount64();
                } else if (GetTickCount64() - idleSince >= idleGraceMs) {
                    resetWorker();
                    break;
                }
            }
        }
        for (;;) {
            auto result = WaitForMultipleObjects(2, events, FALSE, INFINITE);
            if (result == WAIT_OBJECT_0) return false;
            if (desiredEnabled.load(std::memory_order_acquire)) return true;
        }
    }

    enum class WaitResult { cancelled, failed, disabled, resume };
    WaitResult waitForFailure() {
        HANDLE events[]{cancel.value, failed.value, observation.value, stateChanged.value};
        for (;;) {
            auto result = WaitForMultipleObjects(4, events, FALSE, INFINITE);
            if (result == WAIT_OBJECT_0 + 1) return WaitResult::failed;
            if (result == WAIT_OBJECT_0 + 2) {
                measured = probe->measure();
                measuring.store(false);
                continue;
            }
            if (result == WAIT_OBJECT_0 + 3) {
                if (!online.load(std::memory_order_acquire))
                    return desiredEnabled.load(std::memory_order_acquire) ? WaitResult::resume : WaitResult::disabled;
                continue;
            }
            return WaitResult::cancelled;
        }
    }

    bool waitRetry(DWORD delayMs) {
        if (!desiredEnabled.load(std::memory_order_acquire)) return true;
        HANDLE events[]{cancel.value, stateChanged.value};
        auto start = GetTickCount64();
        for (;;) {
            auto elapsed = GetTickCount64() - start;
            if (elapsed >= delayMs) return true;
            auto result = WaitForMultipleObjects(2, events, FALSE, DWORD(delayMs - elapsed));
            if (result == WAIT_OBJECT_0) return false;
            if (result == WAIT_OBJECT_0 + 1 && !desiredEnabled.load(std::memory_order_acquire))
                return true;
        }
    }

    bool load() {
        try {
            worker = std::make_unique<Worker>(path, executable, instance);
            float silence[960]{};
            if (worker->wait(30000, cancel.value) && worker->processBlock(silence, 480, 2000, cancel.value)) {
                std::wcout << path << L" ready, latency in samples: " << worker->latency() << std::endl;
                editorHwnd.store(worker->editor());
                activeWorkerPid.store(worker->pid());
                newWorker = true;
                online.store(true, std::memory_order_release);
                return true;
            }
        } catch (const std::exception& e) {
            std::cerr << e.what() << '\n';
        }
        resetWorker();
        std::wcerr << L"Bypassed " << path << L'\n';
        return false;
    }

public:
    LONG stateWarning() const { return online.load(std::memory_order_acquire) ? worker->stateWarning() : 0; }
    LONG editor() const { return editorHwnd.load(); }
    DWORD workerPid() const { return activeWorkerPid.load(); }
    // Written by the DSP thread and read only after it joins.
    unsigned processed = 0, bypassed = 0;
    unsigned offline = 0, noBudget = 0, pendingReply = 0, failedWorker = 0;
    std::wstring label() const { return std::filesystem::path(path).stem().wstring(); }
    explicit Effect(std::wstring file, std::wstring binary = L"VSTMic.Plugin.exe",
                    std::wstring id = {}, bool initialEnabled = true, DWORD graceMs = 20000)
        : path(std::move(file)), executable(std::move(binary)), instance(std::move(id)),
          initializing(initialEnabled), desiredEnabled(initialEnabled), idleGraceMs(graceMs),
          lastEnabled(initialEnabled) {
        manager = std::jthread([this](std::stop_token stop) {
            unsigned failures = 0;
            if (!desiredEnabled.load(std::memory_order_acquire)) {
                SetEvent(initialized.value);
                if (!waitWhileDisabled()) return;
            }
            while (!stop.stop_requested()) {
                if (!desiredEnabled.load(std::memory_order_acquire)) {
                    if (!waitWhileDisabled()) return;
                    continue;
                }
                bool started = false;
                if (worker && worker->alive()) {
                    resumedWarm.store(true, std::memory_order_release);
                    initializing.store(false);
                    online.store(true, std::memory_order_release);
                    started = true;
                } else {
                    resetWorker();
                    initializing.store(true);
                    started = load();
                    initializing.store(false);
                    SetEvent(initialized.value);
                }
                if (started) {
                    auto since = GetTickCount64();
                    auto result = waitForFailure();
                    if (result == WaitResult::cancelled) return;
                    if (GetTickCount64() - since >= 60000) failures = 0;
                    if (result == WaitResult::resume) continue;
                    if (result == WaitResult::disabled) {
                        if (!waitWhileDisabled()) return;
                        continue;
                    }
                    resetWorker();
                }
                if (!desiredEnabled.load(std::memory_order_acquire)) continue;
                constexpr DWORD delays[]{0, 1000, 5000, 15000, 60000, 300000};
                if (!waitRetry(delays[failures])) return;
                if (failures + 1 < std::size(delays)) ++failures;
            }
        });
    }

    // Only probes and offline tests wait for initialization.
    bool waitUntilLoaded() const {
        return WaitForSingleObject(initialized.value, 33000) == WAIT_OBJECT_0 && online;
    }

    bool apply(float* samples, unsigned frames, DWORD budgetMs = 10) {
        if (!online) ++offline;
        else if (!budgetMs) ++noBudget;
        else {
            if (worker->processBlock(samples, frames, budgetMs)) {
                ++processed;
                return true;
            }
            if (worker->pending()) ++pendingReply;
            else {
                ++failedWorker;
                online = false;
                SetEvent(failed.value);
            }
        }
        ++bypassed;
        return false;
    }

    unsigned latency() const { return lastEnabled ? delay : 0; }
    bool hasMeasurement() const { return calibrated; }
    bool loading() const { return initializing.load(); }

    bool process(float* samples, unsigned frames, DWORD budgetMs, bool enabled = true) {
        if (!frames || frames > Block::limit) return false;
        std::copy_n(samples, 2*frames, dry.data());
        if (!enabled) {
            desiredEnabled.store(false, std::memory_order_release);
            if (online.load(std::memory_order_acquire)) {
                online.store(false, std::memory_order_release);
                SetEvent(stateChanged.value);
            } else if (lastEnabled) {
                SetEvent(stateChanged.value);
            }
            lastEnabled = false;
            if (!awaiting) probe->reset();
            alignment->mix(dry.data(), samples, frames, 0, false);
            return false;
        }
        if (!lastEnabled) {
            lastEnabled = true;
            desiredEnabled.store(true, std::memory_order_release);
            SetEvent(stateChanged.value);
        }
        if (online.load(std::memory_order_acquire) && resumedWarm.exchange(false, std::memory_order_acquire)) {
            alignment->refill();
        }
        bool success = apply(samples, frames, budgetMs);
        if (success && (newWorker || revision != worker->revision())) {
            const auto reported = worker->latency();
            // Keep the last measured delay across a like-for-like restart
            // until the new worker provides a fresh observation.
            if (!newWorker || !generation || reported != previousReport)
                delay = reported <= DelayProbe::limit ? reported : 0;
            previousReport = reported;
            newWorker = false;
            revision = worker->revision();
            parameterRevision = worker->parameterRevision();
            ++generation;
            alignment->refill();
            calibrated = false;
            cooldown = 0;
            retryDelay = 48000;
            if (!awaiting) probe->reset();
        }
        // Some effects change lookahead without notifying the host. Keep
        // the old tap until a new observation after the edit is conclusive.
        if (success && parameterRevision != worker->parameterRevision()) {
            parameterRevision = worker->parameterRevision();
            ++generation;
            calibrated = false;
            cooldown = 4800;
            retryDelay = 48000;
            if (!awaiting) probe->reset();
        }
        if (awaiting && !measuring.load()) {
            awaiting = false;
            if (observedGeneration == generation && measured) {
                delay = *measured;
                calibrated = true;
            }
        }
        if (!awaiting && !calibrated) {
            if (!success) probe->reset();
            else if (cooldown) cooldown -= std::min(frames, cooldown);
            else if (probe->append(dry.data(), samples, frames)) {
                awaiting = true;
                observedGeneration = generation;
                measuring.store(true);
                cooldown = retryDelay;
                retryDelay = std::min(retryDelay * 2, 720000u);
                SetEvent(observation.value);
            }
        }
        alignment->mix(dry.data(), samples, frames, latency(), success);
        return success;
    }

    ~Effect() {
        manager.request_stop();
        SetEvent(cancel.value);
    }
};
}
