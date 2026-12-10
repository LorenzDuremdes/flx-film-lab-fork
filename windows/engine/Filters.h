#pragma once

#include <cstdint>
#include <string>
#include <vector>

// The film stage's CPU-side arithmetic, from Renderer.swift, in the same
// float or double order so the numbers come out the same.

// How much film a pixel covers, in um (Renderer.pixelSizeUm): the picture
// laid on the format's frame, long side by short, as large as it fits.
float pixelSizeUm(int width, int height, double frameLongMM, double frameShortMM);

// Renderer.mean: a sum in float, over the count.
float meanOf(const float *values, int count);

// FNV-1a over UTF-8: the grain's seeds (Renderer.fnv1a).
uint32_t fnv1a(const std::string &text);

// The filter that spreads a grain layer's per-pixel noise over its clouds of
// `sigma` pixels, one axis of it: the square root, in frequency, of the
// pixel-averaged covariance (Renderer.cloudFilter). Sums to one.
std::vector<double> cloudFilter(double sigma);

// The port's Gaussian blur, one axis, edges clamped by the kernel that
// applies it. It follows Metal Performance Shaders' MPSImageGaussianBlur,
// which the Mac blurs with, as measured: below a sigma of 1, an exact
// sampled Gaussian over round(3.5 sigma) pixels each side, rounded half up;
// from 1, Apple's own approximation, within 1e-3 of a pixel-integrated
// Gaussian, which is what this uses there, over 4 sigma. Sums to one.
std::vector<float> gaussianTaps(float sigma);

// The halation ring of an unbacked glass plate (FilmRenderer::halation).
// Light the emulsion scatters into the glass beyond the critical angle,
// tan(theta_c) = 1 / sqrt(n^2 - 1), is reflected whole at the glass's back
// and comes back to the emulsion at r = 2 t tan(theta): nothing inside
// r_c = 2 t tan(theta_c), a sharp edge there. For light scattered evenly
// over the hemisphere (Lambert), the light per area falls as cos^4(theta) =
// (1 + (r / 2t)^2)^-2 beyond it; the emulsion, which the light crosses
// slantwise on its way into the glass and again on its way back, takes
// T^(2 (sec theta - sec theta_c)) more of it the further out, T its
// transmittance straight through: a thin ring (Mees 1920, fig. 98). Drawn
// out to where 95 % of that light is, on the picture reduced `factor` times
// so the edge is some 16 pixels out.
struct GlassRing {
    float radius = 0;       // r_c in pixels of the picture; 0 for no ring
    float reach = 0;        // the outermost radius drawn, in pixels
    float tanCritical = 0;  // tan(theta_c)
    float absorb = 0;       // -2 ln T
    int factor = 1;         // the reduction the ring is drawn at
};
GlassRing glassRing(float thicknessUm, float index, float transmittance, float scale, float pitchUm);
