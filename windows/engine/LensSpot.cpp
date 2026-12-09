#include "LensSpot.h"
#include <algorithm>
#include <cmath>

namespace {
// lens_bokeh.comp's bracket(): the nodes around `value` and the share of the higher one.
struct Bracket { int lo, hi; double t; };
Bracket bracket(const std::vector<Vec4> &node, int start, int count, double value) {
    for (int i = 1; i < count; ++i) {
        const double hi = node[size_t(start + i)].x;
        if (value <= hi) {
            const double lo = node[size_t(start + i - 1)].x;
            return {i - 1, i, std::clamp((value - lo) / (hi - lo), 0.0, 1.0)};
        }
    }
    return {count - 1, count - 1, 0.0};
}
}

lensspot::Spot lensspot::spot(const PsfSlice &slice, double fieldRadius, double look, double side, const Scales &s) {
    Spot out;
    const auto &node = slice.data;
    if (node.size() < 2) return out;
    const int nf = int(node[0].x), nd = int(node[0].y), rays0 = int(node[0].z), taps = int(node[0].w);
    const int angles = int(node[1].y);
    const Bracket f = bracket(node, 1, nf, std::min(fieldRadius * s.offAxis, 1.0));
    const double bokeh = std::max(s.bokeh, 0.01);
    const double lookFocus = look * std::min(bokeh, 1.0);
    const double defocusScale = s.defocus * (1 + (std::max(bokeh, 1.0) - 1) * std::clamp(look, 0.0, 1.0));
    const double sharpScale = s.sharp > 0 ? s.sharp : s.defocus;
    const double lensDefocus = lookFocus * side * defocusScale * std::max(s.over, 1.0) / std::max(sharpScale, 1e-6);
    // beyond the traced range the spot of its end, enlarged in proportion
    const double nearEnd = node[size_t(1 + nf)].x, farEnd = node[size_t(nf + nd)].x;
    const double traced = std::clamp(lensDefocus, nearEnd, farEnd);
    const double beyond = std::abs(traced) > 1e-6 ? std::max(std::abs(lensDefocus) / std::abs(traced), 1.0) : 1.0;
    const Bracket d = bracket(node, 1 + nf, nd, traced), d0 = bracket(node, 1 + nf, nd, 0.0);
    const int bounds = 1 + nf + nd + (angles > 1 ? angles : 0);
    const int cells[4] = {f.lo * nd + d.lo, f.lo * nd + d.hi, f.hi * nd + d.lo, f.hi * nd + d.hi};
    const double weights[4] = {(1 - f.t) * (1 - d.t), (1 - f.t) * d.t, f.t * (1 - d.t), f.t * d.t};
    const int cells0[4] = {f.lo * nd + d0.lo, f.lo * nd + d0.hi, f.hi * nd + d0.lo, f.hi * nd + d0.hi};
    const double weights0[4] = {(1 - f.t) * (1 - d0.t), (1 - f.t) * d0.t, f.t * (1 - d0.t), f.t * d0.t};
    double support = 0, support0 = 0, sigma = 0;
    const int sigmaBase = rays0 + nf * nd * std::max(angles, 1) * 3 * taps;
    const bool hasSpreads = node.size() >= size_t(sigmaBase + nf * nd * std::max(angles, 1));
    for (int k = 0; k < 4; ++k) {
        support += weights[k] * node[size_t(bounds + cells[k])].x;
        support0 += weights0[k] * node[size_t(bounds + cells0[k])].x;
        if (hasSpreads) sigma += weights[k] * node[size_t(sigmaBase + cells[k])].x;
    }
    const double aberration = std::min(support0, support);
    const double most = std::hypot(sharpScale * aberration, defocusScale);
    double extent = sharpScale * support * beyond;
    out.limited = extent > most;
    extent = std::min(extent, most);
    double radius = support > 1e-6 ? extent / support : defocusScale;
    // the mixed green rays' own spread
    double m = 0, cx = 0, cy = 0, q2 = 0;
    for (int i = 0; i < taps; ++i) {
        Vec4 ray{};
        for (int k = 0; k < 4; ++k) {
            const Vec4 &v = node[size_t(rays0 + cells[k] * 3 * taps + taps + i)];
            ray.x += float(weights[k]) * v.x; ray.y += float(weights[k]) * v.y; ray.z += float(weights[k]) * v.z;
        }
        if (ray.z <= 0) continue;
        const double qx = ray.x / ray.z, qy = ray.y / ray.z;
        m += ray.z; cx += ray.z * qx; cy += ray.z * qy; q2 += ray.z * (qx * qx + qy * qy);
    }
    const double own = m > 0 ? std::sqrt(std::max(q2 / m - (cx * cx + cy * cy) / (m * m), 0.0)) : 0.0;
    out.ownSpread = own;
    out.nodeSpread = sigma;
    // sized by the nodes' spread, the outermost ray still stopped at Maximum radius
    if (support > 1e-6 && own > 1e-6 && sigma > 1e-6) {
        const double wanted = sharpScale * sigma * beyond / own;
        out.limited = wanted > most / support;
        radius = std::min(wanted, most / support);
    }
    out.extent = radius * support;
    out.rms = radius * own;
    return out;
}
