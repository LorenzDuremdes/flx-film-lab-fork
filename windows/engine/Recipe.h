#pragma once

#include "FrameGeometry.h"
#include "LensSimulation.h"
#include "PrintCurves.h"

#include <QJsonObject>

#include <optional>
#include <string>
#include <utility>
#include <vector>

// A recipe as the Mac app saves it (Recipe.swift, its Codable form), the
// fields the render reads. A field the file leaves out keeps the Mac's
// default.

struct RGBTrim {
    double red = 0, green = 0, blue = 0;
    double operator[](int i) const { return i == 0 ? red : (i == 1 ? green : blue); }
    bool operator==(const RGBTrim &) const = default;
};

struct CMYOffset {
    double cyan = 0, magenta = 0, yellow = 0;
    bool operator==(const CMYOffset &) const = default;
};

// Graduated exposure (ExposureGradient): the handles in normalised image
// coordinates. A linear gradient's two, the full compensation at and behind
// a, none at and past b; an oval's centre a and the ends of its two axes b and
// c, as a Dodge & Burn oval's, so it can tilt and shear.
enum class GradientShape { Linear, Oval };
struct ExposureGradient {
    static constexpr double kDefaultFeather = 0.5;
    std::string id;                 // a UUID, as Foundation writes it
    std::string name = "Gradient";
    double ax = 0.5, ay = 0.3, bx = 0.5, by = 0.55, cx = 0, cy = 0;
    int points = 2;
    double exposureEV = -1;
    bool enabled = true;
    // Optional, as the Mac's, so gradients saved before ovals load: none is
    // a linear gradient, the default feather, the compensation inside.
    std::optional<GradientShape> shape;
    std::optional<double> feather;  // an oval's transition, a share of its size
    std::optional<bool> inverted;   // an oval's compensation outside it
    bool isOval() const { return shape == GradientShape::Oval; }
    double featherAmount() const { return feather.value_or(kDefaultFeather); }
    bool isInverted() const { return inverted.value_or(false); }
    bool isActive() const { return enabled && exposureEV != 0 && points >= (isOval() ? 3 : 2); }
    // The compensation in EV at (x, y), a pixel position in a width x height
    // frame: a linear gradient's smoothstep along its handles, an oval's
    // across its transition (film_expose.comp's gradientEV does the same).
    double exposureAt(double x, double y, double width, double height) const;
    bool operator==(const ExposureGradient &) const = default;
};
// How much of an oval's compensation reaches a point (px, py) from its centre,
// its axes u and v in pixels: 1 inside the oval shrunk by its feather, 0
// outside it, a smoothstep between, the other way round when inverted;
// nullopt for an oval with no area (ExposureGradient.ovalWeight).
std::optional<double> ovalWeight(double px, double py, double ux, double uy, double vx, double vy, double feather,
                                 bool inverted);

// A darkroom mask (LocalMask): its points in normalised frame coordinates, so
// a mask drawn on the preview applies unchanged to the export.
enum class MaskShape { Polygon, Oval, Gradient };
std::string maskShapeName(MaskShape shape);    // "polygon", "oval", "gradient"

struct LocalMask {
    std::string id;                 // a UUID, as Foundation writes it
    std::string name = "Mask";
    MaskShape shape = MaskShape::Polygon;
    std::vector<PointD> points;     // polygon: N, Catmull-Rom smoothed; oval: centre and two axis ends; gradient: 2
    double stops = 0;               // +burn / -dodge
    double feather = 0.04;          // sigma as a fraction of the short side
    double grade = 0;               // ISO-R points off the frame's grade; negative is harder
    bool inverted = false;
    bool enabled = true;
    bool operator==(const LocalMask &) const = default;
};

// Glow's look (GlowLook.swift): bloom, glow and its halation, laid on the
// finished print. Spatial values are relative to the frame's long edge, so the
// preview blooms as the export does.
struct GlowLook {
    // the Photoshop Pro Mist recipe: highlights selected, blurred, blended back
    struct Bloom {
        bool enabled = true;
        double amount = 100;        // layer opacity in percent, 0 to 200
        double size = 45;           // 0 to 100 (blurSigmaFraction)
        double threshold = 80;      // display brightness where the selection starts, 0 to 100
        double softness = 100;      // the share above the threshold it fades in over
        std::string blend = "lighten";  // lighten, screen, add
        double haze = 0;            // a wide veil over the whole frame, 0 to 100
        bool isActive() const { return enabled && (amount > 0 || haze > 0); }
        bool operator==(const Bloom &) const = default;
    } bloom;
    // NegPy's lens glow: highlights blurred and added back in linear light
    struct Glow {
        bool enabled = false;
        double amount = 30, size = 40, threshold = 50;
        bool isActive() const { return enabled && amount > 0; }
        bool operator==(const Glow &) const = default;
    } glow;
    // NegPy's halation: red-dominant scatter off the film base
    struct Halation {
        bool enabled = false;
        double amount = 40, size = 52, threshold = 83;
        double tint[3] = {1.0, 0.3, 0.05};
        bool haloOnly = false;
        bool isActive() const { return enabled && amount > 0; }
        bool operator==(const Halation &o) const
        {
            return enabled == o.enabled && amount == o.amount && size == o.size && threshold == o.threshold
                && tint[0] == o.tint[0] && tint[1] == o.tint[1] && tint[2] == o.tint[2] && haloOnly == o.haloOnly;
        }
    } halation;
    bool isActive() const { return bloom.isActive() || glow.isActive() || halation.isActive(); }
    bool operator==(const GlowLook &) const = default;
    // everything off: FLX Film Lab's starting point (Glow's own has bloom on)
    static GlowLook off()
    {
        GlowLook look;
        look.bloom.enabled = false;
        return look;
    }
};

// Sigma as a fraction of the long edge for a size slider: 0.1 % at 0, 5 % at
// 100, on a log scale (BlurSize.sigmaFraction).
double blurSigmaFraction(double slider);

struct Recipe {
    LensSimulation lens;
    std::string filmStock = "kodak_portra_400";
    std::string printStock = "kodak_portra_endura";

    double exposureEV = 0;
    bool autoExposure = true;
    std::optional<std::string> lensFilter;
    std::vector<ExposureGradient> gradients;
    // The print's shape: turned, mirrored, levelled, cropped. Like the masks
    // it belongs to its frame: pasted settings and a new image leave it out.
    FrameGeometry geometry;
    bool shaped = false;            // a geometry that turns, levels or crops (geometry is not identity)

    double brightness = 0;
    double density = 0;
    bool autoDensity = false;
    double grade = 115;
    bool autoGrade = false;
    double shadowGrade = 0, highlightGrade = 0;
    double shadows = 0, highlights = 0;
    double toe = 0, shoulder = 0, toeWidth = 1, shoulderWidth = 1, snap = 0;
    RGBTrim gradeTrim, toeTrim, shoulderTrim, snapTrim;
    double filterShiftY = 0, filterShiftM = 0;
    CMYOffset shadowCMY, highlightCMY;
    double preflashExposure = 0, preflashY = 0, preflashM = 0;

    double densityCurveGamma = 1;
    bool couplersEnabled = true;
    double couplersAmount = 1, couplersDiffusion = 1;
    bool halationEnabled = true;
    double halationAmount = 1, halationScale = 1, scatterAmount = 1, scatterScale = 1;
    // the clipped lamps' light halation spreads, % of the estimate
    double halationLamps = 100;
    // from what share of the frame's peak a highlight counts as a lamp, %
    double halationThreshold = 50;
    std::optional<bool> cameraSharpness;
    // A glass plate with an anti-halation backing: no ring from the glass,
    // the soft glow of what the backing still reflects (Film & Paper,
    // Backing); none is backed, false an unbacked plate with its ring
    std::optional<bool> plateBacked;
    // A glass plate printed by contact, the plate on the paper under a bare
    // tungsten lamp, the print the plate's size; none is contact, false an
    // enlarger's lamp (Film & Paper, Printing)
    std::optional<bool> contactPrint;
    // An additive screen plate's (the Autochrome's) intensification after
    // reversal, as Lumiere recommended: the factor on the silver's density,
    // 1 the plain plate (Film & Paper, Intensification)
    double plateIntensification = 1.3;
    // How far an additive screen plate's dyes have aged, in per cent: 0 the
    // plate as new, 100 the granules measured on plates about a century old.
    // It changes the plate as it is seen, not as it was exposed (Film & Paper,
    // Ageing).
    double plateAgeing = 0;
    // Light from the light table that reaches the eye without passing the
    // silver, in per cent of the clear plate's light: the veil of the room,
    // the light table and the reproduction over the dark parts. Research
    // setting for test runs, without a control yet; 0 leaves it out.
    double plateStrayLight = 0;
    // Smoothing within areas, before a screen plate is exposed (research
    // settings for test runs, without controls; plateSmoothing 0 leaves it
    // out): small brightness differences within an area are evened out, by
    // plateSmoothing per cent, over a Gaussian plateSmoothingUm wide on the
    // plate; neighbours plateSmoothingEdge stops apart or more are left alone,
    // so edges stay sharp. plateSmoothingColour per cent of the colour within
    // an area is evened out too, except across colour differences of
    // plateSmoothingColourEdge stops (in R/G and B/G) or more. A neighbour's
    // brightness and colour differences count together in one edge weight.
    // plateSmoothingPasses (1 to 4) repeats the smoothing on its own result.
    double plateSmoothing = 0, plateSmoothingUm = 300, plateSmoothingEdge = 1.0;
    double plateSmoothingColour = 0, plateSmoothingColourEdge = 0.5, plateSmoothingPasses = 1;
    // Clumping of a screen plate's granules (research settings for test runs,
    // without controls): each granule colour's share varies over the plate by
    // plateClump per cent (relative standard deviation), in a field whose
    // lattice is plateClumpUm on the plate; the charcoal's share by
    // plateClumpCarbon per cent, the same as plateClump when absent. 0 leaves
    // it out.
    double plateClump = 0, plateClumpUm = 250;
    std::optional<double> plateClumpCarbon;
    // A glass plate's size (plateFormats); none is 4x5. Films keep filmFormat.
    std::optional<std::string> plateFormat;
    bool grainEnabled = true;
    double grainAmount = 1, grainScale = 1;
    bool glareEnabled = true;
    double glareAmount = 0.03;
    std::vector<LocalMask> masks;
    // Glow's effects; none until first touched, which is all off
    std::optional<GlowLook> effects;
    // Point curves on the finished print; none, as in every recipe saved
    // before them, leaves the print as it is.
    std::optional<PrintCurves> curves;
    std::optional<bool> scanFilm;
    // Lens only: the picture after the lens rendered as Original shows the
    // file, without film, paper, grain, halation, Bloom & Glow or curves.
    bool lensOnly = false;
    // The mask view while a Bloom or Glow slider is dragged with Alt held:
    // 1 Bloom's selection, 2 Glow's, shown alone in place of the print;
    // spread by the effect's Size when effectMaskSpread; 3 the lens's
    // Highlight boost selection (its Threshold dragged with Alt). Set only for the
    // screen, never saved or exported.
    int effectMask = 0;
    bool effectMaskSpread = false;
    bool normalizeToBase = true;
    std::string outputColorSpace = "sRGB";
    // Picked by hand in Output for this picture: Settings' default output
    // colour space no longer replaces it. Older edits lack it, so they follow
    // the default.
    bool outputColorSpaceChosen = false;
    bool gamutCompress = true;
    std::string filmFormat = "120"; // "35 mm" or "120"
    // An instant print's processing temperature, degrees Celsius
    // (ProfilePack::processed); none is its sheet's normal one, 70 F. Films
    // without processing curves ignore it.
    std::optional<double> processingTemperature;
    // What the file carries that the port does not model, kept as it was
    // read so it is written back the same.
    QJsonObject extra;

    bool operator==(const Recipe &) const = default;
    bool keepsCameraSharpness() const { return cameraSharpness.value_or(false); }
    // The format's frame, long side by short, mm (FilmFormat.frameMM).
    double frameLongMM() const { return filmFormat == "35 mm" ? 36 : 84; }
    double frameShortMM() const { return filmFormat == "35 mm" ? 24 : 56; }
    // A glass plate's frame, long side by short, mm (plateFormats)
    std::pair<double, double> plateFrameMM() const;
    double plateGlassMM() const;     // the plate's glass thickness, mm
    std::string plateFormatKey() const;
};

// The glass plates' sizes, image area long side by short, mm: a European
// 9x12 cm plate and the American inch plates, whose image areas the lens
// formats share (lensFormats), so a lens following the film sees them. The
// glass's thickness, mm, sets the halation ring's size (glassRing): 1.5 mm
// for the small plates, thicker glass for the large ones, an estimate (no
// period figures found; research 2026-12-10).
struct PlateFormat { const char *key, *lensKey; double longMM, shortMM, glassMM; };
inline constexpr PlateFormat plateFormats[] = {
    {"9x12 cm", "4x5", 115, 85, 1.5},
    {"4x5", "4x5", 120, 96, 1.5},
    {"5x7", "5x7", 170, 120, 1.8},
    {"8x10", "8x10", 245, 195, 2.2},
};

Recipe recipeFromJson(const QJsonObject &json);
// The recipe in the Mac's Codable form: every key its decoder needs, and the
// optionals where they are set.
QJsonObject recipeToJson(const Recipe &recipe);
// A new UUID, upper case, as Foundation's UUID().uuidString.
std::string newIdentifier();
