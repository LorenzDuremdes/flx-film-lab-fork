#pragma once

#include "LensSimulation.h"
#include <QLineF>
#include <QPainterPath>
#include <QTransform>
#include <limits>

namespace lensguides {

enum class Part { None, Center, Horizontal, Vertical, FocusOutline, Falloff };

inline double radius(QPointF local, bool elliptical)
{
    return elliptical ? std::hypot(local.x(), local.y()) : std::abs(local.y());
}

inline QPainterPath outline(const QTransform &transform, bool elliptical, double scale)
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

inline Part hit(QPointF at, const QTransform &transform, const LensSimulation &lens)
{
    if (!transform.isInvertible() || !lens.usesFocusMask()) return Part::None;
    const bool elliptical = lens.mode == 0;
    const double outer = 1 + lens.falloff / 100;
    auto distance = [&](double x, double y) { return QLineF(at, transform.map(QPointF(x, y))).length(); };
    auto horizontal = [&](double r) { return std::min(distance(r, 0), distance(-r, 0)); };
    auto vertical = [&](double r) { return std::min(distance(0, r), distance(0, -r)); };
    const double dx = elliptical ? horizontal(1) : std::numeric_limits<double>::infinity();
    const double dy = vertical(1);
    const double innerDot = std::min(dx, dy);
    const double outerDot = elliptical ? std::min(horizontal(outer), vertical(outer)) : vertical(outer);
    const double center = distance(0, 0);
    if (center <= 10 && center < std::min(innerDot, outerDot)) return Part::Center;
    // The fall-off dots are drawn last. Give them the shared grab area
    // when the two visible dots overlap, even at minimum fall-off.
    if (outerDot <= 10 && outerDot <= innerDot + 4) return Part::Falloff;
    if (innerDot <= 10) return dx < dy ? Part::Horizontal : Part::Vertical;

    QPainterPathStroker stroke;
    stroke.setWidth(12); // constant screen-space tolerance, even on a narrow rotated ellipse
    const bool onInner = stroke.createStroke(outline(transform, elliptical, 1)).contains(at);
    const bool onOuter = stroke.createStroke(outline(transform, elliptical, outer)).contains(at);
    if (onInner && onOuter) {
        const double r = radius(transform.inverted().map(at), elliptical);
        return r <= (1 + outer) / 2 ? Part::FocusOutline : Part::Falloff;
    }
    if (onInner) return Part::FocusOutline;
    return onOuter ? Part::Falloff : Part::None;
}

// All measurements refer to the geometry at mouse-down. Clicking slightly
// beside a contour or reversing at a slider limit must not change its shape.
inline void resize(LensSimulation &lens, const LensSimulation &start, Part part, QPointF grab, QPointF now)
{
    const double before = radius(grab, start.mode == 0);
    const double after = radius(now, start.mode == 0);
    if (part == Part::Falloff) {
        lens.falloff = std::clamp(start.falloff + 100 * (after - before), 1.0, 1000.0);
    } else if (part == Part::FocusOutline) {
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

} // namespace lensguides
