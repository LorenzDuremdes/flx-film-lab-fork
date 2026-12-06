#pragma once

#include "Vocabulary.h"

#include <QString>

#include <vector>

class QWidget;

// The loupe's magnifications. A loupe on a light table magnifies the
// negative: 8x shows 1 mm of film as 8 mm. On the screen that is 8 mm of the
// screen for each mm of the film format the recipe prints from, so how many
// screen pixels a pixel of the print takes depends on three things: the
// magnification, how much film one pixel of the picture covers (the format's
// width over the picture's pixels), and how many pixels the screen has to a
// mm.
//
//   screen pixels per print pixel = magnification x mm of film per pixel
//                                   x screen pixels per mm
//
// The Photographic names give that ratio as a zoom in %, 100% being one pixel
// of the export to one of the screen. At the same magnification:
//   - more pixels on the same format: each mm of film holds more of them, so
//     the same 8x shows a lower %;
//   - a larger format with the same pixels: each pixel covers more film, so
//     the same 8x shows a higher %, and the loupe takes in less of the scene.
// One step is not a magnification of the film but of the pixels: 100%, pixel
// for pixel, whatever that is as a magnification.
namespace loupe {

// The steps a scroll or the menu goes through, the 100% step as 0.
std::vector<double> magnifications();
// The step chosen last, kept between launches; 8x at first.
double chosen();
void choose(double magnification);

// The screen's pixels to a mm, device pixels, as Windows reports its size;
// 96 dpi where it does not.
double screenPixelsPerMm(const QWidget *widget);

struct Scale {
    double mmPerPixel = 0;          // of film, per pixel of the full-size print
    double screenPixelsPerMm = 0;   // device pixels
    bool valid() const { return mmPerPixel > 0 && screenPixelsPerMm > 0; }
    // screen pixels per pixel of the full-size print at `magnification`
    double zoom(double magnification) const;
    // the magnification that zoom stands for
    double magnificationOf(double zoom) const;
};

// The steps in the order of their zoom, those past 800% left out; the 100%
// step among them where it falls.
std::vector<double> steps(const Scale &scale);
// The step after (up) or before `current`, or `current` at either end.
double next(const Scale &scale, double current, bool up);

// "8x" with Darkroom names, "22%" with Photographic ones.
QString label(const Scale &scale, double magnification, Vocabulary v);
// The other vocabulary's name for the same step, for a menu or a tooltip.
QString otherLabel(const Scale &scale, double magnification, Vocabulary v);
QString percent(double zoom);
QString times(double magnification);

Vocabulary vocabulary();

} // namespace loupe
