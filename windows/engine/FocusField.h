#pragma once

#include "LensSimulation.h"

#include <atomic>
#include <cstdint>
#include <memory>
#include <vector>

// What the focus masks (FocusMask in LensSimulation.h) do to the share of
// the scene's blur a point gets, as one small map of the whole frame.
//
// The lens stage takes one defocus per pixel: the share k the focus shape's
// fall-off gives it, 0 inside the shape to 1 beyond the fall-off, times the
// scene's blur there (Background / foreground, or the depth map's). Each
// mask, in the order of the list, moves that share by its coverage M and its
// Deblur / blur: toward sharp on the left, toward more blur on the right,
// not at all in the middle (focusMaskSteeper below has the steps). The
// shares are clamped to 0..1, so overlapping masks never blur a point beyond
// the scene's blur, and a mask whose coverage is 0 changes nothing. The lens
// then draws its one blur from the result, so no picture is blurred twice or
// blended with another.
//
// Each step is affine in the share (on the progressive scale) and in one
// fixed function of the focus shape's own share, so all of them together
// are too: three numbers per pixel that do not depend on the focus shape.
// That is what the map holds. The kernels keep working out the focus shape's
// own fall-off at each pixel, exactly as without masks, and read only the
// three numbers; with no mask in the list there is no map and nothing
// changes.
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

// Blurring masks (Deblur / blur right of the middle) draw the share's root q
// toward a target by amount x coverage, set by Respect focus area (F) and
// Respect fall-off (L):
//
//     q = q + M a (T - q),   T = (1 - F) + F ((1 - L) s(q0) + L steeper q)
//
// with every share measured against the largest the focus shape gives in
// the frame (c, FocusMap::largestShare), the root's 1 standing for c's root:
// a mask at +100 % blurs as much as the lens's settings blur the frame where
// it is blurred most, and no more (the result is clamped there, or at the
// point's own share where that is larger).
//
// s(q0) is 0 in the focus shape's sharp area and 1 from just past it (its
// root focusAreaEdge, 0.06 % of the share: about 2 % of the focus radius
// past its edge at Focus fall-off 130 %). At F 0 % the target is the full
// blur everywhere, the sharp area too. At F 100 %: at L 0 % everything past
// the sharp area goes to the full blur alike; at L 100 % the target is the
// share made steeper, so the added blur follows the fall-off. Either way the
// sharp area stays sharp. Deblur draws q toward 0: q = q (1 - M a).
// Every step stays affine in q and s(q0), so the list reduces to three
// numbers per pixel: q' = gain q + offset + outside s(q0).
//
// Adaptive blur (FocusMask::adaptive): the mask's full blur is instead the
// most blurred point the focus shape gives within its search radius outside
// its outline (c_m), so a mask near the focus area blurs as little as what
// surrounds it. Its target's terms are scaled by c_m's root, and the field
// keeps a ceiling per pixel that the result is clamped to, so the steeper
// term cannot pass it either. The ceiling is affine in q (cap + capGain q):
// each blurring mask makes it (1 - M) ceiling + M c_m, with the coverage M
// and not the amount, so a lower amount gets to the same full blur later,
// never past it, and in a feather the added blur falls off with the
// coverage (the steeper term alone ran into the full blur halfway out).
//
// Adaptive deblur (adaptive, deblur side): at -100 % the mask's most blurred
// point inside its outline comes down to the least blurred point within its
// search radius outside it, the rest of the mask in proportion: q = q (1 -
// M a (1 - r)), r the ratio of those two roots, at least Respect fall-off /
// focusMaskSteeper: at 100 % the root comes down to a third, so the blur
// still grows with the fall-off under the mask. With fromPoint either takes
// its blur from one picked point instead of from the surroundings; with
// twoPoints from two, the target's root running from the first point's to
// the second's along the line between them (a smoothstep of the place along
// it, bent by pointWeight), the first's before it and the second's past it.
// Without a focus shape (LensSimulation::fieldMasks) the masks come here
// with Respect focus area at 0 and Adaptive off, and the frame's largest
// share is the scene's full blur (FocusMap::largestShare).
inline constexpr double focusMaskSteeper = 3.0;
inline constexpr double focusAreaEdge = 0.05;

// What adaptive masks need of the picture to find their surroundings' blur:
// the focus shape alone (FocusSurround::of keeps only what FocusMap reads of
// it) and the full-size photo's long edge, which their search radius is
// measured in.
struct FocusSurround {
    LensSimulation shape;
    double longEdge = 0;
    bool active() const { return longEdge > 0; }
    bool operator==(const FocusSurround &) const = default;
    static FocusSurround of(const LensSimulation &lens, double longEdge);
};

struct FocusField {
    int width = 0, height = 0;
    // width * height each, on the progressive scale: of the focus shape's
    // share k the masks make (gain k^(1/curve) + offset)^curve
    std::vector<float> gain, offset;
    // the coefficient of s(q0), the focus shape's outside (focusAreaEdge)
    std::vector<float> outside;
    // the ceiling the result's root is clamped to: cap (a fraction of the
    // root of the frame's largest share) + capGain x the point's own root,
    // 0 and 1 under no mask. The point's own share stays the floor of it.
    std::vector<float> cap, capGain;
    // Differs between fields: what a setup's keys take in the field's place.
    uint64_t id = 0;
    // What the maps hold (contentHash): the same for a field made again from
    // the same masks, where `id` is a new one. The key of the loupe's frames
    // through the lens takes it, so that undoing a mask's change finds the
    // frame kept from before it. Worked out when first asked for (5 ms).
    uint64_t content() const;

    // The field of these masks over a frame of this shape (any size of it:
    // only the proportions count). Null where no mask is on, so that a
    // picture without masks renders as it did before there were any.
    static std::shared_ptr<const FocusField> make(const std::vector<FocusMask> &masks, int frameWidth, int frameHeight,
                                                  const FocusSurround &surround = {});
    // The same, kept from the last times it was asked for: the preview, the
    // loupe, the export and the viewer's focus map ask for one list's field
    // at every frame, and get one field with one id.
    // `warp`: the lens's distortion, for the field the lens stage reads; left
    // out for one in the picture's own place (the viewer's focus map).
    static std::shared_ptr<const FocusField> of(const std::vector<FocusMask> &masks, int frameWidth, int frameHeight,
                                                const FocusWarp &warp = {}, const FocusSurround &surround = {});
    // Where the lens shows the point (x, y) of the picture it is given, in
    // pixels of a frame of this size: the inverse of the warp
    // lens_character.comp draws. `source` gives the warp itself.
    static void shown(const FocusWarp &warp, double frameWidth, double frameHeight, double &x, double &y);
    static void source(const FocusWarp &warp, double frameWidth, double frameHeight, double &x, double &y);

    // The share after the masks at (fx, fy), fractions of the frame, of a
    // point the focus shape gives the share k. `ceiling`: the largest share
    // the focus shape gives in the frame (FocusMap::largestShare), which is
    // as far as a blurring mask goes: at +100 % it blurs as much as the
    // lens's settings do where the frame is blurred most, never more.
    double apply(double k, double fx, double fy, double ceiling = 1) const;
    // A brush mask's area (shape 3), 0 to 1, on a map of width x height of
    // the whole frame, before its feather and Invert: its strokes in order,
    // each adding its area or (subtract) taking it off. A freehand stroke's
    // area is what the brush went over, with an edge a map pixel soft; a
    // Find object stroke's is what the object model found (empty, nothing,
    // until it has answered).
    static std::vector<float> brushCoverage(const FocusMask &mask, int width, int height);
    // The same with its feather and Invert, as the field takes it. A brush
    // mask's feather is the width of its edge, laid across the painted
    // outline (half inside, half outside): the inside stays whole however
    // small the area, where a blur of the area (the outlines' feather) would
    // thin out a stroke narrower than the feather.
    static std::vector<float> brushArea(const FocusMask &mask, int width, int height);
    // A mask's whole area as the field takes it, 0 to 1, on a map of width x
    // height of the frame: its outline (or strokes) with feather and Invert,
    // times what its range keeps (rangeKept).
    static std::vector<float> maskArea(const FocusMask &mask, int width, int height);
    // What a mask's range keeps, 0 to 1, on a map of width x height: its
    // rangeArea while it was made for the mask's settings (rangeFor ==
    // rangeKey), else all of it.
    static std::vector<float> rangeKept(const FocusMask &mask, int width, int height);
    // The settings a range's area is made for, as rangeFor names them.
    static std::string rangeKey(const FocusMask &mask);
    // Feather along object (FocusMask::featherAlong). `featherKey`: what a
    // mask's featherArea depends on (its outline or strokes and what was
    // found for them, a colour or lightness mask's range, Feather and Object
    // tolerance), empty when the mask has none. `featherAlongReady`: its
    // featherArea is there and made for it.
    static std::string featherKey(const FocusMask &mask);
    static bool featherAlongReady(const FocusMask &mask);
    // The area without its feather, 0 to 1, before Invert: what the feather
    // along the object grows from. A colour or lightness mask's includes
    // what its range keeps.
    static std::vector<float> coreArea(const FocusMask &mask, int width, int height);
    // How far in CIELAB (CIE76) from the masked area's colours a pixel still
    // counts as alike in full, for Object tolerance 0 to 100.
    static double objectToleranceDE(double tolerance) { return 2 + 0.16 * tolerance; }
    // The feather along the object worked out from the picture in CIELAB, 3
    // floats a pixel, width x height (the app passes twice the field's size
    // and halves the result): 255 in the area (coverage from a half), and
    // outside it smoothstep(1 - g / F), F the Feather in pixels and g the
    // shortest way from the area over 8-neighbour steps of length L costing
    // L (1 + F/2 x unlike) + 3 max(colour jump - 2 L, 0). Unlike, 0 to 1:
    // smoothstep((dE - t) / t), dE the CIE76 distance to the nearest of four
    // colours of the area (k-means), t objectToleranceDE. So the feather
    // runs on along what looks like the area and stops within a few pixels
    // where the picture differs, and a sharp colour edge also holds it back.
    static FocusObject featherAlongOf(const FocusMask &mask, const std::vector<float> &lab, int width, int height);
    // The range's area made from the picture in CIELAB, 3 floats a pixel
    // (L* a* b*), width x height: per pixel the share kept, 0 to 255.
    // Colour: full within t of the nearest picked colour, none from 2t, t =
    // 2 + 0.38 x Amount; the difference weighs lightness by half, so a colour
    // in shade or light still counts. Lightness: full within Low..High, none
    // Smooth further out.
    static FocusObject rangeOf(const FocusMask &mask, const std::vector<float> &lab, int width, int height);
    // The map size of the field over a frame of these proportions (what a
    // Find object stroke's `found` is made at).
    static void fieldSizeOf(int frameWidth, int frameHeight, int &width, int &height);

    // s(q0): 0 in the focus shape's sharp area, 1 just past it, of a share's root
    static double outsideFocusArea(double root);

    // The box (x, y, w, h) of the frame as it is rendered at frameWidth by
    // frameHeight, for the texture the kernels read beside the depth map:
    // gain, offset and outside, written to out[1], out[2] and out[3] of every `stride` values
    // (the depth map's value lies in out[0]). out[1] holds the gain in
    // 2048ths as its whole part and 1 - capGain (times 0.999) as its
    // fraction, /2048, so that no mask still reads 1; out[3] the outside
    // coefficient in 1023ths as its whole part and cap (times 0.999) as its
    // fraction, so that no mask still reads 0.
    void plane(int frameWidth, int frameHeight, int x, int y, int w, int h, float *out, int stride) const;

private:
    void sample(double fx, double fy, double &gainOut, double &offsetOut, double &outsideOut, double &capOut,
                double &capGainOut) const;
    mutable std::atomic<uint64_t> m_content{0};
};
