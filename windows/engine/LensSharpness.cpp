#include "LensSharpness.h"
#include <algorithm>
#include <cmath>

namespace {
constexpr double kPi = 3.14159265358979;
constexpr double kWavelengthMm = 0.000588;
// the slice's channels are 630, 550 and 460 nm (psf::slice), weighted as luminance
constexpr double kLuma[3] = {0.2126, 0.7152, 0.0722};
}

lenssharp::Curve::Curve(const PsfSlice &slice, int fieldNode, const Setup &setup) : m_working(setup.working)
{
    const auto &data = slice.data;
    if (data.size() < 2) return;
    const int nf = int(data[0].x), nd = int(data[0].y), taps = int(data[0].w);
    if (taps <= 0 || fieldNode < 0 || fieldNode >= nf) return;
    int focus = 0;
    for (int d = 0; d < nd; ++d) if (std::abs(data[size_t(1 + nf + d)].x) < 1e-6) focus = d;
    // azimuth 0: the cells run field by field, each over the defocus nodes
    const size_t cell = size_t(fieldNode) * size_t(nd) + size_t(focus);
    const size_t base = size_t(data[0].z) + cell * 3 * size_t(taps);
    for (int c = 0; c < 3; ++c) {
        Channel &channel = m_channels[size_t(c)];
        double mass = 0;
        for (int i = 0; i < taps; ++i) {
            const size_t at = base + size_t(c) * size_t(taps) + size_t(i);
            if (at >= data.size()) break;
            const Vec4 &v = data[at];
            if (v.z <= 0) continue;
            const double x = v.x / v.z * setup.toMm, y = v.y / v.z * setup.toMm;
            std::array<double, 9> ray{};
            for (int k = 0; k < 8; ++k) ray[size_t(k)] = x * std::cos(k * kPi / 8) + y * std::sin(k * kPi / 8);
            ray[8] = v.z;
            channel.rays.push_back(ray);
            mass += v.z;
        }
        if (mass <= 0) continue;
        for (auto &ray : channel.rays) ray[8] /= mass;
        channel.share = kLuma[c];
        m_weight += kLuma[c];
    }
}

double lenssharp::Curve::geometric(double nu) const
{
    if (m_weight <= 0) return 0;
    double sum = 0;
    for (size_t k = 0; k < 8; ++k) {
        double re = 0, im = 0;
        for (const Channel &channel : m_channels) {
            for (const auto &ray : channel.rays) {
                const double phase = 2 * kPi * nu * ray[k];
                re += channel.share * ray[8] * std::cos(phase);
                im += channel.share * ray[8] * std::sin(phase);
            }
        }
        sum += std::hypot(re, im) / m_weight;
    }
    return sum / 8;
}

double lenssharp::Curve::operator()(double nu) const
{
    double value = geometric(nu);
    if (m_working > 0) {
        const double cut = nu * kWavelengthMm * m_working; // the frequency over the cut-off 1 / (lambda N)
        value *= cut >= 1 ? 0 : 2 / kPi * (std::acos(cut) - cut * std::sqrt(1 - cut * cut));
    }
    return value;
}

lenssharp::Sharpness lenssharp::measure(const PsfSlice &slice, const Setup &setup)
{
    Sharpness out;
    if (slice.data.size() < 2) return out;
    const int nf = int(slice.data[0].x);
    const Curve centre(slice, 0, setup);
    if (centre.empty()) return out;
    out.noBlur = half([&](double nu) { return centre.geometric(nu); }) >= kLimit;
    if (out.noBlur && setup.working <= 0) return out;
    // MTF50 at each field node; a node no ray reaches takes the one before it
    const double offAxis = std::max(setup.offAxis, 0.0);
    std::vector<double> node(size_t(std::max(nf, 1)));
    node[0] = half(centre);
    for (int f = 1; f < nf; ++f) {
        if (offAxis <= 0) { node[size_t(f)] = node[0]; continue; }
        const Curve curve(slice, f, setup);
        node[size_t(f)] = curve.empty() ? node[size_t(f - 1)] : half(curve);
    }
    // at a picture radius (0 centre, 1 corner), between the nodes around it
    auto at = [&](double radius) {
        const double field = std::min(radius * offAxis, 1.0);
        for (int f = 1; f < nf; ++f) {
            const double hi = slice.data[size_t(1 + f)].x;
            if (field <= hi) {
                const double lo = slice.data[size_t(f)].x;
                const double t = hi > lo ? std::clamp((field - lo) / (hi - lo), 0.0, 1.0) : 0.0;
                return (1 - t) * node[size_t(f - 1)] + t * node[size_t(f)];
            }
        }
        return node.back();
    };
    out.centre = node[0];
    out.halfway = at(0.5);
    out.corner = at(1);
    // the average over the picture's area, on a grid over one quarter of it
    const double halfLong = std::max(setup.frameLong, setup.frameShort) / 2, halfShort = std::min(setup.frameLong, setup.frameShort) / 2;
    const double halfDiagonal = std::hypot(halfLong, halfShort);
    if (!(halfDiagonal > 0)) { out.average = out.centre; return out; }
    constexpr int columns = 30, rows = 20;
    double sum = 0;
    for (int j = 0; j < rows; ++j)
        for (int i = 0; i < columns; ++i)
            sum += at(std::hypot((i + 0.5) / columns * halfLong, (j + 0.5) / rows * halfShort) / halfDiagonal);
    out.average = sum / (columns * rows);
    return out;
}
