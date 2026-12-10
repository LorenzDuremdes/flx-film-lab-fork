#pragma once

#include "FocusField.h"
#include "LensSimulation.h"

#include <algorithm>
#include <cmath>

// How far out of focus the lens stage takes each point of the frame, worked
// out as lens_bokeh.comp does (keep the two in step): the focus shape and
// its fall-off, the focus masks' shares of the blur (FocusField.h), and with
// a depth map the scene's depth beside it. For the viewer's focus map, which
// shows what stays sharp before any blur is drawn.
struct FocusMap {
    // The focus size, in %, that stands for no focus shape: so large that
    // the whole frame lies inside it, sharp (keep in step with SetupBuilder,
    // which hands the kernels the same).
    static constexpr double focusShapeOff = 100000;
    // `depthFocus`: the inverse depth in focus as the shader reads the map
    // (DepthMap::focus), or 0 where the focus shape alone sets the blur.
    // `masks`: the field of the picture's focus masks, or null without any;
    // it has to outlive the map.
    FocusMap(const LensSimulation &l, double frameWidth, double frameHeight, double depthFocus,
             const FocusField *masks = nullptr)
        : width(frameWidth), height(frameHeight), cx(l.cx / 100 * frameWidth), cy(l.cy / 100 * frameHeight),
          axis(std::min(frameWidth, frameHeight) * (l.focusShapeOn ? l.size : focusShapeOff) / 100), grown(1 + l.falloff / 100),
          inner{l.angle * rad, l.aspect, l.mode == 1}, outer{l.outerAngle() * rad, l.outerAspect(), l.outerMode() == 1},
          locked(l.falloffLocked), inverted(l.inverted), focus(depthFocus), range(l.depthRange / 100),
          zone(l.depthField / 200), behind(l.signedDefocus < 0 || l.profileId.empty()),
          curvature(l.profileId.empty() ? l.field / 100 : 0), shapeOn(l.focusShapeOn), masks(masks)
    {
        if (masks)
            ceiling = largestShare();
    }

    // The focus shape's own share of the blur at (fx, fy), fractions of the
    // frame: its fall-off, inverted or not (no masks, no depth).
    double shapeShare(double fx, double fy) const
    {
        const double f = fallOff(fx * width - cx, fy * height - cy);
        return inverted ? 1 - f : f;
    }

    // The largest share of the blur the focus shape and its fall-off give
    // anywhere in the frame (inverted or not; no masks, no depth): what a
    // blurring focus mask at +100 % goes to (FocusField::apply, the kernels'
    // masks.y). Read on a grid of 65 x 65 points, the frame's edges included.
    // Without a focus shape (LensSimulation::focusShapeOn) the scene's full
    // blur.
    double largestShare() const
    {
        if (!shapeOn)
            return 1;
        double most = 0;
        for (int j = 0; j <= 64 && most < 1; ++j)
            for (int i = 0; i <= 64; ++i) {
                double f = fallOff(i / 64.0 * width - cx, j / 64.0 * height - cy);
                most = std::max(most, inverted ? 1 - f : f);
            }
        return std::clamp(most, 0.0, 1.0);
    }

    // The signed defocus at (fx, fy), fractions of the frame: 0 sharp, down to
    // -1 behind the focus and up to +1 in front of it. `inverse` is the depth
    // map's value there, 0..1 (not read without a depth map). Without one
    // the sign is the side Background / foreground blurs toward.
    double at(double fx, double fy, double inverse) const
    {
        const double x = fx * width - cx, y = fy * height - cy;
        double f = fallOff(x, y);
        if (inverted)
            f = 1 - f;
        if (masks)
            f = masks->apply(f, fx, fy, ceiling);
        double side = behind ? -1 : 1;
        if (focus > 0) {
            double s = std::clamp((inverse / focus - 1) * range, -1.0, 1.0);
            if (zone > 0)
                s *= smooth(zone, 2 * zone, std::abs(s));
            f *= std::abs(s);
            side = s < 0 ? -1 : 1;
        }
        const double offX = (fx - 0.5) * width, offY = (fy - 0.5) * height;
        const double field = std::min(std::hypot(offX, offY) / (0.5 * std::hypot(width, height)), 1.0);
        return side * std::clamp(f + curvature * field * f * (1 - f), 0.0, 1.0);
    }

private:
    struct Shape {
        double angle, aspect;
        bool linear;
    };
    static constexpr double rad = 0.017453292519943295;

    static double smooth(double a, double b, double x)
    {
        const double t = std::clamp((x - a) / (b - a), 0.0, 1.0);
        return t * t * (3 - 2 * t);
    }
    // how many times the focus size the point lies from the centre along the shape: 1 on its boundary
    double distance(double x, double y, const Shape &shape) const
    {
        const double c = std::cos(-shape.angle), s = std::sin(-shape.angle);
        const double dx = c * x - s * y, dy = s * x + c * y;
        const double a = axis * std::sqrt(shape.aspect), b = axis / std::sqrt(shape.aspect);
        return shape.linear ? std::abs(dy / b) : std::hypot(dx / a, dy / b);
    }
    // 0 inside the focus shape, 1 beyond the fall-off's outer boundary
    double fallOff(double x, double y) const
    {
        const double in = distance(x, y, inner);
        if (locked)
            return smooth(1, grown, in);
        if (in <= 1)
            return 0;
        const double out = distance(x, y, outer) / grown;
        const double span = 1 / std::max(out, 0.000001) - 1 / in;
        if (span <= 0.000001)
            return 1;
        return smooth(0, 1, (1 - 1 / in) / span);
    }

    double width, height, cx, cy, axis, grown;
    Shape inner, outer;
    bool locked, inverted;
    double focus, range, zone;
    bool behind;
    double curvature;
    bool shapeOn;
    const FocusField *masks;
    double ceiling = 1;
};
