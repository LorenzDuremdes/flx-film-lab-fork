#pragma once

#include <cstdint>
#include <mutex>
#include <vector>

// The photographed scene's depth for the lens stage: a value per pixel of the
// upright, uncropped frame, the inverse of its distance. 0 lies at infinity
// and 65535 at the nearest point; only ratios matter, so the unit is free.
// A point at distance z with the focus at z_f is out of focus by z_f/z - 1,
// its inverse depth over the one in focus less 1 (lens_bokeh.comp): 0 in
// focus, -1 at infinity behind it, +1 at half the focus distance in front.
struct DepthMap {
    DepthMap(int width, int height, std::vector<uint16_t> inverse);

    int width = 0, height = 0;
    std::vector<uint16_t> inverse;
    // Differs between maps: what a setup's keys take in the map's place.
    uint64_t id = 0;
    // The distance of the nearest value, 65535, in metres, where the map's
    // maker knew it; 0 where the map gives only ratios.
    double nearestMetres = 0;

    // The box (x, y, w, h) of the frame as it is rendered at frameWidth by
    // frameHeight: averaged where the frame is smaller than the map, linear
    // between its values where it is larger. Beyond the frame the edge repeats.
    std::vector<uint16_t> plane(int frameWidth, int frameHeight, int x, int y, int w, int h) const;
    // The inverse depth in focus, as the shader reads the map (0..1): the
    // median around (fx, fy), fractions of the frame, never 0.
    float focus(double fx, double fy) const;

private:
    // The whole frame at the last reduced size asked for: the preview asks for
    // the same one at every change of a slider.
    mutable std::mutex m_lock;
    mutable int m_reducedWidth = 0, m_reducedHeight = 0;
    mutable std::vector<uint16_t> m_reduced;
};
