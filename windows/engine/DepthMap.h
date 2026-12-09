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
//
// The lens stage draws the scene in slices of depth (lens_bokeh.comp), each
// pixel in the slice of its own depth. A pixel between the depths of two
// things, on a step the map draws out over a few pixels, would be drawn as a
// third thing along their outline. So a step is kept a step: crispDepthEdges
// when a map is read, and DepthMap::plane at every size it is rendered at.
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
    // between its values where it is larger. A step in depth stays a step
    // (stepped, below): a pixel that covers both of its sides takes the side
    // its mean lies nearer. Beyond the frame the edge repeats.
    std::vector<uint16_t> plane(int frameWidth, int frameHeight, int x, int y, int w, int h) const;
    // The inverse depth in focus, as the shader reads the map (0..1): the
    // median around (fx, fy), fractions of the frame, never 0.
    float focus(double fx, double fy) const;

    // Whether two depths are the two sides of a step, not points of one
    // surface: they differ by more than 12 % of the nearer one, as the map's
    // maker tells them apart (tools/depth/DepthPipeline.h).
    static bool stepped(uint32_t least, uint32_t most) { return (most - least) * 100 > most * 12; }

private:
    // The whole frame at the last reduced size asked for: the preview asks for
    // the same one at every change of a slider.
    mutable std::mutex m_lock;
    mutable int m_reducedWidth = 0, m_reducedHeight = 0;
    mutable std::vector<uint16_t> m_reduced;
};

// A map's steps made a single pixel wide: where the depths within reach of
// a pixel (a thousandth of the map's long side, a pixel at least) are the two
// sides of a step and the pixel lies between them, a step away from both, it
// takes the side it lies nearer. A map whose steps are single pixels already
// stays as it is, and so does a surface that slopes away beside a step.
std::vector<uint16_t> crispDepthEdges(std::vector<uint16_t> inverse, int width, int height);
