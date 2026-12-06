#pragma once

#include "Vocabulary.h"

#include <QString>

#include <vector>

// The loupe's magnifications. A loupe magnifies what it lies on: here the
// print as the window shows it, fitted. 6x shows it 6 times as large as the
// window does, whatever the film format, the picture's pixels or the screen.
//
//   screen pixels per print pixel (zoom) = magnification x fitted zoom
//   fitted zoom = the fitted print's width on screen (px) / the print's width (px)
//
// The Photographic names give that zoom in %, 100% being one pixel of the
// export to one of the screen. At the same magnification a picture with more
// pixels shows a lower %: the window fits more of them into the same width.
// A larger window gives a higher %.
namespace loupe {

// The steps a scroll or the menu goes through, the 100% step as 0.
std::vector<double> magnifications();
// The step chosen last, kept between launches; 8x at first.
double chosen();
void choose(double magnification);

struct Scale {
    double fitted = 0;              // screen pixels per pixel of the full-size print, as the window fits it
    bool valid() const { return fitted > 0; }
    // screen pixels per pixel of the full-size print at `magnification`
    double zoom(double magnification) const;
    // the magnification that zoom stands for
    double magnificationOf(double zoom) const;
};

// The steps in the order of their zoom, those past 800% left out. With
// Darkroom names only a loupe's magnifications; with Photographic ones the
// 100% step too, in place of a magnification within a fifth of it, so that
// 100% is not followed by 104%; and none under the fitted print's own zoom.
std::vector<double> steps(const Scale &scale, Vocabulary v);
// The step after (up) or before `current`, or `current` at either end.
double next(const Scale &scale, double current, bool up, Vocabulary v);
// `current` where it is among the steps, else the step nearest it in zoom.
double effective(const Scale &scale, double current, Vocabulary v);

// "8x" with Darkroom names, "22%" with Photographic ones.
QString label(const Scale &scale, double magnification, Vocabulary v);
// The other vocabulary's name for the same step, for a menu or a tooltip.
QString otherLabel(const Scale &scale, double magnification, Vocabulary v);
QString percent(double zoom);
QString times(double magnification);

Vocabulary vocabulary();

} // namespace loupe
