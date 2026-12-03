#pragma once

#include <algorithm>
#include <cmath>
#include <string>

struct LensSimulation {
    bool enabled = false, inverted = false, guides = true;
    int mode = 0, shape = 0, preset = 0;
    double amount = 30;
    double boost = 0;
    double radius = 1;
    double cx = 50;
    double cy = 50;
    double size = 14;
    double aspect = 1.8;
    double angle = 0;
    double falloff = 130;
    double threshold = -0.5;
    double knee = 1;
    double saturation = 100;
    double blades = 6;
    double curve = 20;
    double rotation = 0;
    double edge = 0;
    double center = 0;
    double soft = 10;
    double squeeze = 1;
    double cat = 0;
    double swirl = 0;
    double field = 0;
    double aberration = 0;
    double diffusion = 0;
    std::string profileId; // empty selects procedural Custom Lens
    double apertureF = 4, focusMetres = 1.5, signedDefocus = 1, pupilShading = 0;
    bool active() const { return enabled && amount > 0 && radius > 0; }
    double pixels(int width, int height) const {
        return std::max(width, height) * (radius / 100) * (amount / 100);
    }
    bool operator==(const LensSimulation &) const = default;
};

// Shared ranges keep sidecars and sliders in the same units. Size is a
// percentage of the short edge, maximum blur a percentage of the long edge.
struct LensControl {
    const char *key, *title;
    double LensSimulation::*member;
    double low, high;
    int decimals;
    const char *unit;
};
inline constexpr LensControl lensControls[] = {
    {"apertureF", "Profile aperture", &LensSimulation::apertureF, 0.1, 512, 2, " f/N"},
    {"focusMetres", "Profile focus distance", &LensSimulation::focusMetres, 0.001, 1000000, 3, " m"},
    {"signedDefocus", "Background / foreground", &LensSimulation::signedDefocus, -1, 1, 2, ""},
    {"pupilShading", "Pupil shading", &LensSimulation::pupilShading, 0, 100, 0, " %"},
    {"amount", "Blur strength", &LensSimulation::amount, 0, 100, 0, " %"},
    {"boost", "Boost highlights", &LensSimulation::boost, 0, 4, 2, " EV"},
    {"radius", "Maximum radius", &LensSimulation::radius, 0, 3, 2, " %"},
    {"cx", "Focus X", &LensSimulation::cx, 0, 100, 1, " %"},
    {"cy", "Focus Y", &LensSimulation::cy, 0, 100, 1, " %"},
    {"size", "Focus radius", &LensSimulation::size, 0.5, 120, 1, " %"},
    {"aspect", "Focus aspect ratio", &LensSimulation::aspect, 0.1, 10, 2, ""},
    {"angle", "Focus rotation", &LensSimulation::angle, -180, 180, 0, "°"},
    {"falloff", "Focus fall-off", &LensSimulation::falloff, 1, 500, 0, " %"},
    {"threshold", "Highlight threshold", &LensSimulation::threshold, -6, 6, 2, " EV"},
    {"knee", "Highlight soft knee", &LensSimulation::knee, 0.01, 4, 2, " EV"},
    {"saturation", "Highlight saturation", &LensSimulation::saturation, 0, 200, 0, " %"},
    {"blades", "Aperture blades", &LensSimulation::blades, 3, 16, 0, ""},
    {"curve", "Blade curvature", &LensSimulation::curve, 0, 100, 0, " %"},
    {"rotation", "Aperture rotation", &LensSimulation::rotation, -180, 180, 0, "°"},
    {"edge", "Edge brightness", &LensSimulation::edge, 0, 400, 0, " %"},
    {"center", "Center brightness", &LensSimulation::center, 0, 400, 0, " %"},
    {"soft", "Edge softness", &LensSimulation::soft, 0, 100, 0, " %"},
    {"squeeze", "Aperture aspect ratio", &LensSimulation::squeeze, 0.25, 4, 2, ""},
    {"cat", "Cat-eye", &LensSimulation::cat, 0, 100, 0, " %"},
    {"swirl", "Swirl", &LensSimulation::swirl, 0, 100, 0, " %"},
    {"field", "Field curvature", &LensSimulation::field, -100, 100, 0, " %"},
    {"aberration", "Spherical aberration", &LensSimulation::aberration, -100, 100, 0, " %"},
    {"diffusion", "Optical diffusion", &LensSimulation::diffusion, 0, 100, 0, " %"},
};

inline constexpr const char *lensPresets[] = {
    "Neutral Modern", "Smooth Medium Format", "Vintage Soft Portrait",
    "Trioplan-inspired Soap Bubble", "Petzval-inspired Swirl", "Anamorphic",
    "Classic Spherical Aberration", "Soft Diffusion", "Custom"
};
inline void applyLensPreset(LensSimulation &l, int index)
{
    if (index == 8) { l.preset = index; return; }
    const LensSimulation saved = l;
    l = LensSimulation{};
    l.preset = index;
    l.enabled = true;
    l.mode = saved.mode;
    l.inverted = saved.inverted;
    l.guides = saved.guides;
    l.cx = saved.cx;
    l.cy = saved.cy;
    l.size = saved.size;
    l.aspect = saved.aspect;
    l.angle = saved.angle;
    l.falloff = saved.falloff;
    switch (index) {
    case 1: l.center = 75; l.soft = 55; l.amount = 45; break;
    case 2: l.diffusion = 35; l.aberration = -50; l.cat = 35; break;
    case 3: l.edge = 400; l.aberration = 75; l.soft = 2; l.boost = 1; break;
    case 4: l.swirl = 95; l.cat = 85; l.field = 65; l.amount = 65; break;
    case 5: l.squeeze = 0.45; l.cat = 30; l.boost = 0.5; break;
    case 6: l.aberration = -95; l.center = 65; break;
    case 7: l.diffusion = 90; l.soft = 90; l.boost = 0.5; break;
    default: break;
    }
}
