#pragma once
#include "plugin/channel.hpp"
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

    bool wait(DWORD timeout) {
        HANDLE events[]{ipc.ready.value, process};
        return WaitForMultipleObjects(2, events, FALSE, timeout) == WAIT_OBJECT_0;
    }

    bool pending() const { return pendingSince != 0; }

    bool processBlock(float* data, unsigned frames, DWORD timeout) {
        // Never overwrite shared input before its matching reply. A late reply
        // belongs to an already bypassed block and must never reach the cable.
        if (pendingSince) {
            if (!wait(0)) {
                if (GetTickCount64() - pendingSince >= 100 ||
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
        if (!wait(timeout)) {
            if (WaitForSingleObject(process, 0) == WAIT_TIMEOUT) pendingSince = GetTickCount64();
            return false;
        }
        for (unsigned i = 0; i < frames * 2; ++i)
            if (!std::isfinite(b.output[i])) return false;
        std::copy_n(b.output, frames * 2, data);
        return true;
    }

    LONG editor() const { return ipc.block->editor; }
    unsigned latency() const { return ipc.block->latency; }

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
    Handle failed{CreateEventW(nullptr, FALSE, FALSE, nullptr)};
    std::jthread manager;

    bool load() {
        try {
            worker = std::make_unique<Worker>(path, executable, instance);
            float silence[960]{};
            if (worker->wait(30000) && worker->processBlock(silence, 480, 2000)) {
                std::wcout << path << L" ready, latency in samples: " << worker->latency() << std::endl;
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
    LONG editor() const { return online ? worker->editor() : 0; }
    unsigned processed = 0, bypassed = 0;
    std::wstring label() const { return std::filesystem::path(path).stem().wstring(); }
    explicit Effect(std::wstring file, std::wstring binary = L"VSTMic.Plugin.exe", std::wstring id = {})
        : path(std::move(file)), executable(std::move(binary)), instance(std::move(id)) {
        if (!load()) return;
        manager = std::jthread([this](std::stop_token stop) {
            for (int attempt = 0; attempt < 2; ++attempt) {
                WaitForSingleObject(failed.value, INFINITE);
                if (stop.stop_requested()) return;
                std::wcerr << L"Reloading " << path << L'\n';
                worker.reset();
                if (!load()) return;
            }
            WaitForSingleObject(failed.value, INFINITE);
            worker.reset();
        });
    }

    void apply(float* samples, unsigned frames) {
        if (online) {
            // The DSP thread runs ahead of playback. Leave one 10 ms period
            // of the 30 ms target in reserve when a worker responds late.
            constexpr DWORD responseBudgetMs = 20;
            if (worker->processBlock(samples, frames, responseBudgetMs)) {
                ++processed;
                return;
            }
            if (!worker->pending()) {
                online = false;
                SetEvent(failed.value);
            }
        }
        ++bypassed;
    }

    ~Effect() {
        manager.request_stop();
        SetEvent(failed.value);
    }
};
}
