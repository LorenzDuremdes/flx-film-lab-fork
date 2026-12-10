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
// Light the emulsion scatters into the glass comes back to it from the
// glass's back at r = 2 t tan(theta). Beyond the critical angle,
// tan(theta_c) = 1 / sqrt(n^2 - 1), all of it is reflected: a sharp ring at
// r_c = 2 t tan(theta_c). Inside it only the Fresnel part R(theta) of the
// glass-air surface comes back, 4 % straight down, rising to all of it at
// r_c. The emulsion scatters the light many times over (McRae 1930: 25 %
// reflected, 9 % through in blue), so it enters the glass evenly over the
// hemisphere (Lambert), and the light per area is cos^4(theta) R(theta) =
// (1 + (r / 2t)^2)^-2 R: a thin ring near the plate's threshold, a broad
// glow from the strongest lamps (Mees 1921, fig. 92, 98). A backed plate:
// the backing in contact with the glass takes the reflection at its back, so
// no ring, but its pigment still reflects a few per cent diffusely back
// through the same glass: a soft glow of the glass's scale, (1 + (r /
// 1.96 t)^2)^-2.3 a unit of area, the two legs through the glass convolved
// (Mees fig. 99, "irregular blotches"; design 2026-12-10). Drawn out to
// where 90 % of that light is, on the picture reduced `factor` times so the
// edge is some 10 pixels out.
struct GlassRing {
    float radius = 0;       // r_c in pixels of the picture; 0 for no ring
    float reach = 0;        // the outermost radius drawn, in pixels
    float tanCritical = 0;  // tan(theta_c)
    float index = 1.52f;    // the glass's refractive index; for a backed plate's glow, 0
    float share = 1;        // the part of the ring's light within the reach
    int factor = 1;         // the reduction the ring is drawn at
};
// Unpolarised Fresnel reflectance of glass to air at theta inside the glass,
// tan(theta) = x; 1 beyond the critical angle.
double glassReflectance(double x, double index);
GlassRing glassRing(float thicknessUm, float index, float scale, float pitchUm, bool backed = false);
