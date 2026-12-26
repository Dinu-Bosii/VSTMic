#pragma once
#include <cstddef>
#include <cstdint>

namespace vstmic::snapshot {
inline constexpr uint32_t legacyVersion = 0x31534d56;
inline constexpr uint32_t currentVersion = 0x32534d56;
inline constexpr uint32_t partLimit = 64 * 1024 * 1024;
inline constexpr uint32_t fnv1aSeed = 2166136261u;

struct Header {
    uint32_t version, processorBytes, controllerBytes;
};

inline uint32_t fnv1a(uint32_t hash, const void* data, size_t length) {
    auto bytes = static_cast<const unsigned char*>(data);
    for (size_t i = 0; i < length; ++i) hash = (hash ^ bytes[i]) * 16777619u;
    return hash;
}

inline bool validHeader(const Header& h) {
    return (h.version == legacyVersion || h.version == currentVersion) &&
           h.processorBytes <= partLimit && h.controllerBytes <= partLimit &&
           (h.processorBytes != 0 || h.controllerBytes != 0);
}

inline size_t expectedSize(const Header& h) {
    return sizeof(Header) + size_t(h.processorBytes) + size_t(h.controllerBytes) +
           (h.version == currentVersion ? sizeof(uint32_t) : 0);
}
}
