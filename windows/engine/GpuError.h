#pragma once

#include <rhi/qrhi.h>
#include <stdexcept>

class GpuError : public std::runtime_error
{
public:
    using std::runtime_error::runtime_error;
};

inline void checkGpuFrame(QRhi::FrameOpResult result, const char *operation)
{
    if (result != QRhi::FrameOpSuccess)
        throw GpuError(QStringLiteral("%1 failed (GPU frame result %2)").arg(QLatin1StringView(operation))
                           .arg(int(result)).toStdString());
}

// QRhi lets go of a released texture's memory only at a later frame. Two
// empty frames (one for each of the frames it keeps in flight) make it let
// go now, so what comes next sees the memory free: a full-size decode or a
// lens stage after the loupe's textures, rather than filling the card and
// having Windows move textures to system memory.
inline void flushGpuReleases(QRhi *rhi)
{
    if (!rhi)
        return;
    for (int i = 0; i < 2; ++i) {
        QRhiCommandBuffer *cb = nullptr;
        checkGpuFrame(rhi->beginOffscreenFrame(&cb), "Starting GPU frame");
        checkGpuFrame(rhi->endOffscreenFrame(), "Submitting GPU frame");
    }
    checkGpuFrame(rhi->finish(), "Completing GPU work");
}
