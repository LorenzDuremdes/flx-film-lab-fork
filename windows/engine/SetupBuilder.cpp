#include "SetupBuilder.h"
#include "FocusMap.h"
#include "PsfAtlas.h"
#include "Diffraction.h"

#include "FilmMath.h"
#include "Filters.h"
#include "Lights.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <stdexcept>

namespace {

// agx balances the whole print chain against an 18% grey card.
constexpr float kMidgrayValue = 0.184f;
// Callier Q of a glass plate's silver image in a condenser enlarger
// (Mees 1942: practical projection printer 1.25, collimated 1.6; Kodak's
// contrast-index aims 1.35); a contact print sees the diffuse density (1)
constexpr float kCallierCondenser = 1.30f;
// Where the darkest and lightest textured tones should print, paper black 0 to white 1.
constexpr float kAutoShadowTarget = 0.07f;
constexpr float kAutoHighlightTarget = 0.93f;
constexpr float kAutoBrightnessStrength = 0.4f;
constexpr float kBrightnessLimit = 0.2f;

Vec4 vec4(float3 v) { return {v.x, v.y, v.z, 0}; }

// An 18% grey under the light a camera filter is made for, as the decode
// presents it to this film (RenderSetupBuilder.midGrey): neutral in the
// film's own light, and in daylight for the 85 and 85B on a tungsten film.
// The print time is set on it, as the filter factor is, so a daylight frame
// through an 85B prints as light as the bare film in its own light.
float3 midGrey(const ProfilePack &film, const LensFilterRef *filter)
{
    const std::optional<Light> light =
        filter && filter->light != film.referenceIlluminant ? chromaticityLight(filter->light) : std::nullopt;
    if (!light)
        return float3::all(kMidgrayValue);
    const float2 xy = light->xy;
    return film.rgbToXYZMatrix().inverse() * (float3{xy.x / xy.y, 1, (1 - xy.x - xy.y) / xy.y} * kMidgrayValue);
}

void putColumns(const Mat3 &m, Vec4 (&out)[3])
{
    for (int c = 0; c < 3; ++c)
        out[c] = vec4(m.c[c]);
}

Dump table(std::vector<float> values, int width, int height, int channels)
{
    Dump d;
    d.width = width;
    d.height = height;
    d.channels = channels;
    d.floats = std::move(values);
    return d;
}

float2 tri2quad(float2 xy)
{
    const float y = xy.y / std::max(1 - xy.x, 1e-10f);
    const float x = (1 - xy.x) * (1 - xy.x);
    return {std::min(std::max(x, 0.0f), 1.0f), std::min(std::max(y, 0.0f), 1.0f)};
}

float2 intoTriangle(float2 xy, float2 white)
{
    const float2 d{xy.x - white.x, xy.y - white.y};
    float t = 1;
    const float s = d.x + d.y;
    if (s > 0)
        t = std::min(t, (1 - white.x - white.y) / s);
    if (d.x < 0)
        t = std::min(t, -white.x / d.x);
    if (d.y < 0)
        t = std::min(t, -white.y / d.y);
    const float k = std::max(t, 0.0f);
    return {white.x + d.x * k, white.y + d.y * k};
}

float percentileOf(const std::vector<float> &sorted, float q)
{
    const float position = q * float(sorted.size() - 1);
    const size_t i = size_t(position);
    const float t = position - float(i);
    return sorted[i] * (1 - t) + sorted[std::min(i + 1, sorted.size() - 1)] * t;
}


// The share of the profile's in-focus spot on the axis (green) that lies
// within `core` pixels of its centre, with the spot drawn `scale` pixels per
// unit of the atlas's support (the shader's character.z). 1 without a spot.
double inFocusCoreShare(const PsfSlice &atlas, double scale, double core)
{
    const auto &data = atlas.data;
    if (!(scale > 0) || data.size() < 2) return 1;
    const int nf = int(data[0].x), nd = int(data[0].y), taps = int(data[0].w);
    const size_t rays = size_t(data[0].z);
    if (nf <= 0 || nd <= 0 || taps <= 0) return 1;
    // the defocus nodes either side of 0, cells nd apart per field: field 0
    // and the first azimuth are cells 0 .. nd-1
    int lo = 0;
    while (lo + 1 < nd - 1 && data[1 + nf + lo + 1].x <= 0) ++lo;
    const int hi = std::min(lo + 1, nd - 1);
    const double a = data[1 + nf + lo].x, b = data[1 + nf + hi].x;
    const double t = hi > lo && b > a ? std::clamp((0 - a) / (b - a), 0.0, 1.0) : 0.0;
    double inside = 0, total = 0;
    for (const auto &[cell, weight] : {std::pair{lo, 1 - t}, std::pair{hi, t}}) {
        if (weight <= 0) continue;
        const size_t first = rays + (size_t(cell) * 3 + 1) * size_t(taps);
        if (first + size_t(taps) > data.size()) return 1;
        double cx = 0, cy = 0, mass = 0;
        for (int i = 0; i < taps; ++i) {
            const Vec4 &v = data[first + size_t(i)];
            cx += v.x; cy += v.y; mass += v.z;
        }
        if (mass <= 0) continue;
        cx /= mass; cy /= mass;
        double in = 0;
        for (int i = 0; i < taps; ++i) {
            const Vec4 &v = data[first + size_t(i)];
            if (v.z <= 0) continue;
            if (std::hypot(v.x / v.z - cx, v.y / v.z - cy) * scale <= core) in += v.z;
        }
        inside += weight * in / mass;
        total += weight;
    }
    return total > 0 ? std::clamp(inside / total, 0.0, 1.0) : 1.0;
}

// Diffraction at the iris for this aperture, focus distance and format
// (LensDiffractionBlock). One lambda x N, the pattern's unit, is
// lambda N (1 + m) / pixel pitch, with m the magnification at the focus
// distance; the lens is the one that frames the picture on this format.
// inFocusScale: pixels per unit of the atlas's support at which the sharp
// area receives the in-focus spot (Entire image), 0 where it stays as
// photographed (Outside the focus area). bokehOnly: no stars' extra light,
// which comes from lamps in focus, and those lie in the sharp area it keeps.
void fillLensDiffraction(RenderSetup &s, const LensSimulation &l, const PsfSlice &atlas, double formatDiagonalMm,
                         int width, int height, double inFocusScale, bool bokehOnly)
{
    LensDiffractionBlock &b = s.lensDiffraction;
    b = {};
    s.lensDiffractionActive = false;
    s.lensDiffractionReach = 0;
    const double core = l.characterGain(&LensSimulation::diffractionGain);
    const double stars = l.stars ? l.characterGain(&LensSimulation::starGain) : 0;
    if (core <= 0 && stars <= 0) return;
    const double diagonalPx = std::hypot(double(width), double(height));
    const double pitch = formatDiagonalMm / diagonalPx; // mm per pixel
    double focal = atlas.focalLengthMm * formatDiagonalMm / std::max(atlas.diagonalMm, 1e-6);
    if (l.photoFocal35 > 0) focal = l.photoFocal35 * formatDiagonalMm / std::hypot(36.0, 24.0);
    const double distance = l.focusDistance() * 1000;
    const double magnification = distance > focal * 1.01 ? focal / (distance - focal) : 0;
    const double N = l.apertureF * (1 + magnification);
    const double unit = 587.56e-6 * N / pitch; // px per lambda N in green
    const LensCharacter &c = atlas.character;
    const double apodization = c.apodizationF > 0 ? c.apodization * std::pow(c.apodizationF / l.apertureF, 2) : 0;
    const DiffractionKernel k = diffraction::kernel(c.hasPupil ? c.blades : 0, c.curvatureAt(l.apertureF, atlas.apertureMin), 0, c.obstruction,
                                                    apodization);
    double used = 0, reach = 0;
    int rings = 0;
    if (core * unit * k.rings.front().radius >= 0.05) {
        for (const auto &ring : k.rings) {
            b.rings[rings++] = {ring.radius, ring.energy, 0, 0};
            used += ring.energy;
        }
        reach = k.rings.back().radius * core * unit * 1.12;
    }
    int bands = 0;
    double starScale = 0; // the spikes' light relative to the physical iris
    if (stars > 0 && k.directions > 0) {
        // Spikes fall off as 1/r^2; past a tenth of the half diagonal they
        // are too faint to see, and a longer reach made the loupe's tiles
        // too large.
        const double halfDiagonal = diagonalPx / 2;
        while (bands < 34 && size_t(bands) < k.spikes.size() &&
               (k.spikes[bands].radius + k.spikeWidths[bands]) * unit <= lensStarReach * halfDiagonal)
            ++bands;
        starScale = stars;
        const double clip = lensClipLuminance(l.photoFNumber, l.photoShutter, l.photoIso);
        if (clip > 0) {
            // Physical, from the exposure: a lamp of lensLampLuminance lay
            // this many times above the sensor's clipping point (raw value
            // 1). The highlight boost already restored 2^boostEV of that; the
            // spikes carry the rest, from the boosted highlights only.
            starScale = std::clamp(lensLampLuminance / clip * std::exp2(-l.boostEV()) * stars, stars, 1e7);
        } else if (bands > 0) {
            // Without exposure metadata: scaled so a small lamp's spikes stay
            // visible to lensStarLength of the half diagonal.
            // Adaptive: a lamp is clipped in the raw file and so far dimmer
            // than it was, so its physical stars are faint. Scale them so a
            // small lamp (lensStarLamp of the half diagonal across), as bright
            // as the frame's boosted highlights, draws spikes that stay
            // brighter than the median plus minimumHighlightStops, the level
            // at which the Highlight boost calls light a highlight, out to
            // lensStarLength x the slider. Never weaker than the physical iris.
            const double lastRadius = k.spikes[bands - 1].radius;
            const double length = lensStarLength * stars * halfDiagonal / unit;
            // the light per lambda N along one spike at that length, from the
            // bands by log-log interpolation
            double density = k.spikes[0].energy / k.spikeWidths[0];
            for (int i = 1; i < bands; ++i) {
                if (k.spikes[i].radius < length) {
                    density = k.spikes[i].energy / k.spikeWidths[i];
                    continue;
                }
                const double r0 = k.spikes[i - 1].radius, r1 = k.spikes[i].radius;
                const double d0 = std::max(1e-12, double(k.spikes[i - 1].energy / k.spikeWidths[i - 1]));
                const double d1 = std::max(1e-12, double(k.spikes[i].energy / k.spikeWidths[i]));
                const double t = std::clamp(std::log(length / r0) / std::log(r1 / r0), 0.0, 1.0);
                density = std::exp(std::log(d0) + t * (std::log(d1) - std::log(d0)));
                break;
            }
            // Past the last band drawn the spike keeps falling as 1/r^2: the
            // slider still lengthens what is drawn by brightening it.
            if (length > lastRadius) density *= std::pow(lastRadius / length, 2);
            const double highlightEV = l.scene ? l.scene->highlightEV : 0;
            const double medianEV = l.scene ? l.scene->medianEV : -3;
            const double lamp = std::exp2(highlightEV + l.boostEV());
            const double visible = std::exp2(medianEV + LensSimulation::minimumHighlightStops);
            const double line = std::max(density, 1e-12) / unit * (lensStarLamp * halfDiagonal) * lamp;
            starScale = std::clamp(visible / line, stars, 1e7);
        }
        // Up to the physical strength the spikes take their light from the
        // centre, as the iris does, and draw it from every point. Beyond,
        // they stand for light the raw clipped: the extra is drawn from the
        // boosted highlights only and adds light.
        // With the exposure known the lamps' light is set per lamp in the
        // shader, so only the slider sets the iris's part; starScale is then
        // the upper bound, a lamp of lensLampLuminance.
        const bool perLamp = lensClipLuminance(l.photoFNumber, l.photoShutter, l.photoIso) > 0;
        const double physical = perLamp ? std::min(stars, 1.0) : std::min(starScale, 1.0);
        const double extra = starScale / std::max(physical, 1e-9) - 1;
        double spikes = 0;
        for (int i = 0; i < bands; ++i) {
            b.spikes[i] = {k.spikes[i].radius, float(k.spikes[i].energy * physical), k.spikeWidths[i], float(extra)};
            spikes += k.spikes[i].energy * physical * k.directions;
            reach = std::max(reach, (k.spikes[i].radius + k.spikeWidths[i]) * unit);
        }
        used += spikes;
    }
    if (rings == 0 && bands == 0) return;
    b.params = {float(unit * core), float(unit), k.rotation, 0};
    b.channel = {float(656.27 / 587.56), 1, float(486.13 / 587.56), float(std::max(0.0, 1 - used))};
    b.frame = {float(width), float(height), 0, 0};
    double spikeLight = 0; // the part taken from the centre
    for (int i = 0; i < bands; ++i) spikeLight += b.spikes[i].y * k.directions;
    b.counts = {float(rings), float(bands), float(bands ? k.directions : 0), float(spikeLight)};
    // The extra light beyond the iris stands for a lamp the raw clipped, so
    // it comes from the clipped cores only, found at full resolution: the
    // pixels near the frame's peak, not the glow around them.
    // With the exposure known, each lamp's light comes from its clipped
    // radius and the camera lens's halo (lens_starscale.comp), up to
    // lensLampLuminance.
    const bool exposureKnown = lensClipLuminance(l.photoFNumber, l.photoShutter, l.photoIso) > 0;
    const float physicalPart = float(exposureKnown ? std::min(stars, 1.0) : std::min(starScale, 1.0));
    b.star = {bands > 0 && starScale > 1 && !bokehOnly ? (exposureKnown ? 2.0f : 1.0f) : 0.0f,
              float(l.scene ? std::exp2(l.scene->peakEV) : 1.0),
              float(stars * std::exp2(-l.boostEV()) / std::max(physicalPart, 1e-6f)),
              float(std::clamp(l.starThreshold / 100, 0.01, 0.99))};
    const LensHalo halo = lensHaloConstants(l.photoFNumber, l.photoWidestAperture, l.photoSensorDiagonalMm, diagonalPx);
    // the core lens_starsource.comp calls in focus: the Airy core, or two
    // pixels of a 24 MP frame (as a fraction of the diagonal, so the preview
    // gets the same share as the export)
    const double inFocusCore = std::max(2.0 / 7211 * diagonalPx, 2.44 * unit * std::max(core, 0.0));
    b.halo = {float(halo.constant), float(halo.diffraction), float(inFocusCoreShare(atlas, inFocusScale, inFocusCore)), 0};
    // a lit wall, a window or a sky gets less of a lamp's extra light the larger it is
    if (b.star.x > 0.5f && l.scene && l.scene->thumbnail && !l.scene->thumbnail->light.empty()) {
        s.starWeight = std::make_shared<const std::vector<float>>(lampAreaWeights(*l.scene->thumbnail, b.star.w));
        s.starWeightWidth = l.scene->thumbnail->width;
        s.starWeightHeight = l.scene->thumbnail->height;
    }
    s.lensDiffractionActive = true;
    s.lensDiffractionReach = float(reach + 64);
}

// The lens's image-plane character (LensCharacterBlock). Distortion and
// lateral colour are fractions of the ideal image height and of the half
// diagonal; the warp fills the frame by scaling the source in by the
// largest barrel compression.
void fillLensCharacter(RenderSetup &s, const LensSimulation &l, const LensCharacter &c, int width, int height)
{
    LensCharacterBlock &b = s.lensCharacter;
    b = {};
    const double distortion = l.characterGain(&LensSimulation::distortionGain);
    const double lateral = l.characterGain(&LensSimulation::chromaticGain);
    const double glare = c.veilingGlare * l.characterGain(&LensSimulation::glareGain);
    const double cast = l.characterGain(&LensSimulation::castGain);
    const size_t nodes = std::min<size_t>(c.field.size(), 16);
    double fill = 1;
    for (size_t i = 0; i < nodes; ++i) {
        const float d = i < c.distortion.size() ? c.distortion[i] : 0;
        b.nodes[i] = {c.field[i], d, i < c.lateralRed.size() ? c.lateralRed[i] : 0,
                      i < c.lateralBlue.size() ? c.lateralBlue[i] : 0};
        fill = std::min(fill, 1 + distortion * d);
    }
    const double halfDiagonal = 0.5 * std::hypot(double(width), double(height));
    b.gains = {float(distortion), float(lateral), float(std::clamp(glare, 0.0, 0.9)), 0.5f};
    b.frame = {float(width), float(height), 0, 0};
    b.geometry = {float(halfDiagonal), float(std::max(fill, 0.5)), float(nodes), float(lensGlareRadius * halfDiagonal)};
    b.cast = {float(std::pow(double(c.cast[0]), cast)), float(std::pow(double(c.cast[1]), cast)),
              float(std::pow(double(c.cast[2]), cast)), 1};
    if (l.scene) b.mean = {float(l.scene->mean[0]), float(l.scene->mean[1]), float(l.scene->mean[2]), 1};
    const bool warp = nodes > 0 && (distortion != 0 || lateral != 0);
    const bool tint = cast != 0 && c.hasCast();
    s.lensCharacterActive = warp || b.gains.z > 0 || tint;
}

// An Autochrome's intensification after reversal, which Lumiere recommended
// ("renforcement", to raise "l'eclat des couleurs"; Wall 1925, p. 525): the
// intensifier deposits more silver where there is silver, so every density
// above the plate's clear glass is multiplied by k, D-max included. It acts
// on the developed plate and leaves the exposure as it was, so the whole
// plate grows denser, mid-grey too. The factor is the recipe's (1 the plain
// plate Thovert measured, 1924); no intensified plate's curve was measured,
// so it is a reconstruction.
float screenIntensification(const Recipe &recipe, const ProfilePack &film)
{
    return film.isScreenPlate() ? std::clamp(float(recipe.plateIntensification), 1.0f, 2.0f) : 1.0f;
}

} // namespace

float2 tcCoordinate(float3 xyz, float b, const Mat3 &matrix, bool monochrome)
{
    float2 xy{xyz.x / std::max(b, 1e-10f), xyz.y / std::max(b, 1e-10f)};
    if (monochrome) {
        const float3 w = matrix * float3{1, 1, 1};
        const float sum = w.x + w.y + w.z;
        xy = intoTriangle(xy, {w.x / sum, w.y / sum});
    }
    return tri2quad(xy);
}

// Mitchell–Netravali cubic with reflected edges, as sampleTcLut in the kernel.
float3 sampleTcLutCPU(const std::vector<float> &lut, int L, float2 tc)
{
    auto mitchell = [](float t) {
        const float B = 1.0f / 3, C = 1.0f / 3;
        const float x = std::abs(t), x2 = x * x, x3 = x2 * x;
        if (x < 1)
            return (1.0f / 6) * ((12 - 9 * B - 6 * C) * x3 + (-18 + 12 * B + 6 * C) * x2 + (6 - 2 * B));
        if (x < 2)
            return (1.0f / 6) * ((-B - 6 * C) * x3 + (6 * B + 30 * C) * x2 + (-12 * B - 48 * C) * x + (8 * B + 24 * C));
        return 0.0f;
    };
    auto safeIndex = [L](int i) { return i < 0 ? -i : (i >= L ? 2 * (L - 1) - i : i); };
    int base[2];
    float frac[2];
    const float coord[2] = {std::min(std::max(tc.x, 0.0f), 1.0f) * float(L - 1),
                            std::min(std::max(tc.y, 0.0f), 1.0f) * float(L - 1)};
    for (int d = 0; d < 2; ++d) {
        if (coord[d] >= float(L - 1)) {
            base[d] = L - 2;
            frac[d] = 1;
        } else {
            base[d] = int(std::floor(coord[d]));
            frac[d] = coord[d] - float(base[d]);
        }
    }
    float3 acc;
    float weightSum = 0;
    for (int i = 0; i < 4; ++i) {
        const int xi = safeIndex(base[0] - 1 + i);
        const float wx = mitchell(frac[0] + 1 - float(i));
        for (int j = 0; j < 4; ++j) {
            const int yj = safeIndex(base[1] - 1 + j);
            const float w = wx * mitchell(frac[1] + 1 - float(j));
            weightSum += w;
            const size_t o = (size_t(xi) * L + yj) * 3;
            acc += w * float3{lut[o], lut[o + 1], lut[o + 2]};
        }
    }
    return weightSum != 0 ? acc / weightSum : acc;
}

std::vector<float> SetupBuilder::filmDensitySpectral(const ProfilePack &film, float3 rgb, float exposureEV,
                                                     float gamma, const LensFilterRef *lensFilter)
{
    const std::vector<float> &lut = m_packs.tcLut(film, lensFilter);
    const Mat3 matrix = film.rgbToXYZMatrix();
    const float3 xyz = matrix * rgb;
    float b = xyz.x + xyz.y + xyz.z;
    if (!std::isfinite(b))
        b = 0;
    float3 raw = sampleTcLutCPU(lut, film.tcLutSize, tcCoordinate(xyz, b, matrix, film.isMonochrome())) * b;
    raw *= std::pow(2.0f, exposureEV);
    const float3 logRaw{std::log10(std::max(raw.x, 0.0f) + 1e-10f), std::log10(std::max(raw.y, 0.0f) + 1e-10f),
                        std::log10(std::max(raw.z, 0.0f) + 1e-10f)};
    const float3 cmy = filmmath::sampleCurves(film.densityCurves, logRaw, film.logExposureStart(),
                                              film.logExposureStep(), float3::all(gamma));
    return filmmath::densitySpectral(cmy, film.channelDensity, film.baseDensity, film.spectralValid);
}

// The (a*, b*) a mid-grey prints at against the viewing light.
float2 SetupBuilder::printedMidGrey(const ProfilePack &film, const ProfilePack &paper,
                                    const std::vector<float> &midDensity, float3 filters)
{
    const SharedData &shared = m_packs.shared();
    const std::vector<float> lamp = filmmath::enlargerIlluminant(shared.illuminant(paper.referenceIlluminant),
                                                                 shared.dichroicFilters, filters);
    float3 raw;
    for (int l = 0; l < kWavelengths; ++l) {
        if (film.spectralValid[size_t(l)] == 0)
            continue;
        const float light = std::pow(10.0f, -midDensity[size_t(l)]) * lamp[size_t(l)];
        const float3 sensitivity{paper.sensitivity[size_t(l) * 3], paper.sensitivity[size_t(l) * 3 + 1],
                                 paper.sensitivity[size_t(l) * 3 + 2]};
        raw += light * sensitivity;
    }
    raw = max(raw, float3::all(1e-20f));
    const float mean = (std::log10(raw.x) + std::log10(raw.y) + std::log10(raw.z)) / 3;
    const float3 logRaw = float3{std::log10(raw.x), std::log10(raw.y), std::log10(raw.z)} - float3::all(mean);
    float3 cmy;
    for (int c = 0; c < 3; ++c)
        cmy[c] = filmmath::paperDensity(paper.curveModel, c, logRaw[c], 1, paper.isPositive());
    const std::vector<float> &viewing = shared.illuminant(paper.viewingIlluminant);
    float3 xyz;
    for (int l = 0; l < kWavelengths; ++l) {
        if (paper.spectralValid[size_t(l)] == 0)
            continue;
        const float c = cmy.x * paper.channelDensity[size_t(l) * 3];
        const float m = cmy.y * paper.channelDensity[size_t(l) * 3 + 1];
        const float y = cmy.z * paper.channelDensity[size_t(l) * 3 + 2];
        const float base = paper.baseDensity.empty() ? 0 : paper.baseDensity[size_t(l)];
        const float d = c + m + y + base;
        const float light = std::pow(10.0f, -d) * viewing[size_t(l)];
        xyz += light * float3{shared.cmfs[size_t(l) * 3], shared.cmfs[size_t(l) * 3 + 1], shared.cmfs[size_t(l) * 3 + 2]};
    }
    xyz /= shared.cmfNormalization(paper.viewingIlluminant);
    const float3 t = xyz / shared.illuminantXYZ(paper.viewingIlluminant);
    auto f = [](float v) { return v > 0.008856f ? std::cbrt(v) : 7.787f * v + 16.0f / 116; };
    return {500 * (f(t.x) - f(t.y)), 200 * (f(t.y) - f(t.z))};
}

// Magenta and yellow that print the film's mid-grey neutral: Newton on a 2x2
// numerical Jacobian of the print's (a*, b*), from agx's defaults.
float3 SetupBuilder::solveNeutralFiltration(const ProfilePack &film, const ProfilePack &paper)
{
    const std::vector<float> mid = filmDensitySpectral(film, float3::all(kMidgrayValue), 0, 1, nullptr);
    float2 my{65, 55};
    for (int iteration = 0; iteration < 40; ++iteration) {
        const float2 f = printedMidGrey(film, paper, mid, {0, my.x, my.y});
        if (length(f) < 0.005f)
            break;
        const float step = 0.5f;
        const float2 fm = printedMidGrey(film, paper, mid, {0, my.x + step, my.y});
        const float2 fy = printedMidGrey(film, paper, mid, {0, my.x, my.y + step});
        const float2 dm{(fm.x - f.x) / step, (fm.y - f.y) / step};
        const float2 dy{(fy.x - f.x) / step, (fy.y - f.y) / step};
        // the Jacobian's columns dm and dy, and its inverse
        const float det = dm.x * dy.y - dy.x * dm.y;
        if (!(std::abs(det) > 1e-12f))
            break;
        const float2 delta{(dy.y * f.x - dy.x * f.y) / det, (-dm.y * f.x + dm.x * f.y) / det};
        my = {std::min(std::max(my.x - delta.x, 0.0f), 400.0f), std::min(std::max(my.y - delta.y, 0.0f), 400.0f)};
    }
    return {0, my.x, my.y};
}

float3 SetupBuilder::neutralFiltration(const ProfilePack &film, const ProfilePack &paper)
{
    if (paper.isMonochrome())
        return {0, 0, 0};
    if (const auto measured = m_packs.shared().neutralFilters(paper.stock, paper.referenceIlluminant, film.stock))
        return *measured;
    if (film.isPositive())
        return {0, 65, 55};                         // agx EnlargerParams defaults
    return solveNeutralFiltration(film, paper);
}

BuiltSetup SetupBuilder::build(const Recipe &recipe, float exposureEV, int width, int height)
{
    // An instant print is processed at the recipe's temperature: its own
    // curves for it (ProfilePack::processed).
    const ProfilePack film = m_packs.pack(recipe.filmStock).processed(recipe.processingTemperature);
    const ProfilePack &paper = m_packs.pack(recipe.printStock);
    const SharedData &shared = m_packs.shared();
    if (!film.rgbToXYZ)
        throw std::runtime_error(recipe.filmStock + " is not a film for the camera");

    // A slide printed onto RA-4 paper comes out inverted: by default slides
    // are read off the light table. An instant print is the print: it is
    // always seen as it is.
    const bool scanFilm = film.isViewedDirectly(recipe.scanFilm);
    // the frame the picture is laid on: an instant print's own, or the format's
    const auto [frameLong, frameShort] = film.isGlassPlate() ? recipe.plateFrameMM()
                                                             : film.frame(recipe.frameLongMM(), recipe.frameShortMM());
    const LensFilterRef *lensFilter = film.lensFilter(recipe.lensFilter);

    // the enlarger; a glass plate printed by contact, under a bare tungsten
    // lamp (CIE A, 2856 K: the 40 W lamp of Velox's instructions, 1915)
    const float3 neutral = neutralFiltration(film, paper);
    const bool contact = film.isGlassPlate() && recipe.contactPrint.value_or(true);
    const std::vector<float> &source = shared.illuminant(contact ? std::string("T") : paper.referenceIlluminant);
    const std::vector<float> printIlluminant = filmmath::enlargerIlluminant(
        source, shared.dichroicFilters,
        {neutral.x, neutral.y + float(recipe.filterShiftM), neutral.z + float(recipe.filterShiftY)});
    const std::vector<float> preflashIlluminant = filmmath::enlargerIlluminant(
        source, shared.dichroicFilters,
        {neutral.x, neutral.y + float(recipe.preflashM), neutral.z + float(recipe.preflashY)});

    // mid-grey balance, at the reference exposure
    const float curveGamma = float(recipe.densityCurveGamma);
    std::vector<float> midgray = filmDensitySpectral(film, midGrey(film, lensFilter), 0, curveGamma, lensFilter);
    // A glass plate in a condenser enlarger: its lens collects little of the
    // light the silver grains scatter, so the paper sees the silver density
    // times the Callier factor Q (1.30: Mees 1942, fig. 256 and table LXVI;
    // range 1.2 to 1.6). By contact the paper sees the diffuse density the
    // NBS curves give (Q = 1). The base is glass and stays as it is; mid-grey
    // is scaled too, so it still prints mid-grey and contrast turns about it.
    const float callier = film.isGlassPlate() && !contact && !scanFilm ? kCallierCondenser : 1.0f;
    if (callier != 1.0f)
        for (size_t l = 0; l < midgray.size(); ++l) {
            const float base = l < film.baseDensity.size() ? film.baseDensity[l] : 0.0f;
            midgray[l] = base + callier * (midgray[l] - base);
        }
    const float3 exposureFactor = filmmath::midgrayExposureFactor(midgray, printIlluminant, paper.sensitivity,
                                                                  film.spectralValid);
    const float3 preflash = filmmath::preflashRaw(film.baseDensity, film.spectralValid, preflashIlluminant,
                                                  paper.sensitivity, float(recipe.preflashExposure));

    // the spectral tables
    std::vector<float> tables(size_t(kSpectralTableFloats), 0.0f);
    auto put = [&](const std::vector<float> &values, int offset, int count) {
        for (int i = 0; i < std::min(count, int(values.size())); ++i)
            tables[size_t(offset + i)] = values[size_t(i)];
    };
    put(film.channelDensity, kOffFilmChannelDensity, kWavelengths * 3);
    if (callier != 1.0f)
        for (int i = 0; i < kWavelengths * 3; ++i)
            tables[size_t(kOffFilmChannelDensity + i)] *= callier;
    put(film.baseDensity, kOffFilmBaseDensity, kWavelengths);
    put(film.spectralValid, kOffFilmValid, kWavelengths);
    put(printIlluminant, kOffPrintIlluminant, kWavelengths);
    put(paper.sensitivity, kOffPaperSensitivity, kWavelengths * 3);
    // reading a transparency, the "print" slots carry the film's own dyes;
    // an additive screen plate's, its granules' transmittances
    const ProfilePack &scanned = scanFilm ? film : paper;
    const ScreenDefaults *screen = scanFilm && film.screen ? &*film.screen : nullptr;
    // An aged plate (Ageing) is seen through granules whose dyes have faded
    // and yellowed: each one's density moves from the fresh dye's towards
    // that measured on plates about a century old. It was exposed through
    // the fresh ones, so the silver stays as it is, and the light table's
    // white stays set by the fresh plate, so the ageing shows as a cast.
    std::vector<float> viewedScreen;
    if (screen) {
        viewedScreen = screen->transmittance;
        const float ageing = std::clamp(float(recipe.plateAgeing) / 100.0f, 0.0f, 1.0f);
        if (ageing > 0 && screen->agedTransmittance.size() == viewedScreen.size())
            for (size_t i = 0; i < viewedScreen.size(); ++i)
                viewedScreen[i] = std::pow(std::max(screen->transmittance[i], 1e-6f), 1.0f - ageing)
                                * std::pow(std::max(screen->agedTransmittance[i], 1e-6f), ageing);
    }
    put(screen ? viewedScreen : scanned.channelDensity, kOffPrintChannelDensity, kWavelengths * 3);
    put(scanned.baseDensity, kOffPrintBaseDensity, kWavelengths);
    put(scanned.spectralValid, kOffPrintValid, kWavelengths);
    // a transparency's colour balance acts on the light table, with the opposite sign
    const std::vector<float> viewingLight = scanFilm
        ? filmmath::enlargerIlluminant(shared.illuminant(scanned.viewingIlluminant), shared.dichroicFilters,
                                       {0, -float(recipe.filterShiftM), -float(recipe.filterShiftY)})
        : shared.illuminant(scanned.viewingIlluminant);
    put(viewingLight, kOffViewingIlluminant, kWavelengths);
    put(shared.cmfs, kOffCMFs, kWavelengths * 3);

    // a transparency's clear base white-pointed to the light table's own white
    Mat3 scanAdaptation = Mat3::identity();
    if (scanFilm && recipe.normalizeToBase) {
        const std::vector<float> &neutralLight = shared.illuminant(scanned.viewingIlluminant);
        float3 baseXYZ;
        for (int l = 0; l < kWavelengths; ++l) {
            if (scanned.spectralValid[size_t(l)] == 0)
                continue;
            const float base = scanned.baseDensity.empty() ? 0 : scanned.baseDensity[size_t(l)];
            float light = std::pow(10.0f, -base) * neutralLight[size_t(l)];
            // a screen plate's clear areas: its granules' mixed light
            if (screen)
                light *= screen->area[0] * screen->transmittance[size_t(l) * 3]
                    + screen->area[1] * screen->transmittance[size_t(l) * 3 + 1]
                    + screen->area[2] * screen->transmittance[size_t(l) * 3 + 2];
            baseXYZ.x += light * shared.cmfs[size_t(l) * 3 + 0];
            baseXYZ.y += light * shared.cmfs[size_t(l) * 3 + 1];
            baseXYZ.z += light * shared.cmfs[size_t(l) * 3 + 2];
        }
        baseXYZ /= shared.cmfNormalization(scanned.viewingIlluminant);
        scanAdaptation = filmmath::vonKriesAdaptation(baseXYZ, shared.illuminantXYZ(scanned.viewingIlluminant));
    }

    // the DIR couplers
    const Mat3 couplerMatrix = film.dirCouplers ? filmmath::dirCouplerMatrix(*film.dirCouplers, float(recipe.couplersAmount))
                                                : Mat3::diagonal({0, 0, 0});
    const std::vector<float> normalizedCurves = film.normalizedDensityCurves();
    const float3 normalizedDensityMax{film.densityMax[0] - film.densityMin[0], film.densityMax[1] - film.densityMin[1],
                                      film.densityMax[2] - film.densityMin[2]};
    const filmmath::Curves fine = filmmath::oversampled(normalizedCurves, film.logExposure);
    const std::vector<float> curvesBefore = recipe.couplersEnabled && film.dirCouplers
        ? filmmath::densityCurvesBeforeCouplers(fine.curves, fine.logExposure, couplerMatrix, normalizedDensityMax,
                                                film.isPositive())
        : fine.curves;
    std::vector<float> edgeScale;
    if (recipe.couplersEnabled && film.dirCouplers && film.dirCouplers->edgeGainReference)
        edgeScale = filmmath::edgeGainScale(fine.curves, fine.logExposure, couplerMatrix,
                                            *film.dirCouplers->edgeGainReference);

    // the tone stage
    const tonecurve::ToneLut tone = scanFilm ? tonecurve::buildTransparencyLUT(film, recipe, shared)
                                             : tonecurve::buildLUT(paper, recipe, film.softestGrade(), shared);
    const auto toneShift = tonecurve::neutralShift(tone.geometry, recipe);

    BuiltSetup built;
    built.resolved = recipe;
    built.exposureEV = exposureEV;
    built.neutralFilters = neutral;
    built.toneGeometry = tone.geometry;
    RenderSetup &s = built.setup;
    s.width = width;
    s.height = height;

    const auto &l = recipe.lens;
    if (l.active()) {
        constexpr float rad = 0.01745329252f;
        s.lens.frame = {float(width), float(height), 0, 0};
        // without a focus shape one so large that the whole frame lies in its sharp area (FocusMap)
        s.lens.focus = {float(l.cx / 100), float(l.cy / 100),
                        float((l.focusShapeOn ? l.size : FocusMap::focusShapeOff) / 100), float(l.aspect)};
        s.lens.mask = {float(l.angle) * rad, float(l.falloff / 100), float(l.mode), float(l.inverted)};
        s.lens.outer = {float(l.outerAngle()) * rad, float(l.outerAspect()), float(l.outerMode()),
                        l.falloffLocked ? 0.0f : 1.0f};
        s.lens.aperture = {float(l.pixels(width, height)), l.shape ? float(std::round(l.blades)) : 0,
                           float(l.curve / 100), float(l.rotation) * rad};
        s.lens.profile = {float(l.edge / 100), float(l.center / 100), float(l.soft / 100), float(l.squeeze)};
        s.lens.field = {float(l.cat / 100), float(l.swirl / 100), float(l.field / 100), float(l.aberration / 100)};
        s.lens.light = {float(l.boostEV()), float(std::exp2(l.thresholdEV() - l.kneeEV() / 2)),
                        float(std::exp2(l.thresholdEV() + l.kneeEV() / 2)), float(l.boostSaturation() / 100)};
        s.lens.effects.x = float(l.diffusion / 100);
        s.atlas = psf::slice(QString::fromStdString(l.profileId), l.apertureF, l.focusDistance(), l.softFocus / 100);
        if (s.atlas) {
            s.lens.effects = {0, float(s.atlas->taps), float(l.signedDefocus), float(l.pupilShading / 100)};
            // Entire image keeps the focus mask with a profile: 3 or 4 tell the
            // shader to give the sharp area the in-focus PSF instead of the
            // original pixels. The procedural lens has none: it blurs outside
            // the focus mask with either choice.
            if (l.wholeImage) s.lens.mask.z = float(3 + l.mode);
            // Without added blur every pixel is in focus: 5 draws the whole
            // frame through the in-focus PSF.
            if (l.characterOnly()) s.lens.mask.z = 5;
            // The profile's lens scaled to the chosen format (LensFormat):
            // relative to the frame, the blur grows with the diagonal.
            const double scale = lensBlurScale(l, s.atlas->diagonalMm, s.atlas->focalLengthMm, s.atlas->apertureMax,
                                               s.atlas->focusMin, s.atlas->focusMax, frameLong, frameShort, width, height);
            const double projected = s.atlas->supportPerDiagonal * std::hypot(double(width),double(height)) * scale;
            // Bokeh scales the physical blur like the lens's other characteristics.
            const double bokeh = std::max(l.characterGain(&LensSimulation::bokehGain), 0.01);
            // Maximum radius is the largest blur drawn, not a scale: a lens
            // whose blur at full defocus would be larger keeps its real blur
            // wherever that is smaller (a stopped-down aperture, a point near
            // the focus) and stops growing at the maximum. character.w is how
            // many times larger the lens's unit is than the one in aperture.x.
            // As a scale it hid the aperture and the focus distance of a long
            // lens: both changed a blur that was then set back to the maximum.
            const double wanted = projected * l.strength() / 100;
            const double unit = std::min(l.pixels(width, height), wanted);
            s.lens.aperture.x = float(unit * bokeh);
            s.lens.character.w = unit > 0 && wanted > unit ? float(wanted / unit) : 1.0f;
            s.lens.field = {}; // aberrations follow the traced profile
            s.lens.character.x = float(l.characterGain(&LensSimulation::offAxisGain));
            s.lens.character.y = float(bokeh);
            // The in-focus PSF's scale. A lens scaled to another format keeps
            // its aberrations relative to the frame; only defocus blur grows
            // with the format. A longer focal length than the design's
            // (same frame) enlarges aberrations in proportion, defocus by its
            // square. Blur strength and Max radius shape the defocus only.
            // Softness in focus scales it; at 0 the spot is a point (never
            // exactly 0, which the shader reads as "no in-focus scale").
            s.lens.character.z = float(s.atlas->supportPerDiagonal * std::hypot(double(width), double(height)) *
                                       lensSharpScale(l, s.atlas->diagonalMm, s.atlas->focalLengthMm) *
                                       std::max(l.characterGain(&LensSimulation::focusGain), 1e-6));
            // The lens's other characteristics: vignetting, distortion,
            // lateral colour, bloom, cast, diffraction and its stars. Entire
            // image applies them to the whole frame. Outside the focus area
            // leaves the sharp area as it was and applies them around it,
            // fading in with the blur (lens_bokeh, lens_diffraction,
            // lens_character); distortion fades in as a displacement.
            s.lens.shading.x = float(l.vignetting / 100 * l.lensAmount / 100);
            fillLensCharacter(s, l, s.atlas->character, width, height);
            fillLensDiffraction(s, l, *s.atlas, lensFormatDiagonal(l, s.atlas->diagonalMm, frameLong, frameShort),
                                width, height, l.wholeImage ? double(s.lens.character.z) : 0.0, !l.wholeImage);
        } else {
            // The Custom Lens's vignetting: the corners this many stops
            // down, on the cos^4 law's course (lens_bokeh.comp, vignette).
            s.lens.shading.x = float(l.customVignetting / 100);
            // Its out-of-focus blur off: 6 draws every pixel in focus, with
            // the lens's softness and glow over a reach of 1.5 % of the long
            // edge, the same share of the frame at every size.
            if (l.blurOff()) {
                s.lens.mask.z = 6;
                s.lens.aperture.x = l.customInFocus() ? float(0.015 * std::max(width, height)) : 0.0f;
            }
        }
    }

    // film_expose
    putColumns(film.rgbToXYZMatrix(), s.film.rgbToXYZ);
    s.film.scale = {std::pow(2.0f, exposureEV), 0, 0, 0};
    // three vec4 a gradient, as the Mac's ExposureGradientUniform: its handles
    // in pixels (a linear gradient's two, an oval's centre and axis ends), then
    // the compensation, the kind, an oval's feather and side
    for (const ExposureGradient &g : recipe.gradients) {
        if (!g.isActive() || s.gradients.size() / kGradientVec4s >= size_t(kMaxExposureGradients))
            continue;
        s.gradients.push_back({float(g.ax) * float(width), float(g.ay) * float(height),
                               float(g.bx) * float(width), float(g.by) * float(height)});
        s.gradients.push_back(g.isOval() ? Vec4{float(g.cx) * float(width), float(g.cy) * float(height), 0, 0}
                                         : Vec4{0, 0, 0, 0});
        s.gradients.push_back({float(g.exposureEV), g.isOval() ? 1.0f : 0.0f, float(g.featherAmount()),
                               g.isInverted() ? 1.0f : 0.0f});
    }
    s.film.counts = {film.tcLutSize ? film.tcLutSize : 192, film.isMonochrome() ? 1 : 0,
                     int32_t(s.gradients.size() / kGradientVec4s), 0};
    if (s.gradients.empty())
        s.gradients.resize(kGradientVec4s);

    // filming.develop
    s.develop.axis = {film.logExposureStart(), film.logExposureStep(), edgeScale.empty() ? 0.0f : 1.0f,
                      film.dirCouplers ? film.dirCouplers->diffusionFraction.value_or(1.0f) : 1.0f};
    s.develop.gammaFactor = vec4(float3::all(curveGamma));
    s.develop.densityMax = vec4(normalizedDensityMax);
    s.develop.couplers = {float(recipe.couplersAmount), film.isPositive() ? 1.0f : 0.0f, 0, 0};

    // print_and_scan
    const bool dodgeBurn = std::any_of(recipe.masks.begin(), recipe.masks.end(), [](const LocalMask &m) { return m.enabled; });
    putColumns(shared.xyzToRGBMatrix(scanned.viewingIlluminant, recipe.outputColorSpace) * scanAdaptation, s.print.xyzToRGB);
    s.print.exposureFactorMidgray = vec4(exposureFactor);
    s.print.preflashRaw = vec4(preflash);
    s.print.exposure = {std::pow(2.0f, float(recipe.density)), shared.cmfNormalization(scanned.viewingIlluminant),
                        tone.axisStart, tone.axisStep};
    s.print.grades = {kLocalGradeMin, kLocalGradeMax,
                      // a screen plate: the stray light over it, a share of the clear plate
                      screen ? std::clamp(float(recipe.plateStrayLight), 0.0f, 10.0f) / 100
                      : recipe.glareEnabled && !scanFilm ? float(recipe.glareAmount) / 100 : 0.0f,
                      toneShift ? toneShift->densityMax : 0.0f};
    s.print.illuminantXYZ = vec4(shared.illuminantXYZ(scanned.viewingIlluminant));
    // agx OutputGamutCompressSpec.knee as retuned upstream: the last 5% before the edge rolls off
    s.print.gamut = {0.95f, 1.0f, 1.6f, 0};
    s.print.flags = {kToneLutWidth, dodgeBurn ? 1 : 0, recipe.gamutCompress ? 1 : 0, scanFilm ? 1 : 0};
    s.print.flags2 = {toneShift ? int32_t(toneShift->values.size()) : 0, screen ? 1 : 0, 0, 0};
    if (screen) {
        // The granules at their real size on the plate: their mean spacing
        // from how many there are a mm^2, and the band between neighbours
        // the charcoal fills, in spacings. On a jittered grid the points
        // whose nearest two granules lie within e of each other cover 2.4 e
        // of the area (measured), so e = carbon / 2.4.
        s.print.screen = {pixelSizeUm(width, height, frameLong, frameShort), 1000 / std::sqrt(screen->grainsPerMM2),
                          screen->carbon, screen->carbon / 2.4f};
        s.print.screenArea = {screen->area[0], screen->area[1], screen->area[2], screenIntensification(recipe, film)};
        // output RGB <-> linear sRGB, where the granules' colours are kept in gamut
        const Mat3 toSafe = shared.xyzToRGBMatrix(scanned.viewingIlluminant, "sRGB")
                          * shared.xyzToRGBMatrix(scanned.viewingIlluminant, recipe.outputColorSpace).inverse();
        putColumns(toSafe, s.print.screenToSafe);
        putColumns(toSafe.inverse(), s.print.screenFromSafe);
        const float clump = std::clamp(float(recipe.plateClump), 0.0f, 200.0f) / 100;
        const float clumpCarbon = std::clamp(float(recipe.plateClumpCarbon.value_or(recipe.plateClump)), 0.0f, 200.0f) / 100;
        if (clump > 0 || clumpCarbon > 0)
            s.print.screenClump = {std::clamp(float(recipe.plateClumpUm), 10.0f, 5000.0f), clump, clumpCarbon, 0};
    }
    const Mat3 d65 = shared.xyzToRGBMatrix("D65", recipe.outputColorSpace);
    putColumns(filmmath::oklabM1 * d65.inverse(), s.print.gamutRGBToLMS);
    putColumns(d65 * filmmath::oklabM1.inverse(), s.print.gamutLMSToRGB);

    // the frame as it is, and the screen's encoding
    s.shape.columns = {1, 0, 0, 1};
    s.encode.modes = {recipe.outputColorSpace == "ProPhoto RGB" ? 2 : 1, 0, 0, 0};
    // Lens only: the lens's picture in the output colour space's primaries
    // (D65, as Rec.2020's white); the tones are set by the renderer, which
    // knows the file (RenderEngine::setupFor).
    if (recipe.lensOnly) {
        static const float rec2020ToXYZ[9] = {0.636958f, 0.144617f, 0.168881f, 0.262700f, 0.677998f,
                                              0.059302f, 0.0f,      0.028073f, 1.060985f};
        const Mat3 m = shared.xyzToRGBMatrix("D65", recipe.outputColorSpace) * Mat3::rowMajor(rec2020ToXYZ);
        s.lensOnly = true;
        for (int r = 0; r < 3; ++r)
            s.lensOnlyBlock.rows[r] = {m.at(r, 0), m.at(r, 1), m.at(r, 2), 0};
        s.lensOnlyBlock.params = {1, 0, 1, 0};
    }
    if (recipe.curves && !recipe.curves->isIdentity())
        s.printCurves = recipe.curves->table();
    s.encode.columns = s.shape.columns;

    // the tables and LUTs
    s.spectral = table(tables, kSpectralTableFloats, 1, 1);
    s.curves = table(normalizedCurves, kCurveSamples, 1, 3);
    s.curves0 = table(curvesBefore, int(curvesBefore.size() / 3), 1, 3);
    s.edgeScale = edgeScale.empty() ? table({1, 1, 1}, 1, 1, 3) : table(edgeScale, int(edgeScale.size() / 3), 1, 3);
    s.toneShift = toneShift ? table(toneShift->values, int(toneShift->values.size()), 1, 1) : table({0, 0}, 2, 1, 1);
    s.toneLut = table(tone.data, kToneLutWidth, kToneLutHeight, 4);
    s.tcLut = table(m_packs.tcLut(film, lensFilter), film.tcLutSize, film.tcLutSize, 3);

    // the film stage's other inputs
    s.stock = QString::fromStdString(film.stock);
    s.monochrome = film.isMonochrome();
    s.recipe.halationAmount = recipe.halationAmount;
    s.recipe.halationScale = recipe.halationScale;
    s.recipe.scatterAmount = recipe.scatterAmount;
    s.recipe.scatterScale = recipe.scatterScale;
    s.recipe.couplersDiffusion = recipe.couplersDiffusion;
    s.recipe.grainAmount = recipe.grainAmount;
    s.recipe.grainScale = recipe.grainScale;
    s.recipe.cameraSharpness = recipe.keepsCameraSharpness();
    s.recipe.frameLongMM = frameLong;
    s.recipe.frameShortMM = frameShort;
    if (film.isScreenPlate()) {
        s.recipe.plateSmoothing = std::clamp(recipe.plateSmoothing, 0.0, 100.0) / 100;
        s.recipe.plateSmoothingColour = std::clamp(recipe.plateSmoothingColour, 0.0, 100.0) / 100;
        s.recipe.plateSmoothingUm = std::clamp(recipe.plateSmoothingUm, 10.0, 3000.0);
        s.recipe.plateSmoothingEdge = std::clamp(recipe.plateSmoothingEdge, 0.05, 8.0);
        s.recipe.plateSmoothingColourEdge = std::clamp(recipe.plateSmoothingColourEdge, 0.05, 8.0);
        s.recipe.plateSmoothingPasses = std::clamp(int(std::lround(recipe.plateSmoothingPasses)), 1, 4);
    }
    if (film.halation) {
        const HalationDefaults &h = *film.halation;
        s.halation.active = h.active;
        std::copy(std::begin(h.scatterCoreUm), std::end(h.scatterCoreUm), s.halation.scatterCoreUm);
        std::copy(std::begin(h.scatterTailUm), std::end(h.scatterTailUm), s.halation.scatterTailUm);
        std::copy(std::begin(h.scatterTailWeight), std::end(h.scatterTailWeight), s.halation.scatterTailWeight);
        std::copy(std::begin(h.halationStrength), std::end(h.halationStrength), s.halation.halationStrength);
        std::copy(std::begin(h.halationFirstSigmaUm), std::end(h.halationFirstSigmaUm), s.halation.halationFirstSigmaUm);
        s.halation.bounces = h.bounces;
        s.halation.bounceDecay = h.bounceDecay;
        s.halation.renormalize = h.renormalize;
        // the glass a plate of the chosen size was made on
        s.halation.glassThicknessUm = h.glassThicknessUm > 0 ? float(recipe.plateGlassMM() * 1000) : 0;
        s.halation.glassIndex = h.glassIndex;
        // A backed plate: the backing takes the reflection at the glass's
        // back, so no ring; what its pigment reflects diffusely comes back
        // through the same glass as a soft glow, at its own strength.
        // A screen plate is exposed through its glass and cannot be backed.
        if (h.glassThicknessUm > 0 && !film.isScreenPlate() && recipe.plateBacked.value_or(true)) {
            s.halation.glassBacked = true;
            std::fill(std::begin(s.halation.halationStrength), std::end(s.halation.halationStrength), h.backedStrength);
        }
        // A clipped lamp's halation is drawn from the light it really had,
        // estimated from the camera lens's near halo as for the diffraction
        // stars: 1 / (pi c) times each clipped pixel, c at about twice the
        // smallest clipped radius worth a lamp (diffraction's 1 / R part).
        if (recipe.halationEnabled && recipe.halationLamps > 0 && recipe.lens.scene) {
            const LensSimulation &l = recipe.lens;
            const double diagonal = std::hypot(double(width), double(height));
            const LensHalo halo = lensHaloConstants(l.photoFNumber, l.photoWidestAperture, l.photoSensorDiagonalMm,
                                                    diagonal);
            const double c = halo.constant + halo.diffraction / (lensHaloTypicalRadius * diagonal);
            const double estimate = 1 / (3.14159265358979 * std::max(c, 1e-4));
            s.halation.lampGain = float(1 + (estimate - 1) * recipe.halationLamps / 100);
            s.halation.lampPeak = float(std::exp2(l.scene->peakEV));
            s.halation.lampThreshold = float(std::clamp(recipe.halationThreshold / 100, 0.01, 0.99));
            s.halation.lampAreaK = float(lensLampAreaRadius * lensLampAreaRadius /
                                         (2 * lensLampAreaSigma * lensLampAreaSigma));
        }
    }
    s.couplerDiffusionUm = film.dirCouplers ? film.dirCouplers->diffusionSizeUm : 0;
    putColumns(couplerMatrix, s.couplerMatrix);
    if (film.grain) {
        std::copy(std::begin(film.grain->tableDensityMax), std::end(film.grain->tableDensityMax), s.grain.tableDensityMax);
        std::copy(std::begin(film.grain->cloudUm), std::end(film.grain->cloudUm), s.grain.cloudUm);
        s.grain.samples = film.grain->tableSamples();
        s.selwyn = table(film.grain->selwynUm2, 3, 3 * s.grain.samples, 1);
    }
    s.pixelSizeUm = pixelSizeUm(width, height, frameLong, frameShort);
    s.stages.halation = recipe.halationEnabled && film.halation && film.halation->active;
    s.stages.couplers = recipe.couplersEnabled && recipe.couplersAmount > 0 && film.dirCouplers.has_value();
    s.stages.grain = recipe.grainEnabled && recipe.grainAmount > 0 && film.grain.has_value();
    s.stages.shaped = recipe.shaped;
    s.stages.effects = recipe.effects && recipe.effects->isActive();
    s.stages.dodgeBurn = dodgeBurn;
    return built;
}

// One linear scene colour through the film and the enlarger: the paper's
// log exposure, or for a film that is scanned or viewed directly the mean
// density of the film itself. meterFrame's per-cell reading. The function
// keeps references to `film`, `probe` and `lut`.
std::function<float(float3)> SetupBuilder::printPath(const ProfilePack &film, const BuiltSetup &probe,
                                                    const std::vector<float> &lut, float exposureScale, bool scanFilm)
{
    const Mat3 matrix = film.rgbToXYZMatrix();
    const std::vector<float> curves = film.normalizedDensityCurves();
    const std::vector<float> &tables = probe.setup.spectral.floats;
    const float3 factor{probe.setup.print.exposureFactorMidgray.x, probe.setup.print.exposureFactorMidgray.y,
                        probe.setup.print.exposureFactorMidgray.z};
    // an intensified screen plate's silver, as print_and_scan multiplies it
    const float intensification = std::max(probe.setup.print.screenArea.w, 1.0f);
    return [&film, &lut, &tables, matrix, curves, factor, exposureScale, scanFilm, intensification](float3 rgb) -> float {
        const float3 xyz = matrix * rgb;
        float b = xyz.x + xyz.y + xyz.z;
        if (!std::isfinite(b))
            b = 0;
        const float2 tc = tcCoordinate(xyz, b, matrix, film.isMonochrome());
        const float3 raw = max(sampleTcLutCPU(lut, film.tcLutSize, tc) * b * exposureScale, float3::all(0));
        const float3 logRaw{std::log10(raw.x + 1e-10f), std::log10(raw.y + 1e-10f), std::log10(raw.z + 1e-10f)};
        const float3 cmy = filmmath::sampleCurves(curves, logRaw, film.logExposureStart(), film.logExposureStep(),
                                                  float3::all(1));
        if (scanFilm)
            return intensification * (cmy.x + cmy.y + cmy.z) / 3;
        float3 printRaw;
        for (int l = 0; l < kWavelengths; ++l) {
            if (tables[size_t(kOffFilmValid + l)] == 0)
                continue;
            const float d = cmy.x * tables[size_t(kOffFilmChannelDensity + l * 3 + 0)]
                + cmy.y * tables[size_t(kOffFilmChannelDensity + l * 3 + 1)]
                + cmy.z * tables[size_t(kOffFilmChannelDensity + l * 3 + 2)] + tables[size_t(kOffFilmBaseDensity + l)];
            const float light = std::pow(10.0f, -d) * tables[size_t(kOffPrintIlluminant + l)];
            printRaw += light * float3{tables[size_t(kOffPaperSensitivity + l * 3 + 0)],
                                       tables[size_t(kOffPaperSensitivity + l * 3 + 1)],
                                       tables[size_t(kOffPaperSensitivity + l * 3 + 2)]};
        }
        printRaw *= factor;
        return std::log10(std::max((printRaw.x + printRaw.y + printRaw.z) / 3, 0.0f) + 1e-10f);
    };
}

// Print stops per scene stop for a neutral tone over the stop and a half
// above `sceneEV` (log2 of linear scene light), with the recipe's film,
// paper, exposure and grade. 0 where it cannot be read.
double SetupBuilder::printContrast(const Recipe &recipe, double sceneEV)
{
    const ProfilePack &film = m_packs.pack(recipe.filmStock);
    const ProfilePack &paper = m_packs.pack(recipe.printStock);
    if (!film.rgbToXYZ)
        return 0;
    const BuiltSetup probe = build(recipe, float(recipe.exposureEV), 64, 64);
    const bool scanFilm = probe.setup.print.flags.w != 0;
    const std::vector<float> &lut = m_packs.tcLut(film, film.lensFilter(probe.resolved.lensFilter));
    const float exposureScale = std::pow(2.0f, float(recipe.exposureEV));
    const float grade = float(recipe.grade);
    const auto print = printPath(film, probe, lut, exposureScale, scanFilm);
    auto density = [&](double ev) {
        const float v = print(float3::all(float(std::exp2(ev))));
        // a scan's tones are stretched by the grade as Auto Brightness reads them
        return scanFilm ? v * kGradeReference / std::max(grade, 1.0f)
                        : tonecurve::neutralPaperDensity(paper, v, grade, film.softestGrade());
    };
    const double stops = 1.5;
    const double c = std::abs(double(density(sceneEV + stops) - density(sceneEV))) / (stops * std::log10(2.0));
    return std::isfinite(c) ? c : 0;
}

// The recipe's print contrast against Portra 400 on Endura at the reference
// grade, both read at the same exposure and scene light.
double SetupBuilder::printContrastRatio(const Recipe &recipe, double sceneEV)
{
    Recipe reference;
    reference.exposureEV = recipe.exposureEV;
    reference.grade = kGradeReference;
    const double mine = printContrast(recipe, sceneEV), theirs = printContrast(reference, sceneEV);
    return mine > 0 && theirs > 0 ? mine / theirs : 0;
}

// Meter a frame the way a printer reads a negative: block averages on a
// coarse grid, through the film and the enlarger, the textured parts voting.
std::optional<SetupBuilder::FrameMetering> SetupBuilder::meterFrame(const Dump &picture, const ProfilePack &film,
                                                                    const BuiltSetup &probe, float exposureEV,
                                                                    bool scanFilm)
{
    const int width = picture.width, height = picture.height;
    const std::vector<float> &px = picture.floats;
    if (width <= 0 || height <= 0 || px.size() < size_t(width) * height * 4)
        return std::nullopt;
    const std::vector<float> &lut = m_packs.tcLut(film, film.lensFilter(probe.resolved.lensFilter));
    const int gridLongEdge = 128;
    const int cell = std::max(std::max(width, height) / gridLongEdge, 1);
    const int gw = std::max(width / cell, 1), gh = std::max(height / cell, 1);
    std::vector<float3> grid(size_t(gw) * gh);
    for (int gy = 0; gy < gh; ++gy) {
        for (int y = gy * cell; y < std::min((gy + 1) * cell, height); ++y) {
            size_t o = size_t(y) * width * 4;
            for (int gx = 0; gx < gw; ++gx) {
                float3 sum;
                for (int k = 0; k < cell; ++k) {
                    if (!(o + 2 < px.size()))
                        continue;
                    sum += float3{px[o], px[o + 1], px[o + 2]};
                    o += 4;
                }
                grid[size_t(gy) * gw + gx] += sum;
            }
        }
    }
    const float perCell = 1 / float(cell * cell);

    const float exposureScale = std::pow(2.0f, exposureEV);
    const auto print = printPath(film, probe, lut, exposureScale, scanFilm);
    std::vector<float> values(grid.size());
    for (size_t i = 0; i < grid.size(); ++i)
        values[i] = print(grid[i] * perCell);

    // the texture gate over 2x2 sectors of cells
    std::vector<float> votes;
    votes.reserve(values.size());
    const int sw = gw / 2, sh = gh / 2;
    int active = 0;
    for (int sy = 0; sy < sh; ++sy) {
        for (int sx = 0; sx < sw; ++sx) {
            const size_t i = size_t(2 * sy) * gw + 2 * sx;
            const float q[4] = {values[i], values[i + 1], values[i + gw], values[i + gw + 1]};
            if (*std::max_element(q, q + 4) - *std::min_element(q, q + 4) > 0.05f) {
                votes.insert(votes.end(), q, q + 4);
                ++active;
            }
        }
    }
    const float fraction = float(active) / float(std::max(sw * sh, 1));
    if (fraction < 0.05f)
        votes = values;
    if (votes.size() < 8)
        return std::nullopt;
    std::sort(votes.begin(), votes.end());
    const float lo = percentileOf(votes, 0.05f), hi = percentileOf(votes, 0.95f);
    float windowSum = 0;
    int windowCount = 0;
    for (float v : votes) {
        if (v >= lo && v <= hi) {
            windowSum += v;
            ++windowCount;
        }
    }
    const float windowMean = windowCount == 0 ? 0.5f * (lo + hi) : windowSum / float(windowCount);
    FrameMetering m;
    m.shadow = percentileOf(votes, 0.98f);
    m.highlight = percentileOf(votes, 0.02f);
    m.middle = 0.5f * (windowMean + 0.5f * (lo + hi));
    m.texturedFraction = fraction;
    m.isDensity = scanFilm;
    return m;
}

// Where the paper, at the reference grade, reaches a neutral density.
float SetupBuilder::logExposureAtNeutralDensity(const ProfilePack &paper, float target)
{
    float lo = paper.logExposureStart(), hi = paper.logExposure.back();
    for (int i = 0; i < 40; ++i) {
        const float mid = 0.5f * (lo + hi);
        if (tonecurve::neutralPaperDensity(paper, mid, kGradeReference) < target)
            lo = mid;
        else
            hi = mid;
    }
    return 0.5f * (lo + hi);
}

// Auto Contrast: fit the frame's textured range onto the paper.
double SetupBuilder::autoGrade(const FrameMetering &m, const BuiltSetup &probe, const ProfilePack &film,
                               const ProfilePack &paper, bool scanFilm)
{
    const tonecurve::Geometry &g = probe.toneGeometry;
    const float darkest = g.lightness.density(kAutoShadowTarget);
    const float lightest = g.lightness.density(kAutoHighlightTarget);
    const float span = scanFilm ? darkest - lightest
                                : logExposureAtNeutralDensity(paper, darkest) - logExposureAtNeutralDensity(paper, lightest);
    if (!(span > 1e-3f))
        return double(kGradeReference);
    const float ratio = span / m.range();
    const float slope = ratio < 1 ? std::min(ratio * 1.1f, 1.0f) : std::min(0.7f + 0.3f * ratio, 1.25f);
    return double(std::min(std::max(kGradeReference / slope, kGradeMin), film.softestGrade()));
}

// Auto Brightness: the frame's middle tone partway to where an 18% grey prints.
double SetupBuilder::autoBrightness(const FrameMetering &m, const BuiltSetup &probe, const ProfilePack &film,
                                    const ProfilePack &paper, float grade, bool scanFilm)
{
    const tonecurve::Geometry &g = probe.toneGeometry;
    const float middleDensity = scanFilm
        ? g.anchor + (m.middle - g.anchor) * kGradeReference / std::max(grade, 1.0f)
        : tonecurve::neutralPaperDensity(paper, m.middle, grade, film.softestGrade());
    const float tMiddle = g.lightness.lightness(middleDensity);
    const float want = kAutoBrightnessStrength * (g.midGrey() - tMiddle);
    const float reach = std::max(
        tonecurve::LightnessCurve::brightnessProfile(std::min(std::max(tMiddle, 0.0f), 1.0f), g.midGrey()), 0.6f);
    return double(std::min(std::max(want / reach, -kBrightnessLimit), kBrightnessLimit));
}

// How many stops of highlight the stock holds above a mid-grey exposure.
float SetupBuilder::highlightHeadroomStops(const ProfilePack &film)
{
    const std::vector<float> curves = film.normalizedDensityCurves();
    const int n = kCurveSamples;
    std::vector<float> mean(static_cast<size_t>(n));
    for (int i = 0; i < n; ++i)
        mean[size_t(i)] = (curves[size_t(i) * 3] + curves[size_t(i) * 3 + 1] + curves[size_t(i) * 3 + 2]) / 3;
    const float lo = *std::min_element(mean.begin(), mean.end()), hi = *std::max_element(mean.begin(), mean.end());
    if (!(hi > lo))
        return 4;
    const float target = film.isPositive() ? lo + 0.05f * (hi - lo) : lo + 0.95f * (hi - lo);
    float limit = film.logExposure[size_t(n) - 1];
    for (int i = 0; i < n; ++i) {
        if (film.isPositive() ? mean[size_t(i)] <= target : mean[size_t(i)] >= target) {
            limit = film.logExposureStart() + float(i) * film.logExposureStep();
            break;
        }
    }
    return std::max(limit / std::log10(2.0f), 1.0f);
}

// Meter the negative exposure: the highlights inside the film's headroom, never
// further than the median asks, and only part of the way.
float SetupBuilder::autoExposureEV(const Dump &picture, const ProfilePack &film)
{
    const int width = picture.width, height = picture.height;
    if (width <= 0 || height <= 0)
        return 0;
    const Mat3 m = film.rgbToXYZMatrix();
    const size_t total = size_t(width) * height;
    const size_t stride = std::max(total / 200000, size_t(1));
    std::vector<float> luminances, brightest;
    luminances.reserve(total / stride + 1);
    const bool screenPlate = film.isScreenPlate();
    for (size_t i = 0; i < total; i += stride) {
        const size_t o = i * 4;
        const float r = picture.floats[o], g = picture.floats[o + 1], b = picture.floats[o + 2];
        const float y = m.c[0][1] * r + m.c[1][1] * g + m.c[2][1] * b;
        if (std::isfinite(y) && y > 0) {
            luminances.push_back(y);
            // a screen plate clears under each granule colour on its own: a
            // saturated red clears the silver under the red granules long
            // before its luminance says so, so its strongest channel is read
            if (screenPlate)
                brightest.push_back(std::max({r, g, b, y}));
        }
    }
    if (luminances.size() <= 32)
        return 0;
    std::sort(luminances.begin(), luminances.end());
    const float median = percentileOf(luminances, 0.50f);
    float highlight = percentileOf(luminances, 0.995f);
    const float fromMedian = -std::log2(median / kMidgrayValue);
    if (screenPlate && brightest.size() > 32) {
        // A screen plate is metered like every other film. Its curve is
        // calibrated so that a correctly exposed photograph needs no
        // correction (mid-grey passes 18 % of the clear plate's light at the
        // default intensification). The highlights are read in each pixel's
        // strongest channel, because a saturated red clears the silver under
        // the red granules long before its luminance says so.
        std::sort(brightest.begin(), brightest.end());
        highlight = percentileOf(brightest, 0.995f);
    }
    const float headroom = highlightHeadroomStops(film) - 0.5f;
    const float fromHighlight = headroom - std::log2(highlight / kMidgrayValue);
    float ev = std::min(fromMedian, fromHighlight);
    if (!std::isfinite(ev))
        return 0;
    ev *= 0.7f;
    return std::min(std::max(ev, -4.0f), 4.0f);
}

std::optional<SetupBuilder::PrintReading> SetupBuilder::readPrint(const Recipe &recipe, const Dump &picture,
                                                                  float exposureEV)
{
    // the print meters read through the exposure the negative receives
    PrintReading reading{build(recipe, exposureEV, picture.width, picture.height), {}, false};
    reading.scanFilm = reading.probe.setup.print.flags.w != 0;
    const auto metering = meterFrame(picture, m_packs.pack(recipe.filmStock), reading.probe, exposureEV,
                                     reading.scanFilm);
    if (!metering)
        return std::nullopt;
    reading.metering = *metering;
    return reading;
}

Recipe SetupBuilder::applyAuto(const Recipe &recipe, const PrintReading &reading)
{
    const ProfilePack &film = m_packs.pack(recipe.filmStock);
    const ProfilePack &paper = m_packs.pack(recipe.printStock);
    Recipe resolved = recipe;
    if (recipe.autoGrade)
        resolved.grade = autoGrade(reading.metering, reading.probe, film, paper, reading.scanFilm);
    if (recipe.autoDensity)
        resolved.brightness = autoBrightness(reading.metering, reading.probe, film, paper, float(resolved.grade),
                                             reading.scanFilm);
    return resolved;
}

BuiltSetup SetupBuilder::prepare(Recipe recipe, const Dump &picture, const std::string &fileName)
{
    if (recipe.shaped)
        throw std::runtime_error("the port has no turned, levelled or cropped prints yet");
    const ProfilePack &film = m_packs.pack(recipe.filmStock);
    // the meters read what the crop keeps: here the whole frame
    if (recipe.autoExposure)
        recipe.exposureEV = double(autoExposureEV(picture, film));
    const float exposureEV = float(recipe.exposureEV);

    if ((recipe.lens.active() || recipe.halationEnabled) && picture.floats.size() >= picture.count())
        recipe.lens.scene = measureLensSceneLight(picture.floats.data(), size_t(picture.width) * picture.height,
                                                  picture.channels, picture.width);
    Recipe resolved = recipe;
    if (recipe.autoDensity || recipe.autoGrade)
        if (const auto reading = readPrint(recipe, picture, exposureEV))
            resolved = applyAuto(recipe, *reading);
    if (resolved.lens.active() && !resolved.lens.advancedHighlights && resolved.lens.highlightFollowsPrint
        && resolved.lens.scene)
        resolved.lens.printContrastRatio = printContrastRatio(resolved, resolved.lens.scene->medianEV);
    BuiltSetup built = build(resolved, exposureEV, picture.width, picture.height);
    built.setup.fileSeed = fnv1a(fileName);
    built.setup.grainSeed = fnv1a(film.stock) ^ (built.setup.fileSeed * 0x9E3779B9u);
    // a screen plate's granules: the picture's own screen (print_and_scan)
    built.setup.print.flags2.z = int32_t(built.setup.fileSeed);
    return built;
}

EffectsParams effectsFor(const std::optional<GlowLook> &look, int longEdge)
{
    EffectsParams e;
    if (!look || !look->isActive())
        return e;
    const GlowLook::Bloom &b = look->bloom;
    if (b.isActive()) {
        const double sigma = blurSigmaFraction(b.size) * longEdge;
        if (b.amount > 0) {
            e.bloom = true;
            e.bloomAmount = float(b.amount / 100);
            e.bloomSigma = float(sigma);
            const double t0 = std::clamp(b.threshold / 100, 0.0, 1.0);
            e.bloomT0 = float(t0);
            e.bloomT1 = float(t0 + (1 - t0) * std::clamp(b.softness, 0.0, 100.0) / 100);
            e.bloomMode = b.blend == "screen" ? 1 : b.blend == "add" ? 2 : 0;
        }
        if (b.haze > 0) {
            e.haze = float(b.haze / 100 * 0.35);
            e.hazeSigma = float(std::min(sigma * 5, longEdge * 0.08));
        }
    }
    if (look->glow.isActive()) {
        e.glow = true;
        e.glowAmount = float(look->glow.amount / 100);
        e.glowSigma = float(blurSigmaFraction(look->glow.size) * longEdge);
        e.glowT0 = float(look->glow.threshold / 100);
    }
    const GlowLook::Halation &h = look->halation;
    if (h.isActive()) {
        e.halation = true;
        e.halationAmount = float(h.amount / 100);
        e.halationSigma = float(blurSigmaFraction(h.size) * longEdge);
        // masked on linear light, as in NegPy; the slider is display brightness
        const double t = std::clamp(h.threshold / 100, 0.0, 1.0);
        e.halationT0 = float(t <= 0.04045 ? t / 12.92 : std::pow((t + 0.055) / 1.055, 2.4));
        e.halationT1 = 1;
        for (int c = 0; c < 3; ++c)
            e.tint[c] = float(h.tint[c]);
        e.haloOnly = h.haloOnly;
    }
    return e;
}

namespace {

bool isPaper(PackLibrary &packs, const std::string &stock)
{
    const auto &papers = packs.paperEntries();
    return std::any_of(papers.begin(), papers.end(), [&](const PackIndexEntry &e) { return e.stock == stock; });
}

const ProfilePack *tryPack(PackLibrary &packs, const std::string &name)
{
    try {
        return &packs.pack(name);
    } catch (const std::exception &) {
        return nullptr;
    }
}

} // namespace

double defaultGrade(const ProfilePack *film, const ProfilePack *paper)
{
    const double own = film ? double(film->defaultGrade()) : double(kGradeReference);
    const double paperOwn = paper ? double(paper->defaultGrade()) : double(kGradeReference);
    const double softest = film ? double(film->softestGrade()) : double(kGradeMax);
    return std::clamp(own * paperOwn / double(kGradeReference), double(kGradeMin), std::max(softest, own));
}

double defaultGrade(PackLibrary &packs, const Recipe &recipe)
{
    return defaultGrade(tryPack(packs, recipe.filmStock), tryPack(packs, recipe.printStock));
}

Recipe pickingPaper(const Recipe &recipe, const std::string &stock, PackLibrary &packs)
{
    Recipe r = recipe;
    if (stock == r.printStock)
        return r;
    const double before = defaultGrade(packs, r);
    r.printStock = stock;
    if (r.grade == before)
        r.grade = defaultGrade(packs, r);
    return r;
}

Recipe loadingFilm(const Recipe &recipe, const std::string &stock, PackLibrary &packs, PaperRule papers,
                   const PaperMemory &remembered)
{
    Recipe r = recipe;
    if (stock == r.filmStock)
        return r;
    const ProfilePack *film = tryPack(packs, stock);
    const ProfilePack *previous = tryPack(packs, r.filmStock);
    const double gradeBefore = defaultGrade(packs, r);
    r.filmStock = stock;
    if (film && previous) {
        if (film->isPositive() != previous->isPositive())
            r.scanFilm.reset();
    }
    if (film && !film->targetPrint.empty() && isPaper(packs, film->targetPrint)) {
        if (papers == PaperRule::FollowsFilm) {
            r.printStock = film->targetPrint;
        } else {
            const std::optional<FilmKind> kind = filmKind(*film);
            const std::optional<FilmKind> before = previous ? filmKind(*previous) : std::nullopt;
            if (kind && kind != before) {
                const auto last = remembered.find(*kind);
                r.printStock = last != remembered.end() && isPaper(packs, last->second) ? last->second
                                                                                       : film->targetPrint;
            }
        }
    }
    if (r.lensFilter && (!film || !film->lensFilter(r.lensFilter)))
        r.lensFilter.reset();
    // after the paper, which may have come with the film
    if (film && previous && r.grade == gradeBefore)
        r.grade = defaultGrade(packs, r);
    return r;
}

Recipe pickingFilm(const Recipe &recipe, const std::string &stock, PackLibrary &packs, PaperRule papers,
                   PaperMemory &memory)
{
    rememberPaper(memory, recipe.printStock, recipe.filmStock, packs);
    return loadingFilm(recipe, stock, packs, papers, memory);
}

void rememberPaper(PaperMemory &memory, const std::string &paper, const std::string &film, PackLibrary &packs)
{
    if (const ProfilePack *pack = tryPack(packs, film))
        if (const std::optional<FilmKind> kind = filmKind(*pack))
            memory[*kind] = paper;
}

std::optional<std::string> ownPaper(PackLibrary &packs, const std::string &film)
{
    if (const ProfilePack *pack = tryPack(packs, film))
        if (!pack->targetPrint.empty() && isPaper(packs, pack->targetPrint))
            return pack->targetPrint;
    return std::nullopt;
}

Recipe startingRecipe(PackLibrary &packs, const std::string &film, const std::string &paper)
{
    Recipe r;
    const auto &films = packs.filmEntries();
    const bool known = std::any_of(films.begin(), films.end(), [&](const PackIndexEntry &e) { return e.stock == film; });
    if (known && film != r.filmStock)
        r = loadingFilm(r, film, packs, PaperRule::FollowsFilm);
    r.printStock = isPaper(packs, paper) ? paper : ownPaper(packs, r.filmStock).value_or(Recipe().printStock);
    r.grade = defaultGrade(packs, r);
    return r;
}
