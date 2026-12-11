#pragma once
// How sharp an optical profile draws what is in focus, over the whole
// picture: MTF50 from the traced in-focus spots, in one place for the Lens
// panel's sharpness line (Inspector::lensNote) and for flxlens-audit, which
// writes the lens list's numbers with it (lens-index.json).
//
// The MTF at a field position is the Fourier transform of the traced spot,
// averaged over eight directions, with the red, green and blue spots
// weighted as luminance; the iris's diffraction multiplies it. MTF50 is the
// first frequency where it falls to half. A lens is sharpest at the centre
// and softer toward the corners, so the verdict uses the average of MTF50
// over the picture's area and the centre, halfway and corner values are
// given beside it (README, Sharpness of the lens in focus).
#include "PsfAtlas.h"
#include <array>
#include <vector>

namespace lenssharp {

// Frequencies are searched up to this many cycles per mm. A spot whose
// MTF50 lies beyond it has no blur of its own (a look model's sharp core).
inline constexpr double kLimit = 2000;

struct Setup {
    double toMm = 1;      // mm on the format per unit of the slice's spot coordinates (support units)
    double offAxis = 1;   // Off-axis aberrations: a picture radius reads the atlas field at radius * offAxis
    double working = 0;   // the working f-number diffraction is taken at; 0 leaves diffraction out
    double frameLong = 3, frameShort = 2; // the picture's sides, in any unit

    bool operator==(const Setup &) const = default;
};

// The lens's MTF in focus at one field node of a psf::slice.
class Curve {
public:
    Curve(const PsfSlice &slice, int fieldNode, const Setup &setup);
    bool empty() const { return m_weight <= 0; } // no ray reaches the image there
    double geometric(double nu) const;           // the aberrations alone, at nu cycles per mm
    double operator()(double nu) const;          // with diffraction when Setup::working is set

private:
    struct Channel { std::vector<std::array<double, 9>> rays; double share = 0; }; // 8 projections and the mass
    std::array<Channel, 3> m_channels;
    double m_weight = 0, m_working = 0;
};

// The first frequency, in the units `f` takes, where `f` falls to half;
// `limit` where it stays above half up to there.
template <class F> double half(F &&f, double limit = kLimit)
{
    double below = 0, nu = 0.5;
    while (nu < limit && f(nu) > 0.5) { below = nu; nu *= 1.06; }
    if (nu >= limit) return limit;
    for (int i = 0; i < 12; ++i) {
        const double mid = (below + nu) / 2;
        (f(mid) > 0.5 ? below : nu) = mid;
    }
    return (below + nu) / 2;
}

struct Sharpness {
    // The centre's spot has no blur of its own: there is no lens sharpness
    // to estimate, and the values below are 0 unless diffraction is on.
    bool noBlur = false;
    // MTF50 in cycles per mm on the format: at the centre, halfway to the
    // corners, in the corners, and averaged over the picture's area.
    double centre = 0, halfway = 0, corner = 0, average = 0;
};
Sharpness measure(const PsfSlice &slice, const Setup &setup);

// The verdict for an MTF50 in line pairs per picture height (the README's bands).
inline const char *verdict(double perHeight)
{
    return perHeight < 500 ? "soft" : perHeight < 1000 ? "moderately sharp" : perHeight < 1500 ? "sharp" : "very sharp";
}

}
