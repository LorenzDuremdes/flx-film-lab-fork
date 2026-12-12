#pragma once

#include "Dump.h"

#include <QJsonObject>
#include <QString>

#include <cstdint>
#include <memory>
struct PsfSlice;
struct DepthMap;
struct FocusField;
#include <vector>

struct Vec4 {
    float x = 0, y = 0, z = 0, w = 0;
};
struct IVec4 {
    int32_t x = 0, y = 0, z = 0, w = 0;
};

// An exposure gradient takes three vec4 in RenderSetup::gradients: a, b; c;
// the compensation in EV, the kind (0 linear, 1 oval), an oval's feather and
// side (film_expose.comp).
constexpr size_t kGradientVec4s = 3;

// The uniform blocks, laid out as the shaders declare them: whole vec4s only,
// which std140, Direct3D's constant buffers and Metal all lay out alike.
struct LensBlock {
    Vec4 frame;       // whole frame size, tile origin
    Vec4 focus;       // centre (fraction of frame), radius (short edge), aspect
    Vec4 mask;        // rotation in radians, relative transition, mode, inversion
    Vec4 aperture;    // blur radius in pixels, blades (0 = round), curvature, rotation
    Vec4 profile;     // edge, centre, soft rim, aspect
    Vec4 field;       // cat-eye, swirl, field curvature, spherical aberration
    Vec4 light;       // boost EV, linear knee bounds, saturation
    Vec4 effects;     // diffusion, profile taps, signed defocus, pupil shading
    Vec4 shading;     // x: vignetting exponent on the profile's relative illumination (Custom Lens: stops at the corners), y: 1 for final quality (export, loupe), 0 for the light preview; z: full frame size / render size (1 at full size)
    Vec4 character;   // x: off-axis gain (scales the field position the PSF is read at), y: Bokeh gain, z: in-focus PSF px per support unit (format-independent), w: the lens's blur unit over aperture.x's where Maximum radius limits it (1 or more)
    Vec4 outer;       // the fall-off's outer boundary: rotation in radians, aspect, mode (0 elliptical, 1 linear), 1 when it has its own shape
    Vec4 depth;       // x: 1 when RenderSetup::depth sets each pixel's defocus outside the focus shape, y: Depth range (scales the defocus), z: the inverse depth in focus (0..1), w: Focus depth, the defocus within which nothing blurs
    Vec4 slice;       // one depth slice of the blur (GpuGraph::lensBokeh sets it): the defocus it holds from x up to y, z: -1 behind the focus, 1 in front, 0 both sides (the slice at the focus), w: 1 for a slice, 2 for the first one drawn; all 0 elsewhere
    Vec4 masks;       // x: 1 when RenderSetup::focusField changes the focus shape's share of the blur (the kernels then read its gain and offset beside the depth map, GpuGraph::depthPlane); y: the largest share the focus shape gives in the frame, a blurring mask's full blur (FocusMap::largestShare); else all 0
};
// Lens only (lens_only.comp): the picture after the lens rendered as
// Original shows the file, in place of the film and the paper.
struct LensOnlyBlock {
    Vec4 params;      // gain, shadow offset, scale after it, 1 for Apple's tone curve (a raw file)
    Vec4 rows[3];     // linear Rec.2020 to the output colour space, by rows
};
// Diffraction at the iris (lens_diffraction.comp, Diffraction.h).
struct LensDiffractionBlock {
    Vec4 params;      // px per lambda N for the core (with its gain), px per lambda N for the spikes, first spike angle, final quality
    Vec4 channel;     // wavelength / green per colour, centre weight
    Vec4 frame;       // whole frame size, tile origin
    Vec4 counts;      // rings, spike bands, spike directions
    Vec4 rings[12];   // radius in lambda N, energy
    Vec4 spikes[34];  // radius in lambda N, energy per direction, band width, extra on highlights
    Vec4 star;        // x: extra light beyond the iris: 0 none, 1 uniform (spikes.w), 2 from each lamp's clipped size;
                      // y: the frame's peak luminance; z: stars / boost / physical part; w: Star threshold, share of the peak
    Vec4 halo;        // the camera lens's halo: x: aberration + glare constant, y: diffraction coefficient in px
};
// The image-plane character of a real lens, after its blur and before the
// film: distortion and lateral colour as a warp, veiling glare, colour cast.
struct LensCharacterBlock {
    Vec4 gains;    // distortion gain, lateral colour gain, veiling glare share, local share of the glare
    Vec4 frame;    // whole frame size, tile origin
    Vec4 geometry; // half diagonal px, fill scale, field nodes, local glare radius px
    Vec4 cast;     // rgb transmission, already raised to its gain
    Vec4 mean;     // rgb mean of the whole frame's light, for the uniform part of the glare
    Vec4 nodes[16]; // field, distortion, lateral red, lateral blue
};
struct FilmBlock {
    Vec4 rgbToXYZ[3];               // columns
    Vec4 scale;                     // x: 2^exposureEV
    IVec4 counts;                   // tcLutSize, intoTriangle, gradient count
};
struct DevelopBlock {
    Vec4 axis;                      // logE0, logEStep, edgeCap, diffusionFraction
    Vec4 gammaFactor;
    Vec4 densityMax;
    Vec4 couplers;                  // couplersAmount, isPositive
};
struct PrintBlock {
    Vec4 xyzToRGB[3];
    Vec4 exposureFactorMidgray;
    Vec4 preflashRaw;
    Vec4 exposure;                  // printExposure, cmfNormalization, toneLogE0, toneLogEStep
    Vec4 grades;                    // gradeSpanMin, gradeSpanMax, glareAmount, toneShiftMax
    Vec4 illuminantXYZ;
    Vec4 gamut;                     // threshold, limit, power
    IVec4 flags;                    // toneLutWidth, hasDodgeBurn, gamutCompress, scanFilm
    IVec4 flags2;                   // toneShiftCount, 1 for an additive screen
    Vec4 gamutRGBToLMS[3];
    Vec4 gamutLMSToRGB[3];
    // An additive screen plate's (flags2.y 1): the frame's pixel in um on the
    // plate, a granule's mean spacing in um, the charcoal's share and the
    // band it fills between two granules, in spacings; then each colour's
    // share of the area. The print slots of the spectral tables hold
    // the granules' transmittances in place of dye densities.
    Vec4 screen;
    Vec4 screenArea;
    // Output RGB to linear sRGB, the gamut the granules' colours are kept in.
    Vec4 screenToSafe[3];
    Vec4 screenFromSafe[3];
    // The clumping of the granules (research): the field's lattice in um on
    // the plate, the colour shares' and the charcoal's relative spread; all
    // 0 for none.
    Vec4 screenClump;
};
struct ShapeBlock {
    Vec4 columns;                   // column0.xy, column1.xy
    Vec4 offsetSize;                // offset.xy, sourceSize.xy
    IVec4 active;
};
struct EncodeBlock {
    IVec4 modes;                    // encoding, coverage, blue first
    Vec4 columns;
    Vec4 offsetSize;
    IVec4 active;
};

// The stock's halation and scatter (HalationDefaults in ProfilePack.swift).
struct HalationParams {
    bool active = false;
    float scatterCoreUm[3] = {};
    float scatterTailUm[3] = {};
    float scatterTailWeight[3] = {};
    float halationStrength[3] = {};
    float halationFirstSigmaUm[3] = {};
    int bounces = 1;
    float bounceDecay = 0;
    bool renormalize = false;
    // An unbacked glass plate's halation: a ring from the glass's thickness
    // and refractive index (glassRing) in place of the bounces; 0 for none.
    float glassThicknessUm = 0, glassIndex = 1.52f;
    bool glassBacked = false;       // a backed plate: the backing's glow in place of the ring
    // The clipped lamps' light the halation spreads (halation_lamps.comp):
    // 1 / (pi c) per clipped pixel, 0 for none; the frame's peak luminance.
    float lampGain = 0, lampPeak = 1, lampThreshold = 0.5;
    // The fade on clipped areas larger than a lamp: R1^2 / (2 sigma^2), 0 for none.
    float lampAreaK = 0;
};

// The stock's grain (GrainDefaults); its Selwyn table is RenderSetup::selwyn.
struct GrainParams {
    float tableDensityMax[3] = {};
    float cloudUm[9] = {};          // [record][layer]
    int samples = 0;
};

// The recipe's values the film stage reads beyond the uniforms.
struct RecipeParams {
    double halationAmount = 1, halationScale = 1, scatterAmount = 1, scatterScale = 1;
    double couplersDiffusion = 1, grainAmount = 1, grainScale = 1;
    bool cameraSharpness = false;
    double frameLongMM = 84, frameShortMM = 56;
    // a screen plate's smoothing within areas (research, plate_smoothing.comp):
    // luminance and colour shares (0 for none), width in um, edges in stops,
    // passes 1 to 4
    double plateSmoothing = 0, plateSmoothingUm = 300, plateSmoothingEdge = 1.0;
    double plateSmoothingColour = 0, plateSmoothingColourEdge = 0.5;
    int plateSmoothingPasses = 1;
};

// Glow's effects as the print stage runs them, their sizes in pixels of the
// frame's long edge (Renderer.applyEffects, GlowPipeline.apply).
struct EffectsParams {
    bool bloom = false;             // the highlights blended back
    float bloomAmount = 0, bloomSigma = 0, bloomT0 = 0, bloomT1 = 1;
    int bloomMode = 0;              // 0 lighten, 1 screen, 2 add
    float haze = 0, hazeSigma = 0;  // the veil's share; 0 for none
    bool glow = false;
    float glowAmount = 0, glowSigma = 0, glowT0 = 0.5f;
    bool halation = false;
    float halationAmount = 0, halationSigma = 0, halationT0 = 0, halationT1 = 1;
    float tint[3] = {1, 0.3f, 0.05f};
    bool haloOnly = false;
    // The mask view (Recipe::effectMask): 1 Bloom's selection, 2 Glow's,
    // shown alone in place of the print; spread by the effect's blur when
    // maskSpread. 3 the lens's Highlight boost selection, before the lens
    // (FilmRenderer, lens_boost_mask.comp). 0 the print as usual.
    int mask = 0;
    bool maskSpread = false;
    bool active() const { return bloom || haze > 0 || glow || halation || mask != 0; }
};

// MPSImageGaussianBlur's kernel at one sigma, as flxref measured it.
struct MpsKernel {
    float sigma = 0;
    std::vector<float> taps;        // odd length, centred
};

// One render's setup: the picture, the uniforms and the tables and LUTs its
// kernels read, as the Mac engine set it up (tools/mac-reference, read by
// loadSetup) or as the port's SetupBuilder makes it.
struct RenderSetup {
    QString directory;              // the dump's, for one read from a dump
    QJsonObject json;               // its setup.json
    int width = 0;
    int height = 0;

    LensBlock lens;
    LensCharacterBlock lensCharacter;
    bool lensCharacterActive = false;
    LensDiffractionBlock lensDiffraction;
    bool lensDiffractionActive = false;
    float lensDiffractionReach = 0; // px
    std::shared_ptr<const PsfSlice> atlas;
    // The scene's depth, which sets each pixel's defocus outside the focus shape where lens.depth.x is 1.
    std::shared_ptr<const DepthMap> depth;
    // The picture's focus masks as a gain and an offset on the focus shape's share of the blur, where lens.masks.x is 1.
    std::shared_ptr<const FocusField> focusField;
    // The diffraction stars' share of a lamp's extra light over the whole
    // frame (lampAreaWeights), starWeightWidth x starWeightHeight; empty for 1 everywhere.
    std::shared_ptr<const std::vector<float>> starWeight;
    int starWeightWidth = 0, starWeightHeight = 0;
    FilmBlock film;
    std::vector<Vec4> gradients;    // kGradientVec4s per gradient; one zero set when none
    DevelopBlock develop;
    PrintBlock print;
    ShapeBlock shape;               // the frame as it is, or the print's shape (shape.active.x 1)
    EncodeBlock encode;
    int outputWidth = 0, outputHeight = 0;  // the print's size when shaped
    EffectsParams effects;
    // Lens only: no film, no paper, no effects or curves; the lens's picture
    // through lensOnlyBlock, then shaped and encoded as a print would be.
    bool lensOnly = false;
    LensOnlyBlock lensOnlyBlock;
    // The curves' table (PrintCurves::table: red's 4096 samples, then
    // green's, then blue's), laid on the print last; empty without curves.
    std::vector<float> printCurves;

    // A part of a frame, the loupe's (Renderer.render(part:) on the Mac): the
    // picture set is a box of the frame, and the print made is a part of the
    // whole print. Everything that depends on where a pixel is, is worked
    // out in the frame: the film's scale, the grain, the gradients, the
    // masks. Without it the picture is the whole frame.
    struct Part {
        int frameWidth = 0, frameHeight = 0;
        int boxX = 0, boxY = 0;             // the box, in the frame
        int printX = 0, printY = 0;         // the part made, in the whole print
        ShapeBlock held;                    // a shaped part's pixel to the box's, for apply_geometry
    };
    std::optional<Part> part;

    Dump input;                     // RGBA float32, linear working RGB
    Dump spectral, curves, toneShift, toneLut, tcLut;

    // The film stage's other inputs.
    QString stock;
    bool monochrome = false;
    RecipeParams recipe;
    HalationParams halation;        // halation.active false when the stock has none
    float couplerDiffusionUm = 0;
    Vec4 couplerMatrix[3];          // columns
    Dump curves0, edgeScale;        // the coupler pass's curves, and its edge-gain scale
    GrainParams grain;
    Dump selwyn;                    // empty when the stock has no grain
    uint32_t fileSeed = 0;          // Renderer.grainSeed: the picture's file name, hashed
    uint32_t grainSeed = 0;         // what flxref's engine drew the grain with, to check ours
    float pixelSizeUm = 0;          // what the Mac engine worked the pitch out to, to check ours
    std::vector<MpsKernel> mpsKernels;

    // Which of Renderer.render's stages run.
    struct Stages {
        bool halation = false, couplers = false, grain = false;
        bool shaped = false, effects = false, dodgeBurn = false;
    } stages;
};

// Reads the directory flxref wrote. Throws std::runtime_error.
RenderSetup loadSetup(const QString &directory);
