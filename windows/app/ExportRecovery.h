#pragma once

#include "GpuError.h"

// The attempt may select tiles itself after decoding reveals the full size.
// Discard the failed device even when the error will go back to the caller.
template<class Attempt, class Reset>
auto withExportRecovery(bool tiled, Attempt attempt, Reset reset)
{
    for (;;) {
        try {
            return attempt(tiled);
        } catch (const GpuError &) {
            reset();
            if (tiled)
                throw;
            tiled = true;
        }
    }
}
