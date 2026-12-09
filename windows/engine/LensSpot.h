#pragma once
// The spot an optical profile draws, as lens_bokeh.comp's profileRadiance
// sizes it: in one place in C++ for the Inspector's blur readout and for
// flxlens-audit, which checks every lens's atlas with it. A change to the
// spot sizing in the shader goes here as well; the render checks
// (tools/optics/render_rig.py) compare the two.
#include "PsfAtlas.h"

namespace lensspot {

// The scales the lens stage sets for a picture (SetupBuilder), in pixels per
// unit of the atlas's spot coordinates (support units).
struct Scales {
    double sharp = 1;     // character.z: the in-focus scale
    double defocus = 1;   // aperture.x / Bokeh: the blur drawn at full defocus, up to Maximum radius
    double over = 1;      // character.w: how many times Maximum radius cuts the lens's own defocus blur
    double bokeh = 1;     // character.y: Bokeh gain
    double offAxis = 1;   // character.x: Off-axis aberrations gain
};

struct Spot {
    double rms = 0;       // RMS radius of the drawn spot (green), pixels
    double extent = 0;    // its outermost ray, pixels
    double ownSpread = 0; // the mixed rays' spread before sizing, support units
    double nodeSpread = 0;// the nodes' spread mixed (the sizing target), support units
    bool limited = false; // Maximum radius cut it
};

// The spot at `fieldRadius` (0 centre, 1 corner) for a point whose focus
// weight is `look` (0 in focus, 1 full blur) on `side` (-1 behind the
// focus, +1 in front), azimuth 0. `slice` is a psf::slice.
Spot spot(const PsfSlice &slice, double fieldRadius, double look, double side, const Scales &scales);

}
