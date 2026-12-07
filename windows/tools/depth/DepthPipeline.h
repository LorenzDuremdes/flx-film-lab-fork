#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <deque>
#include <limits>
#include <stdexcept>
#include <thread>
#include <vector>

// From a depth model's output to the map the lens stage reads (engine/DepthMap.h):
// inverse depth of the frame at the frame's own size, with the depth's edges
// laid on the picture's. The steps and their numbers are those of the trial
// the method was chosen in (CHANGELOG-FORK.md, 2.2.0.7): MoGe-2's depth
// brought up through a guided filter with the picture as its guide, then
// each pixel beside a step in depth moved to the step's nearer side.
namespace depthmap {

// `work(first, last)` over the rows 0..height, on as many threads as the machine has.
template <typename Work>
void rows(int height, Work work)
{
    const int threads = std::clamp(int(std::thread::hardware_concurrency()), 1, 16);
    if (threads == 1 || height < 64) {
        work(0, height);
        return;
    }
    std::vector<std::thread> pool;
    for (int t = 0; t < threads; ++t)
        pool.emplace_back([=] { work(int(int64_t(height) * t / threads), int(int64_t(height) * (t + 1) / threads)); });
    for (std::thread &t : pool)
        t.join();
}

// One axis of a resize: for each output position the input positions it reads and their weights.
struct Taps {
    int count = 0;                  // per output position
    std::vector<int> at;
    std::vector<float> weight;
};

// Each output pixel the mean of the input it covers (the model's input from
// the picture); where the output is the larger, linear between the input's pixels.
inline Taps areaTaps(int from, int to)
{
    Taps taps;
    if (to >= from) {
        taps.count = 2;
        for (int i = 0; i < to; ++i) {
            const double f = (i + 0.5) * from / to - 0.5;
            const int a = int(std::floor(f));
            const float t = float(f - a);
            taps.at.insert(taps.at.end(), {std::clamp(a, 0, from - 1), std::clamp(a + 1, 0, from - 1)});
            taps.weight.insert(taps.weight.end(), {1 - t, t});
        }
        return taps;
    }
    const double scale = double(from) / to;
    taps.count = int(std::ceil(scale)) + 1;
    for (int i = 0; i < to; ++i) {
        const double a = i * scale, b = std::min((i + 1) * scale, double(from));
        int filled = 0;
        for (int s = int(std::floor(a)); s < from && s < b && filled < taps.count; ++s, ++filled) {
            taps.at.push_back(s);
            taps.weight.push_back(float((std::min(b, s + 1.0) - std::max(a, double(s))) / (b - a)));
        }
        for (; filled < taps.count; ++filled) {
            taps.at.push_back(0);
            taps.weight.push_back(0);
        }
    }
    return taps;
}

// Bicubic (a = -0.75) between the input's pixels, the edge repeated.
inline Taps cubicTaps(int from, int to)
{
    Taps taps;
    taps.count = 4;
    const double A = -0.75;
    for (int i = 0; i < to; ++i) {
        const double f = (i + 0.5) * from / to - 0.5;
        const int a = int(std::floor(f));
        const double t = f - a;
        double w[4];
        w[0] = ((A * (t + 1) - 5 * A) * (t + 1) + 8 * A) * (t + 1) - 4 * A;
        w[1] = ((A + 2) * t - (A + 3)) * t * t + 1;
        w[2] = ((A + 2) * (1 - t) - (A + 3)) * (1 - t) * (1 - t) + 1;
        w[3] = 1 - w[0] - w[1] - w[2];
        for (int k = 0; k < 4; ++k) {
            taps.at.push_back(std::clamp(a - 1 + k, 0, from - 1));
            taps.weight.push_back(float(w[k]));
        }
    }
    return taps;
}

inline Taps linearTaps(int from, int to)
{
    Taps taps;
    taps.count = 2;
    for (int i = 0; i < to; ++i) {
        const double f = (i + 0.5) * from / to - 0.5;
        const int a = int(std::floor(f));
        const float t = float(f - a);
        taps.at.insert(taps.at.end(), {std::clamp(a, 0, from - 1), std::clamp(a + 1, 0, from - 1)});
        taps.weight.insert(taps.weight.end(), {1 - t, t});
    }
    return taps;
}

// `source` (width x height, `channels` values a pixel) at `toWidth` x `toHeight`, columns first.
inline std::vector<float> resize(const std::vector<float> &source, int width, int height, int channels, int toWidth,
                                 int toHeight, Taps (*taps)(int, int))
{
    const Taps across = taps(width, toWidth), down = taps(height, toHeight);
    std::vector<float> wide(size_t(toWidth) * height * channels);
    rows(height, [&](int first, int last) {
        for (int y = first; y < last; ++y) {
            const float *in = &source[size_t(y) * width * channels];
            float *out = &wide[size_t(y) * toWidth * channels];
            for (int x = 0; x < toWidth; ++x)
                for (int c = 0; c < channels; ++c) {
                    float sum = 0;
                    for (int k = 0; k < across.count; ++k)
                        sum += across.weight[size_t(x) * across.count + k] * in[size_t(across.at[size_t(x) * across.count + k]) * channels + c];
                    out[size_t(x) * channels + c] = sum;
                }
        }
    });
    std::vector<float> made(size_t(toWidth) * toHeight * channels);
    const size_t row = size_t(toWidth) * channels;
    rows(toHeight, [&](int first, int last) {
        for (int y = first; y < last; ++y) {
            float *out = &made[size_t(y) * row];
            std::fill(out, out + row, 0.0f);
            for (int k = 0; k < down.count; ++k) {
                const float w = down.weight[size_t(y) * down.count + k];
                if (w == 0) continue;
                const float *in = &wide[size_t(down.at[size_t(y) * down.count + k]) * row];
                for (size_t i = 0; i < row; ++i)
                    out[i] += w * in[i];
            }
        }
    });
    return made;
}

// The mean over the square of `radius` pixels around each pixel, the edge
// mirrored (the edge pixel itself repeated). In place.
inline void boxMean(std::vector<float> &plane, int width, int height, int radius)
{
    const auto mirrored = [](int i, int size) {
        while (i < 0 || i >= size)
            i = i < 0 ? -i - 1 : 2 * size - 1 - i;
        return i;
    };
    const double share = 1.0 / (2 * radius + 1);
    rows(height, [&](int first, int last) {
        std::vector<float> line(width);
        for (int y = first; y < last; ++y) {
            float *p = &plane[size_t(y) * width];
            double sum = 0;
            for (int i = -radius; i <= radius; ++i)
                sum += p[mirrored(i, width)];
            for (int x = 0; x < width; ++x) {
                line[x] = float(sum * share);
                sum += double(p[mirrored(x + radius + 1, width)]) - p[mirrored(x - radius, width)];
            }
            std::copy(line.begin(), line.end(), p);
        }
    });
    // columns, in strips so that neighbouring columns share the cache
    const int strip = 64;
    rows((width + strip - 1) / strip, [&](int first, int last) {
        std::vector<double> sum(strip);
        std::vector<float> made(size_t(height) * strip);
        for (int s = first; s < last; ++s) {
            const int x0 = s * strip, n = std::min(strip, width - x0);
            std::fill(sum.begin(), sum.end(), 0.0);
            for (int i = -radius; i <= radius; ++i) {
                const float *p = &plane[size_t(mirrored(i, height)) * width + x0];
                for (int x = 0; x < n; ++x) sum[x] += p[x];
            }
            for (int y = 0; y < height; ++y) {
                const float *in = &plane[size_t(mirrored(y + radius + 1, height)) * width + x0];
                const float *out = &plane[size_t(mirrored(y - radius, height)) * width + x0];
                float *m = &made[size_t(y) * strip];
                for (int x = 0; x < n; ++x) {
                    m[x] = float(sum[x] * share);
                    sum[x] += double(in[x]) - out[x];
                }
            }
            for (int y = 0; y < height; ++y)
                std::copy_n(&made[size_t(y) * strip], n, &plane[size_t(y) * width + x0]);
        }
    });
}

// The guided filter (He, Sun and Tang) of `p` with the colour picture
// `guide` (3 values a pixel): `p` smoothed over `radius` pixels, except
// across what is an edge in the guide. `eps` is how much the guide must
// change to count as one.
// Worked as OpenCV's ximgproc::guidedFilter works it, which the trial's maps
// were made with, in 32-bit floats and with its rule for a small eps: where
// the determinant of the guide's covariance is under a millionth it is taken
// as 1. With the eps used here (0.0002, on colours of 0..1) that holds for
// nearly every pixel, and the filter is then close to the mean over the
// square taken twice; the guide counts only where the picture changes
// strongly in more than one colour direction. The edges are set afterwards,
// by the step in toMap.
inline std::vector<float> guidedFilter(const std::vector<float> &guide, const std::vector<float> &p, int width,
                                       int height, int radius, float eps)
{
    const size_t n = size_t(width) * height;
    const auto mean = [&](std::vector<float> plane) {
        boxMean(plane, width, height, radius);
        return plane;
    };
    const auto product = [&](int a, int b) {       // guide channel a times guide channel b, or times p (b 3)
        std::vector<float> made(n);
        for (size_t i = 0; i < n; ++i)
            made[i] = guide[3 * i + a] * (b < 3 ? guide[3 * i + b] : p[i]);
        return made;
    };
    std::vector<float> I[3], Ip[3], II[6];
    for (int c = 0; c < 3; ++c) {
        std::vector<float> channel(n);
        for (size_t i = 0; i < n; ++i) channel[i] = guide[3 * i + c];
        I[c] = mean(std::move(channel));
        Ip[c] = mean(product(c, 3));
    }
    const int pairs[6][2] = {{0, 0}, {0, 1}, {0, 2}, {1, 1}, {1, 2}, {2, 2}};
    for (int k = 0; k < 6; ++k)
        II[k] = mean(product(pairs[k][0], pairs[k][1]));
    std::vector<float> P = mean(p);
    // a = (the guide's covariance + eps)^-1 (the guide's covariance with p), b = mean p - a . mean guide
    std::vector<float> a[3] = {std::vector<float>(n), std::vector<float>(n), std::vector<float>(n)}, b(n);
    const bool smallEps = eps < 1e-2f;
    rows(height, [&](int first, int last) {
        for (size_t i = size_t(first) * width; i < size_t(last) * width; ++i) {
            const float r = I[0][i], g = I[1][i], bl = I[2][i];
            const float rr = II[0][i] - r * r + eps, rg = II[1][i] - r * g, rb = II[2][i] - r * bl;
            const float gg = II[3][i] - g * g + eps, gb = II[4][i] - g * bl, bb = II[5][i] - bl * bl + eps;
            const float cr = Ip[0][i] - r * P[i], cg = Ip[1][i] - g * P[i], cb = Ip[2][i] - bl * P[i];
            const float i00 = gg * bb - gb * gb, i01 = gb * rb - bb * rg, i02 = rg * gb - gg * rb;
            const float i11 = bb * rr - rb * rb, i12 = rb * rg - rr * gb, i22 = rr * gg - rg * rg;
            float det = rr * i00 + rg * i01 + rb * i02;
            if (smallEps && std::abs(det) < 1e-6f)
                det = 1;
            const float ar = (i00 * cr + i01 * cg + i02 * cb) / det;
            const float ag = (i01 * cr + i11 * cg + i12 * cb) / det;
            const float ab = (i02 * cr + i12 * cg + i22 * cb) / det;
            a[0][i] = ar, a[1][i] = ag, a[2][i] = ab;
            b[i] = P[i] - ar * r - ag * g - ab * bl;
        }
    });
    for (auto &plane : I) plane = {};
    for (auto &plane : Ip) plane = {};
    for (auto &plane : II) plane = {};
    for (auto &plane : a) boxMean(plane, width, height, radius);
    boxMean(b, width, height, radius);
    std::vector<float> made(n);
    for (size_t i = 0; i < n; ++i)
        made[i] = a[0][i] * guide[3 * i] + a[1][i] * guide[3 * i + 1] + a[2][i] * guide[3 * i + 2] + b[i];
    return made;
}

// The largest (or smallest) value within an ellipse of `radius` pixels
// around each pixel; beyond the frame nothing counts.
inline std::vector<float> extreme(const std::vector<float> &plane, int width, int height, int radius, bool largest)
{
    // the ellipse's half-width in each of its rows, as OpenCV's structuring element has it
    std::vector<int> half(2 * radius + 1);
    for (int i = 0; i <= 2 * radius; ++i) {
        const double dy = i - radius;
        half[i] = int(std::lround(radius * std::sqrt(std::max(0.0, (double(radius) * radius - dy * dy)) / (double(radius) * radius))));
    }
    const float none = largest ? -std::numeric_limits<float>::infinity() : std::numeric_limits<float>::infinity();
    std::vector<float> made(size_t(width) * height, none);
    rows(height, [&](int first, int last) {
        std::vector<float> line(width);
        std::deque<int> window;
        for (int y = first; y < last; ++y) {
            float *out = &made[size_t(y) * width];
            for (int i = 0; i <= 2 * radius; ++i) {
                const int from = y + i - radius;
                if (from < 0 || from >= height) continue;
                const float *in = &plane[size_t(from) * width];
                const int h = half[i];
                // the running extreme of this row over 2h + 1 pixels
                window.clear();
                for (int x = -h; x < width; ++x) {
                    const int entering = x + h;
                    if (entering < width) {
                        while (!window.empty() && (largest ? in[window.back()] <= in[entering] : in[window.back()] >= in[entering]))
                            window.pop_back();
                        window.push_back(entering);
                    }
                    if (x < 0) continue;
                    while (window.front() < x - h)
                        window.pop_front();
                    line[x] = in[window.front()];
                }
                for (int x = 0; x < width; ++x)
                    out[x] = largest ? std::max(out[x], line[x]) : std::min(out[x], line[x]);
            }
        }
    });
    return made;
}

// A Gaussian blur of `sigma` pixels, the edge mirrored about the edge pixel. In place.
inline void gaussian(std::vector<float> &plane, int width, int height, double sigma)
{
    const int radius = std::max(1, int(std::lround(sigma * 4)));
    std::vector<float> kernel(2 * radius + 1);
    double total = 0;
    for (int i = -radius; i <= radius; ++i)
        total += kernel[i + radius] = float(std::exp(-0.5 * i * i / (sigma * sigma)));
    for (float &k : kernel) k = float(k / total);
    const auto mirrored = [](int i, int size) {
        if (size == 1) return 0;
        while (i < 0 || i >= size)
            i = i < 0 ? -i : 2 * size - 2 - i;
        return i;
    };
    std::vector<float> wide(plane.size());
    rows(height, [&](int first, int last) {
        for (int y = first; y < last; ++y) {
            const float *in = &plane[size_t(y) * width];
            float *out = &wide[size_t(y) * width];
            for (int x = 0; x < width; ++x) {
                float sum = 0;
                for (int i = -radius; i <= radius; ++i)
                    sum += kernel[i + radius] * in[mirrored(x + i, width)];
                out[x] = sum;
            }
        }
    });
    rows(height, [&](int first, int last) {
        for (int y = first; y < last; ++y) {
            float *out = &plane[size_t(y) * width];
            std::fill(out, out + width, 0.0f);
            for (int i = -radius; i <= radius; ++i) {
                const float *in = &wide[size_t(mirrored(y + i, height)) * width];
                const float k = kernel[i + radius];
                for (int x = 0; x < width; ++x)
                    out[x] += k * in[x];
            }
        }
    });
}

// What the model gave for a picture it saw at width x height.
struct ModelOutput {
    int width = 0, height = 0;
    std::vector<float> z;       // each pixel's distance along the view, in the model's unit
    std::vector<float> mask;    // above 0.5 where the model found a surface: the sky has none
    float metricScale = 1;      // metres per unit
};

// The model's input size for a picture: the long side `longSide`, each side a multiple of the model's patch of 14.
inline void modelSize(int width, int height, int longSide, int &toWidth, int &toHeight)
{
    const double scale = double(longSide) / std::max(width, height);
    toWidth = std::max(14, int(std::lround(width * scale / 14)) * 14);
    toHeight = std::max(14, int(std::lround(height * scale / 14)) * 14);
}

struct Map {
    int width = 0, height = 0;
    std::vector<float> inverse;     // 1 / metres; 0 at infinity, the sky and where the model found nothing
};

// The map of the frame `rgb` (8-bit sRGB, width x height) from what the model gave for it.
inline Map toMap(const ModelOutput &model, const std::vector<uint8_t> &rgb, int width, int height)
{
    const size_t small = size_t(model.width) * model.height, n = size_t(width) * height;
    if (model.z.size() != small || model.mask.size() != small || rgb.size() != 3 * n)
        throw std::runtime_error("the model's output does not have the size it gave");
    // inverse depth, 0 where there is no surface
    std::vector<float> inverse(small), sky(small);
    std::vector<float> found;
    for (size_t i = 0; i < small; ++i) {
        const float z = model.z[i] * model.metricScale;
        const bool none = !(model.mask[i] >= 0.5f) || !std::isfinite(z) || z <= 0;
        sky[i] = none ? 1.0f : 0.0f;
        inverse[i] = none ? 0.0f : 1.0f / std::max(z, 1e-3f);
        if (inverse[i] > 0) found.push_back(inverse[i]);
    }
    if (found.empty())
        throw std::runtime_error("the model found no surface in this picture");
    // worked on over its 99.9th percentile, so the filter's numbers hold for any scene
    const double position = 0.999 * (found.size() - 1);
    const size_t below = size_t(position);
    std::nth_element(found.begin(), found.begin() + below, found.end());
    double reference = found[below];
    if (below + 1 < found.size())
        reference += (position - below) * (*std::min_element(found.begin() + below + 1, found.end()) - reference);
    for (float &v : inverse) v = float(v / reference);

    const double scale = double(width) / model.width;       // the frame's pixels per pixel of the model's
    std::vector<float> guide(3 * n);
    for (size_t i = 0; i < 3 * n; ++i) guide[i] = rgb[i] / 255.0f;
    std::vector<float> v = guidedFilter(guide, resize(inverse, model.width, model.height, 1, width, height, cubicTaps),
                                        width, height, std::max(1, int(std::lround(2 * scale))), 2e-4f);
    guide = {};
    // Beside a step in depth (the values within reach differ by more than
    // 12 % of the nearest one) a pixel takes the step's nearer side: the
    // model's edges are several pixels of the frame wide.
    const int reach = std::max(1, int(std::lround(2.8 * scale)));
    {
        const std::vector<float> most = extreme(v, width, height, reach, true), least = extreme(v, width, height, reach, false);
        for (size_t i = 0; i < n; ++i)
            if (most[i] - least[i] > 0.12f * std::max(most[i], 1e-6f))
                v[i] = v[i] - least[i] < most[i] - v[i] ? least[i] : most[i];
    }
    gaussian(v, width, height, std::max(0.5, scale / 5));
    const std::vector<float> noSurface = resize(sky, model.width, model.height, 1, width, height, linearTaps);
    Map map{width, height, std::move(v)};
    for (size_t i = 0; i < n; ++i)
        map.inverse[i] = noSurface[i] > 0.5f ? 0.0f : float(std::max(map.inverse[i], 0.0f) * reference);
    return map;
}

} // namespace depthmap
