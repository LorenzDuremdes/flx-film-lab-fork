#include "Diffraction.h"

#include <algorithm>
#include <cmath>
#include <complex>
#include <map>
#include <mutex>
#include <tuple>

namespace {
constexpr int M = 512;          // transform size
constexpr int P = 128;          // samples across the pupil's diameter
constexpr double step = double(P) / M; // one PSF sample, in lambda N (0.25)
constexpr double pi = 3.14159265358979323846;

using Complex = std::complex<double>;

void fft(Complex *a, int n, int stride)
{
    for (int i = 1, j = 0; i < n; ++i) {
        int bit = n >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
        if (i < j) std::swap(a[i * stride], a[j * stride]);
    }
    for (int len = 2; len <= n; len <<= 1) {
        const Complex w(std::cos(-2 * pi / len), std::sin(-2 * pi / len));
        for (int i = 0; i < n; i += len) {
            Complex t(1, 0);
            for (int k = 0; k < len / 2; ++k, t *= w) {
                const Complex u = a[(i + k) * stride], v = a[(i + k + len / 2) * stride] * t;
                a[(i + k) * stride] = u + v;
                a[(i + k + len / 2) * stride] = u - v;
            }
        }
    }
}

// The iris as the lens shader draws it: a polygon inscribed in the unit
// circle whose sides bow toward the circle with `curvature`.
double irisLimit(double theta, int blades, double curvature, double rotation)
{
    if (blades < 3) return 1;
    const double h = pi / blades;
    double x = std::fmod(theta - rotation + h, 2 * h);
    if (x < 0) x += 2 * h;
    x -= h;
    return std::cos(h) / std::cos(x) * (1 - curvature) + curvature;
}

DiffractionKernel compute(int blades, double curvature, double rotation, double obstruction, double apodization)
{
    std::vector<Complex> field(size_t(M) * M);
    // 4x4 coverage per sample keeps the edges free of the grid's own
    // staircase, which would add false spikes along the axes.
    constexpr int sub = 4;
    for (int y = 0; y < M; ++y) {
        for (int x = 0; x < M; ++x) {
            const double cx = (x - M / 2) / (P / 2.0), cy = (y - M / 2) / (P / 2.0);
            if (std::hypot(cx, cy) > 1.05) continue;
            double sum = 0;
            for (int j = 0; j < sub; ++j)
                for (int i = 0; i < sub; ++i) {
                    const double px = cx + (i + 0.5 - sub / 2.0) / sub / (P / 2.0);
                    const double py = cy + (j + 0.5 - sub / 2.0) / sub / (P / 2.0);
                    const double r = std::hypot(px, py);
                    if (r > irisLimit(std::atan2(py, px), blades, curvature, rotation) || r < obstruction) continue;
                    sum += std::exp(-0.5 * apodization * r * r); // amplitude
                }
            // centred output: alternate the sign of every other sample
            field[size_t(y) * M + x] = sum / (sub * sub) * (((x + y) & 1) ? -1.0 : 1.0);
        }
    }
    for (int y = 0; y < M; ++y) fft(&field[size_t(y) * M], M, 1);
    for (int x = 0; x < M; ++x) fft(&field[x], M, M);
    std::vector<double> psf(size_t(M) * M);
    double total = 0;
    for (size_t i = 0; i < psf.size(); ++i) total += psf[i] = std::norm(field[i]);
    for (double &v : psf) v /= total;

    // intensity per square lambda N at a point given in lambda N
    auto at = [&](double u, double v) {
        const double fx = u / step + M / 2, fy = v / step + M / 2;
        const int x = int(std::floor(fx)), y = int(std::floor(fy));
        if (x < 0 || y < 0 || x + 1 >= M || y + 1 >= M) return 0.0;
        const double tx = fx - x, ty = fy - y;
        const double *p = &psf[size_t(y) * M + x];
        return ((p[0] * (1 - tx) + p[1] * tx) * (1 - ty) + (p[M] * (1 - tx) + p[M + 1] * tx) * ty) / (step * step);
    };
    // The round part at radius r: a low percentile over all angles leaves
    // the spikes out.
    auto round = [&](double r) {
        std::vector<double> values(360);
        for (int a = 0; a < 360; ++a)
            values[a] = at(r * std::cos(a * pi / 180), r * std::sin(a * pi / 180));
        std::nth_element(values.begin(), values.begin() + 90, values.end());
        return values[90];
    };

    DiffractionKernel k;
    k.rotation = float(rotation);
    const double edges[] = {0, 0.3, 0.75, 1.25, 1.75, 2.3, 3, 4, 5.5, 7.5, 10, 13, 16};
    constexpr double dr = 0.05;
    double centre = 0, roundTotal = 0;
    for (size_t b = 0; b + 1 < std::size(edges); ++b) {
        double energy = 0, moment = 0;
        for (double r = edges[b] + dr / 2; r < edges[b + 1]; r += dr) {
            const double e = round(r) * 2 * pi * r * dr;
            energy += e;
            moment += e * r;
        }
        roundTotal += energy;
        if (b == 0) centre = energy;
        else k.rings.push_back({float(moment / std::max(energy, 1e-30)), float(energy)});
    }

    double spikeTotal = 0;
    if (blades >= 3) {
        k.directions = blades % 2 ? 2 * blades : blades;
        // light along the spike at angle `rotation`, per unit of radius
        auto line = [&](double r) {
            const double c = std::cos(rotation), s = std::sin(rotation), base = round(r);
            double sum = 0;
            for (double t = -2.5; t <= 2.5; t += step)
                sum += std::max(0.0, at(r * c - t * s, r * s + t * c) - base) * step;
            return sum;
        };
        // Beyond the transform the spike falls off as 1/r^2.
        double fit = 0;
        int fits = 0;
        for (double r = 30; r <= 58; r += 1) { fit += line(r) * r * r; ++fits; }
        fit /= fits;
        // 34 bands, each 1.28x wider than the last, from 1.5 to about 7000
        // lambda N: far enough that a lamp's stars reach a tenth of the half
        // diagonal even on large formats, where lambda N is a fraction of a
        // pixel.
        constexpr int bands = 34;
        const double lo = 1.5, hi = 1.5 * std::pow(400.0, 34.0 / 24.0);
        for (int b = 0; b < bands; ++b) {
            const double a = lo * std::pow(hi / lo, double(b) / bands), e = lo * std::pow(hi / lo, double(b + 1) / bands);
            double energy = 0, moment = 0;
            if (e <= 58) {
                for (double r = a; r < e; r += step / 2) {
                    const double v = line(r + step / 4) * step / 2;
                    energy += v;
                    moment += v * (r + step / 4);
                }
            } else {
                const double from = std::max(a, 58.0);
                if (a < 58)
                    for (double r = a; r < 58; r += step / 2) {
                        const double v = line(r + step / 4) * step / 2;
                        energy += v;
                        moment += v * (r + step / 4);
                    }
                energy += fit * (1 / from - 1 / e);
                moment += fit * std::log(e / from);
            }
            k.spikes.push_back({float(moment / std::max(energy, 1e-30)), float(energy)});
            k.spikeWidths.push_back(float(e - a));
            spikeTotal += energy;
        }
    }
    // Everything the taps carry adds up to one, so the frame keeps its light.
    const double all = roundTotal + spikeTotal * k.directions;
    k.centre = float(centre / all);
    for (auto &ring : k.rings) ring.energy = float(ring.energy / all);
    for (auto &spike : k.spikes) spike.energy = float(spike.energy / all);
    k.spikeEnergy = float(spikeTotal * k.directions / all);
    return k;
}
} // namespace

DiffractionKernel diffraction::kernel(int blades, double curvature, double rotation, double obstruction, double apodization)
{
    static std::mutex lock;
    static std::map<std::tuple<int, float, float, float, float>, DiffractionKernel> cache;
    // Rounded so that nearby apertures share a table.
    const auto key = std::make_tuple(blades, float(std::round(curvature * 100) / 100),
                                     float(std::round(rotation * 1000) / 1000),
                                     float(std::round(obstruction * 100) / 100), float(std::round(apodization * 20) / 20));
    std::lock_guard<std::mutex> guard(lock);
    if (auto it = cache.find(key); it != cache.end()) return it->second;
    if (cache.size() > 64) cache.clear();
    return cache[key] = compute(blades, std::get<1>(key), std::get<2>(key), std::get<3>(key), std::get<4>(key));
}
