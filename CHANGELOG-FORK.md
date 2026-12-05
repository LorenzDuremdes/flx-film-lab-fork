# Windows DNG fork changelog

## Windows Stills highlight boost (unreleased)

- **Highlight boost** is now one percentage slider, on at 100% for new lens edits. It adapts to each picture: the threshold follows the brightest 0.1% of the frame, only light at least two stops above the median is lifted, and the lift depends on how far those highlights stand above the median. The EV, threshold, knee and saturation controls move under **Advanced highlight controls**. Lens presets keep your highlight boost. Existing edits open in advanced mode and render as before.

## Windows Stills in-focus lens character (2026-12-05)

- **Entire image** with an optical profile now keeps the focus mask. Sharp areas get the profile's in-focus point spread instead of being blurred, and the area outside the mask gets the chosen defocus. Custom Lens still blurs the whole frame.
- **Background / foreground** defaults to −0.5, a background at twice the focus distance. Saved edits keep their value. Older Entire image edits with a profile and a non-zero value now show their stored mask.

## Windows Stills lens profiles and coverage (2026-12-04)

- Replaced the default optical list with ten [lens profiles and a point-highlight comparison](docs/optical-profiles.md#shipped-profiles). The collection includes nine original pupil models and one traced Tessar patent example. Saved edits using older profile IDs and imported atlases remain supported.
- Anamorphic Cinema keeps its vertical oval throughout the frame. Soft Focus Portrait preserves a sharp core within its in-focus halo.
- Choose **Entire image** or **Bokeh only** at the top of Lens Simulation. Bokeh only protects the sharp region of the focus mask. Switching coverage remembers the ellipse or linear band, including its position and fall-off. Older Global edits open as Entire image.

## Windows Stills lens simulation (2026-12-03)

The main-branch installer updates **FLX Film Lab DNG**. Builds on `experimental/pre-film-lens-simulation` install alongside it as **FLX Film Lab Lens Preview**.

- **Focus guides.** Move the centre directly on the photo. Drag the inner outline to resize the focus region proportionally, or drag an inner dot to adjust one axis. Drag the outer outline or a shared dot to widen the fall-off, even at its minimum. The Focus X and Focus Y sliders have been removed from the inspector. Lens sliders now explain their effect on hover.
- **Pre-film lens simulation.** Shape bokeh and boost highlights in linear light before film exposure. Choose an elliptical, linear or global focus mask and adjust the aperture in Custom Lens.
- **Optical profiles.** Includes two patent-derived simulations and one generic design, plus import of versioned PSF atlases. Optical rendering supports tiled export. [Controls](docs/windows-lens-simulation.md) · [Profiles and provenance](docs/optical-profiles.md)
- Added a [lens simulation contributor guide](docs/optical-profiles.md#extending-the-lens-simulation) and a [project index](README.md#lens-simulation-resources-for-contributors).

## Windows Stills export (2026-12-01)

- **Render in tiles.** Toggle this at the bottom of the export-size menu to reduce GPU memory use. The setting is remembered and works independently of the selected output dimensions for single and batch exports.
- **GPU export recovery.** After a GPU error on a full-frame attempt, FLX resets the failed renderer and retries in tiles. A failed tiled attempt reports the error.

## Windows DNG fork on 2.2.0 (2026-11-26)

- LibRaw opens Unicode paths for linear DNGs and mosaic RAWs. The Windows
  build keeps both C and C++ enabled for the bundled JPEG XL decoder.

- **DxO PureRAW 6 import.** Open three-channel linear DNGs directly in Stills
  on Windows, including uncompressed files, lossless JPEG and High-Fidelity
  JPEG XL exports.
- **Fujifilm X-H2 colour and exposure.** For PureRAW 6 DNGs with the supported
  X-H2 colour calibration, FLX uses the same camera profile and base exposure
  as it does for the original RAF before applying the film and paper simulation.
- Updated the fork's application icon to the transparent 120 film-back camera.
