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
