#pragma once

#include <vector>

// The diffraction pattern of a lens's pupil, computed as the squared Fourier
// transform of its opening: an iris of `blades` blades (0 for round) whose
// sides bow out toward a circle by `curvature` (0 straight, 1 round), turned
// by `rotation` radians; a central obstruction of `obstruction` times the
// radius; a Gaussian intensity filter exp(-apodization r^2) across the
// opening (0 for none). Radii are in units of lambda x N, the wavelength
// times the working f-number, so one table serves every aperture, format
// and colour.
struct DiffractionKernel {
    float centre = 1;          // light that stays within 0.3 lambda N
    struct Ring { float radius, energy; };
    std::vector<Ring> rings;   // the round part: Airy core and rings
    std::vector<Ring> spikes;  // light along one spike, per radius band
    std::vector<float> spikeWidths; // each band's width
    int directions = 0;        // spikes: the blade count if even, twice it if odd
    float rotation = 0;        // the first spike's angle, radians
    float spikeEnergy = 0;     // all spikes together
};

namespace diffraction {
DiffractionKernel kernel(int blades, double curvature, double rotation, double obstruction, double apodization);
}
