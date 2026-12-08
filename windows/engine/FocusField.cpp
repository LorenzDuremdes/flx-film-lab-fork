#include "FocusField.h"
#include "MaskRasterizer.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <mutex>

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

std::shared_ptr<const FocusField> FocusField::make(const std::vector<FocusMask> &masks, int frameWidth, int frameHeight)
{
    if (std::none_of(masks.begin(), masks.end(), [](const FocusMask &m) { return m.enabled; }))
        return nullptr;
    const maskraster::Size size = fieldSize(frameWidth, frameHeight);
    auto field = std::make_shared<FocusField>();
    field->width = size.width;
    field->height = size.height;
    field->gain.assign(size_t(size.width) * size.height, 1.0f);
    field->offset.assign(size_t(size.width) * size.height, 0.0f);
    field->id = nextId++;
    for (const FocusMask &mask : masks) {
        if (!mask.enabled)
            continue;
        maskraster::Geometry geometry;
        geometry.shape = mask.shape == 0 ? MaskShape::Polygon : mask.shape == 2 ? MaskShape::Gradient : MaskShape::Oval;
        for (const FocusMaskPoint &p : mask.points)
            geometry.points.push_back({p.x, p.y});
        // An outline is filled pixel by pixel of this small map: without a
        // feather its edge would show in the picture as steps of the map's
        // pixels. One map pixel of feather at the least draws it smooth.
        geometry.feather = std::max(mask.feather, 1.0 / std::min(size.width, size.height));
        geometry.inverted = mask.inverted;
        const std::vector<float> coverage = maskraster::coverage(geometry, size.width, size.height);
        const float blur = float(std::clamp(mask.blur, 0.0, 100.0) / 100);
        // The feather is three box blurs over running sums, whose rounding
        // leaves a millionth of coverage on the rows and columns past the
        // outline and takes as much off its inside. The first and last
        // thousandth count as none and all, so that a mask changes nothing
        // at all where it does not reach.
        constexpr float none = 1.0f / 1024;
        for (size_t i = 0; i < coverage.size(); ++i) {
            const float m = std::clamp((coverage[i] - none) / (1 - 2 * none), 0.0f, 1.0f);
            field->gain[i] *= 1 - m;
            field->offset[i] = field->offset[i] * (1 - m) + blur * m;
        }
    }
    return field;
}

std::shared_ptr<const FocusField> FocusField::of(const std::vector<FocusMask> &masks, int frameWidth, int frameHeight)
{
    if (std::none_of(masks.begin(), masks.end(), [](const FocusMask &m) { return m.enabled; }))
        return nullptr;
    struct Kept {
        std::vector<FocusMask> masks;
        maskraster::Size size;
        std::shared_ptr<const FocusField> field;
    };
    static std::mutex lock;
    static std::vector<Kept> kept;
    const maskraster::Size size = fieldSize(frameWidth, frameHeight);
    const std::lock_guard guard(lock);
    for (const Kept &k : kept)
        if (k.size.width == size.width && k.size.height == size.height && k.masks == masks)
            return k.field;
    // the list as it is now and as it was a moment ago, at the preview's and the export's proportions
    if (kept.size() >= 4)
        kept.erase(kept.begin());
    kept.push_back({masks, size, make(masks, frameWidth, frameHeight)});
    return kept.back().field;
}

// Linear between the map's pixels, whose centres lie at (i + 0.5) / width;
// beyond the outermost centres the edge repeats.
void FocusField::sample(double fx, double fy, double &gainOut, double &offsetOut) const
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
}

double FocusField::apply(double k, double fx, double fy) const
{
    double g = 1, o = 0;
    sample(fx, fy, g, o);
    return std::clamp(g * k + o, 0.0, 1.0);
}

void FocusField::plane(int frameWidth, int frameHeight, int x, int y, int w, int h, float *out, int stride) const
{
    for (int py = 0; py < h; ++py) {
        const double fy = (y + py + 0.5) / std::max(frameHeight, 1);
        for (int px = 0; px < w; ++px) {
            double g = 1, o = 0;
            sample((x + px + 0.5) / std::max(frameWidth, 1), fy, g, o);
            float *at = out + (size_t(py) * w + px) * stride;
            at[1] = float(std::clamp(g, 0.0, 1.0));
            at[2] = float(std::clamp(o, 0.0, 1.0));
        }
    }
}
