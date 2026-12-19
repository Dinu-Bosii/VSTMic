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

}
