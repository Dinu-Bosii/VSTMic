#pragma once
#include "ipc/handle.hpp"

namespace vstmic {
struct Block {
    static constexpr unsigned limit = 2048;
    unsigned frames;
    volatile LONG latency;
    LONG editor;
    float input[limit * 2];
    float output[limit * 2];
    volatile LONG stateWarning;
    volatile LONG latencyRevision;
    volatile LONG parameterRevision;
    volatile LONG editorBusy;
    volatile LONG editorActivity;
};

struct Channel {
    Handle mapping, request, ready;
    Block* block;

    Channel(const std::wstring& name, bool owner)
        : mapping(owner ? CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE,
                                            0, sizeof(Block), name.c_str())
                        : OpenFileMappingW(FILE_MAP_ALL_ACCESS, FALSE, name.c_str())),
          request(CreateEventW(nullptr, FALSE, FALSE, (name + L"-in").c_str())),
          ready(CreateEventW(nullptr, FALSE, FALSE, (name + L"-out").c_str())),
          block(static_cast<Block*>(MapViewOfFile(mapping.value, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(Block)))) {
        if (!block) throw std::runtime_error("Cannot map audio buffer");
    }
    ~Channel() { UnmapViewOfFile(block); }
};
}
