#pragma once
#include <windows.h>
#include <avrt.h>

namespace vstmic {
class AudioPriority {
    DWORD index = 0;
    HANDLE task = AvSetMmThreadCharacteristicsW(L"Pro Audio", &index);
public:
    AudioPriority() = default;
    AudioPriority(const AudioPriority&) = delete;
    ~AudioPriority() { if (task) AvRevertMmThreadCharacteristics(task); }
};
}
