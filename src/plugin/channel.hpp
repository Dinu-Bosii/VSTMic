#pragma once
#include <windows.h>
#include <string>
#include <stdexcept>

namespace vstmic {
struct Handle {
    HANDLE value;
    explicit Handle(HANDLE h) : value(h) {
        if (!value) throw std::runtime_error("Windows handle creation failed");
    }
    Handle(const Handle&) = delete;
    ~Handle() { CloseHandle(value); }
};

struct Block {
    static constexpr unsigned limit = 2048;
    unsigned frames;
    unsigned latency;
    LONG editor;
    float input[limit * 2];
    float output[limit * 2];
    volatile LONG stateWarning;
    unsigned latencyRevision;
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
