#include "DepthMap.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <utility>

namespace {

std::atomic<uint64_t> nextId{1};

// The map averaged down to w by h: each pixel the mean of the map's pixels
// it covers.
std::vector<uint16_t> reduced(const DepthMap &map, int w, int h)
{
    std::vector<int> x0(w), x1(w);
    for (int x = 0; x < w; ++x) {
        x0[x] = std::clamp(int(std::floor(double(x) * map.width / w)), 0, map.width - 1);
        x1[x] = std::clamp(int(std::ceil(double(x + 1) * map.width / w)), x0[x] + 1, map.width);
    }
    std::vector<uint16_t> out(size_t(w) * h);
    std::vector<uint32_t> sums(size_t(map.width));
    for (int y = 0; y < h; ++y) {
        const int y0 = std::clamp(int(std::floor(double(y) * map.height / h)), 0, map.height - 1);
        const int y1 = std::clamp(int(std::ceil(double(y + 1) * map.height / h)), y0 + 1, map.height);
        std::fill(sums.begin(), sums.end(), 0u);
        for (int sy = y0; sy < y1; ++sy) {
            const uint16_t *row = map.inverse.data() + size_t(sy) * map.width;
            for (int sx = 0; sx < map.width; ++sx)
                sums[sx] += row[sx];
        }
        for (int x = 0; x < w; ++x) {
            uint64_t sum = 0;
            for (int sx = x0[x]; sx < x1[x]; ++sx)
                sum += sums[sx];
            const uint64_t count = uint64_t(x1[x] - x0[x]) * uint64_t(y1 - y0);
            out[size_t(y) * w + x] = uint16_t((sum + count / 2) / count);
        }
    }
    return out;
}

} // namespace

DepthMap::DepthMap(int width, int height, std::vector<uint16_t> inverse)
    : width(width), height(height), inverse(std::move(inverse)), id(nextId++)
{
}

std::vector<uint16_t> DepthMap::plane(int frameWidth, int frameHeight, int x, int y, int w, int h) const
{
    std::vector<uint16_t> out(size_t(std::max(w, 0)) * std::max(h, 0));
    if (out.empty() || width <= 0 || height <= 0 || frameWidth <= 0 || frameHeight <= 0)
        return out;
    // rows of a whole frame of the frame's own size, the edge repeated
    const auto copy = [&](const std::vector<uint16_t> &whole) {
        for (int py = 0; py < h; ++py) {
            const uint16_t *row = whole.data() + size_t(std::clamp(y + py, 0, frameHeight - 1)) * frameWidth;
            uint16_t *to = out.data() + size_t(py) * w;
            for (int px = 0; px < w; ++px)
                to[px] = row[std::clamp(x + px, 0, frameWidth - 1)];
        }
    };
    if (frameWidth == width && frameHeight == height) {
        copy(inverse);
        return out;
    }
    if (frameWidth <= width && frameHeight <= height) {
        std::lock_guard<std::mutex> lock(m_lock);
        if (m_reducedWidth != frameWidth || m_reducedHeight != frameHeight) {
            m_reduced = reduced(*this, frameWidth, frameHeight);
            m_reducedWidth = frameWidth;
            m_reducedHeight = frameHeight;
        }
        copy(m_reduced);
        return out;
    }
    // a larger frame than the map: linear between the map's pixel centres
    const double sx = double(width) / frameWidth, sy = double(height) / frameHeight;
    for (int py = 0; py < h; ++py) {
        const double v = std::clamp((std::clamp(y + py, 0, frameHeight - 1) + 0.5) * sy - 0.5, 0.0, double(height - 1));
        const int v0 = int(v), v1 = std::min(v0 + 1, height - 1);
        const double fv = v - v0;
        const uint16_t *a = inverse.data() + size_t(v0) * width, *b = inverse.data() + size_t(v1) * width;
        for (int px = 0; px < w; ++px) {
            const double u = std::clamp((std::clamp(x + px, 0, frameWidth - 1) + 0.5) * sx - 0.5, 0.0, double(width - 1));
            const int u0 = int(u), u1 = std::min(u0 + 1, width - 1);
            const double fu = u - u0;
            const double top = a[u0] + (a[u1] - a[u0]) * fu, bottom = b[u0] + (b[u1] - b[u0]) * fu;
            out[size_t(py) * w + px] = uint16_t(std::lround(top + (bottom - top) * fv));
        }
    }
    return out;
}

float DepthMap::focus(double fx, double fy) const
{
    if (width <= 0 || height <= 0)
        return 1;
    // A small window, so one stray value at the focus point decides nothing.
    const int reach = std::max(2, int(std::lround(0.004 * std::min(width, height))));
    const int cx = std::clamp(int(fx * width), 0, width - 1), cy = std::clamp(int(fy * height), 0, height - 1);
    std::vector<uint16_t> values;
    for (int y = std::max(cy - reach, 0); y <= std::min(cy + reach, height - 1); ++y)
        for (int x = std::max(cx - reach, 0); x <= std::min(cx + reach, width - 1); ++x)
            values.push_back(inverse[size_t(y) * width + x]);
    std::nth_element(values.begin(), values.begin() + values.size() / 2, values.end());
    return std::max(float(values[values.size() / 2]), 1.0f) / 65535.0f;
}
