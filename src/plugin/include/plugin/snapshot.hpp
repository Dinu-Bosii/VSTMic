#pragma once
#include "public.sdk/source/common/memorystream.h"
#include <filesystem>
#include <fstream>
#include <vector>

namespace vstmic {
using namespace Steinberg;
using namespace Steinberg::Vst;

// Only the worker's UI thread accesses the files. A separate interlocked
// status word lets the engine report persistence problems during processing.
class Snapshot {
    std::filesystem::path file;
    IComponent* component;
    IEditController* controller;
    volatile LONG* warning;
    static constexpr uint32 legacy = 0x31534d56, current = 0x32534d56;
    struct Header { uint32 version, processorBytes, controllerBytes; };
    static constexpr uint32 limit = 64 * 1024 * 1024;
    bool writable = true, backupUsed = false;
    bool hadProcessor = false, hadController = false;

    static uint32 checksum(uint32 hash, const void* data, size_t length) {
        auto bytes = static_cast<const unsigned char*>(data);
        for (size_t i = 0; i < length; ++i) hash = (hash ^ bytes[i]) * 16777619u;
        return hash;
    }

    bool read(const std::filesystem::path& path) {
        std::ifstream in(path, std::ios::binary);
        Header h{};
        if (!in.read(reinterpret_cast<char*>(&h), sizeof h) ||
            (h.version != legacy && h.version != current) ||
            h.processorBytes > limit || h.controllerBytes > limit) return false;
        size_t bytes = h.processorBytes + h.controllerBytes;
        if (!bytes || std::filesystem::file_size(path) != sizeof h + bytes +
            (h.version == current ? sizeof(uint32) : 0)) return false;
        std::vector<char> data(bytes);
        if (!in.read(data.data(), bytes)) return false;
        if (h.version == current) {
            uint32 expected{};
            auto hash = checksum(2166136261u, &h, sizeof h);
            if (!in.read(reinterpret_cast<char*>(&expected), sizeof expected) ||
                checksum(hash, data.data(), bytes) != expected) return false;
        }
        if (h.processorBytes) {
            MemoryStream stream(data.data(), h.processorBytes);
            if (component->setState(&stream) != kResultOk) return false;
            stream.seek(0, IBStream::kIBSeekSet, nullptr);
            if (controller) controller->setComponentState(&stream);
        }
        if (h.controllerBytes) {
            if (!controller) return false;
            MemoryStream stream(data.data() + h.processorBytes, h.controllerBytes);
            if (controller->setState(&stream) != kResultOk) return false;
        }
        hadProcessor = h.processorBytes != 0;
        hadController = h.controllerBytes != 0;
        return true;
    }

    bool write() {
        if (!writable) return false;
        MemoryStream a, b;
        auto size = [](tresult result, MemoryStream& stream) -> uint32 {
            if (result != kResultOk || stream.getSize() <= 0 || stream.getSize() > limit) return 0;
            return uint32(stream.getSize());
        };
        Header h{current, size(component->getState(&a), a), 0};
        if (controller) h.controllerBytes = size(controller->getState(&b), b);
        if ((!h.processorBytes && !h.controllerBytes) || (hadProcessor && !h.processorBytes) ||
            (hadController && !h.controllerBytes)) return false;
        std::filesystem::create_directories(file.parent_path());
        auto temp = file.wstring() + L".tmp";
        std::ofstream out(std::filesystem::path(temp), std::ios::binary | std::ios::trunc);
        auto hash = checksum(2166136261u, &h, sizeof h);
        out.write(reinterpret_cast<const char*>(&h), sizeof h);
        auto append = [&](MemoryStream& stream, uint32 bytes) {
            if (!bytes) return;
            hash = checksum(hash, stream.getData(), bytes);
            out.write(stream.getData(), bytes);
        };
        append(a, h.processorBytes);
        append(b, h.controllerBytes);
        out.write(reinterpret_cast<const char*>(&hash), sizeof hash);
        out.close();
        if (!out) return false;
        constexpr DWORD flags = MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH;
        if (!backupUsed && std::filesystem::exists(file)) {
            auto backup = file.wstring() + L".bak";
            auto staging = backup + L".tmp";
            if (!CopyFileW(file.c_str(), staging.c_str(), FALSE) ||
                !MoveFileExW(staging.c_str(), backup.c_str(), flags)) return false;
        }
        if (!MoveFileExW(temp.c_str(), file.c_str(), flags)) return false;
        hadProcessor = h.processorBytes != 0;
        hadController = h.controllerBytes != 0;
        backupUsed = false;
        return true;
    }

public:
    Snapshot(std::wstring id, IComponent* processor, IEditController* edit, volatile LONG* status = nullptr)
        : component(processor), controller(edit), warning(status) {
        if (id.empty() || id.size() > 64 ||
            id.find_first_not_of(L"0123456789abcdefABCDEF-") != std::wstring::npos) return;
        wchar_t exe[32768]{};
        GetModuleFileNameW(nullptr, exe, 32768);
        file = std::filesystem::path(exe).parent_path() / "PluginState" / (id + L".bin");
    }

    bool restore() noexcept {
        if (file.empty()) return true;
        writable = false;
        try {
            auto backup = file.wstring() + L".bak";
            if (!std::filesystem::exists(file) && !std::filesystem::exists(backup)) writable = true;
            else if (read(file)) writable = true;
            else if (read(backup)) writable = backupUsed = true;
        } catch (...) { writable = false; }
        if (warning) InterlockedExchange(warning, !writable ? 3 : backupUsed ? 1 : 0);
        return writable;
    }

    bool save() noexcept {
        if (file.empty() || !writable) return false;
        bool saved = false;
        try { saved = write(); } catch (...) {}
        if (warning) InterlockedExchange(warning, saved ? 0 : 2);
        return saved;
    }

    void discard() noexcept { writable = false; }
};
}
