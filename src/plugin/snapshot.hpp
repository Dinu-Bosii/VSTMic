#pragma once
#include "public.sdk/source/common/memorystream.h"
#include <filesystem>
#include <fstream>
#include <vector>

namespace vstmic {
using namespace Steinberg;
using namespace Steinberg::Vst;

// Only called from the worker's UI thread. The two streams form one snapshot.
class Snapshot {
    std::filesystem::path file;
    IComponent* component;
    IEditController* controller;
    static constexpr uint32 magic = 0x31534d56;
    struct Header { uint32 version, processorBytes, controllerBytes; };
    static constexpr uint32 limit = 64 * 1024 * 1024;
    bool writable = true;
public:
    Snapshot(std::wstring id, IComponent* processor, IEditController* edit)
        : component(processor), controller(edit) {
        if (id.empty() || id.size() > 64 ||
            id.find_first_not_of(L"0123456789abcdefABCDEF-") != std::wstring::npos) return;
        wchar_t exe[32768]{};
        GetModuleFileNameW(nullptr, exe, 32768);
        file = std::filesystem::path(exe).parent_path() / "PluginState" / (id + L".bin");
    }

    bool restore() {
        if (file.empty() || !std::filesystem::exists(file)) return true;
        writable = false;
        std::ifstream in(file, std::ios::binary);
        Header h{};
        if (!in.read(reinterpret_cast<char*>(&h), sizeof h) || h.version != magic ||
            h.processorBytes > limit || h.controllerBytes > limit ||
            std::filesystem::file_size(file) != sizeof h + h.processorBytes + h.controllerBytes) return false;
        std::vector<char> data(h.processorBytes + h.controllerBytes);
        if (data.empty() || !in.read(data.data(), data.size())) return false;
        if (h.processorBytes) {
            MemoryStream stream(data.data(), h.processorBytes);
            if (component->setState(&stream) != kResultOk) return false;
            stream.seek(0, IBStream::kIBSeekSet, nullptr);
            if (controller) controller->setComponentState(&stream);
        }
        if (controller && h.controllerBytes) {
            MemoryStream stream(data.data() + h.processorBytes, h.controllerBytes);
            if (controller->setState(&stream) != kResultOk) return false;
        }
        writable = true;
        return true;
    }

    bool save() {
        if (file.empty() || !writable) return false;
        MemoryStream a, b;
        auto size = [](tresult result, MemoryStream& stream) -> uint32 {
            if (result != kResultOk || stream.getSize() <= 0 || stream.getSize() > limit) return 0;
            return uint32(stream.getSize());
        };
        Header h{magic, size(component->getState(&a), a), 0};
        if (controller) h.controllerBytes = size(controller->getState(&b), b);
        if (!h.processorBytes && !h.controllerBytes) return false;
        std::error_code ec;
        std::filesystem::create_directories(file.parent_path(), ec);
        if (ec) return false;
        auto temp = file;
        temp += L".tmp";
        std::ofstream out(temp, std::ios::binary | std::ios::trunc);
        out.write(reinterpret_cast<const char*>(&h), sizeof h);
        if (h.processorBytes) out.write(a.getData(), h.processorBytes);
        if (h.controllerBytes) out.write(b.getData(), h.controllerBytes);
        out.close();
        return out && MoveFileExW(temp.c_str(), file.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
    }
};
}
