# Windows DNG fork changelog

## Windows Stills lens simulation test build (unreleased)

- **Real lenses.** The optical profile menu now lists real lenses from oldest to newest: Tessar 75 mm (1902), Sonnar 5 cm f/1.5 (1932), Nikkor-N 5 cm f/1.1 (1956), Varisoft Rokkor 85 mm f/2.8 (1978) and Zuiko Reflex 500 mm f/8 (1983) are ray-traced from their patent prescriptions. The STF 135 mm f/2.8 [T4.5] (1999) has its apodization fitted to its T4.5, and the Otus 55 mm f/1.4 (2013) is an idealized model because no prescription is public. Petzval, Trioplan and anamorphic remain as labelled look models after them. Each name ends with the year the lens came out, and the text under the menu says what it is known for. Edits that use an earlier profile keep it. Sources are listed in docs/optical-profiles.md.
- **Blur strength** for Custom Lens gives most of its track to low values: 1% sits at about a sixth of the slider and 18% at the middle, and it shows tenths of a percent, so subtle blur is easy to set. The value means the same as before, so edits look the same.
- **Lens character.** At the top of the Lens panel, an **Amount** slider and one gain per characteristic (0–200%, 100% = the real lens): **Bokeh**, **Off-axis aberrations** (coma, astigmatism, cat-eye and the swirl they produce), **Distortion** (scaled so the frame stays filled), **Lateral colour**, **Lens bloom**, **Colour cast** and **Vignetting**. Distortion and lateral colour come from the traced chief rays (the Nikkor-N has 4.3% barrel distortion in the corners, the Sonnar 2.1% pincushion). Lens bloom is veiling glare estimated from the reflections between the air-glass surfaces, so uncoated lenses of 1902 and 1932 glare more than multicoated ones; it happens before the light reaches the film and is separate from Bloom and Glow. A characteristic a profile has no data for is greyed out.
- **Diffraction and diffraction stars.** Two more characteristics. **Diffraction** spreads every point into the Airy pattern of the lens's iris, computed as the Fourier transform of its opening: larger at higher f-numbers (using the working f-number at the focus distance), on smaller formats and in red than in blue. It softens sharp areas too. **Diffraction stars** draws the spikes of a bladed iris around bright points: as many as the blades for an even count, twice as many for an odd count, weaker for rounded blades. The irises follow the production lenses where published: Sonnar 16 curved blades (1932–1934), Varisoft 8, STF 9 rounded, Otus 9 rounded; the Tessar and Nikkor-N are modelled round, and the Zuiko Reflex has no iris but diffracts around its central mirror. Sources are in each profile. Stars come from lights in focus; a blurred light spreads into its bokeh disc instead, and its stars fade as the disc grows. The highlight boost also brightens the lights that form stars, since a clipped lamp in a raw file is far dimmer than the real one. Stars reach up to a tenth of the half diagonal. Because a lamp is clipped in a raw file, its physical stars are faint, so Diffraction stars follows the picture: at 100% a small lamp's spikes stay visible out to a twentieth of the half diagonal, and 200% makes them about twice as long. The extra spike light stands for the light the raw clipped and comes from the boosted highlights only. **Physical diffraction stars** makes 100% the iris's physical strength instead. The preview reads fewer points; export and the 100% loupe read all.
- **Changing the lens keeps your settings.** Choosing another optical profile no longer resets Profile aperture, Profile focus distance, Pupil shading or Vignetting. The aperture keeps its place in the lens's range, in stops: wide open stays wide open, the smallest aperture stays the smallest, halfway stays halfway. The focus distance is kept within what the new lens can focus. Coming from Custom Lens, the profile starts at the photograph's aperture as before.
- **Preview and export quality for profiles.** Like Custom Lens, an optical profile now draws a lighter blur in the live preview: it reads every second ray (every fourth for 128-ray profiles), at a coarser prefilter. Export and the 100% loupe read every traced ray. The text under the profile menu says so.
- **Lens character in the preview.** Changing Distortion, Lateral colour, Lens bloom or Colour cast now redraws the preview at once; the film stage's cache used to keep the previous picture.
- **Lens Simulation in the README.** A separate section explains every step of the lens: the lens list with year, level of accuracy and what each is known for, how to add your own profiles, aperture and format rules, the focus area, the characteristics, highlight boost and the preview and export quality.
- **Follow the film format.** While Lens format is set to another format, a link under it returns to following the film format, like the link to the film's reference paper.

- **Profile aperture** starts at the same place in the profile lens's range as the photograph's f-number has in the camera lens's range, in stops (f/8 on an f/2.8–f/22 lens is halfway, so about f/18 on an 8x10 lens of f/4.5 to f/64). The camera lens's range comes from the raw file, so any lens that records it works; f/22 stands in for a missing smallest aperture, and without a range the photograph's own f-number is used. Without an f-number it opens at the widest aperture of the lens the profile represents. Applying a preset does the same instead of keeping the preset's aperture. Profile aperture moves in third stops (2.8, 3.2, 3.5, 4 ...) and reaches as far as lenses for the format usually stop down: f/16 on small formats, f/22 on 35 mm, f/32 on medium format and f/64 on 4x5 and larger. Every stop is equally wide on the slider, and the arrow keys move a third of a stop (Shift: a full stop). Beyond the profile's sampled f-numbers, the blur keeps the shape of the largest one and shrinks as 1/N.
- **Lens format** follows the film format under Film & Paper by default (35 mm, 120 as 6x9, or an instant film's frame). You can choose a format from 110 up to 8x10 inch, or the profile's own design format. The lens is scaled so the picture keeps its framing, so at the same f-number a larger format blurs more.
- With an optical profile the blur is physical by default: the lens, aperture, format and focus distance set it, limited to 12% of the long edge. **Blur strength** and **Maximum radius** move behind **Advanced blur controls**. Edits made before this change open in advanced mode on the profile's own format, so they look as before.
- The blur follows the photograph's focal length from its metadata. At the same f-number and distance, blur relative to the frame goes with the square of the focal length, so a 50 mm photograph is no longer blurred as if it were taken with the 135 mm the profile was designed for.
- Turning on **Advanced blur controls** or **Advanced highlight controls** no longer changes the picture: the first time, the sliders start at exactly what the simple mode did, and that is also their default, the value a reset returns to. After that, switching advanced mode off and on brings back the values you set; off always uses the simple, data-driven values. With a profile, Blur strength defaults to 100% and Maximum radius to 12%, which now reaches 12%. Pupil shading's default follows the profile.
- **Vignetting** darkens the frame toward the corners as the profile predicts at each aperture. It starts at 100% for a new profile choice and 0% for older edits. While Vignetting is on, Pupil shading no longer counts the pupil clipping a second time. Ultra-fast Vintage no longer starts at 85% Pupil shading.
- **Less halo** around the focus mask. The sharp subject is no longer gathered into the blurred surroundings, so bright edges stay clean. The preview draws bokeh with fewer samples for speed, and export and the 100% loupe use full quality. The bokeh radius now accounts for the soft edge. Help texts on the lens sliders are longer.
- The **Lens Simulation** panel is now called **Lens**: **Enable lens**, **Apply lens to**. The word simulation no longer appears in the app.
- **The lens in the export comment.** Exported pictures name the lens next to the film and paper, by its name alone: "lens: Soft Focus Portrait", or the Custom Lens preset. Switch it off under Settings, Comment in Exported Files, Lens.

## Windows Stills highlight boost (unreleased)

- **Highlight boost** is now one percentage slider, on at 100% for new lens edits. It adapts to each picture: the threshold follows the brightest 0.1% of the frame, only light at least two stops above the median is lifted, and the lift depends on how far those highlights stand above the median. At 100% the highlights are lifted to about three stops above the median, which matches DxO Analog Efex's Boost Highlights at 100% once the film and print contrast is taken into account. **Highlight boost follows film and paper** (off by default) scales that lift by how contrasty the chosen film, paper and Contrast print compared with Portra 400 on Endura at the reference grade, so bokeh highlights stand out about equally on every stock. The EV, threshold, knee and saturation controls move under **Advanced highlight controls**. Lens presets keep your highlight boost. Existing edits open in advanced mode and render as before.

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
