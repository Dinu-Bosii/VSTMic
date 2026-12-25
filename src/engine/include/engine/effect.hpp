#pragma once
#include "ipc/channel.hpp"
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
        GUID id{};
        wchar_t text[40]{};
        if (FAILED(CoCreateGuid(&id))) throw std::runtime_error("GUID generation failed");
        StringFromGUID2(id, text, 40);
        return L"Local\\VSTMic-" + std::wstring(text);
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
        wchar_t path[32768]{};
        GetModuleFileNameW(nullptr, path, 32768);
        auto exe = std::filesystem::path(path).parent_path() / executable;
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
        LONG activity = InterlockedCompareExchange(&ipc.block->editorActivity, 0, 0);
        if (activity != lastEditorActivity) {
            lastEditorActivity = activity;
            editorGraceUntil = GetTickCount64() + 5000;
        }
        const bool editorActive = InterlockedCompareExchange(&ipc.block->editorBusy, 0, 0) != 0 ||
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

    LONG stateWarning() const { return InterlockedCompareExchange(&ipc.block->stateWarning, 0, 0); }
    LONG editor() const { return ipc.block->editor; }
    unsigned latency() const { return unsigned(InterlockedCompareExchange(&ipc.block->latency, 0, 0)); }
    unsigned parameterRevision() const { return unsigned(InterlockedCompareExchange(&ipc.block->parameterRevision, 0, 0)); }
    unsigned revision() const { return unsigned(InterlockedCompareExchange(&ipc.block->latencyRevision, 0, 0)); }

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
    std::atomic<bool> initializing{true};
    Handle failed{CreateEventW(nullptr, FALSE, FALSE, nullptr)};
    Handle cancel{CreateEventW(nullptr, TRUE, FALSE, nullptr)};
    Handle initialized{CreateEventW(nullptr, TRUE, FALSE, nullptr)};
    Handle observation{CreateEventW(nullptr, FALSE, FALSE, nullptr)};
    std::unique_ptr<DelayProbe> probe = std::make_unique<DelayProbe>();
    std::unique_ptr<StageDelay> alignment = std::make_unique<StageDelay>();
    std::array<float, 2 * Block::limit> dry{};
    // Only the DSP thread applies calibration. The manager owns the probe
    // while measuring, then publishes its result for a packet boundary.
    std::atomic<bool> measuring{false};
    std::optional<unsigned> measured;
    bool awaiting = false, calibrated = false, newWorker = false;
    unsigned parameterRevision = 0, revision = 0, generation = 0, observedGeneration = 0;
    unsigned cooldown = 0, retryDelay = 48000, delay = 0, previousReport = 0;
    std::jthread manager;

    bool waitForFailure() {
        HANDLE events[]{cancel.value, failed.value, observation.value};
        for (;;) {
            auto result = WaitForMultipleObjects(3, events, FALSE, INFINITE);
            if (result == WAIT_OBJECT_0 + 1) return true;
            if (result != WAIT_OBJECT_0 + 2) return false;
            measured = probe->measure();
            measuring.store(false);
        }
    }

    bool load() {
        try {
            worker = std::make_unique<Worker>(path, executable, instance);
            float silence[960]{};
            if (worker->wait(30000, cancel.value) && worker->processBlock(silence, 480, 2000, cancel.value)) {
                std::wcout << path << L" ready, latency in samples: " << worker->latency() << std::endl;
                newWorker = true;
                online = true;
                return true;
            }
        } catch (const std::exception& e) {
            std::cerr << e.what() << '\n';
        }
        worker.reset();
        std::wcerr << L"Bypassed " << path << L'\n';
        return false;
    }

public:
    LONG stateWarning() const { return online ? worker->stateWarning() : 0; }
    LONG editor() const { return online ? worker->editor() : 0; }
    // Written by the DSP thread and read only after it joins.
    unsigned processed = 0, bypassed = 0;
    unsigned offline = 0, noBudget = 0, pendingReply = 0, failedWorker = 0;
    std::wstring label() const { return std::filesystem::path(path).stem().wstring(); }
    explicit Effect(std::wstring file, std::wstring binary = L"VSTMic.Plugin.exe", std::wstring id = {})
        : path(std::move(file)), executable(std::move(binary)), instance(std::move(id)) {
        manager = std::jthread([this](std::stop_token stop) {
            unsigned failures = 0;
            while (!stop.stop_requested()) {
                bool started = load();
                initializing.store(false);
                SetEvent(initialized.value);
                if (started) {
                    auto since = GetTickCount64();
                    if (!waitForFailure()) return;
                    if (GetTickCount64() - since >= 60000) failures = 0;
                    worker.reset();
                }
                constexpr DWORD delays[]{0, 1000, 5000, 15000, 60000, 300000};
                if (WaitForSingleObject(cancel.value, delays[failures]) != WAIT_TIMEOUT) return;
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

    unsigned latency() const { return delay; }
    bool hasMeasurement() const { return calibrated; }
    bool loading() const { return initializing.load(); }

    bool process(float* samples, unsigned frames, DWORD budgetMs) {
        if (!frames || frames > Block::limit) return false;
        std::copy_n(samples, 2*frames, dry.data());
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
