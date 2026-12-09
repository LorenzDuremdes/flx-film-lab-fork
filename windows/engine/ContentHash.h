#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>

// A number for what a block of memory holds, the same for the same bytes
// wherever and whenever they were made: what a key takes in the place of
// data that is made again from the same settings (a lens profile's slice, a
// focus field), so that going back to those settings finds what was kept for
// them. FNV-1a over eight bytes at a time, folded so the high half counts.
inline uint64_t contentHash(const void *data, size_t bytes, uint64_t from = 0xcbf29ce484222325ull)
{
    const auto *p = static_cast<const unsigned char *>(data);
    uint64_t h = from;
    size_t i = 0;
    for (; i + 8 <= bytes; i += 8) {
        uint64_t word;
        std::memcpy(&word, p + i, 8);
        h = (h ^ word) * 0x100000001b3ull;
        h ^= h >> 29;
    }
    for (; i < bytes; ++i)
        h = (h ^ p[i]) * 0x100000001b3ull;
    return h ^ (h >> 32);
}
