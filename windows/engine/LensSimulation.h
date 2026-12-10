#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

// The whole frame's light against its brightest pixels, min(luminance /
// peak, 1) averaged over blocks, some 256 pixels along the long side: what
// lampAreaWeights reads the size of each clipped area from.
struct LampThumbnail {
    int width = 0, height = 0;
    std::vector<float> light;
};

// How bright a picture's highlights are relative to its middle tones, in
// stops of scene-linear luminance (1.0 = linear white). The simple Highlight
// boost reads it so that the same percentage suits a dim night scene and a
// bright beach. It is measured at render time and never saved.
struct LensSceneLight {
    double highlightEV = 0; // the brightest 0.1 % of the frame begins here
    double medianEV = 0;
    // The frame's mean linear light per channel: the uniform part of a lens's
    // veiling glare spreads this over the whole frame.
    double mean[3] = {0, 0, 0};
    double peakEV = 0; // the brightest pixels: a clipped lamp sits here
    // with the frame's width given to measureLensSceneLight; compared as
    // the same measurement
    std::shared_ptr<const LampThumbnail> thumbnail;
    bool operator==(const LensSceneLight &) const = default;
};

// Reads `pixels` interleaved linear Rec.2020 values with `channels` per pixel.
// At most about a million pixels are sampled. None for an empty or black frame.
// With `width`, the frame's rows that long, also its LampThumbnail.
inline std::optional<LensSceneLight> measureLensSceneLight(const float *values, size_t pixels, int channels,
                                                           int width = 0)
{
    if (!values || pixels == 0 || channels < 3)
        return std::nullopt;
    const size_t step = std::max<size_t>(1, pixels / 1'000'000);
    std::vector<float> luminance;
    luminance.reserve(pixels / step + 1);
    double sum[3] = {0, 0, 0};
    size_t counted = 0;
    for (size_t i = 0; i < pixels; i += step) {
        const float *p = values + i * size_t(channels);
        if (std::isfinite(p[0]) && std::isfinite(p[1]) && std::isfinite(p[2])) {
            for (int c = 0; c < 3; ++c) sum[c] += std::max(0.0f, p[c]);
            ++counted;
        }
        const float y = 0.2627f * p[0] + 0.6780f * p[1] + 0.0593f * p[2];
        if (std::isfinite(y) && y > 1e-6f)
            luminance.push_back(y);
    }
    if (luminance.size() < 16)
        return std::nullopt;
    auto at = [&](double fraction) {
        const auto n = luminance.begin() + std::ptrdiff_t(fraction * double(luminance.size() - 1));
        std::nth_element(luminance.begin(), n, luminance.end());
        return double(*n);
    };
    const double median = at(0.5), highlight = at(0.999), peak = at(0.99999);
    LensSceneLight light{std::log2(highlight), std::log2(median)};
    light.peakEV = std::log2(std::max(peak, highlight));
    for (int c = 0; c < 3; ++c) light.mean[c] = sum[c] / double(std::max<size_t>(counted, 1));
    if (width > 0 && pixels % size_t(width) == 0) {
        const int height = int(pixels / size_t(width));
        const int f = std::max(1, int(std::ceil(std::max(width, height) / 256.0)));
        auto thumb = std::make_shared<LampThumbnail>();
        thumb->width = (width + f - 1) / f;
        thumb->height = (height + f - 1) / f;
        thumb->light.assign(size_t(thumb->width) * thumb->height, 0.0f);
        std::vector<int> counts(thumb->light.size(), 0);
        const float peakLight = float(std::exp2(light.peakEV));
        for (int y = 0; y < height; ++y)
            for (int x = 0; x < width; ++x) {
                const float *p = values + (size_t(y) * width + x) * size_t(channels);
                const float l = 0.2627f * p[0] + 0.6780f * p[1] + 0.0593f * p[2];
                const size_t at = size_t(y / f) * thumb->width + x / f;
                thumb->light[at] += std::isfinite(l) ? std::clamp(l / peakLight, 0.0f, 1.0f) : 0.0f;
                ++counts[at];
            }
        for (size_t i = 0; i < counts.size(); ++i)
            thumb->light[i] /= float(std::max(counts[i], 1));
        light.thumbnail = std::move(thumb);
    }
    return light;
}

// A focus mask: an area of the frame that takes its own share of the blur,
// whatever the focus shape gives it there. Its outline is a darkroom mask's
// (LocalMask in Recipe.h, drawn by MaskRasterizer): points in normalised
// frame coordinates, a polygon smoothed through its points, an oval from its
// centre and two axis ends, or a gradient from its first point, where it
// counts in full, to its second, where it ends.
//
// The masks do not blur or sharpen anything themselves. They change the
// share of the scene's blur each point gets, 0 in focus to 1 at the full
// blur, before the lens draws it (FocusField.h): the focus shape's fall-off
// first, then each mask in the order of the list moves that share by its
// coverage and its Deblur / blur. One blur is drawn from the result, so two masks
// that overlap never blur a point twice, and none can blur it beyond what
// the scene has.
struct FocusMaskPoint {
    double x = 0, y = 0;
    bool operator==(const FocusMaskPoint &) const = default;
};
// What the object model found for one stroke of an object mask: how much
// each pixel of a small map of the whole frame (the focus field's size,
// FocusField.h) belongs to the object, 0 to 255.
struct FocusObject {
    int width = 0, height = 0;
    std::vector<uint8_t> values;
    bool empty() const { return values.empty(); }
    bool operator==(const FocusObject &) const = default;
};
// One stroke of a brush mask: the line the brush was drawn along (fractions
// of the frame) and its radius (a fraction of the frame's short side).
// Freehand, the stroke covers what the brush went over. With Auto Mask on,
// only what the brush went over that has about the colour under the
// brush's middle, joined to its line: it stops at edges. With Find object
// on, it covers the thing it was drawn over, as the object model (SAM 2.1,
// tools/depth) found it. Auto Mask's and Find object's areas are worked out
// by the app and kept in `found`. A stroke drawn with Alt takes its area
// off the mask.
struct FocusBrushStroke {
    std::vector<FocusMaskPoint> points;
    double radius = 0.03;
    bool subtract = false;
    bool smart = false;    // Find object
    bool autoMask = false;
    FocusObject found;     // Find object and Auto Mask strokes only; empty until worked out
    bool operator==(const FocusBrushStroke &) const = default;
};
// A colour a focus mask's range keeps (FocusMask::range): CIELAB of the
// picture where it was picked, and that place (fractions of the frame).
struct FocusRangeColour {
    double l = 0, a = 0, b = 0;
    double x = 0, y = 0;
    // the colour as the print showed it where it was picked (0xRRGGBB), for its swatch; -1 unknown
    int shown = -1;
    bool operator==(const FocusRangeColour &) const = default;
};

struct FocusMask {
    std::string id;
    std::string name = "Mask";
    int shape = 1;                 // 0 polygon, 1 oval, 2 gradient: MaskShape's order; 3 brush (strokes); 4 the whole frame (a range alone)
    std::vector<FocusMaskPoint> points;
    // A brush mask's strokes, in the order drawn: each adds to the area or
    // (subtract) takes from it.
    std::vector<FocusBrushStroke> strokes;
    // Deblur / blur, -100 to 100 %: what the mask does to the share of the
    // blur each point it covers gets. 0 (the start) changes nothing. Left
    // draws the share toward 0, sharp, at -100 %; right draws it toward more
    // blur, at 100 % as far as Respect focus area lets it (FocusField.h).
    double amount = 0;
    double feather = 0.04;         // sigma as a fraction of the short side; a gradient's own length is its softness
    // A gradient's Feather: its ramp (full at the first point, none at the
    // second) softened further by this sigma, a fraction of the short side,
    // so that its ends fade in and out instead of starting at a line. 0, the
    // start and what gradients had before, leaves the ramp as it is.
    double gradientFeather = 0;
    // Feather along object (not for a gradient): the feather runs only
    // outward, over picture that looks like the masked area, and fades with
    // the distance measured along it instead of in all directions; the area
    // itself stays whole. How unlike the masked area a pixel may be and
    // still carry the feather: objectTolerance, 0 to 100. What it gives,
    // before Invert and Range, 0 to 255 at the focus field's size, is worked
    // out by the app from the picture, as a range's area, and kept in the
    // sidecar; `featherFor` names the mask it was made for
    // (FocusField::featherKey). While it does not match, the plain Feather
    // applies.
    bool featherAlong = false;
    double objectTolerance = 25;
    FocusObject featherArea;
    std::string featherFor;
    bool inverted = false;
    bool enabled = true;
    // For the blur side, 0 to 100 % each (FocusField.h):
    // Respect focus area: at 100 % the focus shape's sharp area stays sharp
    // under the mask; at 0 % the mask blurs it as much as anything else.
    // Respect fall-off: at 100 % the blur a mask adds grows with the focus
    // shape's fall-off, so the transition keeps its course; at 0 % everything
    // past the sharp area gets the added blur alike.
    double respectFocus = 100;
    double respectFalloff = 100;
    // Range, as Lightroom's range mask: the mask's area (after its feather
    // and Invert) is kept only where the picture has about the picked
    // colours (rangeColour) and/or lies in a band of lightness
    // (rangeLuminance); both on, only where both hold.
    bool rangeColour = false, rangeLuminance = false;
    std::vector<FocusRangeColour> rangeColours;
    // how far from the picked colours still counts, 0 to 100
    double rangeAmount = 50;
    // the band of lightness, CIELAB L* 0 to 100, and how softly it ends past either side
    double rangeLow = 0, rangeHigh = 100, rangeSmooth = 10;
    // What the range keeps, 0 to 255, at the focus field's size: worked out
    // by the app from the picture (as-shot, upright, uncropped), like a
    // brush stroke's Auto Mask, and kept in the sidecar. `rangeFor` names
    // the settings it was made for; while it does not match them the range
    // keeps everything.
    FocusObject rangeArea;
    std::string rangeFor;
    bool ranged() const { return rangeColour || rangeLuminance; }
    // Adaptive blur: at 100 % the mask blurs as much as the focus shape
    // blurs its surroundings, the most blurred point within `searchRadius`
    // pixels (of the full-size photo) outside its outline, instead of the
    // most blurred point of the whole frame (FocusField.h).
    // On the deblur side (left of the middle) Adaptive deblur: at -100 % the
    // mask's most blurred point comes down to the least blurred point within
    // `searchRadius` outside its outline, and the rest of it in proportion,
    // instead of everything going sharp.
    bool adaptive = false;
    double searchRadius = 100;
    // With adaptive: the blur is taken from one point picked on the picture
    // (pointX, pointY: fractions of the frame, upright and uncropped, as the
    // mask's own points) instead of searched for around the mask.
    bool fromPoint = false;
    double pointX = 0.5, pointY = 0.5;
    // With fromPoint: a second picked point (point2X, point2Y). The mask's
    // blur then runs smoothly from the first point's blur to the second's
    // along the line between them; beyond either end it keeps that end's.
    // `pointWeight`, -100 to 100: left keeps the first point's blur further
    // along the line, right the second's; 0 an even course.
    bool twoPoints = false;
    double point2X = 0.5, point2Y = 0.5;
    double pointWeight = 0;
    bool operator==(const FocusMask &) const = default;
};

struct LensSimulation {
    // Entire image is the default: with an optical profile the sharp area
    // gets the lens's in-focus rendering and the frame its characteristics.
    bool enabled = false, inverted = false, guides = true, wholeImage = true;
    // Off: no focus shape. The whole frame is sharp (inverted: the whole
    // frame blurred, by Background / foreground), and only the focus masks
    // decide where it blurs; a blurring mask at +100 % goes to the scene's
    // full blur. Its size, place and fall-off are kept for when it is
    // turned on again.
    bool focusShapeOn = true;
    // Simple mode drives the highlight stage from one percentage. Advanced
    // mode exposes EV, threshold, knee and saturation. Sidecars written before
    // highlightBoost existed open in advanced mode so their look is unchanged.
    bool advancedHighlights = false;
    double highlightBoost = 0;
    // Where the simple boost begins, in % of the level at which the frame's
    // brightest 0.1 % begins: 50 % is one stop below it, the adaptive
    // default. As the Threshold of the stars and the Lamp light.
    double highlightThreshold = 50;
    // Off (the default), the simple boost is a fixed lift in scene light: a
    // harder film, paper or grade then makes small lights brighter. On, the
    // lift is scaled by how much the film and paper steepen the picture
    // compared with Portra 400 on Endura at the reference grade, so bokeh
    // highlights look about the same on every stock.
    bool highlightFollowsPrint = false;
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
    // The fall-off's outer boundary, where the blur is full. Locked (the
    // default) it is the focus shape grown by Focus fall-off. Unlocked it has
    // its own shape (0 elliptical, 1 linear), aspect ratio and rotation, still
    // grown from the focus size by Focus fall-off: a round sharp area can
    // fade out over an oval, or a linear band over a tilted one.
    bool falloffLocked = true;
    int falloffMode = 0;
    double falloffAspect = 1.8;
    double falloffAngle = 0;
    int outerMode() const { return falloffLocked ? mode : falloffMode; }
    double outerAspect() const { return falloffLocked ? aspect : falloffAspect; }
    double outerAngle() const { return falloffLocked ? angle : falloffAngle; }
    double threshold = defaultThreshold;
    double knee = defaultKnee;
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
    // The Custom Lens's own vignetting: the corners' darkening, in % of one
    // stop, on the cos^4 law's course. Off by default, so edits made before
    // it stay as they were.
    double customVignetting = 0;
    std::string profileId; // empty selects procedural Custom Lens
    double apertureF = 4, focusMetres = 1.5, signedDefocus = -0.5, pupilShading = 0;
    // What sets the sharp area: 0 the focus shape, 1 the focus shape and,
    // outside it, the picture's depth map where it has one. With the depth map: how
    // far around the focus distance nothing blurs, and how fast the blur
    // grows with distance, in %.
    int sharpFrom = 0;
    double depthField = 0, depthRange = 100;
    // Areas with their own share of the blur, applied in this order after
    // the focus shape (FocusMask, above). They belong to the picture, as the
    // focus point does: a lens preset keeps them.
    std::vector<FocusMask> masks;
    // Percent of the profile's predicted relative illumination. Sidecars
    // written before this control existed read as 0 (see Recipe.cpp).
    double vignetting = 100;
    // The soft-focus ring of a profile that has one (PsfInfo::softFocusRing),
    // 0 % sharp to 100 % softest. Edits saved before it existed read as 100,
    // the state those profiles were traced in (see Recipe.cpp).
    double softFocus = 0;
    // The real lens's characteristics, each as a share of what the profile
    // predicts (100 % = the real lens, 0 % off, 200 % double). Amount scales
    // all of them together, Vignetting included; the effective gain is
    // gain x Amount / 100. Profiles without data for a characteristic leave it out.
    double lensAmount = 100, bokehGain = 100, offAxisGain = 100, distortionGain = 100, chromaticGain = 100,
           glareGain = 100, castGain = 100, diffractionGain = 100, starGain = 100;
    // The size of the in-focus spot the lens's aberrations draw (Entire
    // image): 100 % the traced lens, 0 % the photograph's own detail.
    double focusGain = 100;
    // From what share of the frame's peak a highlight counts as a lamp for
    // the stars' extra light, in %.
    double starThreshold = 50;
    // Diffraction stars are off until turned on: they add light around
    // lamps in focus, which a soft lens or a strong Highlight boost can make
    // far too bright. Edits saved before this switch keep theirs (Recipe.cpp).
    bool stars = false;
    // With an optical profile and Entire image: off renders only the lens's
    // character (its in-focus rendering over the whole frame, diffraction,
    // distortion, lateral colour, bloom, cast, vignetting) and adds no
    // out-of-focus blur, for a photograph whose own bokeh is already strong.
    // The Custom Lens off draws no blur either, only its in-focus glow
    // (Optical diffusion), its softness (Spherical aberration) and its
    // vignetting.
    bool addBlur = true;
    // Entire image with a profile and no added blur: no focus mask.
    bool characterOnly() const { return wholeImage && !profileId.empty() && !addBlur; }
    // No out-of-focus blur: a profile's character only, or the Custom Lens's
    // glow, softness and vignetting. Either way there is no focus mask.
    // What the Custom Lens draws in focus with its blur off.
    bool customInFocus() const { return diffusion > 0 || aberration != 0; }
    bool blurOff() const { return characterOnly() || (profileId.empty() && !addBlur); }
    double characterGain(double LensSimulation::*gain) const { return this->*gain * lensAmount / 10000; }
    // The format an optical profile is simulated on (lensFormats): empty
    // follows the film format, "native" keeps the profile's own design frame.
    std::string format;
    // Follow the film (Optical profile menu): the profile is the lens
    // lenslib::lensesForFilm picks for the film, picked again whenever the
    // film or its format changes (Document::setLensFollower). Choosing a lens
    // yourself ends it.
    bool followFilm = false;
    // With a profile, simple mode applies the physical blur (Blur strength
    // 100 %, limited only by simpleRadiusCap). Advanced mode exposes Blur
    // strength and Maximum radius. Edits from before this switch open in
    // advanced mode on the profile's own format, so their look is unchanged.
    bool advancedBlur = false;
    // Whether the advanced blur and highlight values have been set up once.
    // Turning advanced mode on starts at the simple mode's values only the
    // first time; after that it brings back what you had.
    bool advancedBlurSet = false, advancedHighlightsSet = false;
    static constexpr double simpleRadiusCap = 12; // % of the long edge
    // Measured by the renderer for the simple Highlight boost; never saved.
    std::optional<LensSceneLight> scene;
    // The photograph's focal length in 35 mm terms, from its metadata; 0
    // where the file has none. Set by the renderer; never saved.
    double photoFocal35 = 0;
    // The distance the scene's focus lies at, in metres, where the picture's
    // depth map gives real distances and sets the blur (Sharp area from the
    // focus shape and the depth map); 0 otherwise. It stands in for Profile
    // focus distance. Set by the renderer; never saved.
    double sceneFocusMetres = 0;
    // The distance the lens is focused at: the scene's where a depth map
    // knows it, else Profile focus distance.
    double focusDistance() const { return sceneFocusMetres > 0 ? sceneFocusMetres : focusMetres; }
    // The photograph's exposure from its metadata: shutter in seconds, ISO
    // and f-number; 0 where the file has none. Set by the renderer; never
    // saved. Diffraction stars use them to estimate how far a lamp lay above
    // the sensor's clipping point (lensClipLuminance).
    double photoShutter = 0, photoIso = 0, photoFNumber = 0;
    // The camera lens's widest aperture at the focal length used and the
    // sensor's diagonal in mm, from the metadata; 0 where unknown. Set by
    // the renderer; never saved. They set the camera lens's halo
    // (lensHaloConstants).
    double photoWidestAperture = 0, photoSensorDiagonalMm = 0;
    // The full frame's short edge in sensor pixels (the sharpness note's
    // sensor limit). Set by the renderer; 0 where unknown; never saved.
    double photoShortEdgePx = 0;
    // The film and paper's contrast around the picture's middle tones
    // relative to Portra 400 on Endura at the reference grade (print stops
    // per scene stop, divided). Set by the renderer; 0 when unknown; never
    // saved.
    double printContrastRatio = 0;

    // Simple mode adapts to the picture. The selection is centred one stop
    // below the brightest 0.1 % of the frame, but never closer than
    // minimumHighlightStops to the median: only light that clearly stands out
    // is lifted, so a flat frame or a night sky stays as it is and only its
    // lamps glow. At 100 % the selected highlights are lifted
    // until they sit about three stops above the median, by at least a
    // quarter and at most three stops. Three stops is calibrated against DxO
    // Analog Efex's Boost Highlights at 100 %: the film and print curves that
    // follow the lens raise local contrast by about 1.5x (log-log), so a
    // fourth stop made small specular points far brighter than there.
    // A frame that already has that contrast still gets the
    // minimum lift. Other percentages scale that lift, up to 4 EV.
    // Without a measurement 100 % is +1 EV above the default transition.
    double boostEV() const {
        if (advancedHighlights) return boost;
        double lift = scene ? std::clamp(targetHeadroom - (scene->highlightEV - scene->medianEV), 0.25, 3.0) : 1.0;
        // A print twice as contrasty doubles how far a disc stands out, so
        // following the print takes that factor off the boost's gain.
        if (highlightFollowsPrint && printContrastRatio > 0)
            lift = std::clamp(lift - std::log2(printContrastRatio), 0.0, 3.0);
        return std::min(lift * highlightBoost / 100, 4.0);
    }
    double thresholdEV() const {
        if (advancedHighlights) return threshold;
        // Threshold in stops: 50 % is one stop below the brightest 0.1 %.
        const double shift = std::log2(std::clamp(highlightThreshold, 1.0, 100.0) / 100);
        if (!scene) return defaultThreshold + 1 + shift;
        // The knee's lower edge sits at least minimumHighlightStops above the median.
        return std::max(scene->highlightEV + shift, scene->medianEV + minimumHighlightStops + defaultKnee / 2);
    }
    double kneeEV() const { return advancedHighlights ? knee : defaultKnee; }
    double boostSaturation() const { return advancedHighlights ? saturation : 100; }
    static constexpr double defaultThreshold = -0.5, defaultKnee = 1, targetHeadroom = 3, minimumHighlightStops = 2;
    // Sidecars encode Entire image as mode 2, with the mask's shape in focusShape.
    int renderMode() const { return wholeImage ? 2 : mode; }
    // With an optical profile, Entire image keeps the focus mask: the sharp
    // area receives the profile's in-focus PSF and the rest its defocus.
    // The procedural lens has no in-focus PSF: it blurs outside the focus
    // mask with either choice.
    bool inFocusCharacter() const { return wholeImage && !profileId.empty(); }
    bool usesFocusMask() const { return !blurOff(); }
    // The focus shape's own controls and guides: off without a focus shape.
    bool usesFocusShape() const { return usesFocusMask() && focusShapeOn; }
    // The masks as the focus field takes them. Without a focus shape there
    // is no sharp area or fall-off to respect and no shape's blur to adapt
    // to: Respect focus area counts as 0 % and Adaptive as off.
    std::vector<FocusMask> fieldMasks() const
    {
        if (focusShapeOn)
            return masks;
        std::vector<FocusMask> plain = masks;
        for (FocusMask &m : plain) {
            m.respectFocus = 0;
            m.adaptive = false;
        }
        return plain;
    }
    // Background / foreground at zero would put the background at the focus
    // distance: nothing outside the sharp area would blur, and the focus
    // mask would seem to do nothing. The slider skips the band around zero.
    static constexpr double minimumDefocus = 0.1;
    static double withoutDeadZone(double value, double previous) {
        if (std::abs(value) >= minimumDefocus) return value;
        const double side = value != 0 ? value : previous;
        return side > 0 ? minimumDefocus : -minimumDefocus;
    }
    bool physical() const { return !profileId.empty() && !advancedBlur; }
    bool active() const {
        if (!enabled) return false;
        // the Custom Lens without its blur: only what it does in focus
        if (profileId.empty() && !addBlur) return customInFocus() || customVignetting > 0;
        return physical() || (amount > 0 && radius > 0) || (!profileId.empty() && lensAmount > 0) ||
               (profileId.empty() && customVignetting > 0);
    }
    double strength() const { return physical() ? 100 : amount; }
    double pixels(int width, int height) const {
        return std::max(width, height) * ((physical() ? simpleRadiusCap : radius) / 100) * (strength() / 100);
    }
    bool operator==(const LensSimulation &) const = default;
};

// The radius over which the local part of a lens's veiling glare spreads, as
// a fraction of the half diagonal. The other half of the glare is uniform.
inline constexpr double lensGlareRadius = 0.06;
// How far diffraction stars reach, as a fraction of the half diagonal.
inline constexpr double lensStarReach = 0.1;
// Adaptive diffraction stars at 100 % stay visible this far, as a fraction
// of the half diagonal, around a lamp this wide. A defocused light's stars
// are blurred by its own bokeh, as through a real stopped-down lens.
inline constexpr double lensStarLength = 0.005, lensStarLamp = 0.003;
// The near halo of a camera lens around a lamp: g(r) = c / r^2 of the lamp's
// light per pixel at r pixels. The raw clips out to the radius R where
// E g(R) = 1, so the lamp held E = R^2 / c (in pixels at clip level). c =
// 0.015 is a lens with about 15% of the light in its near halo, as around
// wide apertures; an order of magnitude, not a measurement (research doc
// "Diffraction stars: physical data and model for FLX", 2026-12-05).
inline constexpr double lensHaloC = 0.015;
// The camera lens's halo constant c = aberration + diffraction / R + glare,
// for R in pixels of a frame `diagonalPx` across:
// - aberrations: 0.015 wide open, about 0.6x per stop closed down (the near
//   halo of spherical aberration and coma shrinks as the lens stops down);
// - diffraction: the camera's own Airy tail, (lambda N / p) / (pi^3 R) with p
//   the pixel pitch, lambda 550 nm;
// - far veiling glare: 3.5e-4 (Imatest: 0.3-0.6% veiling glare).
// Returns {aberration + glare, diffraction coefficient in px}. Without an
// f-number the halo is lensHaloC alone. An order of magnitude, from the
// research doc "Diffraction stars: physical data and model for FLX".
struct LensHalo { double constant = lensHaloC, diffraction = 0; };
inline LensHalo lensHaloConstants(double fNumber, double widest, double sensorDiagonalMm, double diagonalPx)
{
    if (!(fNumber > 0)) return {};
    const double open = widest > 0 ? std::min(widest, fNumber) : fNumber;
    LensHalo h;
    h.constant = lensHaloC * std::pow(open / fNumber, 1.5) + 3.5e-4;
    const double sensor = sensorDiagonalMm > 0 ? sensorDiagonalMm : std::hypot(36.0, 24.0);
    const double pitch = sensor / std::max(diagonalPx, 1.0); // mm per pixel of this frame
    h.diffraction = 550e-6 * fNumber / pitch / std::pow(3.14159265358979, 3);
    return h;
}
// A clipped lamp's radius, as a fraction of the frame's diagonal, where its
// halo's diffraction part is read without measuring the lamp (Halation):
// about 3.6 pixels of a 24 MP frame, as a street lamp at a distance clips.
// A fraction, so the preview and the export agree.
inline constexpr double lensHaloTypicalRadius = 0.0005;
// Halation's Lamp light fades on clipped areas larger than a lamp: full up to
// a radius of lensLampAreaRadius of the diagonal, beyond it the extra light
// falls with the area; the area read through a Gaussian of
// lensLampAreaSigma of the diagonal (halation_lamps.comp; design
// 2026-12-10, a synthetic trial: a lit wall 13x its true light -> 1.0x).
inline constexpr double lensLampAreaRadius = 0.010;
inline constexpr double lensLampAreaSigma = 0.03;

// The diffraction stars' share of a lamp's estimated extra light at each
// point of the frame, on the LampThumbnail: 1 for a lamp, falling as
// (lensLampAreaRadius / R)^2 for a clipped area of radius R beyond it, and
// nothing well inside a large one (a sky would otherwise still gather into
// stars along its whole inside). The clipped share s around a point, the
// lamp core (Star threshold z, as lens_starsource.comp) blurred by a
// Gaussian of lensLampAreaSigma of the diagonal, gives the area -ln(1 - s)
// in 2 sigma^2 (design 2026-12-10, lamp-estimate-large-areas.md).
inline std::vector<float> lampAreaWeights(const LampThumbnail &t, double threshold)
{
    const int w = t.width, h = t.height;
    std::vector<float> share(size_t(w) * h), temp(share.size());
    const double z = threshold, span = 0.8 * (1 - threshold);
    for (size_t i = 0; i < share.size(); ++i) {
        const double v = std::clamp((t.light[i] - z) / std::max(span, 1e-6), 0.0, 1.0);
        share[i] = float(v * v * (3 - 2 * v));
    }
    const double sigma = lensLampAreaSigma * std::hypot(double(w), double(h));
    const int radius = std::max(1, int(std::ceil(4 * sigma)));
    std::vector<float> taps(size_t(2 * radius + 1));
    double total = 0;
    for (int k = -radius; k <= radius; ++k)
        total += taps[size_t(k + radius)] = float(std::exp(-0.5 * k * k / (sigma * sigma)));
    for (float &tap : taps)
        tap = float(tap / total);
    for (int y = 0; y < h; ++y)          // edges clamped
        for (int x = 0; x < w; ++x) {
            float s = 0;
            for (int k = -radius; k <= radius; ++k)
                s += taps[size_t(k + radius)] * share[size_t(y) * w + std::clamp(x + k, 0, w - 1)];
            temp[size_t(y) * w + x] = s;
        }
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            float s = 0;
            for (int k = -radius; k <= radius; ++k)
                s += taps[size_t(k + radius)] * temp[size_t(std::clamp(y + k, 0, h - 1)) * w + x];
            share[size_t(y) * w + x] = s;
        }
    const double K = lensLampAreaRadius * lensLampAreaRadius / (2 * lensLampAreaSigma * lensLampAreaSigma);
    for (float &s : share) {
        const double c = std::clamp(double(s), 0.0, 0.999);
        const double area = -std::log(1 - c);
        const double cut = std::clamp((c - 0.4) / 0.4, 0.0, 1.0);
        s = float(std::min(1.0, K / std::max(area, 1e-9)) * (1 - cut * cut * (3 - 2 * cut)));
    }
    return share;
}
// The luminance of a typical lamp, cd/m^2, the one assumption behind
// physically scaled diffraction stars. Light sources span a wide range: a
// candle flame is about 8,000 and a fluorescent tube about 10,000 cd/m^2
// (CTU Prague, building services lecture notes), a frosted bulb or an LED
// street luminaire tens to hundreds of thousands, a bare filament or LED
// chip millions. 50,000 sits among the street and household lamps that
// usually form stars in a photograph.
inline constexpr double lensLampLuminance = 50000;
// The scene luminance, cd/m^2, at which a sensor clips at this exposure:
// ISO 12232's saturation-based speed puts clipping at a focal-plane exposure
// of 78/ISO lux s, and a lens passes q = 0.65 of L t / N^2 to the focal
// plane, so L = 78 N^2 / (0.65 t ISO). Extra dynamic range lies below this
// point, in the shadows, so the clipping luminance is the same for every
// camera at the same f-number, shutter and ISO. 0 when the metadata lacks one.
inline double lensClipLuminance(double fNumber, double shutter, double iso)
{
    if (!(fNumber > 0) || !(shutter > 0) || !(iso > 0)) return 0;
    return 78.0 * fNumber * fNumber / (0.65 * shutter * iso);
}

// Shared ranges keep sidecars and sliders in the same units. Size is a
// percentage of the short edge, maximum blur a percentage of the long edge.
struct LensControl {
    const char *key, *title;
    double LensSimulation::*member;
    double low, high;
    int decimals;
    const char *unit, *help;
};
inline constexpr LensControl lensControls[] = {
    {"lensAmount", "Amount", &LensSimulation::lensAmount, 0, 200, 0, " %", "Scales all characteristics of the lens "
        "below together, Vignetting included, and Diffraction stars above. Each characteristic's own gain is "
        "multiplied by this.\n\n"
        "- 100% is the real lens as traced.\n"
        "- 0% turns them off.\n"
        "- 200% doubles them."},
    {"bokehGain", "Bokeh", &LensSimulation::bokehGain, 0, 200, 0, " %", "Scales the size of the lens's out-of-focus "
        "blur. The shape of the blur still follows the lens.\n\n"
        "- 100% is the real lens at this aperture and distance.\n"
        "- Lower values blur less.\n"
        "- Higher values blur more."},
    {"offAxisGain", "Off-axis aberrations", &LensSimulation::offAxisGain, 0, 200, 0, " %", "Scales how much the blur "
        "changes toward the corners through coma, astigmatism, cat-eye clipping and the swirl they produce.\n\n"
        "- 100% follows the lens.\n"
        "- 0% gives the whole frame the blur of the centre.\n"
        "- Higher values move the corner blur further inward."},
    {"focusGain", "Softness in focus", &LensSimulation::focusGain, 0, 200, 0, " %", "Scales the blur that the lens's "
        "aberrations give a point in focus. This is the sharpness or softness of the sharp area, such as a fast "
        "lens's glow wide open or a soft-focus lens's halo.\n\n"
        "- 100% is the traced lens at this aperture.\n"
        "- Lower values keep more of the photograph's own detail and micro-contrast.\n"
        "- 0% leaves the sharp area exactly as photographed, while the lens's other characteristics still apply.\n"
        "- 200% doubles the spread.\n\n"
        "Out-of-focus blur is unchanged. It applies only with Apply lens to Entire image."},
    {"diffractionGain", "Diffraction", &LensSimulation::diffractionGain, 0, 200, 0, " %", "Spreads every point by "
        "diffraction at the iris into the Airy disc and its rings, which are larger at higher f-numbers and on "
        "smaller formats, and larger in red than in blue. It softens the whole picture, sharp areas included, and "
        "lowers fine contrast.\n\n"
        "- 100% is the physical size for this lens, aperture, focus distance and format.\n"
        "- 0% turns it off, so diffraction leaves detail as photographed.\n"
        "- 200% doubles the size.\n\n"
        "The slider gives most of its track to low values, with 25% at half of it and 100% at approx. 70%. The lens's "
        "own in-focus softness is set by Softness in focus."},
    {"starGain", "Strength", &LensSimulation::starGain, 0, 200, 0, " %", "Draws the spikes that the straight edges of "
        "the iris blades diffract around bright points in focus.\n\n"
        "- An even number of blades draws as many spikes as blades, and an odd number draws twice as many.\n"
        "- Rounded blades draw weaker spikes, and wider apertures draw thinner ones.\n"
        "- Rounded blades are nearly circular two stops below the widest aperture and straighten as the lens stops "
        "down further, so a stopped-down lens draws clear stars.\n"
        "- A round iris or a mirror lens draws none.\n\n"
        "Higher values brighten and lengthen the stars, lower values weaken them, and 0% turns them off.\n\n"
        "A lamp is clipped in the raw file, so its recorded light is much lower than its real light. At 100% the "
        "spikes carry the light each lamp really had, estimated from its clipped radius R. The camera lens spreads a "
        "lamp's light in a halo falling as c/r^2, and the raw clips where that halo still reaches the clipping level, "
        "so the lamp held R^2/c. The value of c follows the photograph's own lens, largest wide open and smaller as "
        "it was stopped down. A misty or hazy halo lowers the estimate. The estimate is capped at a lamp of 50,000 "
        "cd/m2, using the scene luminance at which the sensor clips from the photograph's f-number, shutter speed and "
        "ISO. Without exposure metadata the stars are scaled to stay visible at a short distance from a small "
        "lamp.\n\n"
        "The extra light comes only from clipped lamp cores, not from the glow around them. It is drawn from the "
        "middle of each core, where the lamp is, because the core is as wide as the camera lens's halo made it, and "
        "spikes drawn from all of it would be as wide and much fainter.\n\n"
        "A light out of focus draws its stars as blurred as its bokeh, as a stopped-down lens does, without the extra "
        "light, which its bokeh lacks too."},
    {"starThreshold", "Threshold", &LensSimulation::starThreshold, 10, 95, 0, " %", "Sets how bright a highlight must "
        "be, as a share of the frame's brightest pixels, to count as a clipped lamp that gets the stars' extra "
        "light.\n\n"
        "Lower values give stars to dimmer highlights too, such as reflections and lit windows. Higher values keep "
        "them to the brightest lamp cores.\n\n"
        "It does not change the iris's own physical spikes."},
    {"distortionGain", "Distortion", &LensSimulation::distortionGain, 0, 200, 0, " %", "Bends straight lines as the "
        "traced lens does, outward toward the corners for pincushion distortion and inward for barrel distortion. The "
        "picture is scaled so the frame stays filled.\n\n"
        "- 100% is the real lens.\n"
        "- 0% keeps lines straight.\n"
        "- Higher values bend them more."},
    {"chromaticGain", "Lateral colour", &LensSimulation::chromaticGain, 0, 200, 0, " %", "Shifts red and blue against "
        "green toward the corners, as the traced lens does, which shows as colour fringes along edges far from the "
        "centre.\n\n"
        "- 100% is the real lens.\n"
        "- 0% turns it off.\n"
        "- Higher values widen the fringes."},
    {"glareGain", "Lens bloom", &LensSimulation::glareGain, 0, 200, 0, " %", "Spreads a share of the light over the "
        "frame as veiling glare from reflections between the lens surfaces, before the light reaches the film. It "
        "lifts the shadows and lowers contrast, most around bright areas, and uncoated lenses show more of it. It is "
        "separate from the film's Bloom and Glow.\n\n"
        "- 100% is the estimate for this lens.\n"
        "- 0% turns it off."},
    {"castGain", "Colour cast", &LensSimulation::castGain, 0, 200, 0, " %", "Tints the light by the lens's transmission "
        "per colour. Uncoated glass passes slightly more red than blue.\n\n"
        "- 100% is the estimate for this lens.\n"
        "- 0% is neutral.\n"
        "- Higher values tint more."},
    {"vignetting", "Vignetting", &LensSimulation::vignetting, 0, 200, 0, " %", "Darkens the frame toward the corners as "
        "the lens predicts at this aperture. It also applies to sharp areas, and Amount scales it too.\n\n"
        "- 100% follows the profile.\n"
        "- 0% turns it off.\n"
        "- 200% doubles the falloff in stops."},
    {"softFocus", "Soft focus", &LensSimulation::softFocus, 0, 100, 0, " %", "Turns the lens's soft-focus ring. It "
        "widens an air space inside the lens, which adds spherical aberration. A glow of out-of-focus light then "
        "spreads around a sharp core, wider and brighter at larger apertures and almost gone when stopped down to "
        "f/5.6 and smaller.\n\n"
        "- 0% is the ring's sharp position.\n"
        "- 100% is its softest position.\n\n"
        "The lens refocuses with the ring as the real one does. It is traced at four ring positions and interpolated "
        "between them. On the Varisoft 0% is the ring at 0 (sharp), 33% at 1, 67% at 2 and 100% at 3, the softest."},
    {"apertureF", "Profile aperture", &LensSimulation::apertureF, 0.1, 512, 2, " f/N", "Sets the lens's f-number.\n\n"
        "Lower numbers open the aperture, which gives more blur and usually darker corners. Higher numbers stop it "
        "down, which gives less blur.\n\n"
        "A profile and a preset start at the same place in this lens's range as the photograph's f-number has in the "
        "camera lens's range, in stops, as the raw file gives that range (f/22 where it gives no smallest aperture)."},
    {"focusMetres", "Profile focus distance", &LensSimulation::focusMetres, 0.001, 1000000, 3, " m", "Sets the distance the lens is "
        "focused at, in metres.\n\n"
        "A closer distance gives more blur at the same aperture, and a farther one gives less. Beyond the distances "
        "the profile was traced at, the blur shrinks in proportion to the distance."},
    {"pupilShading", "Pupil shading", &LensSimulation::pupilShading, 0, 100, 0, " %", "Darkens the image where the "
        "profile predicts that the lens blocks incoming light.\n\n"
        "Higher values darken more, and 0% turns it off."},
    {"amount", "Blur strength", &LensSimulation::amount, 0, 100, 1, " %", "Scales the spread of out-of-focus light.\n\n"
        "Higher values blur more, and at zero no blur is applied. The blur radius grows in proportion, but the slider "
        "gives most of its length to low values for subtle blur, with 1% at approx. a sixth of the track and 18% at "
        "the middle.\n\n"
        "With Custom Lens the preview uses a lighter blur with softer bokeh edges. The export and the 100% loupe use "
        "full quality."},
    {"highlightBoost", "Highlight boost", &LensSimulation::highlightBoost, 0, 400, 0, " %", "Estimates the light the sensor "
        "clipped and adds it back before the lens spreads it. A clipped lamp or reflection was brighter in the scene "
        "than the raw records, and film would still separate it on its shoulder and spread its full light as bokeh "
        "and halation.\n\n"
        "The true brightness cannot be measured after clipping, so the lift is estimated from the picture. Highlights "
        "at least 2.5 stops above the median are raised, at 100 % to approx. three stops above it.\n\n"
        "- Higher values assume brighter lights (up to +4 EV).\n"
        "- Lower values stay closer to the raw.\n"
        "- 0 %, the default, turns it off.\n\n"
        "The boost shows where the lens spreads the light, in the blur. The focus area keeps its highlights as "
        "recorded, and the boost grows with the blur toward its full value where the blur is full (with an optical "
        "profile also with Bokeh up to 100 %).\n\n"
        "Threshold below sets which highlights count. Turn on Advanced highlight controls for exact EV, threshold and "
        "knee."},
    {"highlightThreshold", "Threshold", &LensSimulation::highlightThreshold, 10, 95, 0, " %", "Sets how bright a highlight "
        "must be to be boosted, as a share of the level where the frame's brightest 0.1% begins.\n\n"
        "- Lower values boost dimmer highlights too, such as reflections and lit windows.\n"
        "- Higher values keep the boost to the brightest lights.\n"
        "- 50% starts one stop below them.\n\n"
        "It never comes closer than 2.5 stops to the frame's median, so a flat or dark frame keeps its middle "
        "tones.\n\n"
        "Hold Alt while dragging to see the highlights it selects. White is fully selected and black is not selected "
        "at all."},
    {"boost", "Boost highlights (EV)", &LensSimulation::boost, 0, 4, 2, " EV", "Brightens highlights before the lens "
        "spreads their light.\n\n"
        "Higher values give brighter bokeh highlights. One EV doubles the light above the soft transition, and 0 EV "
        "turns it off.\n\n"
        "The focus area keeps its highlights as recorded, and the boost grows with the blur."},
    {"radius", "Maximum radius", &LensSimulation::radius, 0, 12, 2, " %", "Limits the blur radius as a percentage of "
        "the long image edge at full strength.\n\n"
        "Higher values allow a larger blur."},
    {"cx", "Focus X", &LensSimulation::cx, 0, 100, 1, " %", nullptr},
    {"cy", "Focus Y", &LensSimulation::cy, 0, 100, 1, " %", nullptr},
    {"size", "Focus radius", &LensSimulation::size, 0.5, 400, 1, " %", "Sets the size of the sharp region, as a share "
        "of the short image edge.\n\n"
        "Higher values enlarge it and lower values shrink it. Above approx. 90% it reaches past the corners, so only "
        "Focus fall-off decides how soft the edges become.\n\n"
        "Drag its outline on the picture to resize both axes together."},
    {"falloff", "Focus fall-off", &LensSimulation::falloff, 1, 1000, 0, " %", "Sets the distance from the focus "
        "boundary to full blur, as a share of Focus radius.\n\n"
        "Higher values give a gradual transition and lower values an abrupt one. With the outer outline beyond the "
        "frame the edges get only part of the blur.\n\n"
        "Drag the outer outline on the picture, or an outer dot outward or inward. Drag an outer dot along the "
        "outline to rotate."},
    {"signedDefocus", "Background / foreground", &LensSimulation::signedDefocus, -1, 1, 2, "", "Chooses where the blur outside "
        "the sharp region lies.\n\n"
        "- Negative values place it behind the subject.\n"
        "- Positive values place it in front.\n"
        "- The further from zero, the stronger the defocus.\n"
        "- At -0.5, the default, the background lies at twice the focus distance, and at -1 it is at infinity.\n\n"
        "The slider skips the band between -0.1 and 0.1, because at zero the background would lie at the focus "
        "distance and nothing outside the sharp region would blur."},
    {"depthField", "Focus depth", &LensSimulation::depthField, 0, 100, 0, " %", "With a depth map, sets how far in "
        "front of and behind the focus distance the picture stays fully sharp outside the focus shape.\n\n"
        "- Higher values keep more of the subject sharp, such as the sides of a round subject or a face from nose to "
        "ears.\n"
        "- Lower values start the blur closer to the focus distance.\n"
        "- At 0% the blur follows the depth alone.\n"
        "- At 100% everything from two thirds of the focus distance to twice the focus distance stays sharp.\n\n"
        "Beyond twice this depth the blur is as large as without it, so the far background does not change."},
    {"depthRange", "Depth range", &LensSimulation::depthRange, 10, 400, 0, " %", "With a depth map, sets how much the "
        "scene's depth counts for the blur.\n\n"
        "- At 100% the blur is the lens's own at this aperture, format and focus distance for the distances the depth "
        "map gives.\n"
        "- Lower values blur what lies in front of and behind the focus less, as if the scene were shallower. This "
        "suits a lens used for its character more than for a thin depth of field, such as a long lens.\n"
        "- Higher values blur it more, as if the scene were deeper.\n\n"
        "With a depth map that gives distances in metres, the focus distance is the scene's own, read at the focus "
        "point. Without metres it is Profile focus distance, above, which is set to the real distance first."},
    {"aspect", "Focus aspect ratio", &LensSimulation::aspect, 0.1, 10, 2, "", "Changes the width of the focus region "
        "relative to its height.\n\n"
        "Above 1 it is wider, and below 1 it is taller.\n\n"
        "Drag an inner dot to adjust one axis."},
    {"angle", "Focus rotation", &LensSimulation::angle, -180, 180, 0, "°", "Rotates the focus ellipse or linear band "
        "around its centre.\n\n"
        "On the picture, drag an inner dot along the outline. Past a short distance it turns the shape, following the "
        "pointer (hold Shift for 15° steps)."},
    {"falloffAspect", "Fall-off aspect ratio", &LensSimulation::falloffAspect, 0.1, 10, 2, "", "With the fall-off unlocked, "
        "sets the width of its outer boundary relative to its height.\n\n"
        "Above 1 it is wider, and below 1 it is taller. With a round focus area, an oval fall-off blurs sooner above "
        "and below than at the sides.\n\n"
        "Drag an outer dot outward or inward."},
    {"falloffAngle", "Fall-off rotation", &LensSimulation::falloffAngle, -180, 180, 0, "°", "With the fall-off unlocked, "
        "rotates its outer boundary around the focus centre.\n\n"
        "Drag an outer dot along the outline."},
    {"threshold", "Highlight threshold", &LensSimulation::threshold, -6, 6, 2, " EV", "Sets the brightness where "
        "highlight boosting begins, in stops relative to linear white.\n\n"
        "Higher values boost only the brightest lights, and lower values boost more of the picture.\n\n"
        "Hold Alt while dragging to see the highlights it selects. White is fully selected and black is not selected "
        "at all."},
    {"knee", "Highlight soft knee", &LensSimulation::knee, 0.01, 4, 2, " EV", "Sets how gradually highlight boosting "
        "starts around the threshold.\n\n"
        "Higher values give a gentler transition, and lower values give a harder cut-off.\n\n"
        "Hold Alt while dragging to see the highlights it selects. White is fully selected and black is not selected "
        "at all."},
    {"saturation", "Highlight saturation", &LensSimulation::saturation, 0, 200, 0, " %", "Adjusts the colour intensity "
        "of the light added by Boost highlights.\n\n"
        "- 100% keeps the original colour.\n"
        "- Lower values turn it toward white.\n"
        "- Higher values make it more saturated."},
    {"blades", "Aperture blades", &LensSimulation::blades, 3, 16, 0, "", "Sets the number of sides on the polygonal "
        "aperture.\n\n"
        "More blades give rounder highlights, and fewer blades give more angular shapes."},
    {"curve", "Blade curvature", &LensSimulation::curve, 0, 100, 0, " %", "Rounds the sides of the polygonal "
        "aperture.\n\n"
        "Higher values make the opening more circular, and lower values keep straight sides."},
    {"rotation", "Aperture rotation", &LensSimulation::rotation, -180, 180, 0, "°", "Rotates the aperture pattern that "
        "shapes out-of-focus highlights."},
    {"edge", "Edge brightness", &LensSimulation::edge, 0, 400, 0, " %", "Gives the rim of each out-of-focus highlight "
        "more light.\n\n"
        "Higher values give a brighter ring, like soap-bubble bokeh, and 0% leaves the rim even."},
    {"center", "Center brightness", &LensSimulation::center, 0, 400, 0, " %", "Gives the centre of each out-of-focus "
        "highlight more light.\n\n"
        "Higher values give a brighter core, and 0% leaves the centre even."},
    {"soft", "Edge softness", &LensSimulation::soft, 0, 100, 0, " %", "Softens the rim of out-of-focus highlights. The "
        "size of the blur stays the same.\n\n"
        "Higher values fade the edge gradually, and lower values give a crisp edge.\n\n"
        "While editing, the preview draws bokeh edges softer than the export. The export and the 100% loupe show them "
        "at full quality."},
    {"squeeze", "Aperture aspect ratio", &LensSimulation::squeeze, 0.25, 4, 2, "", "Stretches out-of-focus highlights, "
        "like anamorphic lenses.\n\n"
        "Above 1 they become wider, and below 1 they become taller. At 1 their proportions are unchanged."},
    {"cat", "Cat-eye", &LensSimulation::cat, 0, 100, 0, " %", "Clips the aperture toward the image edges to give "
        "highlights a cat-eye shape.\n\n"
        "Higher values clip more, and 0% keeps them round across the frame."},
    {"swirl", "Swirl", &LensSimulation::swirl, 0, 100, 0, " %", "Flattens off-centre highlights along the radial "
        "direction to create a swirling pattern.\n\n"
        "Higher values swirl more, and 0% turns it off."},
    {"field", "Field curvature", &LensSimulation::field, -100, 100, 0, " %", "Changes how quickly blur builds toward "
        "the image edges within the focus transition.\n\n"
        "Positive values blur the edges sooner, and negative values blur them later."},
    {"aberration", "Spherical aberration", &LensSimulation::aberration, -100, 100, 0, " %", "Shifts light within "
        "out-of-focus highlights.\n\n"
        "Positive values brighten the rim and negative values brighten the centre, and 0% leaves them even.\n\n"
        "With Out-of-focus blur off it softens the sharp picture instead, with a faint halo approx. 0.4% of the long "
        "edge wide around a sharp core, stronger further from 0% either way."},
    {"diffusion", "Optical diffusion", &LensSimulation::diffusion, 0, 100, 0, " %", "Adds a soft spread of light around "
        "blurred detail.\n\n"
        "Higher values give more glow, and 0% turns it off.\n\n"
        "With Out-of-focus blur off it spreads light around the sharp picture instead, up to approx. 1.5% of the long "
        "edge, as a glow that lifts the shadows next to bright areas."},
    {"customVignetting", "Vignetting", &LensSimulation::customVignetting, 0, 200, 0, " %", "Darkens the frame toward the "
        "corners as the cos^4 law does. It also applies to sharp areas and with Out-of-focus blur off.\n\n"
        "- 100% darkens the corners by one stop.\n"
        "- 200% darkens them by two stops.\n"
        "- 0% turns it off."},
};

// Formats an optical profile can be simulated on, image area long side by
// short side in mm. The profile's lens is scaled with the format so that the
// photograph keeps its framing, as an equivalent lens would: at the same
// f-number and subject distance the blur grows with the frame's diagonal.
struct LensFormat { const char *key, *name; double longMM, shortMM; };
inline constexpr LensFormat lensFormats[] = {
    {"110", "110 (17 x 13 mm)", 17, 13},
    {"half-frame", "Half frame (24 x 18 mm)", 24, 18},
    {"35mm", "35 mm (36 x 24 mm)", 36, 24},
    {"645", "6x4.5 (56 x 41.5 mm)", 56, 41.5},
    {"6x6", "6x6 (56 x 56 mm)", 56, 56},
    {"6x7", "6x7 (70 x 56 mm)", 70, 56},
    {"6x9", "6x9 (84 x 56 mm)", 84, 56},
    {"4x5", "4x5 inch (120 x 96 mm)", 120, 96},
    {"5x7", "5x7 inch (170 x 120 mm)", 170, 120},
    {"8x10", "8x10 inch (245 x 195 mm)", 245, 195},
};
inline const LensFormat *lensFormat(const std::string &key)
{
    for (const auto &f : lensFormats) if (key == f.key) return &f;
    return nullptr;
}
// The diagonal a picture of `width` x `height` covers when laid on a frame as
// large as it fits, mm.
inline double fittedDiagonal(double frameLong, double frameShort, int width, int height)
{
    const double l = std::max(width, height), s = std::max(1, std::min(width, height));
    const double scale = std::min(std::max(frameLong, frameShort) / l, std::min(frameLong, frameShort) / s);
    return scale * std::hypot(l, s);
}

// How much larger the blur is, relative to the frame, than on the profile's
// own design format. The lens is scaled so the picture keeps its framing on
// `frameLong` x `frameShort`: the blur grows with the diagonal. With the
// photograph's focal length known, the lens is also matched to its field of
// view: at the same f-number and distance, blur relative to the frame goes
// with the square of the focal length. Above the profile's largest sampled
// f-number the blur shrinks as 1/N. Beyond the focus distances the profile
// was traced at (`sampledNearM` to `sampledFarM`) the blur of a point at a
// given defocus goes with one over the distance: half at twice the farthest.
inline double lensBlurScale(const LensSimulation &l, double designDiagonalMm, double designFocalMm,
                            double sampledMaxF, double sampledNearM, double sampledFarM,
                            double frameLong, double frameShort, int width, int height)
{
    if (designDiagonalMm <= 0) return 1;
    double scale = 1;
    if (l.format != "native") {
        const LensFormat *f = lensFormat(l.format);
        const double formatLong = f ? f->longMM : frameLong, formatShort = f ? f->shortMM : frameShort;
        // the profile's design frame, taken as 3:2
        const double designLong = designDiagonalMm * 3 / std::sqrt(13.0), designShort = designDiagonalMm * 2 / std::sqrt(13.0);
        scale = fittedDiagonal(formatLong, formatShort, width, height) /
                fittedDiagonal(designLong, designShort, width, height);
    }
    if (l.photoFocal35 > 0 && designFocalMm > 0) {
        const double design35 = designFocalMm * std::hypot(36.0, 24.0) / designDiagonalMm;
        const double ratio = l.photoFocal35 / design35;
        scale *= ratio * ratio;
    }
    if (sampledMaxF > 0 && l.apertureF > sampledMaxF) scale *= sampledMaxF / l.apertureF;
    const double distance = l.focusDistance();
    if (distance > 0 && sampledFarM > 0 && distance > sampledFarM) scale *= sampledFarM / distance;
    if (distance > 0 && sampledNearM > 0 && distance < sampledNearM) scale *= sampledNearM / distance;
    return scale;
}
// The farthest Profile focus distance offers, in metres. Profiles are traced
// at a few distances a lens of their focal length is used at; a photograph
// through a longer lens, or of something far away, is focused well beyond.
inline constexpr double lensFocusFar = 1000;
// The focus distance a profile starts at on this photograph: its nearest
// traced one, moved out with the photograph's focal length over the
// design's, so the subject fills the frame as it does for the profile's own
// lens there. A 450 mm photograph through a 75 mm profile traced from 1.5 m
// starts at 9 m, not at a distance no one photographs from with that lens.
inline double lensDefaultFocus(double sampledNearM, double designDiagonalMm, double designFocalMm, double photoFocal35)
{
    if (designDiagonalMm <= 0 || designFocalMm <= 0 || photoFocal35 <= 0) return sampledNearM;
    const double design35 = designFocalMm * std::hypot(36.0, 24.0) / designDiagonalMm;
    if (photoFocal35 <= design35 || sampledNearM <= 0) return sampledNearM;
    // two significant digits: 9.0 m, not 9.001
    const double distance = sampledNearM * photoFocal35 / design35;
    const double step = std::pow(10.0, std::floor(std::log10(distance)) - 1);
    return std::clamp(std::round(distance / step) * step, sampledNearM, lensFocusFar);
}
// The in-focus (aberration) scale of the profile relative to its design:
// independent of Lens format, which scales the whole lens with the frame,
// and linear in the photo's focal length against the design's.
inline double lensSharpScale(const LensSimulation &l, double designDiagonalMm, double designFocalMm)
{
    if (designDiagonalMm <= 0 || l.photoFocal35 <= 0 || designFocalMm <= 0) return 1;
    const double design35 = designFocalMm * std::hypot(36.0, 24.0) / designDiagonalMm;
    return l.photoFocal35 / design35;
}
// The diagonal of the frame the lens is used on, mm: the chosen format, the
// profile's own, or the film's frame.
inline double lensFormatDiagonal(const LensSimulation &l, double designDiagonalMm, double frameLong, double frameShort)
{
    if (l.format == "native") return designDiagonalMm;
    if (const LensFormat *f = lensFormat(l.format)) return std::hypot(f->longMM, f->shortMM);
    return std::hypot(frameLong, frameShort);
}
// The largest f-number Profile aperture offers: at least the profile's own,
// and as far as lenses for that format usually stop down: f/16 on small
// formats, f/22 on 35 mm, f/32 on medium format, f/64 on large format. A
// fixed-aperture profile stays fixed.
inline double lensApertureLimit(double sampledMinF, double sampledMaxF, double formatDiagonalMm)
{
    if (sampledMaxF <= sampledMinF) return sampledMaxF;
    const double typical = formatDiagonalMm < 35 ? 16 : formatDiagonalMm < 60 ? 22 : formatDiagonalMm < 120 ? 32 : 64;
    return std::max(sampledMaxF, typical);
}
// Third stops, as lenses click, from f/1 to f/64.
inline constexpr double apertureStops[] = {
    1, 1.1, 1.2, 1.4, 1.6, 1.8, 2, 2.2, 2.5, 2.8, 3.2, 3.5, 4, 4.5, 5, 5.6, 6.3, 7.1, 8, 9, 10, 11,
    13, 14, 16, 18, 20, 22, 25, 29, 32, 36, 40, 45, 51, 57, 64};
// The third stop nearest `f` within [lo, hi]. The lens's own widest aperture,
// lo, counts as a stop even where it falls between two, such as f/5.5.
inline double nearestApertureStop(double f, double lo, double hi)
{
    double best = lo;
    for (double s : apertureStops)
        if (s > lo && s <= hi * 1.0001 && std::abs(std::log(s / f)) < std::abs(std::log(best / f)))
            best = s;
    return best;
}

// The profile aperture for a photograph taken at f/`taken` with a lens that
// opens to f/`widest` and closes to f/`smallest` at that focal length: the
// same place in the profile's range [lo, hi], measured in stops. Wide open
// stays wide open, the smallest aperture the smallest, halfway halfway.
// Where the file does not give the smallest aperture, f/22 stands in, as
// most interchangeable lenses close to it; where it gives neither, the
// photograph's own f-number is used as far as the profile reaches. Without
// an f-number the profile opens wide open.
inline double lensMatchingAperture(double taken, double widest, double smallest, double lo, double hi)
{
    if (!(taken > 0) || !std::isfinite(taken)) return lo;
    if (!(hi > lo)) return lo;
    if (!(widest > 0)) return nearestApertureStop(taken, lo, hi);
    widest = std::min(widest, taken);
    smallest = std::max(smallest > 0 ? smallest : 22.0, taken);
    const double t = smallest > widest * 1.0001 ? std::log(taken / widest) / std::log(smallest / widest) : 0;
    return nearestApertureStop(lo * std::pow(hi / lo, std::clamp(t, 0.0, 1.0)), lo, hi);
}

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
    l.wholeImage = saved.wholeImage;
    l.inverted = saved.inverted;
    l.guides = saved.guides;
    l.cx = saved.cx;
    l.cy = saved.cy;
    l.size = saved.size;
    l.aspect = saved.aspect;
    l.angle = saved.angle;
    l.falloff = saved.falloff;
    l.falloffLocked = saved.falloffLocked;
    l.falloffMode = saved.falloffMode;
    l.falloffAspect = saved.falloffAspect;
    l.falloffAngle = saved.falloffAngle;
    l.sharpFrom = saved.sharpFrom;
    l.depthField = saved.depthField;
    l.depthRange = saved.depthRange;
    l.masks = saved.masks;
    // The highlight strength is the photographer's choice, not part of a look.
    // Preset EV values below apply in advanced mode.
    l.advancedHighlights = saved.advancedHighlights;
    l.highlightBoost = saved.highlightBoost;
    l.highlightFollowsPrint = saved.highlightFollowsPrint;
    l.highlightThreshold = saved.highlightThreshold;
    l.stars = saved.stars;
    l.addBlur = saved.addBlur;
    l.format = saved.format;
    l.advancedBlur = saved.advancedBlur;
    l.advancedBlurSet = saved.advancedBlurSet;
    l.advancedHighlightsSet = saved.advancedHighlightsSet;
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
