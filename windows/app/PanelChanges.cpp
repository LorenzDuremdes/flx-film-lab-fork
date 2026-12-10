#include "PanelChanges.h"

namespace {

int differs(bool changed)
{
    return changed ? 1 : 0;
}

// A value with an Auto beside it: the Auto switched, or, with it off as it
// starts, the value moved. Once either way.
int automatic(bool autoNow, bool autoStart, double value, double start)
{
    if (autoNow != autoStart)
        return 1;
    return differs(!autoNow && value != start);
}

int crop(const FrameGeometry &g)
{
    const FrameGeometry d;
    return differs(g.quarterTurns != d.quarterTurns) + differs(g.mirrored != d.mirrored)
         + differs(g.straighten != d.straighten)
         + differs(g.aspect != d.aspect || g.portrait != d.portrait || g.customWidth != d.customWidth
                   || g.customHeight != d.customHeight)
         + differs(g.crop.has_value());
}

int lens(const Recipe &now, const PanelReference &reference)
{
    const LensSimulation &l = now.lens, &start = reference.lens;
    const LensSimulation d;
    int n = differs(l.enabled != d.enabled) + differs(now.lensOnly != reference.look.recipe.lensOnly)
          + differs(l.profileId != d.profileId) + differs(l.wholeImage != d.wholeImage)
          + differs(l.addBlur != d.addBlur) + differs(l.mode != d.mode) + differs(l.shape != d.shape)
          + differs(l.inverted != d.inverted) + differs(l.stars != d.stars)
          + differs(l.advancedHighlights != d.advancedHighlights)
          + differs(l.highlightFollowsPrint != d.highlightFollowsPrint)
          + differs(l.falloffLocked != d.falloffLocked) + differs(l.falloffMode != d.falloffMode)
          + differs(l.focusShapeOn != d.focusShapeOn)
          + differs(l.advancedBlur != d.advancedBlur) + differs(l.format != d.format)
          + differs(l.followFilm != d.followFilm);
    // the focus area's centre is one place, dragged as one
    n += differs(l.cx != start.cx || l.cy != start.cy);
    for (const LensControl &c : lensControls)
        if (c.member != &LensSimulation::cx && c.member != &LensSimulation::cy)
            n += differs(l.*c.member != start.*c.member);
    return n;
}

int filmAndPaper(const Recipe &now, const PanelReference &reference)
{
    const Recipe &start = reference.look.recipe;
    return differs(now.filmStock != reference.film) + differs(now.filmFormat != start.filmFormat)
         + differs(now.keepsCameraSharpness() != start.keepsCameraSharpness())
         + differs(now.processingTemperature != start.processingTemperature)
         + differs(reference.printsOnPaper != reference.startsOnPaper)
         + differs(reference.printsOnPaper && now.printStock != start.printStock);
}

int exposure(const Look &now, const Look &start)
{
    const Recipe &r = now.recipe, &s = start.recipe;
    int n = automatic(r.autoExposure, s.autoExposure, r.exposureEV, s.exposureEV) + differs(r.lensFilter != s.lensFilter)
          + differs(now.whiteBalance != start.whiteBalance);
    if (now.whiteBalance == WhiteBalance::Custom)
        n += differs(now.customTemperature != start.customTemperature) + differs(now.customTint != start.customTint);
    return n;
}

int print(const Recipe &r, const Recipe &s)
{
    int n = automatic(r.autoDensity, s.autoDensity, r.brightness, s.brightness) + differs(r.density != s.density)
          + automatic(r.autoGrade, s.autoGrade, r.grade, s.grade) + differs(r.shadowGrade != s.shadowGrade)
          + differs(r.highlightGrade != s.highlightGrade);
    if (r.curves)
        for (const auto channel : {PrintCurves::RGB, PrintCurves::Red, PrintCurves::Green, PrintCurves::Blue})
            n += differs(!PrintCurves::isStraight((*r.curves)[channel]));
    return n;
}

int shadowsHighlights(const Recipe &r, const Recipe &s)
{
    return differs(r.shadows != s.shadows) + differs(r.highlights != s.highlights) + differs(r.toe != s.toe)
         + differs(r.toeWidth != s.toeWidth) + differs(r.shoulder != s.shoulder)
         + differs(r.shoulderWidth != s.shoulderWidth) + differs(r.snap != s.snap)
         + differs(r.gradeTrim != s.gradeTrim) + differs(r.toeTrim != s.toeTrim)
         + differs(r.shoulderTrim != s.shoulderTrim) + differs(r.snapTrim != s.snapTrim);
}

int colour(const Recipe &r, const Recipe &s)
{
    return differs(r.filterShiftY != s.filterShiftY) + differs(r.filterShiftM != s.filterShiftM)
         + differs(r.shadowCMY != s.shadowCMY) + differs(r.highlightCMY != s.highlightCMY)
         + differs(r.preflashExposure != s.preflashExposure || r.preflashY != s.preflashY
                   || r.preflashM != s.preflashM);
}

int bloomAndGlow(const Recipe &r)
{
    const GlowLook g = r.effects.value_or(GlowLook::off()), d = GlowLook::off();
    int n = differs(g.bloom.enabled != d.bloom.enabled) + differs(g.glow.enabled != d.glow.enabled);
    if (g.bloom.enabled)
        n += differs(g.bloom.amount != d.bloom.amount) + differs(g.bloom.size != d.bloom.size)
           + differs(g.bloom.threshold != d.bloom.threshold) + differs(g.bloom.softness != d.bloom.softness)
           + differs(g.bloom.blend != d.bloom.blend) + differs(g.bloom.haze != d.bloom.haze);
    if (g.glow.enabled)
        n += differs(g.glow.amount != d.glow.amount) + differs(g.glow.size != d.glow.size)
           + differs(g.glow.threshold != d.glow.threshold);
    return n;
}

int filmCharacter(const Recipe &r, const Recipe &s)
{
    return differs(r.couplersEnabled != s.couplersEnabled) + differs(r.couplersAmount != s.couplersAmount)
         + differs(r.couplersDiffusion != s.couplersDiffusion) + differs(r.halationEnabled != s.halationEnabled)
         + differs(r.halationAmount != s.halationAmount) + differs(r.halationScale != s.halationScale)
         + differs(r.halationLamps != s.halationLamps) + differs(r.halationThreshold != s.halationThreshold)
         + differs(r.scatterAmount != s.scatterAmount || r.scatterScale != s.scatterScale)
         + differs(r.grainEnabled != s.grainEnabled) + differs(r.grainAmount != s.grainAmount)
         + differs(r.grainScale != s.grainScale) + differs(r.glareEnabled != s.glareEnabled)
         + differs(r.glareAmount != s.glareAmount) + differs(r.densityCurveGamma != s.densityCurveGamma);
}

} // namespace

std::array<int, kPanelCount> changedSettings(const Look &now, const PanelReference &reference)
{
    const Recipe &r = now.recipe, &s = reference.look.recipe;
    std::array<int, kPanelCount> n{};
    n[int(InspectorPanel::Crop)] = crop(r.geometry);
    n[int(InspectorPanel::Lens)] = lens(r, reference);
    n[int(InspectorPanel::FilmAndPaper)] = filmAndPaper(r, reference);
    n[int(InspectorPanel::Exposure)] = exposure(now, reference.look);
    for (const ExposureGradient &g : r.gradients)
        n[int(InspectorPanel::Gradients)] += differs(g.enabled);
    n[int(InspectorPanel::Print)] = print(r, s);
    n[int(InspectorPanel::ShadowsHighlights)] = shadowsHighlights(r, s);
    n[int(InspectorPanel::Colour)] = colour(r, s);
    for (const LocalMask &m : r.masks)
        n[int(InspectorPanel::DodgeAndBurn)] += differs(m.enabled);
    n[int(InspectorPanel::BloomAndGlow)] = bloomAndGlow(r);
    n[int(InspectorPanel::FilmCharacter)] = filmCharacter(r, s);
    n[int(InspectorPanel::Output)] = differs(r.outputColorSpace != s.outputColorSpace) + differs(r.gamutCompress != s.gamutCompress);
    return n;
}
