# Lens Emulation for Windows Stills

This document is the working note of the first lens version (December 2026). It describes the Custom Lens, the first highlight boost and the renderer of that version. The [Lens Emulation section of the README](../README.md#lens-emulation) describes the lens as it is now, and [Optical profiles](optical-profiles.md) describes the profiles.

Open a photograph and expand **Lens** between Crop & Straighten and Film & Paper. Turn it on, then choose **Apply lens to**. **Outside the focus area** (called Bokeh only in the first version) uses your focus mask to protect sharp detail, including bright reflections. **Entire image** applies the highlight boost across the frame. With an optical profile it keeps the focus mask: the sharp area receives the profile's in-focus point spread (its residual aberrations, glow and colour fringes) instead of the original pixels, and the rest the chosen defocus. **Background / foreground** defaults to −0.5, a background at twice the focus distance, so the area outside the mask is rendered as background. Use −1 for a background at infinity. Set it to 0 to give the whole frame the in-focus character. Custom Lens has no in-focus point spread and blurs the entire frame. The mask is drawn by hand. Switching back restores its shape, position and fall-off.

With the mask visible, drag the centre onto the subject. Drag the inner outline between its dots to scale both focus axes together. An inner dot adjusts one axis. Drag the outer outline or any outer dot to scale the fall-off uniformly around the focus boundary. When dots overlap at low fall-off, the outer dot takes priority. Hover over a lens slider for its description. The outer contour can extend beyond the picture. Show radial mask guides (at the top of Sharp area) toggles the editing overlay. Linear protects a band across the image. Invert reverses the elliptical or linear mask.

Start with Blur strength at 30% and a round aperture. **Highlight boost** is on at 100% for new edits and adapts to the picture. The app measures the brightest 0.1% of the frame and its median brightness. The selection is centred one stop below those highlights, and only light at least two stops above the median is lifted. A flat frame therefore stays almost unchanged, and in a night scene the lamps glow while the sky stays dark. At 100% the selected highlights are lifted until they sit about three stops above the median, by at least 0.25 and at most 3 EV. Other percentages scale that lift, up to 4 EV. Compare 0%, 100% and 200% on small reflections. Turn on **Advanced highlight controls** to set the boost in EV and adjust the threshold, knee and saturation by hand. Advanced mode starts at the fixed equivalent (+1 EV per 100%), so the picture can change when you switch. Leaving it returns to your percentage. Edits made before this slider existed open in advanced mode with their saved values. Maximum radius is a percentage of the long image edge at 100% strength. Focus radius is a percentage of the short edge. Highlight threshold is in stops relative to scene-linear 1.0. The knee brackets that threshold in stops. Try **Trioplan / Soap Bubble** for a bright rim or **Apodized / Smooth Trans Focus** for a soft edge. For a glow around sharp details, choose **Soft Focus Portrait**, **Entire image**, f/2.8 and **Background / foreground** at **0**.

The main-branch installer updates **Post-Analog Film Lab**. The experimental branch installer appears as **Post-Analog Film Lab Lens Preview** in the Start menu and has its own installation directory. The app normally saves edits alongside the source. Use copies for photographic A/B tests if you want to keep those edits independent.

For the ten built-in profiles, a visual comparison, imported PSF grids, sources and validation, see [Optical profiles](optical-profiles.md).

## Rendering

The QRhi compute graph consumes decoded linear working RGB immediately before film exposure. A luminance-selected highlight pass operates on optical radiance while the protected region reads the original. A normalized 96-sample aperture integrates linear RGB. Up to five box-filtered pyramid levels reduce sparse sampling at large radii. Film development, halation, grain, geometry and output encoding use the existing pipeline. Previous recipes start with this module disabled. LUT baking omits spatial optics. The recipe and preset JSON key is `lensSimulation`.

The film pass cache includes the optical uniforms. The pyramid uses the renderer's reusable texture pool. The optical output reuses the full-precision print texture before the print pass. Highlight processing reuses a full-precision film scratch texture when available. Export uses full-frame coordinates and an aligned, padded tile footprint. Optical settings increase the memory estimate used to select tiled export.

## Build and test

On the experimental branch, use the Qt, Visual Studio, submodule and FFmpeg prerequisites in [the Windows build guide](../windows/README.md). From the repository root run:

```powershell
windows\tools\pc\build.cmd
windows\build\win\flxport-checks.exe --packs FLXFilmLab/Resources/packs
python -m pip install numpy tifffile imagecodecs
python windows/tools/compare/lens_simulation.py windows/build/win/FLXFilmLab.exe
```

For a photographic comparison use the same source, recipe and export dimensions with **Render in tiles** on and off. Compare fine reflections at 100%, especially near the focus transition. Halve the preview size and check the same locations. A downsampled preview has already averaged subpixel highlights before the lens pass, so tiny light sources can differ from a full-resolution export.

## Initial procedural GPU measurements (commit 06990bb)

The production GLSL lens shaders were compiled, linked and dispatched directly using OpenGL 4.6 on a Radeon RX 6700 XT (driver 26.11.2.261112). A constant HDR colour field, including corners, stayed within 0.00003 linear units. Five red impulses with total energy 40 produced 39.9999996 at neutral settings. +2 EV multiplied that result by four within 0.001. Focus protection, inversion and triangular aperture rotation were exercised. An odd-sized padded crop differed from the corresponding full-frame region by at most 0.000071 linear units. On a smooth HDR chart rendered at 128 and 256 pixels wide, the maximum difference after 2× downsampling was 0.012 linear units.

| Synthetic frame | Tiles | Lens-stage test time |
| --- | ---: | ---: |
| 7,728 × 5,152 (39.8 MP) | 24 | 0.21 s |
| 11,648 × 8,736 (101.8 MP) | 48 | 0.33 s |
| 15,456 × 10,304 (159.3 MP) | 77 | 0.49 s |
| 15,500 × 11,624 (180.2 MP) | 88 | 0.58 s |

Single local runs, 1,536-pixel tile interiors with overlap, elliptical focus, round aperture, 30% strength, 1% maximum radius and +1 EV. The timings cover synthetic source generation, texture allocation, lens compute, synchronization, a finite positive output probe per tile and cleanup. Full FLX exports also include decoding, film processing, readback and encoding. The packaged application uses Direct3D on Windows.

## Limits

This experiment targets the Windows Stills renderer. Focus is a two-dimensional mask. Foreground objects cannot occlude background discs according to depth. The swirl, field curvature, diffusion, cat-eye and aberration controls are approximations, and the presets are starting points. Irrecoverably clipped input highlights carry no original brightness information. At very large radii, a hard aperture rim or a tiny isolated highlight may show sampling texture. Wide cumulative effects can require substantial tile overlap. Live preview, loupe and export performance depend on the driver, source size and blur settings.
