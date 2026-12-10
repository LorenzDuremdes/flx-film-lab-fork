#pragma once

#include "Presets.h"

#include <array>
#include <string>

// The Stills inspector's sections, in the order Inspector builds them.
enum class InspectorPanel {
    Crop,
    Lens,
    FilmAndPaper,
    Exposure,
    Gradients,
    Print,
    ShadowsHighlights,
    Colour,
    DodgeAndBurn,
    BloomAndGlow,
    FilmCharacter,
    Output,
};
inline constexpr int kPanelCount = int(InspectorPanel::Output) + 1;

// What a picture's settings are compared with to count its changes.
struct PanelReference {
    // How a new picture opens on the film in use (startingRecipe with this
    // film and the default paper, the default output colour space), white
    // balance Film reference: grade, paper and the rest as that film starts.
    Look look;
    // The film a new picture opens with (Settings, Film & Paper).
    std::string film;
    // The lens a chosen optical profile opens with, coming from Custom Lens:
    // the photograph's aperture, the profile's closest focus and pupil
    // shading. For Custom Lens, LensSimulation's defaults.
    LensSimulation lens;
    // Whether the film in use prints on paper, and whether it does as it
    // starts (a slide film is viewed directly unless Print on paper is on).
    bool printsOnPaper = true, startsOnPaper = true;
};

// How many settings in each section differ from `reference`: one per
// control, a slider, a switch or a menu. A setting with an Auto beside it
// counts once, for the Auto turned off or on or for the value set by hand.
// A gradient or a dodge & burn mask counts once while it is switched on, a
// curve once per channel that is not straight. Settings a section hides
// because they do nothing (Bloom's sliders while Bloom is off) are not
// counted. Render in tiles is the app's, not the picture's, so it never counts.
std::array<int, kPanelCount> changedSettings(const Look &now, const PanelReference &reference);

// `now` with the settings `panel` counts set back to `reference`, so the
// section's count goes to 0 and every other section's settings stay. A
// gradient or a mask is removed, as a new picture has none; the lens goes
// back to Custom Lens, off, its guides shown or hidden as they were. Film &
// Paper is not done here: choosing the film is the Document's
// (Document::resetFilmAndPaper), and it changes `now` unchanged.
Look resetPanel(const Look &now, InspectorPanel panel, const PanelReference &reference);
