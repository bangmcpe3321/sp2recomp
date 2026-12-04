#pragma once

#include <cstdint>
#include <cstdlib>
#include <cstring>

namespace nx {

// Only languages with message assets in the USA v5.5.2 dump are offered.
inline uint64_t selected_language_code(const char* tag) {
    constexpr const char* supported[] = {
        "en-US", "fr-CA", "es-419", "ja", "en-GB", "fr", "de", "es", "it", "nl", "ru"
    };
    const char* selected = "en-US";
    for (const char* candidate : supported) {
        if (tag && std::strcmp(tag, candidate) == 0) {
            selected = candidate;
            break;
        }
    }
    uint64_t code = 0;
    for (unsigned i = 0; selected[i]; ++i) code |= uint64_t(uint8_t(selected[i])) << (8 * i);
    return code;
}

inline uint64_t system_language_code() {
    return selected_language_code(std::getenv("NX_LANGUAGE"));
}

}  // namespace nx
