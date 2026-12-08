#pragma once

#include "LensSimulation.h"

#include <cstdint>
#include <memory>
#include <vector>

// What the focus masks (FocusMask in LensSimulation.h) do to the share of
// the scene's blur a point gets, as one small map of the whole frame.
//
// The lens stage takes one defocus per pixel: the share k the focus shape's
// fall-off gives it, 0 inside the shape to 1 beyond the fall-off, times the
// scene's blur there (Background / foreground, or the depth map's). Each
// mask, in the order of the list, draws that share toward its own Blur b by
// its coverage M:
//
//     k = k + M (b - k)
//
// Every step is a weighted mean of two shares, so k stays between 0 and 1
// whatever overlaps: two masks that keep an area sharp leave it sharp, not
// sharper; two that blur it leave it at the scene's blur, not twice that;
// and a mask whose coverage is 0 changes nothing. The lens then draws its
// one blur from the result, so no picture is blurred twice or blended with
// another.
//
// Each step is also linear in k, so all of them together are too: k' =
// gain * k + offset, with a gain and an offset per pixel that do not depend
// on the focus shape. That is what the map holds. The kernels keep working
// out the focus shape's own fall-off at each pixel, exactly as without masks,
// and read only the two numbers; with no mask in the list there is no map
// and nothing changes.
//
// The map is at most 1024 pixels long (as Dodge & burn's, MaskRasterizer.h)
// and read linearly between its pixels, and every outline gets at least one
// map pixel of feather. A mask's edge is therefore never harder than about
// four thousandths of the frame's long edge, which keeps the blur's size
// from jumping, and the map's pixels from showing as steps, along an outline
// drawn by hand.
// The lens's distortion, for a field the lens stage reads. A mask is drawn on
// the picture as the lens shows it, but the blur is made before the lens's
// character moves the picture (lens_character.comp): a point shown at q was
// taken from W(q) of the blurred picture. Read at the same place in both,
// what a mask keeps sharp would stand beside its outline by the warp's shift
// there (85 pixels for an oval a third of the width off the centre, Nikkor-N
// 50 at Distortion 200 %). So the blur's field holds for each of its pixels
// the mask's value where the lens will show that pixel.
struct FocusWarp {
    struct Node {
        double field = 0, distortion = 0;   // fraction of the half diagonal; of the ideal image height
        bool operator==(const Node &) const = default;
    };
    std::vector<Node> nodes;    // LensCharacterBlock::nodes
    double gain = 0;            // LensCharacterBlock::gains.x
    double fill = 1;            // LensCharacterBlock::geometry.y
    // Outside the focus area: the warp fades in with the focus shape's share
    // of the blur, worked out from `shape` (its masks and depth left out).
    bool fades = false;
    LensSimulation shape;
    bool active() const { return gain != 0 && !nodes.empty(); }
    bool operator==(const FocusWarp &) const = default;
};

// The masks mix shares of the blur on a progressive scale: the share's root
// of this order (keep in step with the kernels' maskedShare). On the plain
// scale a mask's feather ran from the full blur to none with the radius
// falling evenly, so with a blur of hundreds of pixels all but the last
// hundredth of the feather was still plainly blurred and a mask was sharp
// only where it covers in full. On this scale half the coverage leaves 18 %
// of the radius and four fifths leave 2 %, as the track of Blur strength
// gives its length to the small values.
inline constexpr double focusMaskCurve = 2.5;

struct FocusField {
    int width = 0, height = 0;
    // width * height each, on the progressive scale: of the focus shape's
    // share k the masks make (gain k^(1/curve) + offset)^curve
    std::vector<float> gain, offset;
    // Differs between fields: what a setup's keys take in the field's place.
    uint64_t id = 0;

    // The field of these masks over a frame of this shape (any size of it:
    // only the proportions count). Null where no mask is on, so that a
    // picture without masks renders as it did before there were any.
    static std::shared_ptr<const FocusField> make(const std::vector<FocusMask> &masks, int frameWidth, int frameHeight);
    // The same, kept from the last times it was asked for: the preview, the
    // loupe, the export and the viewer's focus map ask for one list's field
    // at every frame, and get one field with one id.
    // `warp`: the lens's distortion, for the field the lens stage reads; left
    // out for one in the picture's own place (the viewer's focus map).
    static std::shared_ptr<const FocusField> of(const std::vector<FocusMask> &masks, int frameWidth, int frameHeight,
                                                const FocusWarp &warp = {});
    // Where the lens shows the point (x, y) of the picture it is given, in
    // pixels of a frame of this size: the inverse of the warp
    // lens_character.comp draws. `source` gives the warp itself.
    static void shown(const FocusWarp &warp, double frameWidth, double frameHeight, double &x, double &y);
    static void source(const FocusWarp &warp, double frameWidth, double frameHeight, double &x, double &y);

    // The share after the masks at (fx, fy), fractions of the frame, of a
    // point the focus shape gives the share k.
    double apply(double k, double fx, double fy) const;

    // The box (x, y, w, h) of the frame as it is rendered at frameWidth by
    // frameHeight, for the texture the kernels read beside the depth map:
    // gain and offset, written to out[1] and out[2] of every `stride` values
    // (the depth map's value lies in out[0]).
    void plane(int frameWidth, int frameHeight, int x, int y, int w, int h, float *out, int stride) const;

private:
    void sample(double fx, double fy, double &gainOut, double &offsetOut) const;
};
