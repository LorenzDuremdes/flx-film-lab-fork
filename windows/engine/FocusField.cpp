#include "FocusField.h"
#include "ContentHash.h"
#include "FocusMap.h"
#include "MaskRasterizer.h"

#include <algorithm>
#include <array>
#include <cstdio>
#include <functional>
#include <limits>
#include <queue>
#include <atomic>
#include <cmath>
#include <mutex>
#include <sstream>

namespace {

std::atomic<uint64_t> nextId{1};

// The map's size for a frame of these proportions: 1024 along its long edge
// whatever size the frame is rendered at, so the preview, the loupe and the
// export read the same field.
maskraster::Size fieldSize(int frameWidth, int frameHeight)
{
    const double w = std::max(frameWidth, 1), h = std::max(frameHeight, 1);
    const double scale = maskraster::kMapMaxDimension / std::max(w, h);
    return {std::max(int(std::lround(w * scale)), 1), std::max(int(std::lround(h * scale)), 1)};
}

} // namespace

FocusSurround FocusSurround::of(const LensSimulation &lens, double longEdge)
{
    FocusSurround s;
    LensSimulation &l = s.shape;
    l.cx = lens.cx; l.cy = lens.cy; l.size = lens.size; l.falloff = lens.falloff; l.aspect = lens.aspect;
    l.angle = lens.angle; l.mode = lens.mode; l.inverted = lens.inverted; l.falloffLocked = lens.falloffLocked;
    l.falloffAspect = lens.falloffAspect; l.falloffAngle = lens.falloffAngle; l.falloffMode = lens.falloffMode;
    l.focusShapeOn = lens.focusShapeOn;
    s.longEdge = longEdge;
    return s;
}

namespace {

// The most and the least blurred points the focus shape gives outside the
// coverage's outline (coverage under a half) and within `radius` map pixels
// of it, by a chamfer distance (3-4) to the nearest point inside, and the
// most blurred point inside it. -1 where there is no such point.
struct Around {
    double most = -1, least = -1, inside = -1;
};

Around surroundingShares(const std::vector<float> &coverage, int w, int h, double radius, const FocusMap &shape)
{
    constexpr int far = 1 << 28;
    std::vector<int> d(coverage.size());
    for (size_t i = 0; i < coverage.size(); ++i)
        d[i] = coverage[i] >= 0.5f ? 0 : far;
    const auto relax = [&](int x, int y, int dx, int dy, int cost) {
        const int nx = x + dx, ny = y + dy;
        if (nx < 0 || ny < 0 || nx >= w || ny >= h)
            return;
        int &here = d[size_t(y) * w + x];
        here = std::min(here, d[size_t(ny) * w + nx] + cost);
    };
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            relax(x, y, -1, 0, 3); relax(x, y, 0, -1, 3); relax(x, y, -1, -1, 4); relax(x, y, 1, -1, 4);
        }
    for (int y = h - 1; y >= 0; --y)
        for (int x = w - 1; x >= 0; --x) {
            relax(x, y, 1, 0, 3); relax(x, y, 0, 1, 3); relax(x, y, 1, 1, 4); relax(x, y, -1, 1, 4);
        }
    const int reach = int(std::ceil(radius * 3));
    Around out;
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const int at = d[size_t(y) * w + x];
            if (at > reach)
                continue;
            const double share = shape.shapeShare((x + 0.5) / w, (y + 0.5) / h);
            if (at == 0) {
                out.inside = std::max(out.inside, share);
            } else {
                out.most = std::max(out.most, share);
                out.least = out.least < 0 ? share : std::min(out.least, share);
            }
        }
    return out;
}

// The most blurred point inside the coverage's outline (coverage from a half).
double insideShare(const std::vector<float> &coverage, int w, int h, const FocusMap &shape)
{
    double most = -1;
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x)
            if (coverage[size_t(y) * w + x] >= 0.5f)
                most = std::max(most, shape.shapeShare((x + 0.5) / w, (y + 0.5) / h));
    return most;
}

// A two-point mask's course from its first picked point to its second, 0 to
// 1 per pixel of a map of width x height of the frame: the pixel's place
// along the line between them (in pixels, so the frame's proportions
// count), 0 at and before the first, 1 at and past the second. Weight
// bends it (left keeps it near 0 for longer, right reaches 1 sooner); a
// smoothstep leaves no kink at either end.
std::vector<float> twoPointCourse(const FocusMask &mask, int width, int height)
{
    std::vector<float> course(size_t(std::max(width, 0)) * std::max(height, 0), 0.0f);
    const double ax = mask.pointX * width, ay = mask.pointY * height;
    const double dx = mask.point2X * width - ax, dy = mask.point2Y * height - ay;
    const double length2 = dx * dx + dy * dy;
    if (length2 < 1e-6)
        return course;
    const double bend = std::pow(4.0, -std::clamp(mask.pointWeight, -100.0, 100.0) / 100);
    for (int y = 0; y < height; ++y)
        for (int x = 0; x < width; ++x) {
            const double t = std::clamp(((x + 0.5 - ax) * dx + (y + 0.5 - ay) * dy) / length2, 0.0, 1.0);
            const double u = std::pow(t, bend);
            course[size_t(y) * width + x] = float(u * u * (3 - 2 * u));
        }
    return course;
}

} // namespace

std::shared_ptr<const FocusField> FocusField::make(const std::vector<FocusMask> &masks, int frameWidth, int frameHeight,
                                                   const FocusSurround &surround)
{
    if (std::none_of(masks.begin(), masks.end(), [](const FocusMask &m) { return m.enabled; }))
        return nullptr;
    const maskraster::Size size = fieldSize(frameWidth, frameHeight);
    auto field = std::make_shared<FocusField>();
    field->width = size.width;
    field->height = size.height;
    field->gain.assign(size_t(size.width) * size.height, 1.0f);
    field->offset.assign(size_t(size.width) * size.height, 0.0f);
    field->outside.assign(size_t(size.width) * size.height, 0.0f);
    field->cap.assign(size_t(size.width) * size.height, 0.0f);
    field->capGain.assign(size_t(size.width) * size.height, 1.0f);
    field->id = nextId++;
    // what adaptive masks measure their surroundings against: the frame's most blurred point
    const FocusMap shape(surround.shape, frameWidth, frameHeight, 0);
    const double largest = surround.active() ? shape.largestShare() : 1;
    const double largestRoot = std::pow(largest, 1 / focusMaskCurve);
    for (const FocusMask &mask : masks) {
        if (!mask.enabled)
            continue;
        const std::vector<float> coverage = maskArea(mask, size.width, size.height);
        // Deblur / blur, on the progressive scale (the masks mix the shares' roots)
        const float amount = float(std::clamp(mask.amount, -100.0, 100.0) / 100);
        const float a = std::abs(amount);
        const float focus = float(std::clamp(mask.respectFocus, 0.0, 100.0) / 100);
        const float falloff = float(std::clamp(mask.respectFalloff, 0.0, 100.0) / 100);
        // The feather is three box blurs over running sums, whose rounding
        // leaves a millionth of coverage on the rows and columns past the
        // outline and takes as much off its inside. The first and last
        // thousandth count as none and all, so that a mask changes nothing
        // at all where it does not reach.
        constexpr float none = 1.0f / 1024;
        // Adaptive blur: the mask's full blur, as a fraction of the frame's
        // on the root scale. Adaptive deblur: how far its most blurred point
        // comes down, as a fraction of its root (1: not at all).
        float reachAll = 1, keepAll = 0;
        // Two picked points: the target's root runs from the first point's
        // to the second's along the line between them, per map pixel.
        std::vector<float> reachAt, keepAt;
        if (amount != 0 && mask.adaptive && surround.active() && largestRoot > 0) {
            double target = -1, inside = -1;
            if (mask.fromPoint) {
                target = shape.shapeShare(std::clamp(mask.pointX, 0.0, 1.0), std::clamp(mask.pointY, 0.0, 1.0));
                if (amount < 0)
                    inside = insideShare(coverage, size.width, size.height, shape);
            } else {
                const double radius = mask.searchRadius * std::max(size.width, size.height) / surround.longEdge;
                const Around around = surroundingShares(coverage, size.width, size.height, std::max(radius, 1.0), shape);
                target = amount > 0 ? around.most : around.least;
                inside = around.inside;
            }
            if (amount > 0 && target >= 0)
                reachAll = float(std::clamp(std::pow(target, 1 / focusMaskCurve) / largestRoot, 0.0, 1.0));
            if (amount < 0 && target >= 0 && inside > 0)
                keepAll = float(std::clamp(std::pow(target / inside, 1 / focusMaskCurve), 0.0, 1.0));
            if (mask.fromPoint && mask.twoPoints && target >= 0 && (amount > 0 || inside > 0)) {
                const double second =
                    shape.shapeShare(std::clamp(mask.point2X, 0.0, 1.0), std::clamp(mask.point2Y, 0.0, 1.0));
                const std::vector<float> course = twoPointCourse(mask, size.width, size.height);
                const double rootA = std::pow(target, 1 / focusMaskCurve), rootB = std::pow(second, 1 / focusMaskCurve);
                const double insideRoot = amount < 0 ? std::pow(inside, 1 / focusMaskCurve) : 1;
                (amount > 0 ? reachAt : keepAt).resize(course.size());
                for (size_t i = 0; i < course.size(); ++i) {
                    const double root = rootA + (rootB - rootA) * course[i];
                    if (amount > 0)
                        reachAt[i] = float(std::clamp(root / largestRoot, 0.0, 1.0));
                    else
                        keepAt[i] = float(std::clamp(root / insideRoot, 0.0, 1.0));
                }
            }
        }
        // Adaptive deblur with Respect fall-off: at most down to the share
        // made flatter (the root over focusMaskSteeper, the mirror of the
        // blur side's steeper target), so what lies further from the focus
        // stays more blurred under the mask, only less.
        const float keepLeast = amount < 0 && mask.adaptive ? falloff / float(focusMaskSteeper) : 0.0f;
        keepAll = std::max(keepAll, keepLeast);
        for (size_t i = 0; i < coverage.size(); ++i) {
            const float m = std::clamp((coverage[i] - none) / (1 - 2 * none), 0.0f, 1.0f);
            const float ma = m * a;
            if (ma == 0)
                continue;
            const float reach = reachAt.empty() ? reachAll : reachAt[i];
            const float keep = keepAt.empty() ? keepAll : std::max(keepAt[i], keepLeast);
            // Deblur: the share toward 0 by the amount (adaptive: toward
            // `keep` of itself). Blur: toward the target of FocusField.h, by
            // the two respects.
            const bool blurs = amount > 0;
            const float scale = blurs ? 1 - ma + ma * focus * falloff * float(focusMaskSteeper) : 1 - ma * (1 - keep);
            field->gain[i] *= scale;
            field->offset[i] = field->offset[i] * scale + (blurs ? ma * (1 - focus) * reach : 0.0f);
            field->outside[i] = field->outside[i] * scale + (blurs ? ma * focus * (1 - falloff) * reach : 0.0f);
            // The ceiling, cap + capGain q (FocusField.h): what the mask
            // gives at full amount, (1 - m) q + m min(T, reach), is at most
            // (1 - m) q + m reach. It follows the coverage, not the amount:
            // a lower amount stops at the same blur and only gets there
            // later, and in the feather the blur falls off with the
            // coverage instead of the steeper target running into it.
            if (blurs) {
                field->cap[i] = field->cap[i] * (1 - m) + reach * m;
                field->capGain[i] *= 1 - m;
            } else {
                field->cap[i] *= scale;
                field->capGain[i] *= scale;
            }
        }
    }
    return field;
}

namespace {
std::vector<float> foundArea(const FocusObject &found, int width, int height);
}

std::vector<float> FocusField::maskArea(const FocusMask &mask, int width, int height)
{
    std::vector<float> coverage;
    if (featherAlongReady(mask)) {
        // the feather along the object, made by the app from the picture
        // (a colour or lightness mask's with its range in it)
        coverage = foundArea(mask.featherArea, width, height);
        if (mask.inverted)
            for (float &c : coverage)
                c = 1 - c;
        if (mask.shape == 4)
            return coverage;
    } else if (mask.shape == 3) {
        coverage = brushArea(mask, width, height);
    } else if (mask.shape == 4) {
        // the whole frame, or where its brush strokes went when it has any:
        // what its range keeps there is the mask (inverted, the rest)
        coverage.assign(size_t(std::max(width, 0)) * std::max(height, 0), 1.0f);
        if (!mask.strokes.empty()) {
            FocusMask painted = mask;
            painted.inverted = false;
            coverage = brushArea(painted, width, height);
        }
        if (mask.ranged() && mask.rangeFor == rangeKey(mask) && !mask.rangeArea.empty()) {
            const std::vector<float> kept = rangeKept(mask, width, height);
            for (size_t i = 0; i < coverage.size() && i < kept.size(); ++i)
                coverage[i] *= kept[i];
        } else {
            // nothing picked yet: the mask covers nothing
            std::fill(coverage.begin(), coverage.end(), 0.0f);
        }
        if (mask.inverted)
            for (float &c : coverage)
                c = 1 - c;
        return coverage;
    } else {
        // An outline is filled pixel by pixel of this small map: without a
        // feather its edge would show in the picture as steps of the map's
        // pixels. One map pixel of feather at the least draws it smooth.
        maskraster::Geometry geometry;
        geometry.shape = mask.shape == 0 ? MaskShape::Polygon : mask.shape == 2 ? MaskShape::Gradient : MaskShape::Oval;
        for (const FocusMaskPoint &p : mask.points)
            geometry.points.push_back({p.x, p.y});
        geometry.feather = std::max(mask.feather, 1.0 / std::max(std::min(width, height), 1));
        geometry.inverted = mask.inverted;
        if (mask.shape == 2 && mask.gradientFeather > 0) {
            // the ramp softened before Invert (maskraster leaves a gradient's alone)
            geometry.inverted = false;
            coverage = maskraster::coverage(geometry, width, height);
            maskraster::feather(coverage, width, height, float(mask.gradientFeather * std::min(width, height)));
            if (mask.inverted)
                for (float &c : coverage)
                    c = 1 - c;
        } else {
            coverage = maskraster::coverage(geometry, width, height);
        }
    }
    if (mask.ranged() && mask.rangeFor == rangeKey(mask) && !mask.rangeArea.empty()) {
        const std::vector<float> kept = rangeKept(mask, width, height);
        for (size_t i = 0; i < coverage.size() && i < kept.size(); ++i)
            coverage[i] *= kept[i];
    }
    return coverage;
}

std::vector<float> FocusField::rangeKept(const FocusMask &mask, int width, int height)
{
    if (!mask.ranged() || mask.rangeFor != rangeKey(mask) || mask.rangeArea.empty())
        return std::vector<float>(size_t(std::max(width, 0)) * std::max(height, 0), 1.0f);
    return foundArea(mask.rangeArea, width, height);
}

std::string FocusField::featherKey(const FocusMask &mask)
{
    if (!mask.featherAlong || mask.shape == 2)
        return {};
    std::ostringstream key;
    key.precision(9);
    key << "a1 " << mask.shape << ' ' << mask.feather << ' ' << mask.objectTolerance;
    for (const FocusMaskPoint &p : mask.points)
        key << ' ' << p.x << ',' << p.y;
    uint64_t found = 0xcbf29ce484222325ull;
    for (const FocusBrushStroke &stroke : mask.strokes) {
        key << " s" << stroke.radius << (stroke.subtract ? '-' : '+') << (stroke.smart ? 'f' : '.')
            << (stroke.autoMask ? 'a' : '.');
        for (const FocusMaskPoint &p : stroke.points)
            key << ' ' << p.x << ',' << p.y;
        if (stroke.smart || stroke.autoMask) {
            key << " w" << stroke.found.width << 'x' << stroke.found.height;
            found = contentHash(stroke.found.values.data(), stroke.found.values.size(), found);
        }
    }
    if (mask.shape == 4) {
        const bool kept = mask.ranged() && mask.rangeFor == rangeKey(mask) && !mask.rangeArea.empty();
        key << " r" << rangeKey(mask) << (kept ? " k" : " -");
        if (kept) {
            key << mask.rangeArea.width << 'x' << mask.rangeArea.height;
            found = contentHash(mask.rangeArea.values.data(), mask.rangeArea.values.size(), found);
        }
    }
    // the settings in full would be long: their hash names them
    const std::string all = key.str();
    const uint64_t h = contentHash(all.data(), all.size(), found);
    char out[24];
    std::snprintf(out, sizeof out, "a1-%016llx", static_cast<unsigned long long>(h));
    return out;
}

bool FocusField::featherAlongReady(const FocusMask &mask)
{
    return mask.featherAlong && mask.shape != 2 && !mask.featherArea.empty() && !mask.featherFor.empty()
           && mask.featherFor == featherKey(mask);
}

std::vector<float> FocusField::coreArea(const FocusMask &mask, int width, int height)
{
    const size_t count = size_t(std::max(width, 0)) * std::max(height, 0);
    if (mask.shape == 3)
        return brushCoverage(mask, width, height);
    if (mask.shape == 4) {
        std::vector<float> area = mask.strokes.empty() ? std::vector<float>(count, 1.0f) : brushCoverage(mask, width, height);
        if (mask.ranged() && mask.rangeFor == rangeKey(mask) && !mask.rangeArea.empty()) {
            const std::vector<float> kept = rangeKept(mask, width, height);
            for (size_t i = 0; i < area.size() && i < kept.size(); ++i)
                area[i] *= kept[i];
        } else {
            std::fill(area.begin(), area.end(), 0.0f);
        }
        return area;
    }
    if (mask.shape == 2)
        return std::vector<float>(count, 0.0f);
    // the outline filled with an edge one map pixel soft
    maskraster::Geometry geometry;
    geometry.shape = mask.shape == 0 ? MaskShape::Polygon : MaskShape::Oval;
    for (const FocusMaskPoint &p : mask.points)
        geometry.points.push_back({p.x, p.y});
    geometry.feather = 1.0 / std::max(std::min(width, height), 1);
    geometry.inverted = false;
    return maskraster::coverage(geometry, width, height);
}

FocusObject FocusField::featherAlongOf(const FocusMask &mask, const std::vector<float> &lab, int width, int height)
{
    FocusObject out;
    out.width = width;
    out.height = height;
    const size_t count = size_t(std::max(width, 0)) * std::max(height, 0);
    out.values.assign(count, 0);
    if (count == 0 || lab.size() != count * 3)
        return out;
    const auto smoothstep = [](double t) {
        t = std::clamp(t, 0.0, 1.0);
        return t * t * (3 - 2 * t);
    };
    const std::vector<float> area = coreArea(mask, width, height);
    std::vector<uint8_t> core(count, 0);
    size_t cores = 0;
    for (size_t i = 0; i < count; ++i)
        if (area[i] >= 0.5f) {
            core[i] = 1;
            ++cores;
        }
    if (cores == 0)
        return out;

    // the picture softened a little (1 2 1 across and down), so that noise
    // does not count as colour edges
    std::vector<float> soft(lab.size()), across(lab.size());
    for (int y = 0; y < height; ++y)
        for (int x = 0; x < width; ++x)
            for (int c = 0; c < 3; ++c) {
                const auto at = [&](int xx) { return lab[(size_t(y) * width + std::clamp(xx, 0, width - 1)) * 3 + c]; };
                across[(size_t(y) * width + x) * 3 + c] = 0.25f * at(x - 1) + 0.5f * at(x) + 0.25f * at(x + 1);
            }
    for (int y = 0; y < height; ++y)
        for (int x = 0; x < width; ++x)
            for (int c = 0; c < 3; ++c) {
                const auto at = [&](int yy) { return across[(size_t(std::clamp(yy, 0, height - 1)) * width + x) * 3 + c]; };
                soft[(size_t(y) * width + x) * 3 + c] = 0.25f * at(y - 1) + 0.5f * at(y) + 0.25f * at(y + 1);
            }

    // Four colours of the area (k-means, started from the colour nearest
    // the area's mean and then each time the one furthest from those
    // chosen), from at most 20000 of its pixels, evenly spread.
    std::vector<size_t> samples;
    samples.reserve(std::min<size_t>(cores, 20000));
    const size_t stride = std::max<size_t>(cores / 20000, 1);
    for (size_t i = 0, seen = 0; i < count; ++i)
        if (core[i] && seen++ % stride == 0)
            samples.push_back(i);
    const auto distance2 = [&](size_t i, const std::array<double, 3> &c) {
        const float *v = &soft[i * 3];
        const double dl = v[0] - c[0], da = v[1] - c[1], db = v[2] - c[2];
        return dl * dl + da * da + db * db;
    };
    std::array<double, 3> mean{0, 0, 0};
    for (size_t i : samples)
        for (int c = 0; c < 3; ++c)
            mean[c] += soft[i * 3 + c] / double(samples.size());
    std::vector<std::array<double, 3>> centres;
    {
        size_t first = samples.front();
        double best = 1e300;
        for (size_t i : samples)
            if (const double d = distance2(i, mean); d < best) {
                best = d;
                first = i;
            }
        centres.push_back({soft[first * 3], soft[first * 3 + 1], soft[first * 3 + 2]});
    }
    std::vector<double> nearest(samples.size(), 1e300);
    while (centres.size() < 4) {
        size_t far = 0;
        double best = -1;
        for (size_t k = 0; k < samples.size(); ++k) {
            nearest[k] = std::min(nearest[k], distance2(samples[k], centres.back()));
            if (nearest[k] > best) {
                best = nearest[k];
                far = samples[k];
            }
        }
        if (best <= 1e-6)
            break;   // fewer than four colours
        centres.push_back({soft[far * 3], soft[far * 3 + 1], soft[far * 3 + 2]});
    }
    for (int round = 0; round < 12; ++round) {
        std::vector<std::array<double, 3>> sum(centres.size(), {0, 0, 0});
        std::vector<size_t> n(centres.size(), 0);
        for (size_t i : samples) {
            size_t k = 0;
            double best = 1e300;
            for (size_t c = 0; c < centres.size(); ++c)
                if (const double d = distance2(i, centres[c]); d < best) {
                    best = d;
                    k = c;
                }
            for (int c = 0; c < 3; ++c)
                sum[k][c] += soft[i * 3 + c];
            ++n[k];
        }
        for (size_t c = 0; c < centres.size(); ++c)
            if (n[c] > 0)
                for (int j = 0; j < 3; ++j)
                    centres[c][j] = sum[c][j] / double(n[c]);
    }

    // how unlike the area each pixel is, 0 to 1
    const double t = objectToleranceDE(std::clamp(mask.objectTolerance, 0.0, 100.0));
    std::vector<float> unlike(count);
    for (size_t i = 0; i < count; ++i) {
        double best = 1e300;
        for (const auto &c : centres)
            best = std::min(best, distance2(i, c));
        unlike[i] = float(smoothstep((std::sqrt(best) - t) / t));
    }

    // the shortest way out from the area, no further than the feather
    const double feather = std::max(mask.feather * std::min(width, height), 1.0);
    const float limit = float(feather);
    std::vector<float> way(count, std::numeric_limits<float>::infinity());
    using Step = std::pair<float, uint32_t>;
    std::priority_queue<Step, std::vector<Step>, std::greater<Step>> open;
    for (size_t i = 0; i < count; ++i)
        if (core[i]) {
            way[i] = 0;
            open.push({0.0f, uint32_t(i)});
        }
    constexpr int dx[8] = {1, -1, 0, 0, 1, 1, -1, -1};
    constexpr int dy[8] = {0, 0, 1, -1, 1, -1, 1, -1};
    while (!open.empty()) {
        const auto [g, at] = open.top();
        open.pop();
        if (g > way[at] || g >= limit)
            continue;
        const int x = int(at % uint32_t(width)), y = int(at / uint32_t(width));
        const float *here = &soft[size_t(at) * 3];
        for (int k = 0; k < 8; ++k) {
            const int nx = x + dx[k], ny = y + dy[k];
            if (nx < 0 || ny < 0 || nx >= width || ny >= height)
                continue;
            const size_t next = size_t(ny) * width + nx;
            if (core[next])
                continue;
            const float length = k < 4 ? 1.0f : 1.41421356f;
            const float *there = &soft[next * 3];
            const float jump = std::sqrt((here[0] - there[0]) * (here[0] - there[0]) + (here[1] - there[1]) * (here[1] - there[1])
                                         + (here[2] - there[2]) * (here[2] - there[2]));
            const float cost = length * (1 + float(feather / 2) * 0.5f * (unlike[at] + unlike[next]))
                               + 3 * std::max(jump - 2 * length, 0.0f);
            if (const float to = g + cost; to < way[next]) {
                way[next] = to;
                if (to < limit)
                    open.push({to, uint32_t(next)});
            }
        }
    }
    for (size_t i = 0; i < count; ++i) {
        const double c = core[i] ? 1.0 : way[i] >= limit ? 0.0 : smoothstep(1 - way[i] / feather);
        out.values[i] = uint8_t(std::lround(c * 255));
    }
    return out;
}

std::string FocusField::rangeKey(const FocusMask &mask)
{
    if (!mask.ranged())
        return {};
    std::ostringstream key;
    key.precision(6);
    key << (mask.rangeColour ? 'c' : '-') << (mask.rangeLuminance ? 'l' : '-');
    if (mask.rangeColour) {
        key << ' ' << mask.rangeAmount;
        for (const FocusRangeColour &c : mask.rangeColours)
            key << ' ' << c.l << ',' << c.a << ',' << c.b;
    }
    if (mask.rangeLuminance)
        key << ' ' << mask.rangeLow << '-' << mask.rangeHigh << '~' << mask.rangeSmooth;
    return key.str();
}

FocusObject FocusField::rangeOf(const FocusMask &mask, const std::vector<float> &lab, int width, int height)
{
    FocusObject out;
    out.width = width;
    out.height = height;
    out.values.assign(size_t(std::max(width, 0)) * std::max(height, 0), 255);
    if (lab.size() != out.values.size() * 3)
        return out;
    const bool colour = mask.rangeColour && !mask.rangeColours.empty();
    const double t = 2 + 0.38 * std::clamp(mask.rangeAmount, 0.0, 100.0);
    const double low = std::min(mask.rangeLow, mask.rangeHigh), high = std::max(mask.rangeLow, mask.rangeHigh);
    const double smooth = std::max(mask.rangeSmooth, 0.0);
    const auto smoothstep = [](double e0, double e1, double x) {
        if (e1 <= e0)
            return x < e0 ? 0.0 : 1.0;
        const double u = std::clamp((x - e0) / (e1 - e0), 0.0, 1.0);
        return u * u * (3 - 2 * u);
    };
    for (size_t i = 0; i < out.values.size(); ++i) {
        const float *v = &lab[i * 3];
        double keep = 1;
        if (colour) {
            double nearest = 1e30;
            for (const FocusRangeColour &c : mask.rangeColours) {
                const double dl = 0.5 * (v[0] - c.l), da = v[1] - c.a, db = v[2] - c.b;
                nearest = std::min(nearest, dl * dl + da * da + db * db);
            }
            keep *= std::clamp((2 * t - std::sqrt(nearest)) / t, 0.0, 1.0);
        }
        if (mask.rangeLuminance)
            keep *= smoothstep(low - smooth, low, v[0]) * (1 - smoothstep(high, high + smooth, v[0]));
        out.values[i] = uint8_t(std::lround(std::clamp(keep, 0.0, 1.0) * 255));
    }
    return out;
}

// The warp as lens_character.comp draws it (keep the two in step): the
// output pixel at (x, y) reads the picture at the returned place. Green's
// image; red and blue lie their lateral shift beside it.
void FocusField::source(const FocusWarp &warp, double frameWidth, double frameHeight, double &x, double &y)
{
    const double cx = 0.5 * frameWidth, cy = 0.5 * frameHeight;
    const double half = 0.5 * std::hypot(frameWidth, frameHeight);
    const double dx = x - cx, dy = y - cy, length = std::hypot(dx, dy);
    if (length <= 1e-4 || !warp.active())
        return;
    const double r = length / half, at = std::min(r, 1.0);
    double distortion = warp.nodes.back().distortion;
    if (at <= warp.nodes.front().field) {
        distortion = warp.nodes.front().distortion;
    } else {
        for (size_t i = 1; i < warp.nodes.size(); ++i) {
            if (at <= warp.nodes[i].field) {
                const double t = (at - warp.nodes[i - 1].field) / std::max(warp.nodes[i].field - warp.nodes[i - 1].field, 1e-6);
                distortion = warp.nodes[i - 1].distortion + (warp.nodes[i].distortion - warp.nodes[i - 1].distortion) * t;
                break;
            }
        }
    }
    const double radius = r / (1 + warp.gain * distortion) * warp.fill * half;
    double bent = 1;
    if (warp.fades) {
        const FocusMap shape(warp.shape, frameWidth, frameHeight, 0);
        const double t = std::clamp(std::abs(shape.at(x / frameWidth, y / frameHeight, 0)) / 0.12, 0.0, 1.0);
        bent = t * t * (3 - 2 * t);
    }
    x += (cx + dx / length * radius - x) * bent;
    y += (cy + dy / length * radius - y) * bent;
}

// The warp moves a point by a few hundredths of the frame and changes slowly
// across it, so stepping back by what it moved the last guess closes in fast.
void FocusField::shown(const FocusWarp &warp, double frameWidth, double frameHeight, double &x, double &y)
{
    if (!warp.active())
        return;
    const double px = x, py = y;
    double missed = 0;
    for (int i = 0; i < 5; ++i) {
        double sx = x, sy = y;
        source(warp, frameWidth, frameHeight, sx, sy);
        missed = std::hypot(sx - px, sy - py);
        x -= sx - px;
        y -= sy - py;
    }
    if (missed < 0.01)
        return;
    // Where the warp fades in steeply, just outside the focus shape, the
    // steps overshoot. The warp moves a point along its line through the
    // frame's centre, so the place is found on that line by halving.
    const double cx = 0.5 * frameWidth, cy = 0.5 * frameHeight;
    const double length = std::hypot(px - cx, py - cy);
    if (length <= 1e-4)
        return;
    const double ux = (px - cx) / length, uy = (py - cy) / length;
    double low = 0, high = 3 * length + 1;
    for (int i = 0; i < 40; ++i) {
        const double middle = 0.5 * (low + high);
        double sx = cx + ux * middle, sy = cy + uy * middle;
        source(warp, frameWidth, frameHeight, sx, sy);
        if ((sx - cx) * ux + (sy - cy) * uy < length)
            low = middle;
        else
            high = middle;
    }
    x = cx + ux * 0.5 * (low + high);
    y = cy + uy * 0.5 * (low + high);
}

std::shared_ptr<const FocusField> FocusField::of(const std::vector<FocusMask> &masks, int frameWidth, int frameHeight,
                                                 const FocusWarp &warp, const FocusSurround &surroundOf)
{
    // only adaptive masks read the focus shape: without them one field serves every shape
    const bool adapts = std::any_of(masks.begin(), masks.end(),
                                    [](const FocusMask &m) { return m.enabled && m.adaptive && m.amount != 0; });
    const FocusSurround surround = adapts ? surroundOf : FocusSurround{};
    if (std::none_of(masks.begin(), masks.end(), [](const FocusMask &m) { return m.enabled; }))
        return nullptr;
    struct Kept {
        std::vector<FocusMask> masks;
        maskraster::Size size;
        FocusWarp warp;
        FocusSurround surround;
        std::shared_ptr<const FocusField> field;
    };
    static std::mutex lock;
    static std::vector<Kept> kept;
    const maskraster::Size size = fieldSize(frameWidth, frameHeight);
    const FocusWarp none;
    const FocusWarp &bend = warp.active() ? warp : none;
    const std::lock_guard guard(lock);
    const auto find = [&](const FocusWarp &w) -> std::shared_ptr<const FocusField> {
        for (const Kept &k : kept)
            if (k.size.width == size.width && k.size.height == size.height && k.masks == masks && k.warp == w &&
                k.surround == surround)
                return k.field;
        return nullptr;
    };
    // the list as it is now and as it was a moment ago, in the picture's own
    // place and through the lens, at the preview's and the export's proportions
    const auto keep = [&](const FocusWarp &w, std::shared_ptr<const FocusField> field) {
        if (kept.size() >= 8)
            kept.erase(kept.begin());
        kept.push_back({masks, size, w, surround, field});
        return field;
    };
    if (const auto found = find(bend))
        return found;
    std::shared_ptr<const FocusField> plain = find(none);
    if (!plain)
        plain = keep(none, make(masks, frameWidth, frameHeight, surround));
    if (!bend.active())
        return plain;
    // Through the lens: each pixel of the map takes the masks' values from
    // where the lens shows it. That place is worked out at every fourth
    // pixel and read linearly between them: it changes slowly.
    auto field = std::make_shared<FocusField>();
    field->width = size.width;
    field->height = size.height;
    field->gain.resize(plain->gain.size());
    field->offset.resize(plain->offset.size());
    field->outside.resize(plain->outside.size());
    field->cap.resize(plain->cap.size());
    field->capGain.resize(plain->capGain.size());
    field->id = nextId++;
    constexpr int step = 4;
    const int gridWidth = (size.width + step - 1) / step + 1, gridHeight = (size.height + step - 1) / step + 1;
    std::vector<double> gridX(size_t(gridWidth) * gridHeight), gridY(gridX.size());
    for (int gy = 0; gy < gridHeight; ++gy) {
        for (int gx = 0; gx < gridWidth; ++gx) {
            double x = (gx * step + 0.5) / size.width * frameWidth, y = (gy * step + 0.5) / size.height * frameHeight;
            shown(bend, frameWidth, frameHeight, x, y);
            gridX[size_t(gy) * gridWidth + gx] = x / frameWidth;
            gridY[size_t(gy) * gridWidth + gx] = y / frameHeight;
        }
    }
    for (int y = 0; y < size.height; ++y) {
        const int gy = y / step;
        const double ty = double(y % step) / step;
        for (int x = 0; x < size.width; ++x) {
            const int gx = x / step;
            const double tx = double(x % step) / step;
            const auto mix = [&](const std::vector<double> &grid) {
                const size_t at = size_t(gy) * gridWidth + gx;
                return (grid[at] * (1 - tx) + grid[at + 1] * tx) * (1 - ty) +
                       (grid[at + gridWidth] * (1 - tx) + grid[at + gridWidth + 1] * tx) * ty;
            };
            double g = 1, o = 0, e = 0, c = 0, cg = 1;
            plain->sample(mix(gridX), mix(gridY), g, o, e, c, cg);
            field->gain[size_t(y) * size.width + x] = float(g);
            field->offset[size_t(y) * size.width + x] = float(o);
            field->outside[size_t(y) * size.width + x] = float(e);
            field->cap[size_t(y) * size.width + x] = float(c);
            field->capGain[size_t(y) * size.width + x] = float(cg);
        }
    }
    return keep(bend, field);
}

uint64_t FocusField::content() const
{
    uint64_t h = m_content.load(std::memory_order_relaxed);
    if (h)
        return h;
    h = contentHash(&width, sizeof width);
    h = contentHash(&height, sizeof height, h);
    for (const std::vector<float> *map : {&gain, &offset, &outside, &cap, &capGain})
        h = contentHash(map->data(), map->size() * sizeof(float), h);
    if (!h)
        h = 1;
    m_content.store(h, std::memory_order_relaxed);
    return h;
}

// Linear between the map's pixels, whose centres lie at (i + 0.5) / width;
// beyond the outermost centres the edge repeats.
void FocusField::sample(double fx, double fy, double &gainOut, double &offsetOut, double &outsideOut, double &capOut,
                        double &capGainOut) const
{
    const double x = std::clamp(fx * width - 0.5, 0.0, double(width - 1));
    const double y = std::clamp(fy * height - 0.5, 0.0, double(height - 1));
    const int x0 = int(x), y0 = int(y), x1 = std::min(x0 + 1, width - 1), y1 = std::min(y0 + 1, height - 1);
    const double tx = x - x0, ty = y - y0;
    const auto mix = [&](const std::vector<float> &v) {
        const double a = v[size_t(y0) * width + x0] * (1 - tx) + v[size_t(y0) * width + x1] * tx;
        const double b = v[size_t(y1) * width + x0] * (1 - tx) + v[size_t(y1) * width + x1] * tx;
        return a * (1 - ty) + b * ty;
    };
    gainOut = mix(gain);
    offsetOut = mix(offset);
    outsideOut = mix(outside);
    capOut = mix(cap);
    capGainOut = mix(capGain);
}

void FocusField::fieldSizeOf(int frameWidth, int frameHeight, int &width, int &height)
{
    const maskraster::Size size = fieldSize(frameWidth, frameHeight);
    width = size.width;
    height = size.height;
}

namespace {

// What a freehand stroke went over: each pixel by its distance from the
// brush's line, the edge a pixel soft.
void paintStroke(std::vector<float> &area, int width, int height, const FocusBrushStroke &stroke)
{
    if (stroke.points.empty())
        return;
    const double radius = std::max(stroke.radius * std::min(width, height), 0.5);
    std::vector<std::pair<double, double>> line;
    for (const FocusMaskPoint &p : stroke.points)
        line.push_back({p.x * width, p.y * height});
    if (line.size() == 1)
        line.push_back(line.front());
    for (size_t s = 0; s + 1 < line.size(); ++s) {
        const auto [ax, ay] = line[s];
        const auto [bx, by] = line[s + 1];
        const int x0 = std::max(int(std::floor(std::min(ax, bx) - radius - 1)), 0);
        const int x1 = std::min(int(std::ceil(std::max(ax, bx) + radius + 1)), width - 1);
        const int y0 = std::max(int(std::floor(std::min(ay, by) - radius - 1)), 0);
        const int y1 = std::min(int(std::ceil(std::max(ay, by) + radius + 1)), height - 1);
        const double dx = bx - ax, dy = by - ay, length2 = dx * dx + dy * dy;
        for (int y = y0; y <= y1; ++y) {
            for (int x = x0; x <= x1; ++x) {
                const double px = x + 0.5 - ax, py = y + 0.5 - ay;
                const double t = length2 > 0 ? std::clamp((px * dx + py * dy) / length2, 0.0, 1.0) : 0.0;
                const double distance = std::hypot(px - t * dx, py - t * dy);
                const float c = float(std::clamp(radius - distance + 0.5, 0.0, 1.0));
                float &at = area[size_t(y) * width + x];
                at = std::max(at, c);
            }
        }
    }
}

// What the object model found, at this map's size (linear between its pixels).
std::vector<float> foundArea(const FocusObject &found, int width, int height)
{
    std::vector<float> area(size_t(width) * height, 0.0f);
    if (found.width < 1 || found.height < 1 || found.values.size() != size_t(found.width) * found.height)
        return area;
    for (int y = 0; y < height; ++y) {
        const double sy = std::clamp((y + 0.5) / height * found.height - 0.5, 0.0, double(found.height - 1));
        const int y0 = int(sy), y1 = std::min(y0 + 1, found.height - 1);
        const double ty = sy - y0;
        for (int x = 0; x < width; ++x) {
            const double sx = std::clamp((x + 0.5) / width * found.width - 0.5, 0.0, double(found.width - 1));
            const int x0 = int(sx), x1 = std::min(x0 + 1, found.width - 1);
            const double tx = sx - x0;
            const auto v = [&](int xx, int yy) { return found.values[size_t(yy) * found.width + xx] / 255.0; };
            area[size_t(y) * width + x] =
                float((v(x0, y0) * (1 - tx) + v(x1, y0) * tx) * (1 - ty) + (v(x0, y1) * (1 - tx) + v(x1, y1) * tx) * ty);
        }
    }
    return area;
}

} // namespace

std::vector<float> FocusField::brushCoverage(const FocusMask &mask, int width, int height)
{
    std::vector<float> area(size_t(std::max(width, 0)) * std::max(height, 0), 0.0f);
    if (area.empty())
        return area;
    for (const FocusBrushStroke &stroke : mask.strokes) {
        std::vector<float> own;
        if (stroke.smart || stroke.autoMask) {
            own = foundArea(stroke.found, width, height);
        } else {
            own.assign(area.size(), 0.0f);
            paintStroke(own, width, height, stroke);
        }
        for (size_t i = 0; i < area.size(); ++i)
            area[i] = stroke.subtract ? std::min(area[i], 1 - own[i]) : std::max(area[i], own[i]);
    }
    return area;
}

std::vector<float> FocusField::brushArea(const FocusMask &mask, int width, int height)
{
    std::vector<float> area = brushCoverage(mask, width, height);
    if (area.empty())
        return area;
    // the edge's width in map pixels: at least one, so it is drawn smooth
    const double edge = std::max(mask.feather * std::min(width, height), 1.0);
    // Each pixel's distance to the nearest pixel on the other side of the
    // outline (where the area crosses a half), by two chamfer passes
    // (steps 1 and sqrt 2: within 8 % of the straight distance).
    const size_t count = area.size();
    constexpr float far = 1e9f;
    std::vector<float> toOutside(count), toInside(count);
    for (size_t i = 0; i < count; ++i) {
        const bool in = area[i] >= 0.5f;
        toOutside[i] = in ? far : 0;
        toInside[i] = in ? 0 : far;
    }
    const auto chamfer = [&](std::vector<float> &d) {
        constexpr float diagonal = 1.41421356f;
        for (int y = 0; y < height; ++y)
            for (int x = 0; x < width; ++x) {
                float &v = d[size_t(y) * width + x];
                if (x > 0) v = std::min(v, d[size_t(y) * width + x - 1] + 1);
                if (y > 0) {
                    v = std::min(v, d[size_t(y - 1) * width + x] + 1);
                    if (x > 0) v = std::min(v, d[size_t(y - 1) * width + x - 1] + diagonal);
                    if (x + 1 < width) v = std::min(v, d[size_t(y - 1) * width + x + 1] + diagonal);
                }
            }
        for (int y = height - 1; y >= 0; --y)
            for (int x = width - 1; x >= 0; --x) {
                float &v = d[size_t(y) * width + x];
                if (x + 1 < width) v = std::min(v, d[size_t(y) * width + x + 1] + 1);
                if (y + 1 < height) {
                    v = std::min(v, d[size_t(y + 1) * width + x] + 1);
                    if (x + 1 < width) v = std::min(v, d[size_t(y + 1) * width + x + 1] + diagonal);
                    if (x > 0) v = std::min(v, d[size_t(y + 1) * width + x - 1] + diagonal);
                }
            }
    };
    chamfer(toOutside);
    chamfer(toInside);
    // How deep the area reaches near each pixel: the most distance to its
    // outline within twice the edge's width (a square, max filtered across
    // and down). The inner half of the edge is laid over at most a quarter
    // of that depth, so a part thinner than the edge keeps nearly its full
    // strength instead of staying near a half (a twig a few pixels thick);
    // an area at least twice as deep as the edge is wide keeps its edge half
    // inside, half outside, as before.
    const int reach = int(std::ceil(edge * 2));
    std::vector<float> depth(count, 0.0f);
    for (size_t i = 0; i < count; ++i)
        depth[i] = area[i] >= 0.5f && toOutside[i] < far ? toOutside[i] : 0.0f;
    if (reach > 0) {
        const auto maxFilter = [&](std::vector<float> &v, int lines, int length, size_t lineStep, size_t step) {
            std::vector<float> line(static_cast<size_t>(length)), prefix(line.size()), suffix(line.size());
            const int window = 2 * reach + 1;
            for (int l = 0; l < lines; ++l) {
                for (int k = 0; k < length; ++k)
                    line[size_t(k)] = v[size_t(l) * lineStep + size_t(k) * step];
                // van Herk / Gil-Werman: running maxima over blocks of the window's length
                for (int k = 0; k < length; ++k)
                    prefix[size_t(k)] = k % window == 0 ? line[size_t(k)] : std::max(prefix[size_t(k - 1)], line[size_t(k)]);
                for (int k = length - 1; k >= 0; --k)
                    suffix[size_t(k)] = k == length - 1 || (k + 1) % window == 0
                                            ? line[size_t(k)]
                                            : std::max(suffix[size_t(k + 1)], line[size_t(k)]);
                for (int k = 0; k < length; ++k) {
                    const int lo = std::max(k - reach, 0), hi = std::min(k + reach, length - 1);
                    v[size_t(l) * lineStep + size_t(k) * step] = std::max(suffix[size_t(lo)], prefix[size_t(hi)]);
                }
            }
        };
        maxFilter(depth, height, width, size_t(width), 1);
        maxFilter(depth, width, height, 1, size_t(width));
    }
    for (size_t i = 0; i < count; ++i) {
        // signed: positive inside, the outline half a pixel from both sides
        const double d = area[i] >= 0.5f ? toOutside[i] - 0.5 : -(toInside[i] - 0.5);
        if (toOutside[i] >= far || toInside[i] >= far) {
            area[i] = area[i] >= 0.5f ? 1.0f : 0.0f;   // all inside, or none
        } else {
            const double inner = std::clamp(0.25 * double(depth[i]), 0.5, edge / 2);
            const double t = std::clamp(d >= 0 ? 0.5 + 0.5 * d / inner : d / edge + 0.5, 0.0, 1.0);
            area[i] = float(t * t * (3 - 2 * t));
        }
        if (mask.inverted)
            area[i] = 1 - area[i];
    }
    return area;
}

double FocusField::outsideFocusArea(double root)
{
    const double t = std::clamp(root / focusAreaEdge, 0.0, 1.0);
    return t * t * (3 - 2 * t);
}

double FocusField::apply(double k, double fx, double fy, double ceiling) const
{
    double g = 1, o = 0, e = 0, c = 0, cg = 1;
    sample(fx, fy, g, o, e, c, cg);
    // under no mask the share as it was, to the bit
    if (g == 1 && o == 0 && e == 0)
        return k;
    const double root = std::pow(std::clamp(k, 0.0, 1.0), 1 / focusMaskCurve);
    const double top = std::pow(std::clamp(ceiling, 0.0, 1.0), 1 / focusMaskCurve);
    return std::pow(std::clamp(g * root + (o + e * outsideFocusArea(root)) * top, 0.0, std::max(top * c + cg * root, root)),
                    focusMaskCurve);
}

void FocusField::plane(int frameWidth, int frameHeight, int x, int y, int w, int h, float *out, int stride) const
{
    for (int py = 0; py < h; ++py) {
        const double fy = (y + py + 0.5) / std::max(frameHeight, 1);
        for (int px = 0; px < w; ++px) {
            double g = 1, o = 0, e = 0, c = 0, cg = 1;
            sample((x + px + 0.5) / std::max(frameWidth, 1), fy, g, o, e, c, cg);
            float *at = out + (size_t(py) * w + px) * stride;
            // the gain in 2048ths as its whole part, 1 - capGain (times
            // 0.999) as its fraction: exactly 1 under no mask
            at[1] = float((std::round(std::clamp(g, 0.0, focusMaskSteeper) * 2048) + (1 - std::clamp(cg, 0.0, 1.0)) * 0.999) /
                          2048);
            at[2] = float(std::clamp(o, 0.0, focusMaskSteeper));
            if (stride > 3)
                at[3] = float(std::round(std::clamp(e, 0.0, 1.0) * 1023) + std::clamp(c, 0.0, 1.0) * 0.999);
        }
    }
}
