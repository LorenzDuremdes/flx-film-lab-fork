#pragma once

#include "LensSimulation.h"
#include <QLineF>
#include <QPainterPath>
#include <QTransform>
#include <cmath>
#include <limits>

namespace lensguides {

// The focus shape's parts and the fall-off's outer boundary's. Each shape is
// a unit circle (or a band of half-height 1) through its own transform: the
// focus shape's, and the outer boundary's, which is the focus shape grown by
// Focus fall-off while the fall-off is locked.
enum class Part { None, Center, Horizontal, Vertical, FocusOutline, Falloff, FalloffHorizontal, FalloffVertical };

inline bool isFalloff(Part p) { return p == Part::Falloff || p == Part::FalloffHorizontal || p == Part::FalloffVertical; }
// the dots on the shapes' axes, which also turn the shape when dragged along it
inline bool isDot(Part p)
{
    return p == Part::Horizontal || p == Part::Vertical || p == Part::FalloffHorizontal || p == Part::FalloffVertical;
}

inline double radius(QPointF local, bool elliptical)
{
    return elliptical ? std::hypot(local.x(), local.y()) : std::abs(local.y());
}

inline QPainterPath outline(const QTransform &transform, bool elliptical, double scale = 1)
{
    QPainterPath path;
    if (elliptical) {
        path.addEllipse(QPointF(), scale, scale);
    } else {
        for (double y : {-scale, scale}) {
            path.moveTo(-1000, y);
            path.lineTo(1000, y);
        }
    }
    return transform.map(path);
}

inline Part hit(QPointF at, const QTransform &inner, const QTransform &outer, const LensSimulation &lens)
{
    if (!inner.isInvertible() || !outer.isInvertible() || !lens.usesFocusMask()) return Part::None;
    const bool innerElliptical = lens.mode == 0, outerElliptical = lens.outerMode() == 0;
    constexpr double none = std::numeric_limits<double>::infinity();
    auto distance = [&](const QTransform &t, double x, double y) { return QLineF(at, t.map(QPointF(x, y))).length(); };
    auto horizontal = [&](const QTransform &t) { return std::min(distance(t, 1, 0), distance(t, -1, 0)); };
    auto vertical = [&](const QTransform &t) { return std::min(distance(t, 0, 1), distance(t, 0, -1)); };
    const double dx = innerElliptical ? horizontal(inner) : none, dy = vertical(inner);
    const double odx = outerElliptical ? horizontal(outer) : none, ody = vertical(outer);
    const double innerDot = std::min(dx, dy), outerDot = std::min(odx, ody);
    const double center = distance(inner, 0, 0);
    if (center <= 10 && center < std::min(innerDot, outerDot)) return Part::Center;
    // The fall-off dots are drawn last. Give them the shared grab area
    // when the two visible dots overlap, even at minimum fall-off.
    if (outerDot <= 10 && outerDot <= innerDot + 4) return odx < ody ? Part::FalloffHorizontal : Part::FalloffVertical;
    if (innerDot <= 10) return dx < dy ? Part::Horizontal : Part::Vertical;

    QPainterPathStroker stroke;
    stroke.setWidth(12); // constant screen-space tolerance, even on a narrow rotated ellipse
    const bool onInner = stroke.createStroke(outline(inner, innerElliptical)).contains(at);
    const bool onOuter = stroke.createStroke(outline(outer, outerElliptical)).contains(at);
    if (onInner && onOuter) {
        const double ri = radius(inner.inverted().map(at), innerElliptical);
        const double ro = radius(outer.inverted().map(at), outerElliptical);
        return std::abs(ri - 1) <= std::abs(ro - 1) ? Part::FocusOutline : Part::Falloff;
    }
    if (onInner) return Part::FocusOutline;
    return onOuter ? Part::Falloff : Part::None;
}

// All measurements refer to the geometry at mouse-down, in the local units
// of the dragged part's own shape. Clicking slightly beside a contour or
// reversing at a slider limit must not change its shape.
inline void resize(LensSimulation &lens, const LensSimulation &start, Part part, QPointF grab, QPointF now)
{
    const double grown = 1 + start.falloff / 100;
    auto setGrown = [&](double g) { lens.falloff = std::clamp(100 * (g - 1), 1.0, 1000.0); };
    if (part == Part::Falloff || (isFalloff(part) && start.falloffLocked)) {
        // the outer boundary grows or shrinks as a whole
        const bool elliptical = start.outerMode() == 0;
        const double before = radius(grab, elliptical), after = radius(now, elliptical);
        if (before > 0) setGrown(grown * after / before);
    } else if (part == Part::FalloffHorizontal || part == Part::FalloffVertical) {
        // an unlocked outer boundary's own axes, as the focus shape's dots
        const bool horizontal = part == Part::FalloffHorizontal;
        const double axis = horizontal ? grab.x() : grab.y();
        if (axis == 0) return;
        const double factor = std::max(0.01, std::abs((horizontal ? now.x() : now.y()) / axis));
        setGrown(grown * std::sqrt(factor));
        lens.falloffAspect = std::clamp(horizontal ? start.falloffAspect * factor : start.falloffAspect / factor, 0.1, 10.0);
    } else if (part == Part::FocusOutline) {
        const double before = radius(grab, start.mode == 0), after = radius(now, start.mode == 0);
        if (before > 0) lens.size = std::clamp(start.size * (after / before), 0.5, 400.0);
    } else if (part == Part::Horizontal || part == Part::Vertical) {
        const bool horizontal = part == Part::Horizontal;
        const double axis = horizontal ? grab.x() : grab.y();
        if (axis == 0) return;
        const double factor = std::max(0.01, std::abs((horizontal ? now.x() : now.y()) / axis));
        lens.size = std::clamp(start.size * std::sqrt(factor), 0.5, 400.0);
        lens.aspect = std::clamp(horizontal ? start.aspect * factor : start.aspect / factor, 0.1, 10.0);
    }
}

// Which rotation a dot turns: the focus shape's, or an unlocked outer
// boundary's own.
inline double LensSimulation::*rotated(Part part, const LensSimulation &lens)
{
    return isFalloff(part) && !lens.falloffLocked ? &LensSimulation::falloffAngle : &LensSimulation::angle;
}

// How far a dot must be dragged along its shape, in screen pixels and against
// the drag toward or away from the centre, before it turns the shape instead
// of resizing it: a resize that wanders sideways does not turn it.
inline constexpr double rotateAfter = 20, resizeAfter = 4;

// An angle in degrees brought into -180..180.
inline double wrapDegrees(double a)
{
    a = std::fmod(a + 180, 360);
    if (a < 0) a += 360;
    return a - 180;
}

} // namespace lensguides
