# Post-Analog Film Lab

Post-Analog Film Lab is a modified version for Windows of [FLX Film Lab](https://github.com/felixjablonka/flx-film-lab) by Felix Jablonka, based on FLX Film Lab 2.4.0. Up to version 2.3.0.1 it was called FLX Film Lab DNG. It adds the following to Windows Stills:

- **DxO PureRAW 6 import.** Open three-channel linear DNGs directly, including uncompressed, lossless JPEG and High-Fidelity JPEG XL files.
- **Tiled export.** **Render in tiles** is an on/off switch in the inspector's Output section and in Settings, Export. It renders Export and Export Selected in tiles, which uses less GPU memory, so a high-resolution print exports where a whole one would run out of it, at the cost of speed. The print is the same either way. It is one setting for the app, kept between pictures and launches, and presets and pasted settings do not change it.
- **Lens emulation.** The Lens panel shapes the light before it reaches the film: bokeh, highlight boost, diffraction, vignetting and the lens's other characteristics are computed in linear light. Choose one of [55 lenses](docs/lenses.md), from a Wollaston meniscus (1812) to the Otus (2013), most traced from their patents, a labelled look model, a procedural aperture, or import your own profile. Adjust focus and fall-off directly on the photo. A line under the lens gives its sharpness in focus. The traced lenses ship as prescriptions and are traced once on your computer by the app's C++ tracer ([why](#the-lens-tracer-in-c)). See [Lens Emulation](#lens-emulation).
- **Blur from a depth map (experimental).** *Sharp area from: Focus shape and depth map* lets a depth model's estimate of the scene set the blur outside the focus shape, so that what lies at the focus distance stays sharp and the rest blurs by its own distance. The estimate is often wrong at outlines and fine detail, and the blur shows it; the focus shape alone stays the default and the dependable way. It is in the app as groundwork for when depth estimation gets better, and off until turned on under *Settings > Lenses > Experimental*. See [Blur from a depth map](#blur-from-a-depth-map-experimental).
- **Round loupe.** The loupe magnifies the print as the window shows it, by the steps real loupes are made in (2x, 3x, 4x, 5x, 6x, 8x, 10x, 16x), or shows it at 100%. See [The loupe](#magnifications-windows).
- **Reset all settings.** Edit > Reset All Settings (Ctrl+Shift+R), or the link under the last inspector section, returns the picture on screen to how a new picture opens with the default film and paper. Undo brings everything back in one step.
- **7:6 crop.** A 7:6 proportion for 6×7 medium format is added, and crop proportions are named as they stand on the picture, so on an upright picture 5:4 reads 4:5.
- **Presets can keep the crop.** *Save crop* in Save Settings as Preset keeps the crop's proportions and its share of the frame, applied from the middle. Turns, mirroring and levelling stay with each picture. *Crop follows the picture's orientation* (on by default) stands a crop saved on a landscape picture upright on a portrait one (3:2 becomes 2:3). When it is off, the crop keeps the orientation it was saved with. Both are stored in the preset file beside the Mac's keys, and the Mac app ignores them.
- **Settings, Export.** This tab holds a default **Output colour space** that every picture gets whenever it gets settings (when it opens without settings of its own, from a preset, from pasted settings or with Reset All), Render in tiles, and the exported-file comment settings.

The rest of this README after the Lens Emulation section is the upstream FLX Film Lab README, with notes where the fork's Windows app differs. Where that text names FLX Film Lab in the window title, in the settings folder or in the metadata of an exported file, this app reads Post-Analog Film Lab. See the [fork changelog](CHANGELOG-FORK.md) for each change.

**For AI coding agents: jCodeMunch.** The repository ships with [jCodeMunch](https://github.com/jgravelle/jcodemunch-mcp), an MCP server that indexes the code by symbol (functions, classes, structs) with tree-sitter. An agent such as Claude Code can then look up and read just the function it needs instead of whole files, which saves tokens and time in a codebase this size. [`.mcp.json`](.mcp.json) starts it with `uvx jcodemunch-mcp`, and the GLSL compute shaders (`.comp`) and Metal shaders (`.metal`) are indexed as C++ so they are searchable too; [`.claude/settings.json`](.claude/settings.json) enables it for Claude Code sessions. It needs [uv](https://docs.astral.sh/uv/) on the machine and changes nothing about the app. jCodeMunch is free for non-commercial use; commercial use needs its own licence.

## Lens Emulation

The Lens panel shapes the light before it reaches the film. Blur, highlight boost, vignetting and the lens's other characteristics are computed in scene-linear light, ahead of exposure, development and print, so out-of-focus highlights and glare are developed by the film like any other light.

It is called emulation because a traced lens is not a filter that imitates a look. The app traces rays through the lens's own prescription from its patent (glass, curvatures, spacings, stop), and the blur and aberrations follow from that design at the chosen aperture and focus distance. Look models such as the Petzval, Trioplan and Anamorphic are not traced from a prescription and are labelled as artistic look models.

### Lenses in the base package

**[All 55 lenses](docs/lenses.md)** are listed with what each was made for and its patent. The *Optical profile* menu shows the base lenses below that suit the film's format, your favourites and the lenses used last; every lens is in the Lens Browser (last line of the menu).

Each name ends with the year the lens came out; the text under the menu opens with that year and says what the lens is known for. Real lenses come first, oldest to newest, then three look models. Sources and transcriptions are listed in [docs/optical-profiles.md](docs/optical-profiles.md#shipped-profiles).

| Lens | Level | Known for |
| --- | --- | --- |
| Tessar 75 mm (1902) | Ray-traced from the patent (US 721,240) | Paul Rudolph for Carl Zeiss, the "eagle eye": four elements in three groups, crisp and contrasty; one of the most copied designs of the 20th century. |
| Sonnar 5 cm f/1.5 (1932) | Ray-traced from the patent (US 1,975,678) | Ludwig Bertele for the Contax: one of the fastest lenses of its day with few glass-air surfaces; high contrast, gentle fall-off from focus, some field curvature wide open. |
| Nikkor-N 5 cm f/1.1 (1956) | Ray-traced from the patent (US 2,828,671) | Saburo Murakami for Nikon S rangefinders: a glowing, low-contrast look wide open, strong cat's-eye highlights and dark corners at f/1.1. |
| Varisoft Rokkor 85 mm f/2.8 (1978) | Ray-traced from the patent (US 4,124,276) at four soft-focus ring positions (Soft focus slider) | Minolta: a soft-focus ring widens one air space and adds spherical aberration, so a sharp core sits inside a glow. |
| Zuiko Reflex 500 mm f/8 (1983) | Ray-traced from the patent (US 4,188,091), with mirrors | Olympus: a compact mirror telephoto with doughnut-shaped highlights from the secondary mirror. |
| STF 135 mm f/2.8 [T4.5] (1999) | Fitted: ideal pupil with an apodization filter fitted to f/2.8 and T4.5 | Minolta: highlights fade smoothly at the rim instead of ending in a hard edge. |
| Otus 55 mm f/1.4 (2013) | Idealized: no prescription is public | Carl Zeiss: apochromatic and sharp to the corners wide open, with neutral, evenly lit bokeh. |
| Petzval portrait look | Artistic look model | Swirling background blur, based on Petzval's portrait lens of 1840. |
| Trioplan soap-bubble look | Artistic look model | A bright rim around a filled disc, based on the Meyer-Optik Trioplan. |
| Anamorphic 2x look | Artistic look model | Vertical oval highlights, based on 2x anamorphic cinema lenses. |

A patent example is the designer's published version of the lens; the production lens may differ in glass, spacing or coatings. No laboratory measurements of production lenses are included. The Sonnar, Nikkor-N, Varisoft and Zuiko Reflex are sampled at 7 field positions, 9 defocus values and 3 focus distances, at 5 to 6 apertures (the mirror lens at its one), with 128 rays per wavelength at each point and three wavelengths. The Tessar, the first lens traced, keeps a coarser table: 3 field positions, 5 defocus values, 2 focus distances, 3 apertures and 64 rays.

**Adding your own lenses.** **Import lens profile…** under the menu adds any `.flxpsf` file; it is stored by its checksum and listed with the built-in lenses. A profile is generated from a prescription with [tools/optics/generate.py](tools/optics/generate.py) (Python standard library only) or its C++ twin `flxlens-trace`, which write the same bytes (see [The lens tracer in C++](#the-lens-tracer-in-c)): add the surface table to [designs.json](tools/optics/designs.json) and run the generator. The traced built-in lenses ship as these prescriptions and FLX traces each once on your computer, after an install or update, showing its progress in the Lens panel. Measured or simulated raster PSFs can be packed with `pack_raster.py`. The file format is described in [docs/optical-profiles.md](docs/optical-profiles.md#file-format-and-import). Edits that use an earlier built-in profile keep it.

### Aperture, focus and format

- **Profile aperture** starts at the same place in the profile lens's range as the photograph's f-number has in the camera lens's range, measured in stops.
  - Wide open stays wide open, and the smallest aperture stays the smallest. For example, f/8 on an f/2.8–f/22 lens sits halfway, so an 8x10 lens of f/4.5–f/64 starts at approx. f/18.
  - The camera lens's range at the focal length used comes from the raw file (LibRaw's lens data and maker notes), so the app needs no lens list.
  - Where the file gives no smallest aperture, f/22 stands in. Where it gives no range at all, the profile starts at the photograph's own f-number, rounded to the nearest third stop. Where it gives no f-number, the lens opens wide.
  - Applying a preset does the same, so a preset does not carry its own aperture to another photograph.
  - It moves in third stops (2.8, 3.2, 3.5, 4 ...) down to where lenses for the format usually stop: f/16 below 35 mm, f/22 on 35 mm, f/32 on medium format, f/64 on 4x5 inch and larger.
  - Beyond the f-numbers sampled in the profile, the blur keeps the shape of the largest one and shrinks as 1/N. A fixed-aperture lens such as the mirror lens stays fixed.
- Under the lens description a line gives its **sharpness in focus**, averaged over the whole picture. It shows the verdict and MTF50 in line pairs per picture height, with smaller lines under it for the centre, halfway and corner values, the value in lp/mm on this format, the photograph's pixel limit and how far to trust the estimate. With **Apply lens to** on *Outside the focus area* it reads *Sharpness: as photographed*. See [Sharpness of the lens in focus](#sharpness-of-the-lens-in-focus).
- Under each lens characteristic a line gives its physical value for the chosen lens at the current settings (for example the Airy disc in µm, or the share of light in veiling glare), so a characteristic the lens barely has is not mistaken for a control that does nothing.
- **Soft focus** (lenses with a soft-focus ring, such as the Varisoft) turns the ring. It sits right under the lens description, in a box marked "Only on this lens".
  - 0% is the sharp position and 100% the softest. One widened air space adds spherical aberration, so a glow surrounds a sharp core.
  - The glow is strongest wide open and nearly gone from f/5.6.
  - 0, 33, 67 and 100% are the ring at 0, 1, 2 and 3. Each position is traced from the patent and refocused as the lens does; between them the app interpolates. Edits from before this slider keep the softest position.
- **Profile focus distance** sets where the lens is focused, from its close focus. Switching lenses keeps its place in the lens's focus range (on a log scale), like the aperture. Every traced lens is focused, for the chosen aperture, on the plane where the centre of the picture is sharpest, as when focusing at the taking aperture, so the sharp area of the focus mask is the sharpest part of the picture. Sharpest means the highest MTF50 of the luminance, the figure of the sharpness line. The soft positions of the Varisoft are focused on the sharp core of the spot instead, because their softness is a glow around that core.
- **Background / foreground** places the blur outside the sharp region. Negative values put it behind the subject, positive in front. The default, −0.5, is a background at twice the focus distance; −1 is at infinity.
- **Lens format** follows the film format under Film & Paper by default (35 mm, 120 as 6x9, or an instant film's frame). Any format from 110 (17 x 13 mm) to 8x10 inch can be chosen, or the profile's own design format. The lens is scaled so the picture keeps its framing, so at the same f-number a larger format blurs more. After you choose another format, the link **Follow the film format** under the menu switches back to the film's format, as **Use this film's reference paper** does for the paper.
- **Lens for this film** (top of the *Optical profile* menu) picks a lens for the film once: one made for its format (for a glass plate its Plate format) and, for a film with a year such as the 1922 plates, of that year or earlier. Real lens data comes first, then a lens of about normal angle of view, then the newest. The focus distance and f-number stay as set where the new lens has them. The lens is never changed by itself: when the film or its format changes and the lens no longer fits, a yellow note under it says why (the lens still works as set), with a link to one that does. The menu's first group, *For this film*, lists the lenses that fit.
- **Physical blur.** With a profile, the lens, aperture, format, focus distance and the photograph's focal length from its metadata set the blur size. At the same f-number and distance, blur relative to the frame grows with the square of the focal length. It is limited to 12% of the long edge. **Advanced blur controls** expose Blur strength and Maximum radius.

### Focus area

The sharp area is an ellipse or a band drawn on the photo, with a fall-off to full blur. **Focus radius** sets its size as a share of the short edge (up to 400%, past the corners). **Focus fall-off** under it sets the distance to full blur as a share of the radius (up to 1000%). With the outer outline beyond the frame the edges get only part of the blur. **Background / foreground** sets where the blur lies. It skips the band between -0.1 and 0.1, because at zero the background would lie at the focus distance and nothing would blur. A lens with spherical aberration can draw a tighter spot a little to one side of focus than in focus (the Sonnar wide open toward the foreground); FLX never lets the blur shrink away from the focus, so the transition is never sharper than the sharp area.

With a profile, **Apply lens to** chooses what the lens touches:

- **Entire image** (the default) keeps the mask for where the blur goes, and also gives the sharp area the lens's in-focus point spread from the trace: its sharpness or softness, such as the Varisoft's glow, without blurring what should be sharp. The lens's other characteristics apply to the whole frame: diffraction and its stars, distortion, lateral colour, lens bloom, colour cast and vignetting.
- **Outside the focus area** (formerly *Bokeh only*) leaves everything inside the focus radius exactly as it was and applies the lens around it. That covers the blur and, with a profile, the lens's characteristics (distortion, lateral colour, diffraction and its stars, lens bloom, colour cast, vignetting, pupil shading), which fade in over the fall-off. Distortion fades in as a displacement, so the surroundings bend smoothly away from the untouched sharp area without a double image. The stars' extra light comes from lamps in focus, which lie in the sharp area, so this mode draws only the iris's physical spikes around blurred lights.

With Entire image, turning **Out-of-focus blur** off adds no blur. The whole frame gets the lens's in-focus rendering and its other characteristics, and the photograph's own background blur stays as photographed. Background / foreground and Bokeh do nothing then and are greyed out. The Custom Lens has the same switch, and with it off the Custom Lens keeps only what it does in focus. Spherical aberration then softens the sharp picture with a faint halo (approx. 0.4% of the long edge), Optical diffusion spreads a glow around it (up to 1.5% of the long edge), and its Vignetting darkens the corners (one stop at 100%, on the cos^4 law's course; it also applies with the blur on). The blur's own sliders are greyed out until it is turned on again.

The Custom Lens has no in-focus rendering: it always blurs outside the focus mask.

**Lock fall-off to focus shape**, a padlock (closed by default), makes the outer outline the focus shape grown by Focus fall-off. With the padlock open, the fall-off has its own **Fall-off shape** (ellipse or band), aspect ratio and rotation, so a round sharp area can fade out in an oval. Along each line from the focus centre the blur grows from the focus outline to the outer one; where the outer outline lies inside the focus shape the blur is full at once. The outer outline is then dashed, and its dots resize and turn it on their own.

On the photo, dragging the centre moves the shape, dragging an outline scales it, and dragging a dot along the outline turns it (dragged toward or away from the centre, the dot stretches that axis). The turn starts only after the pointer has moved 20 pixels along the outline, so a resize that wanders sideways does not turn the shape; Shift snaps to 15°.
 Light from the sharp subject is kept out of the blur gathered around it, so bright edges do not leave a halo in the background.

### Blur from a depth map (experimental)

**This part is experimental.** The depth map is a model's estimate of the scene from the one picture, and it is often imperfect: outlines lie a few pixels off, thin and fine things (twigs, hair, fences, things behind glass) are merged with what lies behind them, and the blur then shows hard or stepped edges, bands or patches that the focus shape alone does not have. It also renders more slowly. It is built as groundwork for when depth estimation is better; for a picture that has to be right, use the focus shape, which stays the default.

It is hidden until **Lens blur from a depth map** is turned on under *Settings > Lenses > Experimental*. While it is off, the Lens panel offers neither *Sharp area from* nor the model's download, no depth map is made, and a picture set to use its depth map renders with the focus shape alone; its setting is kept for when the switch is on again. For a test run the command line's `--experimental-depth` turns it on, and so does the test switch `FLX_DEPTH_DIR`.

**Sharp area from**, above Focus radius, chooses what sets the sharp area:

- **Focus shape** (the default) uses the shape drawn on the photo, as described above.
- With **Focus shape and depth map (experimental)**, the picture stays sharp inside the focus shape as before. Outside it the depth map sets the blur. What lies at the distance of the focus point (the shape's centre dot) stays sharp, and everything else blurs by how far in front of or behind that distance it lies, each with the lens's own spot for that side and distance. Over Focus fall-off the blur grows from none to what the depth gives. A shape drawn around the subject keeps all of it sharp where the map is wrong, and a small Focus radius leaves the blur to the depth alone. Background / foreground is not shown, because the map says what lies behind and in front.

Under it, while the depth map sets the blur:

- **Focus depth** (0 to 100%) keeps everything within that distance of the focus fully sharp, for a subject that is deep itself. Higher values keep more in front of and behind the focus sharp; the far background does not change.
- **Depth range** (10 to 400%) sets how much the scene's depth counts. At 100% the blur is the lens's own for the distances the map gives; lower values blur what lies in front of and behind the focus less, higher values more.
- **Show focus map** (also *View > Focus Map*, **F**) shows what the lens keeps sharp before any blur is drawn. The picture turns grey, with blue behind the focus and orange in front of it. It is the quickest way to see where the map is wrong.

The map is made the first time a picture asks for it and kept. The depth model (MoGe-2, MIT licence, 1.3 GB) is an optional download offered in the Lens panel; it runs on this computer's graphics card and no picture leaves the computer. Where the map gives distances in metres the focus distance is the scene's own and Profile focus distance is not shown; a picture through a long lens (from 200 mm in 35 mm terms) gets a map without metres, and Profile focus distance sets the distance. *Make the depth map again* makes the map anew after an update.

The blur is drawn in depth slices, from the nearest to the furthest, each blurred on its own. There are known limits. Content hidden behind a blurred foreground has to be made up. Each pixel has one depth, so hair and other half-transparent edges cannot be right. A very large blur (limited by *Maximum radius*) is slow and can show steps at outlines.

### Lens character

At the top of the panel are **Amount** and one gain per characteristic, each from 0 to 200%. 100% is the lens as traced, 0% turns the characteristic off and 200% doubles it. Amount multiplies every gain.

- **Bokeh**: the size of the out-of-focus blur.
- **Off-axis aberrations**: how much the blur changes toward the corners (coma, astigmatism, cat's-eye clipping and the swirl they produce). 0% gives the whole frame the centre's blur.
- **Distortion**: barrel or pincushion distortion from the traced chief rays, for example −4.3% in the corners of the Nikkor-N and +2.1% for the Sonnar. The picture is scaled so the frame stays filled.
- **Lateral colour**: red and blue shifted against green toward the corners, from the chief rays at each wavelength.
- **Lens bloom**: veiling glare from reflections between the lens's air-glass surfaces, estimated per surface from its coating generation.
  - Approx. 4–5% for the uncoated Tessar and Sonnar, 1.5% for the single-coated Nikkor-N, 0.1–0.3% for multicoated lenses.
  - One half lifts the whole frame by its mean light; the other spreads around bright areas.
  - It happens before the film and is separate from Bloom and Glow, which act on the print.
- **Softness in focus**: the blur the lens's aberrations give a point in focus, from the trace: a fast lens's glow wide open, a soft-focus lens's halo. 0% keeps the photograph's own detail and micro-contrast in the sharp area while the other characteristics stay. It applies with Entire image only.
- **Diffraction**: every point spreads into the Airy pattern of the lens's iris, computed as the Fourier transform of its opening.
  - It grows with the working f-number at the focus distance and with the wavelength, and shrinks relative to the frame on larger formats.
  - Example: on 35 mm at f/22 the Airy disc is approx. 30 µm across; on 4x5 at f/64 approx. 86 µm, which is relatively smaller.
  - It softens sharp areas too.
  - The slider is progressive (its value squared), so the low half is fine-grained; 0% keeps the original detail.
- **Diffraction stars**: the spikes that straight iris blades diffract around bright points. They are off by default, and a switch turns them on, with **Strength** and **Threshold** under it. They add light around every lamp in focus, which a soft lens or a strong Highlight boost can make too bright. How the lamps' light is estimated is described in [Diffraction stars in detail](#diffraction-stars-in-detail).
- **Colour cast**: the transmission per colour of uncoated glass, which passes slightly more red than blue.
- **Vignetting**: the corner falloff the lens predicts at this aperture and distance, from its pupil clipping and the cos⁴ law. **Pupil shading** adds only the light loss beyond it.

A characteristic a profile has no data for is greyed out.

### Sharpness of the lens in focus

The focus area is meant to be sharp, and how sharp it is belongs to the lens's character. An Otus renders it crisply, and a Varisoft at its softest ring setting puts a glow around it. The line under the lens description estimates how sharp this lens draws what is in focus at the current aperture and soft-focus position. The estimate combines the lens's aberrations with the diffraction of its iris (their MTFs multiply). Film and grain are not part of it.

**What the number means.** MTF50 is the finest pattern of lines that the lens still renders at half its contrast. The line gives it in line pairs per picture height (lp/ph), which is the number of such line pairs that fit along the short side of the picture. This unit compares pictures across formats, because a screen or a print shows the whole picture at one size whatever format it was taken on. A smaller line gives the same value in line pairs per mm (lp/mm) on the chosen format, which compares lenses on one format.

**Where it is measured.** A lens is sharpest near the centre and softer toward the corners, and many old lenses lose most of their sharpness there. The verdict therefore uses the average of MTF50 over the whole picture area. The line under it gives the values at the centre, halfway to the corners and in the corners. With Off-axis aberrations at 0% the whole frame has the centre's value.

**What counts as sharp.** The bands apply to the average over the picture, and they are the same for every format.

| Line pairs per picture height | lp/mm on 35 mm | Verdict | Print height that still looks crisp at 25 cm |
| --- | --- | --- | --- |
| under 500 | under 21 | Soft. The softness is visible on a screen and in a small print. | under 10 cm |
| 500 – 1,000 | 21 – 42 | Moderately sharp. The picture is slightly soft on a 4K screen and visibly soft in an A4 print at reading distance. | 10 – 20 cm |
| 1,000 – 1,500 | 42 – 63 | Sharp. The lens causes no visible loss of sharpness on a 4K screen and at most a slight loss in an A4 print at 25 cm. | 20 – 30 cm, A4 to A3 |
| over 1,500 | over 63 | Very sharp. A difference shows only at 100% zoom or in a print larger than A3 that is seen from close by. | over 30 cm |

These bands are a rule of thumb, not a standard. They follow from weighting the lens's contrast at each level of detail with the eye's sensitivity to that detail, which peaks at approx. 4 cycles per degree (the acutance measure of IEEE CPIQ). By that measure a lens causes no visible loss of sharpness on a 27 inch 4K screen at 60 cm from approx. 750 to 1,200 lp/ph, depending on the shape of its MTF curve. In an A4 print at 25 cm that point lies at approx. 1,100 to 1,750 lp/ph. The last column divides the value by 5 lp/mm, which is approximately the detail that a print needs to look crisp at 25 cm.

For comparison, a good modern lens reaches approx. 60–90 lp/mm at the centre at f/5.6 on 35 mm, and old lenses wide open are often well below that.

**What it depends on.**
- *Aberrations.* Lens format scales the whole lens with the frame, so the traced spot keeps its size relative to the picture. The value in lp/mm falls on a larger format, and the value in lp/ph stays the same. Stopping down usually reduces aberrations, and the soft-focus ring adds them.
- *Diffraction.* It counts with Entire image and Diffraction on, and it depends only on the f-number and the wavelength. The Airy disc, 2.44·λ·N across, is as many µm wide on 8x10 as on 35 mm, so relative to the picture it is far smaller on a large format. At the centre, f/64 on 8x10 gives approx. 2,100 lp/ph, which is the same as f/8 on 35 mm. A large-format lens that is stopped down is therefore always above 1,500 lp/ph at the centre, and its verdict depends on how well it holds up toward the corners.
- *The photograph's pixels.* The lens is drawn onto a photograph that has a limit of its own. A sensor records at most one line pair per two pixels (the Nyquist limit), which is half its pixel height in lp/ph. That is 2,000 lp/ph for a 24 MP sensor (4,000 px high) and 2,750 lp/ph for 45 MP (5,500 px high). Each pixel also averages the light over its own width, which lowers contrast as sinc(π·ν·p) for pixel pitch p. A small line gives the limit, and the value of the lens and the pixels together at the centre. That value is a ceiling, because the lens that took the photograph, an anti-aliasing filter and demosaicing lower it further.

**An aperture the lens never had.** Profile aperture runs as far as lenses for the format usually stop down, which can be further than the stops of the lens itself. The Chevalier landscape lens of 1839, for example, had one fixed stop of approx. f/14. Where the stops of the lens itself are recorded, a note under Profile aperture says so when the chosen aperture is smaller than the lens had.

**How it is computed.** The first line gives the verdict from the table above and the average of MTF50 over the picture in lp/ph (for example *Estimated sharpness: soft*, with the value at the right, where a slider shows its value). The MTF of the lens is MTF_aberrations · MTF_diffraction. The aberration part comes from the traced in-focus spot, averaged over eight directions, with the red, green and blue spots weighted as luminance (0.21, 0.72 and 0.07). MTF50 is taken at each traced field position and averaged over the area of the picture. A traced lens is focused, at each aperture, on the plane where this MTF50 is highest at the centre of the picture. The smaller lines under it give the centre, halfway and corner values with the f-number and whether diffraction is included, the average in lp/mm on the chosen format, the photograph's pixel limit, and how far to trust the number. Hovering explains MTF50, lp/ph and the bands. With **Apply lens to** on *Outside the focus area* the sharp area keeps the photograph's own sharpness, so the first line reads *Sharpness: as photographed*, and the lens's value is named as what *Entire image* would give.

**How far to trust it.** The last small line says so itself:
- Patent lenses: an estimate from the patent design, with ideal glass and perfect assembly. Production lenses are usually softer; the absolute value may be off by roughly 20–30%, but comparisons between lenses and apertures hold.
- Reconstructions (the Wollaston meniscus and the Chevalier landscape lens): an estimate from the known form of the lens, because no prescription survives. The lens as it was made was probably softer.
- Otus: an idealized model, since no prescription is public.
- Petzval, Trioplan and Anamorphic: look models, not real lenses' values.
- A model that draws what is in focus without blur of its own (the look models, and idealized designs such as the Otus) has no lens sharpness to estimate: the line reads *Estimated sharpness: not modelled*, and the line under it says that only diffraction softens it there and that a real lens of that kind is softer.
- Diffraction is exact physics. The sensor's pixel and Nyquist limits are exact, but demosaicing is not counted.

### Diffraction stars in detail

**Spikes.**
- There are as many spikes as blades for an even count and twice as many for an odd count, and they are weaker for rounded blades.
- Rounded blades are cut to an arc that makes the opening about round two stops below the widest aperture. Closed further, the opening shrinks while the arc stays, so the sides straighten: the curvature falls as `curvature · min(1, 2 · N_widest / N)`. The Otus (9 rounded blades, f/1.4) is round to f/2.8 and nearly a straight-sided nonagon at f/22, where it draws clear stars.
- A lamp's extra light (below) is drawn from the middle of its clipped core, a few pixels across, not from the whole core. The core is as wide as the camera lens's halo made it at the clipping level; the lamp itself is far smaller. Spikes drawn from the whole core were as wide as the core and about π R / 2 times fainter.
- Blade counts follow the production lenses where published: Sonnar 16 curved, Varisoft 8, STF and Otus 9 rounded. The Tessar and Nikkor-N are modelled round; the Zuiko Reflex has no iris but diffracts around its central mirror.
- Each spike is read at points at most 0.11% of the half diagonal apart, so it stays a thin line however far it reaches.

**How much light a lamp had.** A lamp is clipped in a raw file, so its recorded light is far less than it was. At 100% the spikes carry the light each lamp really had, estimated from its clipped radius R (in pixels):

```
halo around a lamp:      g(r) = c / r²            (per pixel)
clipping edge:           E · g(R) = 1
lamp's light:            E = R² / c               = 1/(π c) × what its clipped area recorded
```

c follows the photograph's own lens and aperture (N the f-number, N_open the camera lens's widest aperture from the raw file, p the pixel pitch, λ = 550 nm):

```
c = 0.015 · (N_open / N)^1.5      near halo of aberrations: 15% wide open, approx. 0.6× per stop closed down
  + (λ N / p) / (π³ R)            the camera lens's own diffraction tail, for small lamps at small apertures
  + 3.5·10⁻⁴                      far veiling glare (Imatest: 0.3–0.6%)
```

- Without an f-number in the photograph's metadata, c = 0.015. All of these values are estimates, not measurements of the camera lens.
- Mist, snow or a dirty lens widen the halo. That matters because a wider halo clips a larger area around the same lamp, so R grows and E = R²/c would overestimate the lamp: a street lamp in fog would get far brighter stars than the same lamp on a clear night. To correct for it, the halo is measured at 2R: a clean 1/r² halo is a quarter of the clipping level there. Where it is h instead, with h above a quarter, c becomes c · 4h, which lowers the estimate by the same factor the halo widened.
- The spikes' share of the light is the Fourier transform of the iris, which Lendermann et al. (2018) validated against photographs of a real 7-blade iris.

**Large clipped areas.** The estimate holds for a lamp: a small source the raw clips out to its halo. A lit wall, a window or a white sky is clipped by its own picture and is only a few times the clipping level, yet every clipped pixel of it would get a lamp's 20–40×, laid flat over its inside, which brightens a large light and draws no star. So a clipped area keeps the full extra light up to a lamp's size, a radius of 1% of the diagonal; beyond it the extra light falls with the area, (1% / R)², and well inside a large area it is none. The size is read from the whole frame once, so the loupe and the export agree: the frame's light against its peak, averaged to approx. 256 pixels on the long side; the cores above Threshold blurred with a Gaussian of 3% of the diagonal give the clipped share s around each point, and −ln(1 − s) the area there (`lampAreaWeights` in LensSimulation.h). Halation's Lamp light uses the same rule. Known limits: a single small window keeps a lamp's star; a strongly blown lamp larger than 1% of the diagonal gets the star of a 1% lamp; lamps within 3% of each other share one allowance.

**Upper bound.** The estimate is capped at a lamp of 50,000 cd/m². The photograph's f-number, shutter time t and ISO give the scene luminance at which the sensor clips (ISO 12232's saturation-based speed):

```
L_clip = 78 · N² / (0.65 · t · ISO)   cd/m²
```

The lamp's luminance over L_clip is how much more light it had; the Highlight boost's share is taken off. Extra dynamic range lies below the clipping point, so this is the same on every camera. The slider's help names the number of stops for the photograph.

**Which pixels count as lamps.**
- Only the clipped cores count. These are pixels near the frame's brightest (the peak is the brightest 0.001% of the unblurred scene), found at full resolution before the blur. The glow around a lamp in mist or snow adds none.
- **Threshold** (10–95%, 50% by default) sets where that starts: a pixel's lamp weight rises smoothly from T to T + 0.8·(1 − T) of the peak. Lower values give stars to reflections and lit windows too; the iris's own physical spikes do not depend on it.

**Out of focus.** A light out of focus draws its stars blurred by its own bokeh disc, as through a real stopped-down lens. The extra core light goes to lamps in focus only: a defocused lamp's bokeh shows the boosted raw light without the clipped part, so its stars carry none either, or they would outshine the disc they come from.

**Soft lenses.** A lens that spreads light in focus (the Varisoft at a high Soft focus, an aberrated design wide open) spreads a lamp's light and its stars too. The extra light is drawn sharp, so only the share of the lens's in-focus spot that stays within the core (two pixels or the Airy core) carries it; the rest would have glowed. Before this change, a soft Varisoft drew bright sharp star roots on a dimmed glow.

**Other modes.**
- Without exposure metadata the stars are scaled to stay visible out to a two-hundredth of the half diagonal.
- Edits saved before the switch keep the stars their slider drew.

**Sources.**
- Research doc "Diffraction stars: physical data and model for FLX"
- DOE (2020), KIT, Imatest
- Talvala et al. (2007), Spencer et al. (1995), Hullin et al. (2011), Lendermann et al. (2018)

### Highlight boost

Before the lens spreads the light, highlights can be lifted so that small light sources form bright discs, as they do on film.

**Why it is needed.** A digital sensor clips: every pixel brighter than its saturation point is recorded at the same value. A lamp, a sun reflection or a specular highlight was often many stops brighter than that in the real scene. Film has no hard ceiling: its long shoulder keeps separating those lights, and halation and lens blur spread their full energy. A clipped raw pixel holds only a fraction of that energy, so without a boost a blurred lamp becomes a dull grey disc and the film's shoulder never sees the light it would have received. Highlight boost estimates the missing light and adds it back in scene-linear light, before the lens, so blur, halation and the film's response work with it.

**An estimate, not a measurement.** Once a pixel has clipped, its true brightness cannot be read from the raw file. The boost therefore follows a reasoned rule based on the picture's own brightness distribution instead of a measured value. Higher percentages assume the clipped lights were brighter; lower percentages stay closer to what the sensor recorded; 0% leaves the raw data unchanged.

- **Highlight boost** is one percentage (0–400%, 0% by default) that adapts to the photo.
- **Threshold** (10–95%, 50% by default, indented under it, as for the stars and the lamp light) sets where the boost begins, as a share of the level where the brightest 0.1% of the frame begins: 50% is one stop below it, 25% two stops. It never comes closer than 2.5 stops to the median, with a soft knee of one stop. Only light that clearly stands out is lifted, so a flat frame or a night sky stays as it is while its lamps are raised.
- **Not in the focus area.** The boost stands for clipped light where the lens spreads it, in the blur. The focus area keeps its highlights as recorded, and the boost grows with the blur: none at the edge of the focus area, all of it where the blur is full; with a profile also with **Bokeh** up to 100%. A lens with a glow of its own in focus (Entire image with a soft lens) would otherwise spread boosted lamps through its sharp area.
- At 100% those highlights are lifted until they stand approx. three stops above the median (lift at least 0.25, at most 3 stops). A frame whose highlights already stand far above the median gets only the minimum lift. Other percentages scale the lift, up to 4 stops.
- **Highlight boost follows film and paper** (off by default) corrects the lift for how contrasty the chosen film, paper and grade print compared with Portra 400 on Endura: the lift is lowered by log₂ of that contrast ratio (a print twice as contrasty gets one stop less), so highlights stand out about equally on every stock.
- **Advanced highlight controls** expose the boost in EV, threshold, knee and saturation.

### Lens only

**Lens only, no film or paper**, under Enable lens, renders the picture through the lens as **Original** (\\) shows it: a raw file with Apple's rendering, a TIFF or other rendered file (the usual case, for example from another raw developer) as it is. Film, paper, grain, halation, Bloom, Glow and the curves are left out; Exposure and the crop still apply. The export file and its comment then name only the lens.

### Custom Lens

Without a profile, **Custom Lens** draws a procedural aperture: round or polygonal with blade count, curvature and rotation, edge and centre brightness, edge softness, aspect ratio, cat's-eye, swirl, field curvature, spherical aberration and diffusion, with presets.

### Preview and export quality

While editing, the preview uses lighter calculations: Custom Lens uses 192 rays per pixel with softer bokeh edges, and a profile reads every second or fourth traced ray. Export and the 100% loupe use full quality: 1,536 rays for Custom Lens and every traced ray for a profile. Diffraction reads fewer points in the preview as well. Bokeh edges are therefore crisper in the export than in the preview.

### Lamps, thresholds and halation

A lamp in a raw file is clipped: its recorded light stops at the sensor's white, while the real lamp was often hundreds of times brighter. Two effects need that missing light, and both estimate it the same way.

**Diffraction stars** take it in the lens, before the film; see [Diffraction stars in detail](#diffraction-stars-in-detail).

**Halation** (Film Character) is the film's own: light passes through the emulsion, reflects off the base and comes back as a red glow.
- Strength and spread per stock come from spektrafilm: for example 1.5% red and 65 µm for Portra 400, 8% for Superia and Gold.
- Applied to the recorded, clipped light of a small lamp, that amounts to a fraction of a percent of white. That is why halation used to be invisible around lamps, even at 4.00.
- Halation now spreads each lamp's estimated light. A clipped core pixel is raised to

  ```
  lamp light = 1/(π c) × peak        (c as for the stars, with R = 0.05% of the frame's diagonal)
  ```

  approx. 21× at f/2 or without metadata, approx. 37× at f/8 where diffraction joins in.
- Only the light the halation spreads is raised; the exposure itself stays what the raw recorded. A pixel the Highlight boost already lifted keeps what it has, so no light is counted twice.
- Indented under Halation are **Lamp light** (0–200%, where 100% is the estimate and 0% is only the recorded light) and **Threshold** (as for the stars). Clipped areas larger than a lamp (radius approx. 1% of the diagonal), such as a lit wall or a white sky, get less of the estimate the larger they are: they are clipped by their own picture, not by a lamp's halo, and are only a few times the clipping level.
- It works with the lens off.

**Order in the pipeline.**
1. Lens, in scene-linear light: Highlight boost, blur, diffraction and stars, distortion, lateral colour, lens bloom, colour cast, vignetting.
2. Film: exposure, then scatter and halation (with the lamp light) on the linear irradiance, then the characteristic curve, development, DIR couplers and grain.
3. Print: the print itself, Viewing glare, Bloom and Glow.

The thresholds compare against the scene's own peak, so nothing later in the chain changes which pixels count as lamps.

### How the lens is calculated

**Profiles.**
- A profile (`.flxpsf`) is a table of point spreads: for each soft-focus position, focus distance, aperture, field position and defocus value, the landing points of up to 128 traced rays per wavelength (656, 588 and 486 nm), with their weights.
- The generator traces real rays through the patent's surfaces: spheres, aspheres and mirrors, real ray aiming to the stop, clear diameters from the stop's marginal ray. It focuses each aperture on the plane where the centre of the picture is sharpest (the highest MTF50 of the luminance with diffraction), and records chief rays for distortion and lateral colour.
- The renderer interpolates between the nearest table entries and draws each ray as a tap of the blur, prefiltered by the distance to its nearest neighbouring ray, so a tight core stays sharp and a sparse rim does not break into dots.

**Blur size.**

```
blur radius = spread per diagonal (profile) × picture diagonal (px) × scale

scale = (fitted diagonal of chosen format / fitted diagonal of design format)
      × (photo focal length / design focal length)²        both in 35 mm terms
      × N_max / N                                          only above the largest sampled f-number
```

- The radius is capped at 12% of the long edge.
- The in-focus rendering scales only with the focal-length ratio, not with the format, so a lens on 8x10 does not blur the sharp area.

**Formats and apertures.**

| Format | Size (mm) | Smallest aperture offered |
| --- | --- | --- |
| 110 | 17 × 13 | f/16 |
| Half frame | 24 × 18 | f/16 |
| 35 mm | 36 × 24 | f/22 |
| 6x4.5, 6x6, 6x7, 6x9 | 56 × 41.5 to 84 × 56 | f/32 |
| 4x5 inch | 120 × 96 | f/64 |
| 5x7 inch | 170 × 120 | f/64 |
| 8x10 inch | 245 × 195 | f/64 |

The limit is set by the format's diagonal (under 35 mm, under 60 mm, under 120 mm, beyond) and is never below the profile's own sampled range. Apertures move in third stops.

**Relative aperture.** With the camera lens's range [N_wide, N_small] at the focal length used (from the raw file; f/22 when the smallest is unknown):

```
t   = log(N / N_wide) / log(N_small / N_wide)                 place of the photo's f-number, 0..1
N_p = N_p,wide · (N_p,limit / N_p,wide)^t                     rounded to the nearest third stop
```

Switching profiles and applying presets keep t.

**Relative focus distance.** Switching profiles keeps u within each lens's focus range, so close focus stays close focus:

```
u = log(d / d_min) / log(d_max / d_min)
```

**Soft focus.** The Varisoft is traced at four air spaces of its ring: 2.44, 4.36, 6.27 and 8.19 mm (the end positions from the patent, the two between evenly spaced), at 0, 33, 67 and 100%. Between them the point spreads are interpolated.

**Diffraction.** The Airy pattern and the blade spikes are the Fourier transform of the iris (blade count and curvature from the production lens), scaled by wavelength and format:

```
working f-number  N_w = N · (1 + magnification)
Airy disc         Ø = 2.44 · λ · N_w
```

**Vignetting.** RI is the traced transmission at each field position relative to the axis, times cos⁴ of the field angle:

```
gain = RI^(Vignetting / 100)
```

**Lens bloom.** Veiling glare from reflectance products over pairs of air-glass surfaces, per coating generation:

```
glare = Σ R_i · R_j        one half lifts the frame by its mean light, the other spreads over a disc of approx. 6% of the diagonal
```

**Preview and export match.** The preview judges ray spacing and prefilter widths in full-resolution pixels, so it shows the same blur as the export, only with fewer rays.

### The lens tracer in C++

The profiles of the traced lenses used to be generated by [tools/optics/generate.py](tools/optics/generate.py) and shipped in the app as finished tables. The same generator now also exists in C++, [windows/engine/LensTracer.cpp](windows/engine/LensTracer.cpp), and the app uses it to trace its built-in lenses itself. It is also built as the command-line tool `flxlens-trace`. The traced profiles are the same bytes as before, so nothing in the picture changes.

**What it does.**

```
flxlens-trace [--designs FILE] [--profiles DIR] [--output DIR] [--check] [--threads N] [DESIGN_ID ...]
```

- Reads the prescriptions in [designs.json](tools/optics/designs.json) and traces them exactly as `generate.py` does: paraxial transport, real ray aiming to the stop, 3D tracing with Snell refraction and mirrors, best focus per aperture, clear diameters, the soft-focus air space, distortion and lateral colour from the chief rays, and the packing of the `.flxpsf` file.
- `--output DIR` writes the profiles; `--check` traces every design and requires the SHA-256 recorded in `tools/optics/atlas-manifest.json`, and exits with an error on any difference.

**Byte-identical to the Python generator.** Every operation follows `generate.py` in the same order, including Python's rounding (`round()` rounds half to even, on the exact binary value), CPython's own `math.hypot` (the C library's differs in approx. 1 case in 1,000) and Python's way of writing floats and JSON. So for all nine designs in `designs.json` (the five traced lenses in the menu and four older profiles kept for earlier edits) the C++ tracer writes the same file, byte for byte. The Windows release build runs `flxlens-trace --check` next to `generate.py --check`, so the two cannot drift apart: a change to the tracer goes into both, and `generate.py` stays the reference. The look models and fitted pupils (STF, Otus and the three artistic profiles, made by `tools/optics/basis.py`) are not ported and still ship as files.

**Why.**
- *Speed.* `generate.py` needs approx. 41 s for the Sonnar and over 4 minutes for all nine designs. The C++ tracer traces the Sonnar in 1.3 s on one core and all nine in 7.5 s (2.3 s on four cores). That is fast enough to trace the lenses inside the app instead of shipping their traced tables.
- *A smaller installer.* A traced table is large: 3.5 MB for the Sonnar or Nikkor-N, 11.6 MB for the Varisoft with its four soft-focus positions; together the traced lenses were approx. 10 MB of the installer, compressed. The prescription they come from is approx. 2 KB, so the installer is now approx. 10 MB smaller.
- *Lens packs, later.* With tracing in the app, a lens only needs its prescription, so more lenses can later be added as small files, without a new installer. Such packs are not part of this release.

**In the app.**
- The installer carries the prescriptions of the nine traced designs ([designs.json](tools/optics/designs.json)) instead of their tables. The look models and fitted pupils (STF, Otus, Petzval, Trioplan, Anamorphic) still ship as tables.
- After an install or update, the app traces each lens once on this computer, on a worker thread. The Lens panel shows which lens it is tracing and how many remain. All of them take approx. 2 to 8 seconds, depending on the processor. Choosing a lens before its trace is done waits for it.
- The result is kept in a `lens-cache` folder next to the imported lens profiles (under `%LOCALAPPDATA%`), named after the lens and a hash of the tracer version and the prescription, so an update that changes either traces again.
- The lens menu reads each profile's entry once per session instead of reading every profile's rays each time it is built; a lens not yet traced is listed from its prescription.
- The repository keeps the SHA-256 of each traced table in [atlas-manifest.json](tools/optics/atlas-manifest.json) instead of the tables; `--check` compares against it. Details are in [docs/optical-profiles.md](docs/optical-profiles.md#generation), and the checks every lens must pass are in [docs/lens-checks.md](docs/lens-checks.md).

### Sources for more custom lens emulations

To add a lens of your own, start with the [contributor guide](docs/optical-profiles.md#extending-the-lens-emulation): it covers the offline generator, the profile format, the GPU side and the tests. The [source audit](docs/optical-profiles.md#source-and-redistribution-audit) lists the code and data licences and the sources behind the included profiles.

| What you need | Where to find it |
| --- | --- |
| A lens's prescription (radii, thicknesses, glasses, stop) | Patents, searchable at [Google Patents](https://patents.google.com); each included profile names its patent and embodiment in [docs/optical-profiles.md](docs/optical-profiles.md#shipped-profiles) |
| Turning a prescription into a `.flxpsf` profile | [tools/optics/generate.py](tools/optics/generate.py) with the surface table in [designs.json](tools/optics/designs.json); `pack_raster.py` for measured or simulated PSF images |
| Checking a prescription by tracing and comparing it | [DeepLens](https://github.com/vccimaging/DeepLens), [LensSim](https://github.com/yumcyaWiz/LensSim), [Optiland](https://github.com/optiland/optiland), [LensVisualizer](https://github.com/ronbuening/LensVisualizer), [instaOptics](https://github.com/Oneptica/instaOptics) |
| Ray tracing through compound camera lenses, pupil bounds, example prescriptions | [PBRT v4](https://github.com/mmp/pbrt-v4), [PBRT v4 scenes](https://github.com/mmp/pbrt-v4-scenes) |
| Lens blur that varies across the frame, calibration from photographs, defocus synthesis | [Learning Lens Blur Fields](https://github.com/estherlin/learning-lens-blur-fields), [CLDefocus](https://github.com/lykelee/CLDefocus) |
| Measured distortion, lateral colour and vignetting of production lenses (for comparison; its CC BY-SA data cannot be shipped in this GPL project) | [Lensfun](https://github.com/lensfun/lensfun) |

<img src="docs/images/icon.png" width="128" alt="The FLX Film Lab icon">

# FLX Film Lab

FLX Film Lab is a Mac and Windows app for shooting digital photos as if they
were film.

**Its films are physical models, not presets.** Each of its 60 film stocks,
whether colour negative, slide, cinema, black and white or instant, is modelled
from its manufacturer's datasheet. That means the spectral sensitivity of each
layer, its characteristic curves and the dyes it forms, with the development
couplers that shape its colour. The light in your RAW file exposes that virtual
film, which is then developed and printed onto paper, viewed as a slide on a
light table, or, for a Polaroid, seen as the print it develops into.

**Around them sits a hybrid workflow, half digital camera and half darkroom.**
- **Before the negative:** exposure correction, white balance set by the film,
  auto exposure that keeps the stock's highlights, graduated filters, and
  camera filters: Wratten filters for black and white, warming, cooling and
  conversion filters for colour.
- **After it:** a print on paper, or on a motion picture film's own print film,
  with paper grades and split grade, tone and colour controls, dodge and burn,
  and a crop.
- **Across a shoot:** a folder sidebar to cull, edit and batch-export pictures
  and clips, each keeping its settings between launches.
- **Beyond stills:** the same looks grade log video, and bake into LUTs for a
  Lumix camera's Real Time LUT or an iPhone camera app.

![FLX Film Lab: a folder of pictures in the sidebar, and a lake on Kodak Ektar 100, printed on Portra Endura, with a graduated exposure over the sky and the print's curves](docs/images/overview.jpg)

It is a native SwiftUI + Metal app. There is no Python at runtime, no LibRaw, no
bundled interpreter: it opens RAW files from any camera macOS supports through
macOS's own RAW pipeline and runs the whole film model on the GPU. On Windows
it is the same engine in C++ and Qt, with a RAW decoder of its own (*Windows*).

- **The physics** is a port of [agx-emulsion / spektrafilm][agx] — real spectral
  sensitivities, characteristic curves and dye absorption spectra read off
  manufacturer datasheets, plus DIR couplers, halation and a stochastic grain
  model. FLX Film Lab ships with 60 film stocks and 18 print stocks, among them
  sixteen black-and-white films, two black-and-white papers, a black-and-white
  print film and three Polaroid instant prints. Slides are read off a virtual
  light table rather than printed, white-balanced on the film base, as a
  projector or a scanner treats clear film.
- **The controls** follow [NegPy][negpy]'s darkroom ergonomics — ISO-R grade,
  split grade, separate shadow and highlight density, independent toe and
  shoulder, regional colour timing, and masked dodge & burn where each mask
  carries its own contrast filter.

Both are GPLv3; so is this. See `NOTICE.md` for attribution and for the list of
places where this deliberately departs from either reference.

![The film menu: every stock, by kind, over a bridge in Lofoten on Kodak Vericolor III 160](docs/images/film-menu.jpg)

## Download

Each release comes as a disk image: open it and drag FLX Film Lab to
Applications. The app is not signed with a paid Apple developer certificate, so
macOS refuses the first launch, calling it damaged or from an unidentified
developer. Run this once in Terminal, then open it normally:

```bash
xattr -cr "/Applications/FLX Film Lab.app"
```

It needs macOS 26 or later, on a Mac with Apple Silicon. FLX Film Lab 1.1.1,
the last for macOS 14 and 15 and for Intel Macs, stays on the releases page.

For Windows, releases from 1.3.0 also carry an installer, `FLX Film Lab
<version> Setup.exe`. It installs the app for the person running it, without
administrator rights, and offers it under Open with for RAW, JPEG, TIFF and
movie files, never as their default. It is not signed either, so Windows
SmartScreen may hold it back: More info, then Run anyway. It needs 64-bit
Windows 10 or 11 (it is tested on 11) and a graphics card with Direct3D 12
or 11.

Once a week the app asks GitHub whether a newer version has been released, and
if so shows what is new in it with a button to download it. It sends nothing but
its version number and installs nothing itself. Check for Updates… (in the app
menu on the Mac, the Help menu on Windows) asks at any time, and Settings turns
the weekly check off.

Releases also carry a V-Log LUT pack, `FLX-Film-Lab-V-Log-LUTs-<version>.zip`,
for a Lumix camera's Real Time LUT: every film stock on its usual paper, slides
on a light table and Polaroid's prints as they develop at 70 F, Tri-X pushed two
stops and through its five camera filters, and, for daylight, EXR 200T through a
Wratten 85 and an 85B on Fujifilm F-CP 3519 and Kodak 5251 through an 85 on
Kodak 5385, to load onto the camera and shoot without the app. Its read-me says
how.

## Built on spektrafilm, and what is new here

spektrafilm is the foundation. Its physical model of exposure, development,
printing and scanning, and most of its film data, are what everything here
stands on. Its author describes it as a reference implementation, the place
where the model grows, with a Python desktop GUI for exploring it. FLX Film Lab
sets out to be something else: a tool to photograph and grade with. Getting
there meant a native port of the whole model, a film library more than twice
the size, rebuilt slide films, a capture and darkroom workflow of its own, and
a video mode. That is where most of the work in this repository went.

### What it uses

- **spektrafilm's model.** This covers spectral upsampling of the scene, each
  film's spectral sensitivities and characteristic curves, development with DIR
  couplers, the dichroic colour enlarger, the print and the scan, and in-emulsion
  scatter and halation. It is ported to Metal function by function and held to
  the original: film exposure and negative density match bit for bit, the final
  colour to within 6e-4 (`tests/parity`). Its grain model, a count of the
  particles that develop in each emulsion layer, is where the app's grain starts
  (*Grain*).
- **spektrafilm's data.** 14 of the 60 film stocks are spektrafilm's: Kodak
  Portra 160, 400 and 800 (and Portra 800's two pushes), Ektar 100, Gold 200,
  Ultramax 400, the four Vision3 stocks, Verita 200D, and Fujifilm C200, Pro
  400H and X-TRA 400. They are used as they are, but for two changes. Their
  grain, as every stock's here, comes from its own datasheet (*Grain*). And
  Vision3 200T and 500T are balanced for the 3200 K lamp their datasheets name,
  where spektrafilm balances them for a household bulb of about 2810 K: only
  each layer's sensitivity level moves, and with it the enlarger filtration
  that prints them neutral, solved again in spektrafilm's own pipeline. The
  curves, dyes and couplers are spektrafilm's (*White balance*, `NOTICE.md`
  items 3 and 16). All eight of its print stocks are used as they are. The colour profiles
  built here take from its sister stocks what a datasheet does not give, such as
  base densities and coupler matrices; `NOTICE.md` lists it stock by stock.
- **NegPy's design.** The darkroom controls, the print meters, and the glow
  and halation effects follow NegPy; no NegPy code is used.

### What is new

- **A native app.** The model runs on the GPU. A slider move re-renders the
  2560-pixel preview in about 17 to 42 ms, and a 45-megapixel NEF renders at
  full resolution in under a second on an M4 Pro. RAW files decode through macOS
  itself, and nothing in the app needs Python.
- **Camera-side controls, before the negative.** spektrafilm's controls are
  mostly the model's own parameters: coupler and channel switches, curve gamma
  factors, spectral upsampling options. That suits a reference. FLX Film Lab puts
  a camera in front of the negative instead:
  - **Exposure** moves the scene along the film's curve with the print time held
    fixed, so over- and under-exposure look the way they do on film. spektrafilm
    re-times the enlarger by default, which hides the change.
  - **Auto exposure** places the scene within the stock's own highlight
    headroom, rather than metering the frame to mid-grey.
  - **White balance** defaults to the light the film is balanced for, D55 for
    daylight film and a 3200 K lamp for tungsten film, so daylight film under
    tungsten light goes orange and tungsten film in daylight goes blue.
  - **Graduated exposure** stacks plus-or-minus gradients and ovals on the
    negative, like grad filters on the lens.
  - **Camera filters**, measured, with their filter factors: Kodak's Wratten
    filters for black and white; for colour film Kodak's Wratten 81C, 82A, 82C,
    85 and 85B and Tiffen's 812, each applied through the film's own spectral
    sensitivities. The 85 and 85B convert daylight for tungsten film, their
    factor and print time set in daylight, the light they are made for.
- **A darkroom, after the negative.** This follows NegPy's design:
  - contrast as an ISO-R paper grade, with split grade;
  - brightness, shadows, highlights, blacks and whites on the print's lightness,
    plus toe and shoulder;
  - colour timing through the enlarger's filters, and in the shadows and
    highlights separately;
  - pre-flash;
  - dodge and burn with polygon, oval and gradient masks, each with its own
    contrast;
  - print meters that read the frame the way a printer reads a negative;
  - slides viewed on a light table and white-balanced on the film base;
  - the print cropped, turned, mirrored and levelled, with the grain drawn on
    the print as it is cut.

  spektrafilm's print side offers print exposure, the yellow and magenta
  filters, pre-flash, auto-compensation, and gamma factors that reshape the
  paper's curve, overall, per channel and per sub-layer.
- **Curves, a histogram and a loupe.**
  - Point curves on the finished print, one for all three channels and one
    for each, on its values as the file will hold them.
  - The finished print's RGB histogram, and behind the curves the histogram
    of what they are given.
  - A round loupe that magnifies the print as the window shows it by a
    real loupe's steps (2x to 16x), or shows it at 100% with the
    export's pixels.
- **Undo and redo**, one step per gesture, with a history for each image.
- **Folders of pictures and clips**, with culling, batch paste and export, and
  settings kept between launches (*A folder of pictures*).
- **53 more stocks, each from its own datasheet.**
  - 42 film stocks spektrafilm does not have: Fujifilm Astia 100F, Provia
    400X, Velvia 50, Superia 1600, Superia Reala 100, Eterna Vivid 160T,
    Eterna 500T, Reala 500D, Neopan 100 Acros II and Neopan 1600; Kodak
    Kodachrome 25 and 200, Elite Chrome Extra Color 100, Elite Chrome 200,
    Royal Gold 100, Vericolor III 160, EXR 50D, EXR 200T, 5251 50T, Tri-X 400,
    T-Max 100, T-Max P3200 and Double-X 5222; Agfa Optima II 100, Portrait XPS
    160, APX 25, APX 100 and APX 400; Ilford HP5 Plus, Delta 100, Delta 400,
    Delta 3200, FP4 Plus, Pan F Plus and Ortho Plus; Konica Centuria Super
    100, Centuria Super 1600 and Impresa 50; HARMAN Phoenix 200; and
    Polaroid's peel-apart prints, 553, Polapan Pro 100 and Polacolor 559.
  - Tri-X pushed two stops, and Ilford's Multigrade papers, RC Deluxe and FB
    Classic.
  - Three Fujifilm colour papers: Crystal Archive Type CA, DP II and Maxima,
    from Fujifilm's own bulletins. Only DP II's plots its curves; Type CA and
    Maxima take its shape at their own D-max (`docs/profiles.md`).
  - Five motion picture print films to print on, beside Kodak's 2383 and
    2393: Fujifilm's F-CP 3519, F-CP 3510 and Eterna-CP 3513DI, Kodak's
    5385 of 1962, and Kodak's black-and-white 2302. Each motion picture film
    has its own print film, as a lab prints it.

  Each profile's characteristic curves and spectral sensitivities, and, where
  the sheet plots them, its dye spectra and MTF curves, are read off the sheet's
  own plots (`tools/bake`).
- **Slide films, rebuilt.** All eleven slide films come from their own sheets.
  That includes the four spektrafilm has, Provia 100F, Velvia 100, Ektachrome
  E100 and Kodachrome 64, whose profiles here replace its own.
  - **Colour:** spektrafilm sets coupler strength by eye. Here each slide's
    colour is checked against what its sheet says about it next to its sister
    stocks, and set from it where they disagreed.
  - **Sharpness:** each slide is fitted to its sheet's MTF curve. That took two
    engine changes, a share of the inhibitor that diffuses and a cap on its edge
    gain, and a grid sixteen times finer for inverting the couplers.
- **Black and white.** spektrafilm's main line is colour only; its
  black-and-white work sits on an unmerged branch. Here sixteen black-and-white
  films, Tri-X's two-stop push, a silver paper and a silver print film are built
  from datasheets alone, as noted above. They run neutral through the
  three-layer engine, with grain and sharpness from Kodak's and Agfa's published
  data.
- **Instant prints.** Polaroid's peel-apart films are their own print: shown
  as they develop, on their own 4x5 frame, at the processing temperatures their
  sheets plot (*Instant prints*).
- **Grain from the datasheets.** spektrafilm gives every colour stock the same
  grain, set by eye. Here each stock has its own, from its sheet: Fujifilm's
  and Agfa's RMS granularity, Kodak's Print Grain Index, and for the Vision3
  and EXR stocks Kodak's granularity curves for each layer, whose Vision3
  shape every other colour negative follows. It is drawn per emulsion layer,
  coarsest where a negative is thin, with dye clouds and silver clumps of a
  real size on the film, so the preview shows the grain a full-size export has
  (*Grain*).
- **Video.** The Motion mode grades log footage through the same engine as
  photographs, live while it plays, with the film's grain if you want it, and
  exports the graded clip. Output is ProRes 422 (Proxy, LT, 422 or HQ) or
  10-bit HEVC at a level or a data rate of your own, with audio and metadata
  kept, encoded so that QuickTime, Photos and Safari show what the preview
  shows.
  - It reads N-Log, V-Log, Apple Log and Apple Log 2, F-Log and F-Log2, Canon
    Log 2 and 3, S-Log3 and I-Log, and tells the format from the file or the
    camera.
  - It meters each clip for slide film, and adds bloom, glow and halation
    on the print.

  spektrafilm has no video mode.
- **LUTs of the app's own look.** spektrafilm has a capable LUT creator of its
  own, with more log inputs and LUT formats: ARRI, RED and DJI log, HDR, `.3dl`,
  Hald images and OCIO configs.
  - `flxlut` and Export LUT… bake the look exactly as it is set in the app,
    print grade, split grade and filters included, from the same engine as the
    preview.
  - They cover every format the Motion mode reads, Apple Log 2 and Canon Log 2
    among them.
  - The output is ready for a Lumix camera's Real Time LUT and for iPhone camera
    apps, and the baker is checked against the engine (`lutchecks`).
  - Each release carries a V-Log pack of every stock, for a Lumix camera
    (*Download*).
- **Checked as it goes.** Besides the parity harness, invariant checks cover
  what parity cannot see. Separate suites cover the app, the LUT baker and the
  video path (*Verification*).

## The pipeline

Scene light in, print out. Each stage names its origin in the shader source.

| Stage | What happens |
|---|---|
| RAW decode | `CIRAWFilter`, scene-referred and linear — no tone curve, no highlight boost, no gamut mapping, and none of the "shadow bias" Apple otherwise subtracts, which put the darkest light the sensor recorded below zero. No luminance noise reduction, so the film's grain is the texture; colour noise reduction and sharpening stay at Apple's defaults for the camera. White-balanced for the *film's* reference illuminant, not as-shot. Kept on Core Image's version 8 decoder should a newer one become its choice: macOS 27's version 9, offered for some cameras so far, turns this linear decode cyan |
| Film exposure | RGB → XYZ (CAT16 to the stock's reference illuminant) → chromaticity → a baked 192×192 LUT that carries the whole spectral upsampling *and* the film's 81-band sensitivity projection; through a camera filter, the film's own LUT for it, its sensitivities times the filter's transmittance |
| Scatter & halation | linear irradiance propagated through the emulsion and reflected off the base — the red bloom around bright edges. Sharpness, under Film & Paper, set to Camera leaves the scatter out, and the couplers' spread with it, so a picture keeps the camera file's own detail with the film's colour, halation and grain |
| Development | characteristic curves plus DIR couplers: inhibitor released as density forms, diffused, then re-developed against the pre-coupler curves |
| The print's shape | when the print is cropped, turned or levelled, the developed negative is shaped with it, and everything after runs at the print's own size (*Crop, turn and level*) |
| Grain | each stock's own granularity, per emulsion layer, with dye clouds or silver clumps of a real size on the film (*Grain*). The film format, 120 (a 6×9 frame, 84 × 56 mm) by default or 35 mm, sets how much the frame is enlarged, so the same emulsion is finer on 120; an instant print has its own 4x5 frame. Added as texture only: every region averages to the grain-free light, so a full-size export matches the preview |
| Enlarger | 81-band integral through the negative's dyes, a tungsten-halogen source and CMY dichroic filters, onto the paper's own sensitivities |
| Dodge & burn | per-pixel print-exposure and local-grade map |
| Paper | the paper's characteristic curve, reshaped by the tone controls |
| Scan | 81-band integral under the viewing illuminant → XYZ → output RGB, with gamut compression |
| Curves | last of all, after bloom and glow: the point curves, on the print as its file encodes it, RGB first, then each channel (*Curves and the histogram*) |

The enlarger, dodge & burn, the paper and the scan are one fused Metal kernel,
which is why the tone controls are instant: a slider move re-runs only the
per-pixel print stage, not the film.

## Opening and exporting

FLX Film Lab has two modes, switched in the middle of the toolbar or with ⌘1
and ⌘2: **Stills**, for a RAW photograph, and **Motion**, for a log video clip
(*Motion mode*). Each keeps its own file open while the other is in front, and
a file opened from Finder goes to the mode that reads it. In Stills, drop a RAW
on the window, or use Open. On the Mac, Stills opens every RAW file macOS
opens, compressed modes included (Nikon's HE and HE★, Canon's C-RAW, Sony's
lossless compressed); the Windows app reads fewer (*Windows*).

Export writes a 16-bit TIFF, a JPEG or a PNG with the output profile embedded,
and carries the photograph's metadata over from the source — when it was taken,
the camera, the lens, the exposure, where — for NEF, DNG and any other file
macOS can read. It adds what made the print: FLX Film Lab and its version as
the software, and in the EXIF user comment, after any comment the camera wrote,
*Edited with FLX Film Lab. Film profile: Kodak Tri-X 400; camera filter: Red,
Wratten 25; paper: Ilford Multigrade RC Deluxe*. A motion picture film's print
names its *print film*; a slide or a Polaroid, seen as it is, no paper. The same
line is the image description, where Photos and Lightroom find a caption,
unless the camera or an editor left one, and an exported clip's description.
Settings chooses what it says: *Edited with FLX Film Lab.*, the film profile,
the paper or print film and the camera filter, or nothing at all (*Settings*;
in the Windows fork its Export tab, which adds the lens).

In the Windows fork the exported file is named after the picture and the film.
With a lens, the lens's name follows after an underscore, with spaces left
out:
`DSC_0655_KodakPortra400_Sonnar5cmf1.5.tif`. With Lens only it names the lens alone.

The format and the size are chosen beside Export in the toolbar, and kept
between launches. The size is **Full Size**, or a long edge in pixels, 2048 to
begin with; **Set Long Edge…** sets another, from 64 to 65,500. The short edge
follows the picture's shape, and a picture smaller than the long edge is written
at its own size, never enlarged. A smaller file is made from the full-size
print, as the loupe shows it, not printed again at that size. It is shrunk in
linear light, so fine detail, grain and colour keep their brightness: shrunk
after the tone curve, as most editors shrink a picture, branches against a
bright sky and grain come out darker. The filter is Lanczos-3, crisp and
without aliasing; each pixel is held to the light under the filter's main
lobe, so it does not ring into dark outlines or coloured specks at a hard
edge.

## A folder of pictures

**Open Folder** (⇧⌘O, or a folder dropped on the window) lists a folder's RAW
files down the left of the Stills window, in the sidebar (⌃⌘S shows or hides
it); opening one picture lists its folder too. JPEG and TIFF files are left
out: the film is made from the camera's raw data, and they are often a RAW's
own exports or edits. One still opens on its own. Click a picture to work
on it. ↑ and ↓ in the sidebar, or ⌘↑ and ⌘↓ anywhere, step through them, and
the pictures either side are decoded ahead, so the next is on screen at once.

- **Sorting.** By file name, as Finder sorts them, or by the date they were
  shot: the camera's own date and time, to the hundredth of a second and in
  its time zone where it records them, a clip's creation time from its movie
  header, and for a file with neither, when the file was made. Chosen in the
  sidebar's ••• menu or View > Sort Folder By, kept between launches, and the
  same in Stills and Motion. The dates are read as the folder opens, about
  half a millisecond a NEF.

- **The grid.** **Grid** (⌘G in the View menu, or the grid button beside the
  folder's name) fills the window with the folder's pictures, larger, to cull
  them: the slider in its head sets their size, and they widen to fill the
  window. Click, ⌘-click and ⇧-click select, the arrow keys move (⇧ extends),
  P, X and U flag, and All, Picks or No Rejects filter, as in the sidebar.
  Selecting opens nothing, so culling decodes nothing. Return, Space or a
  double-click opens a picture in the editor, and Esc or Done goes back to the
  editor as it was. The pictures are 768 px on the long side: the camera's own
  preview, read in the same time as the sidebar's (about 0.5 s for a screen
  of 24 NEFs on an M4 Pro, 1.3 s for 89), or for a picture with settings of
  its own its print, the sidebar's shown at once while its own is made. They
  take some 1.4 MB each, at most 200 are kept, and all go when the grid
  closes. Clips have it too.
- **Culling.** P picks, X rejects and U unflags the pictures selected, as the
  sidebar's right-click menu does, which shows the keys. With the pointer
  over a row, a flag and a cross show at its end: they pick and reject its
  picture, or the selection it is in, and unflag it again. The sidebar shows
  all of them, only the picks, or all but the rejects. A reject is dimmed and
  left out of the batch actions; nothing is ever deleted.
- **Several at once.** ⌘-click and ⇧-click select several, ⌘A all of them.
  **Paste Settings to Selected** puts the copied settings on each, as Paste
  Settings puts them on one: each keeps its own masks, gradients and crop,
  and has the paste as a step of its own undo history. **Export Selected**
  (⇧⌘E) prints each at full size into a folder, one after another, in the
  format and at the size Export writes and under the name Export gives it.
  Each is metered on its own, so it prints as it would on screen, and a
  picture never opened gets the look on screen, its autos as opening it
  would set them.
- **Duplicates.** **Duplicate** (⌘D, in the File menu or a picture's
  right-click menu) gives a picture a second edit, listed right after it as
  *DSC_0871.NEF 2*: the same RAW file, with settings, a flag and an undo
  history of its own, starting from the picture's as they are. No second file
  is made. Each prints on its own in Export Selected, its name numbered,
  *DSC_0871-2_Portra400.jpg*, and **Delete Duplicate…** takes a duplicate away
  again, never the file. Clips have them too, each with a look of its own.
- **Kept between launches.** Each picture's settings and flag are kept in the
  app's library, in Application Support, and nothing is written into the
  folder. A folder moved or renamed is found again by its files' names and
  sizes. With **Save settings beside images** on (in Settings, ⌘,), each
  picture's settings and flag also go into a small file beside it,
  `DSC_0871.NEF.flx`, which travels with the folder to another drive, another
  Mac or the Windows app, and a duplicate's into its own, `DSC_0871.NEF.2.flx`,
  which versions of the app before duplicates leave alone. Of the two, the newer
  counts; a sidecar is read wherever there is one.
- **Thumbnails.** A picture shows the camera's own preview until it has
  settings of its own, then its print. Only the pictures in view are read, so a
  folder of hundreds lists at once. A print is made from the RAW decoded at
  about four times its size, after the picture being edited has opened and
  rendered, and it is kept through an update that doesn't change how prints
  are made; when one does, the print before stays until the new one is made.

## Opening another image

The image on screen stays, with everything you did to it, until the new one has
actually decoded — a file that will not open changes nothing, and Export waits
until loading is done so it never mixes one image's file with another's
settings.

Each image's edits are remembered: going back to one restores it exactly,
and the settings it has of its own are kept between launches (*A folder of
pictures*). An image opened for the first time keeps the *look* — film, paper,
print or transparency, the film character and the output settings — while
everything dialled for one frame starts fresh: exposure, white balance, tone,
colour, gradients, dodge-and-burn masks and the crop. So do the autos, whatever
the last image had: Auto Exposure on, Auto Brightness and Auto Contrast off. A
section's Reset puts them back the same way.

**Undo** and **Redo**, in the Edit menu or ⌘Z and ⇧⌘Z, take back the last
change and do it again. A step is one gesture: a slider from press to release,
a handle, a crop edge or a curve point dragged on the picture, a click on a
switch, a choice from a menu, a reset or a paste. In the Windows fork, Edit >
Reset All Settings (Ctrl+Shift+R) puts every setting of the picture on screen
back to how a new picture opens with the default film and paper (Settings,
Film & Paper): film, paper, every slider, lens, white balance, crop, masks
and gradients, as one step. A double-click that resets a
slider is one step with its two clicks, so ⌘Z puts the slider back where it
was. The Edit menu names the step it would take back: Undo Exposure, Redo Add
Mask. Each image keeps its own history for the session, the last 30 visited,
and a cancelled crop leaves none behind. A text field being typed in keeps its
own typing's undo. Motion keeps a history for each clip the same way; how its
files are written is a preference, not part of it.

**Copy Settings** and **Paste Settings**, in the toolbar or ⇧⌘C and ⇧⌘V, take
one image's settings onto another: film, paper, print or transparency, camera
filter, every slider and auto, and white balance. Masks, gradients and the crop
belong to the frame they were made for, so the image pasted onto keeps its own.

**Presets** keep settings for later sessions. Save Settings as Preset…, in the
toolbar's Presets menu beside Crop, saves what Copy Settings would copy under a
name. Choosing the preset puts it on the image on screen, as Paste
Settings does. Each preset is a small JSON file in
`~/Library/Application Support/FLX Film Lab/Presets` (Show Presets in Finder),
so it can be shared by copying the file. A file copied in appears when the app
next comes forward, and Delete Preset moves the file to the Trash.

## White balance

The decode is balanced for the illuminant the loaded **film** is balanced for —
D55 for a daylight stock, a 3200 K lamp for a tungsten one — not for the scene. D55 is
set as its chromaticity, not as "5503 K": Core Image reads a bare temperature as
a lamp of that colour, which is pinker than daylight, and every daylight frame
then decoded green-yellow. The 3200 K is set as its chromaticity too, the
Planckian 3200 K, which Core Image's own "3200 K" misses by 14 K.

The tungsten stocks are balanced for 3200 K because their datasheets are: "balanced
for exposure with tungsten illumination (3200K)", Kodak's say, and Fujifilm's
expose their curves to a "3200K tungsten light source". agx balances its Vision3
200T and 500T for a household bulb of about 2810 K instead, which left a 3200 K
lamp printing blue (b* -6 to -9); only each layer's sensitivity level differs
for it here. A 3200 K lamp now prints neutral, and household bulbs warm, as
they do on tungsten film.

That is the whole point. A daylight film shot under tungsten really does go
orange, and Vision3 500T in daylight really does go blue; that is the emulsion
reacting to light it was not designed for. Decoding "as shot" lets the camera
neutralise the illuminant before the film ever sees it, which quietly throws all
of that away and makes every stock behave as if the light were perfect. As shot,
Daylight D55 (the daylight stocks' own balance), Daylight D65, Tungsten 3200 K
(the tungsten stocks'), Tungsten 2850 K (a household bulb) and Custom are still
there when you want a neutral start.

## Exposure

Exposure moves the scene along the film's characteristic curve — the negative
receives more or less light, exactly as if you had changed the aperture.

agx's default re-times the enlarger to match (`print_exposure_compensation`),
which is the darkroom reflex: a denser negative gets a longer print time. It
also makes the control invisible, because the print comes out the same
brightness either way. Here the print time is held fixed, so exposure does both
halves of what over- or under-exposing film does — the negative sits somewhere
else on its curve *and* the picture gets lighter or darker, with highlights
rolling into the shoulder instead of clipping. (This is also what agx itself
does under `lut_mode`, so the parity references are unaffected.)

Exposure comes first and is authoritative: Auto Brightness meters the result of
whatever exposure you set and corrects what is left, rather than trying to undo
it.

**Warming, cooling and conversion filters for colour film.** Every colour film,
slide, negative or motion picture, can be shot through Kodak's Wratten 81C
warming filter or Tiffen's 812, Kodak's Wratten 82A or 82C cooling filter, or
its 85 or 85B conversion filter, chosen under Negative Exposure (Exposure on a
slide), each read off its maker's own transmission curves. A filter is applied
as what it is: the film's own spectral sensitivities, wavelength by wavelength,
times its transmittance, so each layer sees the scene's light through it as the
film would on the camera, rather than as a shift of white balance. Exposure
opens up by the filter factor the film's green layer measures, so the picture
keeps its brightness: about half a stop for the 81C, 812 and 82A, three
quarters for the 82C and about one for the 85 and 85B, more than their ratings,
a third and two thirds, which are a meter's luminous readings. The 812 adds
about the 81C's red with half its yellow, and leans pink. The 82A and 82C cool
warm light: morning and evening sun on a daylight film, or lamps warmer than a
tungsten film's 3200 K. The 85 and 85B convert daylight for tungsten film, so
their factor and the print time are set in daylight, the light they are made
for. Measured, both go further than rated, taking daylight to about 3300 K and
2800 K rather than 3400 K and 3200 K: a tungsten film in daylight prints a grey
a little cool through the 85, the filter Kodak names for its tungsten stocks,
and a little warm through the 85B. On a daylight film they warm strongly.

## Metering

Two meters, doing two different jobs — which is the point, because a single
brightness meter ends up normalising every scene to mid-grey and a night shot
comes out looking like noon.

**Auto exposure** decides where the scene sits on the *film's* latitude. It
places the top of the scene inside the stock's own highlight headroom, never
pushes further than the median asks for, and then goes only part of the way —
so a frame that was deliberately exposed dark stays dark.

The print meters read the frame the way a printer reads a negative: block
averages on a coarse grid, pushed through the film and the enlarger, and only
the parts of the frame that carry texture get a vote — NegPy's texture gate,
after Boyack & Juenger. Sky, a black backdrop or a flat wall would otherwise
decide the print.

**Auto contrast** fits the frame onto the paper. The textured range, darkest
tone to lightest, has to land between a black that still holds detail and a
white that is still tone. Where the negative carries more range than that, the
grade softens until it fits — that is what keeps shadows from being crushed.
Where the frame is flatter than the paper, the grade hardens only a third of
the way and never past R92, so a flat scene stays a little flat rather than
turning garish.

**Auto brightness** then pulls the textured middle tone partway toward where an
18% grey prints, by moving the same midtone curve the Brightness slider drives.
Auto Exposure has already done most of that work on the negative, so the pull is
gentle, and paper black and white stay where they are.

All three read only what the crop keeps (*Crop, turn and level*).

Each auto puts its slider where the meter reads and keeps it there as the
frame, the stock or the controls upstream of it change. Moving the slider takes
over from that position and turns the auto off; turning the auto off by hand
leaves the slider where it was. Export prints with exactly the values the
sliders show.

## Graduated exposure

Exposure compensation that fades across the frame, given to the film when the
picture is taken: the capture-side counterpart of the darkroom gradient in
Dodge & burn. A burn can only darken what the film recorded; this changes what
the film receives, so a darkened sky moves down the film's own curve, off a
slide's clear base or a negative's shoulder, and keeps the detail it would
otherwise have lost.

Add a gradient and set its Exposure, in EV like the main Exposure slider:
negative gives the covered side less light, positive more. On the image, the
full compensation is at the solid line and none past the dashed one, with the
darkroom gradient's smooth transition between: handles close together for a
hard edge, far apart for a soft one. The handle between them moves both.

Or add an oval, to give a subject more light or its surroundings less. Its
centre and the ends of its two axes are handles, as a Dodge & Burn oval's, so
it can be stretched, tilted and sheared, and the centre moves it. The
compensation is full inside the oval shrunk by its Feather, the solid line,
and fades out to the oval itself, the dashed one: Feather 0 is a hard edge, 1
a fade from the very centre. Invert puts the compensation outside the oval
instead, and the two lines swap.

Gradients and ovals stack, up to eight, and where they overlap their exposures
add: a sky held back from the top and a face lifted with an oval, say. In the
engine they scale the light in `film_expose`, after Exposure and before
halation.

Nothing else follows them. The meters read the frame as if the gradients were
not there, so neither Auto Exposure nor the print autos move when they do, and
each changes only the part of the frame it covers. They belong to the frame,
like the masks, and stay out of LUTs.

## Black and white

**Kodak Tri-X 400**, also pushed two stops, **Kodak T-Max 100** and **T-Max
P3200**, **Ilford HP5 Plus**, **Ilford Delta 100**, **Delta 400** and **Delta
3200**, **Ilford FP4 Plus**, **Ilford Pan F Plus**, **Ilford Ortho Plus**,
**Fujifilm Neopan 100 Acros II** and **Neopan 1600**, and **Agfa APX 25**, **APX
100** and **APX 400** print on **Ilford Multigrade RC Deluxe** (or the
fibre-based **Multigrade FB Classic**), and **Kodak Double-X 5222**, Kodak's
motion picture negative, on its release print film, **Kodak 2302**, each built
from its maker's datasheet (`docs/profiles.md`). Picking one moves the print
onto Multigrade, or Double-X onto 2302, and picking a colour film again moves it
back. A paper chosen on purpose for a kind of film stays with it, and comes back
when you return to that kind; Settings can have each film bring its own paper
instead (*Settings*).

Three dry plates of 1922, **Ordinary plate (1922)**, **Orthochromatic plate
(1922)** and **Panchromatic plate (1922)**, are built from the Bureau of
Standards' survey of American plates (NBS Scientific Paper 439), one chart
of each kind; the survey names no makers. The ordinary plate is sensitive
only to violet and blue (spectral sensitivity to approx. 540 nm) and takes
only the blue filter; the orthochromatic plate has a second sensitivity band
at 550 nm and no sensitivity beyond 600 nm; the panchromatic plate is
sensitive to approx. 680 nm, with lower green and red sensitivity than a
modern panchromatic film. Their speed points come out at approx. ISO 27, 24
and 7 (`docs/profiles.md`). A bright point on an unbacked plate draws the
ring that the plate's glass reflects back to the emulsion, which is a dark
gap and then a thin light ring approx. 2.6 mm out on the plate. The plates
have their own *Plate format* (9x12 cm, 4x5, 5x7 or 8x10 inch) in place of
Film format, and a *Backing* control. *Backed* (the default) is a plate with
an anti-halation coating on the glass's back, which shows no ring and only a
small soft glow around the brightest lamps from what the coating itself
still reflects. *None* draws the full rings. Halation Size sets the glass's
thickness. The ring's strength follows each plate's measured emulsion
transmittance (the orthochromatic plate's is strongest), and larger plates
have thicker glass, so the ring is wider in millimetres. The plates print by
default on **Artura Iris, glossy (1920)**, a silver chloride contact paper,
and **Velox Special, velvet (1920)** is the other. Both are reconstructions
from their published exposure scale and maximum density (D-max), and both
are under *Historic papers*. With *Printing* set to Contact (the default)
the plate lies on the paper, which then sees its full measured density.
Enlarger is a condenser enlarger, whose lens misses most of the light that
the silver grains scatter, so the paper sees 1.3 times the plate's density
(the Callier factor; Mees 1942 gives 1.25 for a practical projection printer
and 1.6 in collimated light). That is approx. one paper grade higher in
contrast, with coarser grain and mid-grey unchanged.

**Albumen paper, gold-toned (approx. 1870, reconstruction)**, also under
*Historic papers*, is the printing-out paper of the collodion era. Its
characteristic curve is measured on a laboratory-made, gold-toned albumen
paper (Reilly, Severson and McCabe, 1982), and its exposure scale (2.57) is
about 1.7 times that of Artura Iris. No spectrum of a fresh albumen print is
published, so the image colour is the one measured on a fresh gold-toned
salted paper print, the same printing-out silver image on plain paper
(koraks, 2023): a purplish brown, not the yellow brown of most surviving
prints, whose colour is that of ageing. Because the paper needs a negative
of a far longer density range than a plate or film of today gives, it opens
at Contrast +72, which corresponds to a negative developed that much harder.

**Lumière Autochrome (1907)**, also under *Glass plates*, is the first
commercial colour process, a glass plate whose colours form additively. A
screen of potato-starch granules dyed orange-red, green and blue-violet,
approx. 6,500 per square millimetre with charcoal in the gaps, lies between
the glass and a thin panchromatic emulsion. The plate was exposed through the
glass and a yellow compensating filter, and reversal processing left a
positive silver image behind each granule. On the light table each granule
passes its own colour, dimmed by the silver behind it, and the eye mixes the
colours. The app draws the granules at their real size on the plate: a view
of the whole plate shows them as a fine colour mottle, and the loupe at a high
magnification shows the single coloured granules and their clumps. The dyes'
spectral density and the share of each granule colour are measured
(Lavédrine and Gandolfo, as plotted by Ciortan, Arteaga and Trumpy 2025;
counts in Wall 1925), and so is the tone curve's gradient of 1.0 (Thovert
1924). The emulsion's spectral sensitivity, the compensating filter and the
curve's end points are reconstructions from period descriptions
(`docs/profiles.md`). The plate is shown as it was when new, without faded
dyes. Because an Autochrome is a unique positive that was never printed, it is
always shown as on a light table, and because it was exposed through its
glass, it cannot be backed: it has no *Backing* or *Printing* control. The
*Intensification* slider sets how strongly the plate was intensified after
reversal, as Lumière recommended: 1.00 is the plain plate, and higher values
multiply the silver's density, which makes the whole plate denser, with
deeper, more saturated colours (default 1.30, a reconstruction). The plate is calibrated so that a correctly exposed photograph needs no exposure correction at the default. The *Ageing*
slider shows the plate with its dyes faded and yellowed, as most surviving
plates are seen today (default 0 %, the plate as new). Its halation ring is approx. a third of the panchromatic plate's, because the
reflected light passes the screen twice.

- **The film is panchromatic, and bluer than the eye.** Each film sees the
  scene through its own measured spectral sensitivity, so an unfiltered blue
  sky prints lighter and a red darker than their luminance — what yellow and
  red filters exist to correct. Of equal-luminance patches, Tri-X prints the
  blue at L* 75 and the red at 57. HP5 Plus leans less blue. Ilford Ortho Plus
  is orthochromatic, blue and green sensitive only: it sees nothing past 565
  nm, so reds print dark and skin darker than on a panchromatic film, and it
  takes only the filters Ilford gives it factors for, blue, green and yellow.
  Neopan 100 Acros II sees red up to 650 nm about as strongly as green, and
  nothing past 660, so its red filter does less than on other films. Delta
  3200, as HARMAN plots it, is as sensitive at 670 nm as at 550: it sees red
  further than the eye, and unfiltered it prints that red at L* 72 and the
  blue at 67.
- **Camera filters**, under Negative Exposure: blue, green, yellow, orange and
  red — Kodak Wratten 47, 58, 8, 22 and 25, read off Kodak's own transmission
  curves. Each film has its own exposure LUT per filter, its sensitivity times
  the filter's transmittance, with the exposure opened up by the filter factor
  as a photographer would, so a grey card prints the same and only colours
  move: through red, Tri-X prints that red patch at L* 80 and the blue at 30.
  The factors come out of the model — Tri-X yellow 2.4x, red 8.2x, blue 6.2x,
  against Kodak's published 2, 8 and 6 (green 9.9 against 6). T-Max 100's own
  spectral plot gives yellow 2.5x, red 10.9x, blue 5.2x and green 8.3x, where
  Kodak's table for it says 1.5, 8, 8 and 6: the sheet's plot and table
  disagree, and the film is built from the plot. T-Max P3200's plot and table
  disagree the same way: yellow 2.0x, red 10.8x, blue 5.6x and green 6.5x,
  against the same 1.5, 8, 8 and 6.
- **Contrast is Multigrade's grade.** The paper's own curve is filter grade 1,
  ISO R110 on Ilford's table, and Contrast is relative to a paper's own curve
  with 115 as neutral, so the slider reads close to Multigrade's ISO-R grades:
  around 160 for grade 00, 90 for grade 2, 50 for grade 5.
- **Multigrade FB Classic** is the fibre-based paper, from HARMAN's own sheet
  (2013), whose grades trace at R178, 145, 114, 94, 75, 58 and 52 against
  Ilford's 170, 140, 110, 95, 80, 60 and 50; grade 1 is its own curve too. Its
  sheet plots density over the paper base and gives the base no figure, so it
  takes RC Deluxe's, 0.056, an estimate. Its black is a shade deeper, 2.07 over
  the base against 2.04.
- **Silver has no colour.** On Multigrade every layer is the same silver, so
  the picture is neutral however it is filtered, and the colour controls are
  hidden. Pre-flash still holds the highlights.
- **Grain is the datasheet's, where the sheet gives it.** Kodak gives Tri-X a
  diffuse RMS granularity of 17, T-Max 100 one of 8, T-Max P3200 one of 18 and
  Double-X one of 14, Agfa gives APX 25, 100 and 400 7, 9 and 14, and Fujifilm
  gives Neopan 100 Acros II 7, read the way the datasheets read it: net density
  1.0 through a 48 um aperture. Ilford publishes none for any of its films, so
  each takes the Kodak film of its own class: HP5 Plus Tri-X's 17; Delta 100 and
  Delta 400, Ilford's tabular-grain emulsions, T-Max 100's and T-Max 400's 8 and
  10, and Delta 3200 T-Max P3200's 18; FP4 Plus, Pan F Plus and Ortho Plus,
  classical emulsions as HP5's is, its 17 stepped to their speeds as Agfa's own
  classical range steps (APX 25, 100 and 400 measure 7, 9 and 14), 11.7, 9.6 and
  10.5. Neopan 1600, the push and the two EI 3200 films are below. It is one
  silver layer, so the grain is neutral, and its clumps are smaller and crisper
  than a colour film's dye clouds (*Grain*).
- **So is the sharpness.** Kodak publishes Tri-X's modulation transfer in D-76:
  above 100% at coarse detail, 112% at 8 cycles/mm, back to 101% at 24 and 55%
  at 50. The hump is development's edge effect — its by-products spread out of
  dense areas and hold development back beside them — which the engine runs as
  the one silver layer's own inhibition, through the stage that runs a colour
  film's DIR couplers. It and the scatter under it are fitted to Kodak's curve
  (`tools/bake/bw_mtf.py`), within 4% from 2.4 to 71 cycles/mm; Ilford's films,
  for which Ilford publishes none, take the same response, each with the edge
  effect its own curve's slope gives it; APX 25, 100 and 400, T-Max 100, T-Max
  P3200 and Double-X are fitted to their makers' own curves, up to 50
  cycles/mm (T-Max 109% at 5, 114% at 20, 112% at 30; Double-X 126% at 5, 92%
  at 20, 68% at 30, a broad hump and a steep fall that takes the scatter's
  tail as well as its core). Acros II, for which Fujifilm publishes none,
  takes T-Max 100's, which resolves the same, and Delta 3200 T-Max P3200's. A
  colour film's scatter without the couplers' sharpening had left Tri-X at
  36% at 24 cycles/mm, visibly softer than any colour stock
  on the same file. Edge effects, under Film Character, sets how strong it is.
- **Neopan 1600 is shot at its rating.** Fujifilm's D-76 time for EI 1600,
  7 1/2 minutes, gives a curve whose own ISO speed point is 721: the rating is
  a push of about a stop, with the contrast that brings (average gradient
  0.81, Fujifilm's figure, which the traced curve reproduces). Mid-grey sits
  where a meter set to EI 1600 puts it, so shadows fall onto the toe as they
  do on film shot at 1600. Fujifilm publishes no MTF and no granularity, so it
  takes Tri-X's measured sharpness, and grain of RMS 23: Tri-X's 17 scaled by
  the square root of the two films' speed points, as granularity goes for one
  emulsion technology.
- **Tri-X 400 (Push 2) is Tri-X shot at EI 1600** and given Kodak's D-76 time
  for a two-stop push, 10 3/4 minutes. Kodak plots Tri-X at 6, 8, 10 and 12
  minutes, and the curves move steadily with time (contrast index 0.58 at 8,
  0.68 at 10, 0.79 at 12), so the push curve is interpolated between the 10 and
  12 minute ones along exposure at each density. A push buys contrast, not
  shadow speed: the curve's own ISO speed point is 501. Metered at 1600,
  mid-grey sits 0.40 over fog where Tri-X at 400 has it at 0.64, two stops
  under it the film is all but clear (0.07), and from mid-grey up its slope is
  a quarter steeper (0.75 against 0.61). Printed mid-grey on mid-grey at
  Multigrade's own grade 1, as every print here starts, those empty shadows
  come out dark grey and only the highlights show the push; the hard pushed
  print is a printer's harder grade, Contrast 90 for grade 2 or 70 for grade 3
  (Auto Contrast keeps both ends' detail, so it will not do it). Grain is RMS
  19: the same grains, each developed to more silver, and granularity goes as
  the square root of the density per grain (Selwyn), so Tri-X's 17 times the
  root of the two slopes, 0.718 against 0.581. The sharpness is Tri-X's.
- **T-Max P3200 and Delta 3200 are shot at EI 3200.** Kodak and Ilford rate
  both about ISO 1000 and give times for EI 3200: Kodak's 12 minutes in T-MAX
  Developer, between its 11 and 13 minute curves, and Ilford's 9 minutes in
  MICROPHEN, one of its own. Mid-grey sits where a meter set to EI 3200 puts
  it; Delta 3200's sheet plots relative exposure, so Ilford's ISO 1000 places
  its axis first (`docs/profiles.md`). Kodak's March 2018 edition of P3200's
  sheet plots curves three stops slower than the film's own rating; the April
  2019 revision agrees with it and is the one read. Grain is P3200's 18 (in
  D-76, at its nominal EI 800), which Delta 3200, with no figure from Ilford,
  takes too, each pushed as Tri-X's is: 20.1 and 20.2.
- **Double-X 5222 prints on 2302, and is projected.** Kodak's black-and-white
  camera negative for motion pictures, rated EI 250 in daylight and 200 under
  tungsten, prints on Kodak's black-and-white release print film, 2302, which
  is projected as 2383 is. Double-X's own contrast, 0.66, times 2302's, 2.78,
  gives the projected print about 1.8: the hard, luminous look of a
  black-and-white release print, where on Multigrade the same negative prints
  much like Tri-X. Mid-grey sits at Kodak's normal exposure for its motion
  picture films, 10/EI. 2302 is blue-sensitive: it sees nothing past 500 nm.
- **On colour paper** a silver negative prints neutral at mid-grey: agx's table
  of neutral filtration only covers its own colour pairs, so the filtration is
  solved for this case — magenta and yellow until a printed mid-grey has no
  colour. A colour negative on Multigrade prints in plain grey.
- **Impossible colours are pulled in.** Deep in a shadow, demosaicing noise can
  produce a colour no light has — a negative X, Y or Z, outside the
  chromaticity triangle. agx clamps the spectral LUT's coordinate, which lands
  such a pixel on the LUT's edge, an extreme purple-red; three colour layers
  share it out, but one silver layer sees it as several times brighter than it
  is, and the dark inside of an ear printed as a light patch on Tri-X. For
  black-and-white stocks it is pulled back towards white onto the triangle's
  edge instead. Colour stocks keep agx's clamp, which the parity references
  hold them to.

## Instant prints

**Polaroid 553**, **Polapan Pro 100** and **Polacolor 559**, Polaroid's 4x5
peel-apart films, each from Polaroid Corporation's data sheet of 1999, are a
group of their own. An instant film is its own print: the exposure develops
straight into the picture, which is seen by reflection. The app shows it as it
shows a slide, white-pointed on its base, here the print's paper white, its
D-min, with a print's black, about 1.7 to 1.9 in density; it is never printed
on paper, and the picture is laid on the 4x5 print's own image, 117.5 x 88.9
mm, whatever the film format, which the inspector does not offer for them.

**Processing** picks the temperature the print develops at, among the three
each sheet plots it at: 55, 70 and 95 F (13, 21 and 35 C), each its own curves
and nothing between. 70 F is their normal. Cold, the prints come out slower
and softer, hot faster and harder, with the colour shifts Polacolor's sheet
draws. The exposure stays where you set it, as a meter's would: the sheets
open up a third of a stop to a stop for cold processing.

Polacolor's sheet covers the Polacolor ER of T-669 pack film too. It plots no
dye spectra, so its dyes are those of the set, of agx's slides and papers, that
view its curves most neutral, Fujifilm's Crystal Archive; and as its sheet
draws its print's green 0.1 to 0.4 denser than its red and blue, its greys run
magenta with any of them, a* +6 at mid-grey and +10 in the shadows: the magenta
shadows Polacolor is known for (`docs/profiles.md`).

## How shadows and highlights are controlled

This is the part the app is really for. Every control is exactly identity at its
default, so a slider at zero is provably doing nothing.

The sliders are named the way Capture One and Lightroom name them — Brightness,
Contrast, Shadows, Highlights, Blacks, Whites, Temperature, Tint — and positive
always means brighter. Underneath, each one drives a darkroom quantity, and the
tooltip always tells you which and shows its current physical value.
**Settings (⌘,) → Control names → Darkroom** relabels everything to the
underlying controls.

| Slider | What it really is |
|---|---|
| Brightness | a midtone move on the print's lightness: mid-grey moves most, paper black and white not at all |
| Print exposure | the enlarger timer, in stops — every tone moves, rolling into toe and shoulder instead of clipping |
| Contrast | the paper's contrast grade, as an ISO range value (R115 neutral) |
| Shadow / Highlight contrast | split grade: the hard-filter and soft-filter halves of a split-grade print |
| Shadows / Highlights | lightness moves confined to the dark or light half of the print |
| Blacks / Whites | the toe and shoulder — how each end of the scale rolls off |
| Blacks / Whites range | how far each roll-off reaches into the tonal scale |
| Midtone contrast | an anchor-preserving midtone gamma |
| Temperature / Tint | the enlarger's yellow and magenta dichroic filters |
| Highlight protection | paper pre-flash |

**Reset exposure**, **Reset tone**, **Reset colour** and **Reset film character**
each put their own section back to its defaults.

Brightness, Shadows and Highlights are defined on the print's *lightness* —
paper black to paper white, linear in L*, computed from the paper's own dyes —
rather than on density. Density is logarithmic: on an RA-4 paper the shadows
take up three quarters of it, so weights placed in density reached deep into
the midtones from one side and barely cleared paper white on the other, and at
full travel Highlights folded the curve back on itself. On lightness each
control keeps to its band: Brightness peaks at the paper's own mid-grey and
fades to nothing at either end; Shadows acts hardest in the deep shadows just
above black (around L* 15) and is gone just short of mid-grey; Highlights
mirrors it just below white. None of the three moves paper black or paper
white — Blacks and Whites do that — so a deep shadow can be lifted much further
than it can be darkened before it runs into black, and the same for highlights
the other way: ±100 means the most each direction can do smoothly.

The three are applied as one density change to all three dye layers at once,
looked up by their mean, rather than to each layer separately. The same curve
per layer lifts a skin tone's yellow and magenta (near mid-grey) far more than
its cyan (near white), which turned a face 15° toward yellow; moved together,
a tone gets lighter without changing hue, which is also what a print-exposure
change does. No setting, alone or combined, can reverse a tone: each band stops
short of where it could, and the curve's slope is floored for extreme
combinations.

The split-contrast and regional-colour zones use the same lightness scale, set
around where the paper prints an 18% grey.

**Colour crossover** exists because a dichroic filter can only shift a whole dye
layer in parallel — it cannot fix crossover, where shadows cast one colour and
highlights the complement. The per-layer trims can.

The Print's histogram is counted from the print on screen, in the values the
file will hold, so it cannot drift out of step with the image.

## Curves and the histogram

The Print opens with the finished print's histogram and, under it, point
curves on the print: **RGB** for all three channels together, and **Red**,
**Green** and **Blue** for each, which act after RGB.

- **The histogram** counts the print's pixels at each of the 256 values an
  8-bit file would hold, per channel, as the print is finished: curves and
  bloom and glow included. Red, green and blue are laid over one another and
  added, so they show white where they agree. A mark at either end shows a
  channel piled up at black or at white, in that channel's colour, once more
  than 0.05% of the print is there.
- **The curves** act on the print as its file encodes it, with the output
  space's own transfer curve: the values the histogram shows. Click to add a
  point (on the curve, if the click is close to it), drag it, and drag it off
  the graph to take it away. The end points set where black and white fall.
  The curve through the points is a monotone cubic, Fritsch and Butland's
  (SciPy's PCHIP), so it never overshoots them: a curve pulled up stays below
  white between its points, and a rising one never turns back on itself.
  Behind the curve is the histogram of what it is given, so the points can be
  put where the print's tones are.

The curves come after the film, the paper and the scan, so they change
nothing the film or the paper does, and the print meters read the print
before them: an auto never chases a curve. They run on the GPU, last, on the
linear print the export writes, so the screen and the file carry them alike.
Straight, they are skipped, and the print is bit for bit what it was without
them. They travel with Copy and Paste Settings and with presets, Reset tone
straightens them, and a newly opened image starts without them, as it does
with the tone sliders.

## Dodge & burn

Masks change print exposure, so a burn rides the full characteristic curve the
way a real one does. Three shapes: **polygon** (Catmull-Rom smoothed — a cut
card has no sharp corners either), **oval** (three control points defining an
affine frame, so tilt and shear are free), and **gradient** (the graduated card
edge, where handle spacing *is* the softness). Any mask can be inverted.

Each mask carries stops, feather, and a **local grade** in ISO-R points —
burning through a different filter, which on variable-contrast paper is what a
hard-filter burn actually is.

![Dodge & burn: an oval that brightens a taxi at night, on Fujifilm Superia 1600 with glow](docs/images/dodge-burn.jpg)

## Mask lines

The eye at the end of Graduated Exposure's buttons and of Dodge & Burn's, or
**Show or Hide Mask Lines** (⇧⌘H, in the View menu), takes the lines of the
masks and the gradients off the print, to judge it without them: they go on
acting, and only their lines go. Choosing a mask or gradient to edit, or adding
one, shows them again.

## Crop, turn and level

The print's shape, in Stills. **Crop** (⌘R, in the toolbar or Crop & Straighten
in the inspector) shows the whole frame, turned and levelled, with the crop on
it. Drag a corner or an edge to size the crop, or inside it to move it, then
Done (Return) keeps it and Cancel (Escape) goes back.

- **Proportions:** Original, 3:2, 4:3, 5:4, 7:6, 65:24, Custom (any width to
  height) or Free. The button beside them stands the crop up or lays it down. A
  fixed proportion holds to the pixel at any size: drawn on the preview, a 4:5
  crop exports at 4:5. In the Windows fork the menu names each proportion as it
  stands on the picture, so on an upright picture 5:4 reads 4:5 and 7:6 reads
  6:7.
- **Turns and mirrors:** a quarter turn either way (⌘[ and ⌘]), and mirrors left
  to right and top to bottom. They move pixels without changing them.
- **Levelling:** Straighten turns the picture up to 45° either way. With Level
  on, a line drawn along a horizon or an upright levels the picture to it. The
  crop shrinks as far as it must to stay inside the picture, and grows back
  when the picture is levelled back.

It is the print that is shaped, as an enlarger's easel and a trimmer would
shape it. The film is exposed, given its halation and developed whole, so a
light just outside the crop still haloes into it. The developed negative is
then turned, levelled and cropped with the print, and the grain, the print and
bloom and glow are made at the print's own size. A crop keeps the frame's
pixels at their size, so it enlarges the grain as cropping a print does.

The grain is drawn after the levelling, on the print's own pixels, so it is as
crisp between the frame's pixels as on them. Levelling is bicubic, and goes no
further than the four nearest pixels, so edges do not ring. The preview of a tight crop is the
preview's own pixels enlarged; Preview size, in Settings, goes to 4096.

The meters read only what the crop keeps, turned back upright, so turning or
mirroring a print never changes how it is printed. While a crop is being drawn
they hold the reading they had, and read the new crop when it is done. Masks
and gradients stay where they were drawn on the frame, and a new one starts in
the middle of the print as it stands.

The crop belongs to its frame. It stays out of Copy and Paste Settings, out of
a newly opened image, and out of LUTs. The Motion mode has none.

## Grain

Each stock's grain is its datasheet's. The sheets give a diffuse RMS
granularity — the density fluctuation through a 48 um aperture, times 1000:

| Read at | Stocks |
|---|---|
| visual density 1.0 over the minimum | Fujifilm's, Agfa's and Konica's colour negatives and Fujifilm's slides, from their sheets |
| gross visual density 1.0 | Kodak's slides |
| net silver density 1.0 | Tri-X, T-Max 100, T-Max P3200, Double-X, APX 25, 100 and 400, Neopan 100 Acros II |
| Print Grain Index | Kodak's colour negatives for stills: four units are a just-noticeable step, and doubling the enlargement adds 22, so a difference of d is a factor of 2 to the power d/22. The scale is set at Portra 400 = 4, where Kodak's own curves put Vision3 250D and 500T and Fujifilm puts Pro 400H |
| per layer, against density | Kodak Vision3 50D, 250D and 500T, and EXR 50D and 200T. Vision3 200T's sheet repeats 500T's plot, so 200T sits between 50D and 250D at the 100-speed grain Kodak claims for it, and Verita 200D between them at its own speed |

A few publish nothing: Ilford's films and Neopan 1600 are derived as noted above,
Reala 500D takes Eterna 500's figure, Ultramax 400 takes Gold 200's, Phoenix
200 takes Superia 1600's, and 5251 EXR 200T's curves. Konica's Impresa 50
takes Konica's own step from Centuria Super 100 to 1600 (4 to 6 over four
stops), carried down one stop to its ISO 50: 3.6. Polaroid's sheets give none:
Polapan Pro 100 and Polacolor 559 take an estimate of 4, and 553, rated ISO
800, Polapan's 4 stepped to its speed as Agfa's range steps, 6.2. Pushed stocks
take their
normal figure times the root of the slope ratio at mid-grey (Selwyn: the same
grains, each developed to more density).

The grain follows the density the way the film's does. Kodak's Vision3 curves
show every layer coarsest just above the fog, where only the fast emulsion has
developed, then levelling off as the slower ones fill in, and blue — the
yellow-dye layer — about twice as grainy as red and green. Every colour
negative without curves of its own follows that measured shape at its own
sheet's level; the EXR stocks have theirs, and 5251 takes EXR 200T's. Slides
and black-and-white films publish no curve, so theirs comes from spektrafilm's
counting model on each stock's own emulsion layers.

It is drawn per emulsion layer, fast, medium and slow. Each layer's grain
follows Selwyn's law — the fluctuation over an area A has a variance that goes
as 1/A — so a pixel draws noise of the variance its area on the film calls for,
and the noise is spread over the layer's dye clouds or silver clumps. Their size
is micrometres on the film, larger for a grainier stock and for its fast
layer, and the same whatever the pixel pitch. So the preview and a full-size
export carry the same grain at the same viewing size, and cropping enlarges it.
Grain size scales the clouds, and the grain's coarseness with them.

Printing is not linear, so grain shifts a region's average colour, by more
where pixels are smaller. The grain's mirror image is printed as well, and the
mean of the two prints holds that shift and none of the texture; each region is
scaled back to the grain-free light by it, which keeps the grain's coarse
structure as well as its fine one.

## Bloom and glow

Two optional effects work on the finished print's highlights, before it is
encoded for the screen or a file. Both blur the frame's brightest areas; they
differ in what they do with them. Bloom spreads the highlights into their
surroundings without making anything brighter. Glow adds their light on top.

- **Bloom** is diffusion, like a mist filter on the lens: bright areas bleed
  softly into the darker ones round them, edges near lights and bright skies
  soften, and contrast falls around the highlights. It is the Photoshop
  "Pro Mist" recipe, on display values as in Photoshop: the highlights above
  Threshold are selected, blurred and laid back with Lighten. Lighten raises
  a darker pixel towards the colour of the highlight spreading over it, never
  past it, so nothing comes out brighter than the highlight it came from and
  nothing burns out. Screen and Add, under More, brighten as well. Haze adds
  the veil such a filter lays over the whole frame: a share of all the light,
  spread wide, which lifts the shadows by what it takes from the highlights.
- **Glow** adds light, like the halo round a street lamp on a damp night. The
  blurred highlights are added to the picture in linear light, the way stray
  light adds up, so a light source and what is near it get brighter, and the
  halo takes the light's colour. A soft shoulder rolls the sum off towards
  white instead of clipping it. It follows NegPy's glow.

In the Windows fork, holding Alt while dragging a Bloom or Glow slider shows
the selection in grey instead of the picture, as Lightroom and darktable show
a mask: white is fully selected, black not at all. Threshold and its softness
show the highlights selected; the other sliders show them spread by the
effect's size.

Bloom suits a soft, low-contrast look, such as a backlit portrait; glow makes
lamps, windows and reflections shine. Used together, the bloom goes on first.

Sizes are fractions of the frame's long edge, so the preview blooms exactly as
the full-size export does, and a crop enlarges them as it enlarges the grain.
They run in Core Image on the renderer's own texture and command buffer, in
float throughout, so a 16-bit TIFF keeps its precision. Both are off by default
and travel with the look to the next image. The Motion mode adds a halation
effect; Stills leaves it out, since the film model's own halation, the physical
one, does that job here.

## Before / After

**Original** (`\`, in the toolbar) shows the picture before film and paper: the
RAW as macOS renders it by default, as Preview and Photos show it, as shot. It
takes the print's place, turned, levelled and cropped as the print is, so
switching between the two moves nothing; a label says which is on screen. It is
decoded the first time it is asked for, about 0.3 s for a 45 MP frame, and
switching is immediate after that.

## The loupe

**Loupe** (⌘L, in the toolbar) lays a square over the print that shows it at
100%: one pixel of the full-size export to one pixel of the screen. Drag it
over the print. It shows what the export will: the grain, the halation, the
couplers' edges and the sharpness at the size they come out at, which a
fitted preview cannot.

### Magnifications (Windows)

On Windows the loupe is round and magnifies the print as the window shows it,
as a loupe magnifies the print it lies on, by the steps real loupes for negatives and slides
are made in: 2x, 3x, 4x, 5x, 6x, 8x, 10x and 16x (Peak and Kaiser 2x,
Rodenstock 3x, Peak, Kaiser and Rodenstock 4x, Peak 5x, Rodenstock 6x, Peak and
Kaiser 8x, Schneider 10x, and the top of Peak's 8-16x zoom). 6x shows the
fitted print 6 times as large. With Photographic control names 100% (pixel for pixel) is a
step too, and takes the place of a magnification within a fifth of it, so the
steps never read 100% then 104%; with Darkroom names there are only the
magnifications. Scroll over the loupe to step (up for more, 4x to 5x to 6x to
8x), or choose a step from the arrow beside the Loupe button or from Edit >
Loupe Magnification. The step is kept between launches. Choosing one opens the
loupe. Past the print's edges the loupe shows the surround the print lies on.

**Labels.** With **Darkroom** control names (Settings, Interface) the loupe's
label shows the magnification, "8x"; with **Photographic** names it shows
the zoom in %, which is screen pixels per pixel of the export. The menu
lists each step with the
other name beside it, and above them the fitted print's own zoom.

```
fitted zoom = the print's width on screen (px) / the print's width (px)
zoom        = magnification × fitted zoom      (100% = one export pixel to one screen pixel)
```

**More pixels give a lower % at the same magnification.** The window fits the
whole print into the same width whatever its pixels, so a picture with more
of them is shown smaller per pixel, and 8x of it is a lower %. A larger window
gives a higher %. With the print 1320 screen pixels wide (a 1080p screen with
the sidebar and the inspector open):

| Picture | fitted | 4x | 8x | 16x | 100% is |
|---|---|---|---|---|---|
| 16 MP (4928 × 3264) | 27% | 107% | 214% | 429% | 3.7x |
| 24 MP (6000 × 4000) | 22% | 88% | 176% | 352% | 4.5x |
| 45.7 MP (8256 × 5504) | 16% | 64% | 128% | 256% | 6.3x |
| 100 MP (11648 × 8736) | 11% | 45% | 91% | 181% | 8.8x |

Steps past 800% are left out.

**Why not the negative.** A loupe on a light table magnifies the negative:
8x shows 1 mm of film as 8 mm. That depends on the film format and the
screen's size in mm, and the fitted window already shows a 120 negative about
4x and a 35 mm one approx. 10x, so the lower steps would magnify little or
nothing. The steps therefore apply to the print as it is seen, like a loupe on
a print, so 2x always doubles what the window shows. The film format still
decides the sizes of the grain, the halation and the lens on the print, which
the loupe shows as the export has them.

**Which pixels it shows.** Where the loupe's circle needs at most 1024 × 1024
pixels of the export (on a 1080p screen at 100% scaling, from a zoom of approx. 29%), that part is printed
from the picture at full size as the export prints it and scaled to the zoom:
averaged down below 100%, filtered up above it. Below that the loupe enlarges
the preview's print, which also shows at once under every step while a part
is printed. A part also takes in the reach of every blur around it, so with a
lens's wide bokeh or wide glows a part can need more GPU memory than there is;
the loupe then halves the largest part it prints for that picture and enlarges
the preview past it, instead of failing. A part that took more than 40 ms is
printed again only once a drag pauses (0.4 s) or ends: while dragging, the preview's
print moves with the loupe and the last part stays where it lies on the
print.

**With a lens.** A lens's blur reaches far: with a soft-focus profile a part of
170 pixels needs a box of 2800 × 2800 around it, 350 to 780 ms a part on an
RX 6700 XT. So the loupe also makes the whole frame through the lens once, as
the export does, and keeps it while the lens's settings stay; a part printed
from it needs only the film and paper around it, 9 ms. A 24 MP frame takes
approx. 6 seconds of the graphics card. It is made a tile at a time (65 to
380 ms each), and only while nothing else needs the card: not while the loupe
moves or prints a part, a slider redraws the picture, a picture is opened or
exported, or a menu item is previewed. The loupe says how far it is (*Lens at
full size… 40%*).

Where the lens blurs, a draft of that frame is made first (*Lens at full
size (draft)… 40%*). Its blur is gathered from 192 points a pixel, as
in the preview, instead of the export's 1,536, which is an eighth of
the blur's
work. What is in focus is as sharp in the draft as in the frame itself; the
edges of blurred discs are softer. Until the draft is whole the loupe prints
its part with the lens drawn the same way, which follows a slider; from then
on its parts come from the draft, wherever the loupe goes. Once the loupe has
rested 0.3 s, the place under it is printed as the export draws it, and when
the frame itself is whole every part is.

The frame of the lens's settings before the last change is kept as well, so
undoing and redoing a change of the lens (Ctrl+Z, Ctrl+Y) changes between the
two prints under the loupe at once, without making either frame again. Each
frame takes 16 bytes a pixel of the computer's memory, not the graphics
card's (384 MB for 24 MP, 640 MB for 40 MP). Where less memory is free than
three frames and 2 GB, only the frame in use is kept and no draft is made.

![The loupe at 100% over Venice in fog, on Kodak EXR 200T printed on Fujifilm F-CP 3519](docs/images/loupe.jpg)

While the loupe is open the picture is held at full size on the GPU, decoded
as the export decodes it: about half a second for a 45 MP Nikon Z 7 frame,
which then holds 720 MB until the loupe is put away. Only the part under the
loupe is printed, with the values the preview resolved, from a box of the frame wide
enough for every blur and the grain's filters to reach into it, so it draws the
same grains and the same dodges and burns as the whole print. Bloom and glow
reach further than a part can hold, up to 8% of the frame's long edge, and
take the light from beyond it from the preview's print. The loupe's pixels are
the exported file's to 1 of 255. A move takes about 6 ms on a 45 MP frame,
16 ms with bloom and glow on a levelled print.

## Surround

Three canvas backgrounds — dark, middle grey (L* 50) and white — on a segmented
control in the toolbar, or ⌘B to cycle.

Brightness and colour are judged against their surround, not in isolation: the
same print reads heavy against white and washed against black, which is exactly
why a darkroom uses a neutral wall and why every printing standard specifies
one. Flipping between the three is how you tell a genuinely dark print from one
that only looks dark.

It changes nothing about the render — it is a viewing preference, kept out of
`Recipe` so it never lands in a sidecar.

## Settings

**Settings** (⌘,) holds what belongs to the app rather than to a picture, and
keeps it between launches. Its General tab:

- **Text size.** Standard, Larger or Largest: the inspector and the sidebar,
  in both modes, grow as a whole by 15 or 30 %, their text, controls and width
  together, so nothing is cut short. The toolbar keeps the system's size.
- **Control names.** Photographic or Darkroom, for the Stills sliders (*How
  shadows and highlights are controlled*).
- **Preview films, papers and lenses on hover** (Windows fork). Pointing at a film,
  paper or optical profile in its menu shows the picture with it, as Lightroom previews
  presets; only a click applies it. On by default.
- **Preview size.** The Stills preview's long side, 1024 to 4096 px
  (*Performance*).
- **Save settings beside images.** A `.flx` file beside each picture or clip
  (*A folder of pictures*).
- **Comment in exported files.** What the comment in an exported picture or
  clip says: *Edited with FLX Film Lab.*, the film profile, the paper or print
  film (a slide or an instant print names none), the camera filter, each
  ticked or not, all four to begin with. Without the first it starts at the
  film profile. With none ticked, nothing is written there, and a camera's own
  comment and description stay as they were either way (*Opening and
  exporting*).
- **Updates.** Whether the app asks GitHub once a week for a newer version,
  when it last asked, and Check Now (*Download*).

Its Film & Paper tab:

- **Open with.** What a picture with no settings of its own opens with: the
  look of the picture before, its film, paper and film character with the
  exposure, tone and colour fresh, as it always has; or the default film and
  paper, everything else at its default. The first picture after launch opens
  with the defaults, and a picture with settings of its own with those.
- **Default film and paper.** Portra 400 on Portra Endura unless set; a new
  default film brings its own paper, which can then be changed.
- **The paper.** When the film changes, it follows the film, each film
  bringing the paper it is printed on by reference and a motion picture film
  its own print film; or it stays with the kind of film, colour negatives,
  motion picture negatives and black-and-white films each keeping theirs, and
  a film of another kind bringing back the paper last used with it. In Stills
  and Motion.

Its Films tab chooses which films the Film menu lists, in Stills and Motion:
every film, in the menu's groups and order, ticked or not, with Show All and
Hide All for each group. A film left out keeps working: a picture, clip or
preset that uses it opens with it, and the menu shows it while it is in use.
Films a later version adds are shown.

A picture's colour space and gamut compression stay in the inspector's Output
section: they belong to the picture, and travel with its settings and
presets.

In the Windows fork, the comment settings above move to a fourth tab,
**Export**, which also holds:

- **Output colour space.** This is either each picture's own (as above), or
  one colour space that every picture gets whenever it gets settings: when it
  opens with no settings of its own, from a preset, from pasted settings and
  with Reset All. It overrides the one the preset or copied picture brings.
  The Output section still changes it for the picture on screen.
- **Render in tiles.** Export and Export Selected render a still in tiles, for
  less GPU memory and at the cost of speed. The print is the same. It is the
  same setting as the switch in the Output section and is kept for every
  picture.
- **Comment in exported files**, with **Lens** as a fifth item.

The fork also splits the General tab so that no tab needs scrolling. General
keeps Text size, Control names, *Single-panel mode*, *Full tooltip text*
(every tooltip shows its full text at once instead of only while Alt is
held), Save settings beside
images and Updates. **Preview** holds Preview size, Monitor and *Preview films,
papers and lenses on hover*. **Lenses** holds *Show base lenses of all
formats*, the lens cache limit with *Clear lens cache*, *Trace all lenses*
(which traces every lens that is not traced yet in the background, so that
none is grey in the Lens Browser; the 48 traced lenses take approx. 1 to 2
minutes and 175 MB, and a Stop button ends it), and **Experimental** (*Lens blur from a depth map*). The fork's own settings show one line under
the control; hovering that line shows the full text.

## Motion mode: log video

FLX Film Lab's Motion mode (the video camera in the toolbar, or ⌘2) grades log
clips — Nikon N-Log, Panasonic V-Log, Apple Log and Apple Log 2, Fujifilm
F-Log and F-Log2, Canon Log 2 and 3, Sony S-Log3, Insta360 I-Log — with the
same engine, Portra 800 printed on Portra Endura by default, and writes the
graded clip.

Every stage of the engine that works pixel by pixel — film exposure,
development, the couplers' colour, the enlarger, the paper and its tone
controls, the scan — is a fixed function of the pixel's own colour, so it is
sampled once on a 65³ lattice and interpolated. A bake is one render of the
lattice, about 10 ms, so every slider move re-bakes and the frame on screen
redraws at once, playing or paused. Each frame is read straight off its
decoded Y′CbCr planes — no colour management, no conversion — into the log
format's own values, looked up, and then given bloom, glow and halation in
Core Image. Preview and export run the same code; the effects' sizes follow
the frame, so the smaller preview blooms the way the full-size export does.

**Grain.** Under Grain, each finished frame gets the film's own grain, after
the look and the effects, and every frame new grains, as every frame of film
is a new piece of emulsion. It is the grain the Stills mode draws: each
layer's Selwyn coefficient from the stock's data at the negative density that
prints the pixel's tone, with its dye clouds, mixed as the print mixes the
negative's layers. How the print answers each layer is read off the look's
grey scale, rendered through the engine with each layer of the negative a
little denser and thinner. On a flat grey it measures within 1% of the Stills
mode's grain at the same size on the film, from 5 stops under to 3 over, its
colour included, and it leaves the frame's light where it was. Its size
follows the gauge the clip is taken to be shot on: Super 16 (12.52 × 7.41 mm),
Super 35 (24.89 × 18.66 mm), or 65 mm 5-perf (52.48 × 23.01 mm), the negative
a 70 mm print is made from, with the frame laid on it as large as it fits. A
4K frame's grain takes about 10 ms on an M4 Pro. The exported LUT has none: no
table can.

**N-Log in.** The curve is Nikon's (N-Log Specification 1.0.0), defined on
10-bit code values: an 18% grey records at code 372, scene black at 127. A Zf
(firmware 2.00) writes those code values as they are into full-range 10-bit
HEVC tagged BT.709, so they read straight off the file. Nikon gives N-Log's
primaries as BT.2020, which is already the engine's working space. Levels and
the Y′CbCr matrix follow the file's own tags and can be overridden under Log
Input. Hovering over the picture shows the code values under the pointer, and
the stops from grey — a grey card exposed the way Nikon recommends reads 372,
and prints as mid-grey at Exposure 0.

**Other log formats.** V-Log (Lumix) is defined on code values like N-Log —
grey at 433, black at 128 — but in V-Gamut, wider than BT.2020, so its decode
adds a matrix; Apple Log (iPhone 15 Pro and later) is BT.2020 but defined on
the 0–1 signal once the file's levels are out, not on code values, so a
video-range file reads differently; Apple Log 2 (iPhone 17 Pro and later) is
Apple Log's curve in Apple Wide Gamut. The grade kernel hands the baked look
whichever value the format is defined on, and the look is baked for that
format, so each one prints the light it recorded: an 18% grey prints the same
from all of them.

Fujifilm's F-Log and F-Log2 (Fujifilm's data sheets), Canon Log 2 and 3
(Canon's input transform, v1.2) and Sony's S-Log3 (Sony's technical summary),
with their constants as colour-science gives them, are all defined on code
values, like N-Log: an 18% grey records at code 470, 400, 407, 351 and 420,
scene black at 95 (128 for Canon Log 3). F-Log and F-Log2 record in F-Gamut,
which is BT.2020; Canon's in Cinema Gamut and Sony's in S-Gamut3.Cine or
S-Gamut3, which all reach outside BT.2020, so their decode adds a matrix
derived from the primaries each maker publishes. `lutchecks` holds every
curve to colour-science's value for an 18% grey and every matrix to
colour-science's, and the same scene prints the same through each as through
N-Log.

Insta360's I-Log (Insta360's 10-bit I-Log white paper, June 2026) is defined
on code values too: an 18% grey records at code 432 and scene black at 93,
and code 1023 is 6.9 stops over grey. It records in BT.2020, so its decode is
the curve alone. colour-science does not have it, so `lutchecks` holds it to
the white paper's own table.

Apple tags its log footage (Core Video's log transfer function), so an iPhone
clip is recognised; a Sony camera names its curve and gamut in the
NonRealTimeMeta XML it writes into the file. Otherwise the camera's maker
decides: a Lumix records V-Log, a Fujifilm F-Log2 where the model has it and
F-Log before, a Canon most often Canon Log 3 (Canon Log 2 has to be chosen),
a Sony with no XML S-Log3 in S-Gamut3.Cine, an Insta360 I-Log (its clips are
tagged BT.709 whatever they hold); anything else is taken for N-Log, which a
Zf writes untagged. A real Lumix S1H clip is read as V-Log this way; none of
it has been tried on a real Fujifilm, Canon, Sony or Insta360 file yet. The
format shown under Log Input says which it was, and can be overridden for
that clip: the next one is read from its own tags. Read as N-Log, an Apple Log
clip's grey card would print at L* 71 instead of 49.

**A folder of clips.** Open Folder (⇧⌘O) in the Motion mode lists a folder's
clips in the same sidebar as the Stills mode's pictures, each shown by a frame
of it (*A folder of pictures*): graded with its look, for a clip with a look of
its own, and otherwise log footage as QuickTime shows it. The flags work as
there, and so does keeping each clip's look and flag between launches, in the
library and, by the same setting, beside the clip. **Copy Look** and **Paste
Look** (⇧⌘C, ⇧⌘V) take a grade from one clip to another, and from the sidebar
to every clip selected; each keeps how its own footage is read. **Export
Selected** (⇧⌘E) writes each clip selected, one after another, with its own
look, in the format and for the displays chosen in the toolbar; a clip never
opened gets the look on screen, metered for itself.

**Exposure, and slides.** At Exposure 0 a clip prints the way it was
exposed. That suits a negative, which holds seven to nine stops above an 18%
grey, but a slide runs to clear film about one and a half stops above it, and
N-Log keeps six: printed as shot, a bright wall goes blank and the picture
reads flat and washed — which is why slide film is exposed for its
highlights. *Auto exposure* (on by default) does that once per clip: in each
of nine frames spread across it, the level only the brightest 2% of the picture
exceeds; the middle of those across the clip, so one shot of a window does not
darken the rest; then, with the Stills mode's half-stop margin and partial pull,
exposure is pulled down only as far as the stock needs to hold it, and never
more than two stops. It never brightens, so negatives print exactly as shot;
on a bright indoor Zf clip Ektachrome is pulled 0.4 EV and Velvia 50 0.8.
Lamps, windows and speculars burn out, as they would on the real film. Moving
the slider takes over from the meter.

**White balance** happens in the camera, before N-Log. A fixed 5500 K on the
camera is what loading daylight film was: tungsten light then goes orange, as
it would on Portra. For a tungsten stock 3200 K is the film's own light, and
daylight goes blue unless it is shot through an 85. Temperature and Tint
correct it the way a lab would, with the enlarger's filters.

**Black and white.** Tri-X, Tri-X Push 2, T-Max 100, T-Max P3200, HP5 Plus,
Ilford's Delta 100, 400 and 3200, FP4 Plus, Pan F Plus and Ortho Plus, Neopan
100 Acros II and Neopan 1600, and APX 25, 100 and 400 print on Multigrade, as in
Stills: picking one moves the print onto silver paper, which has no colour to
balance, and the same camera filters (Wratten 47, 58, 8, 22 and 25) sit under
Film & Paper. Double-X 5222, Kodak's black-and-white motion picture negative,
prints on its release print film, 2302, as a cinema would show it. The halation
effect, red on colour film, glows grey in a black-and-white picture.

**Motion picture film, filters and instant prints, as in Stills.** A motion
picture film prints on its own print film, or the one last chosen for motion
picture film (*Settings*), colour films take the 81C, 812,
82A, 82C, 85 and 85B under Film & Paper, and Polaroid's instant prints are
seen as the
prints they are, processed at 70 F.

**What a frame cannot carry.** Grain, the film's own halation, coupler
diffusion, dodge and burn and the meters depend on neighbouring pixels or on
the whole frame, so they are not in the look. Grain goes on the finished
frames instead (*Grain*, above); the halation effect stands in for the film's
own.

**Out.** ProRes 422 or 10-bit HEVC, chosen beside Export in the toolbar as a
still's format is, with how hard it compresses beside that, each choice
showing the data rate it comes to for the clip on screen. ProRes takes no
rate: Proxy, LT, 422 and HQ each come out near Apple's target, 45, 102, 147
and 220 Mbit/s at 1080p 29.97 and four times that at 4K. HEVC's four levels
are HEVC's own limits (ITU-T H.265, Annex A): each level of the standard says
how large a picture, how many of them a second and how many Mbit/s a player
that declares it decodes. Standard is the most the level the clip needs
allows, at High tier: 100 Mbit/s for 4K up to 30 fps (level 5), 160 up to 60
(5.1) and 240 up to 120 (5.2); 30, 50 and 100 for HD. High and Maximum are
the next two levels' limits and Smaller half of Standard: 50, 100, 160 and
240 Mbit/s for 4K at 30 fps, 80, 160, 240 and 480 at 60. Cameras' own HEVC
sits on the same steps: a Sony FX5's 4K is 30, 50 or 100 Mbit/s at 24 fps
and 45, 75 or 150 at 60, a Lumix S1II's 150, 200 and 300 at 30, 60 and 120.
Nothing in HEVC favours a rate between them: 104 Mbit/s kept 1% more grain
than 100, for 4% more data. Or a rate set in Mbit/s. Each file is labelled
with the lowest level and tier that hold it, as cameras label theirs;
VideoToolbox, which encodes it, labels Main tier only and climbs levels with
the rate, so a 4K 30 fps file at 100 Mbit/s would say level 6.1, an 8K
level, and above 240 Mbit/s level 7, which few players know. What the levels
keep of the film's grain, the hardest thing in a clip to compress because it
is new in every frame, was measured on 4K footage from a Nikon, a Lumix and
an iPhone: at 4K 30 fps about 50%, 60%, 70% and 75% of the grain survives,
against the uncompressed frames, and at 60 fps a little less, as a camera's
would. ProRes 422 HQ keeps 98–99%, so it is the one to grade further from.
Without grain the picture levels off at 57–58 dB PSNR from 1 or 2 bits a
pixel, and HEVC writes less than it aims for. The status line says
the rate the file came out at. The audio is copied as it is, rotation and metadata kept,
with FLX Film Lab, the film and the paper as its software and description,
tagged Rec.709. macOS and iOS decode Rec.709 video with a 1.961
power (measured with VideoToolbox, not assumed), so *Apple displays* writes the
values with its inverse and QuickTime, Photos and Safari show exactly what the
preview shows; *Rec.709 broadcast* writes for a BT.1886 (2.4) reference
display, which a Mac then shows lighter and flatter.

**A LUT for other software.** Export LUT…, or headless:

```bash
./build.sh lut
./build/flxlut "Portra 800 on Endura.cube" --exposure 0.3 --grade 105
```

A 65-point .cube, N-Log code values / 1023 in — how DaVinci Resolve hands a
full-range Zf clip to a LUT — and Rec.709 BT.1886 out (the app's Export LUT…
writes the open clip's own format: V-Log, F-Log, Canon Log, S-Log3 and I-Log
the same way, Apple Log on its signal); `--input video-levels` is for video-range
files and `--output apple` writes for Apple displays;
`--film kodak_tri_x_400 --filter red` bakes Tri-X shot through a red filter,
`--film kodak_exr_200t --filter 85b` EXR 200T through an 85B.
Per-pixel only, like the app's look. The app's Export LUT… follows the open
clip's own range.

`--input applelog` takes Apple Log from an iPhone 15 Pro or later instead
(Apple Log Profile White Paper, 2023: BT.2020 primaries, the curve defined on
the 0–1 signal). For the phone itself:

```bash
./build/flxlut "Portra 800 on Portra Endura - Apple Log 33.cube" --input applelog --output apple --size 33
./build/flxlut "Fuji C200 on Crystal Archive II - Apple Log 33.cube" --film fujifilm_c200 --input applelog --output apple --size 33
```

33 points is the size camera and editing apps on a phone accept most widely;
from Apple Log a 33-point table stays within dE2000 0.6–0.9 (p99) of the
engine, a 65-point one within 0.2–0.3.

`--input applelog2` takes Apple Log 2, which iPhone 17 Pro and later record
when Settings > Camera > Formats > ProRes Log Video Encoding is set to Log 2
(Log is still offered). It keeps Apple Log's curve but records in Apple Wide
Gamut, wider than BT.2020 (its blue primary lies outside the spectral locus,
like V-Gamut's). Apple publishes only the primaries, so the decode's matrix is
derived from them, the way OpenColorIO's built-in transform does, and
`lutchecks` holds it to OpenColorIO's own test value. The two are not
interchangeable: Log 2 footage through an Apple Log table is off by dE2000 1.5
on average and 8 at p99, most of it in saturated colours.

`--input vlog` takes Panasonic V-Log (V-Log/V-Gamut Reference Manual), for a
Lumix camera's Real Time LUT, which applies one table to both photos and
movies. V-Log is defined on code values like N-Log — grey at 433, black at
128 — but its primaries are V-Gamut, wider than BT.2020, so the decode adds a
matrix into the engine's working space. For the camera the table wants 33
points (the most it reads), full-range data and the sRGB curve (exact for a
JPEG or HEIF, between the two video curves for a movie); `flxlut` writes the
camera's base Photo Style under the title (`#LUMIXPHOTOSTYLE VLOG` — V-Log is
also what the camera assumes without it), leaves out the optional DOMAIN
lines and keeps every value inside 0–1. File names for an SD card in FAT32
are at most eight letters and digits:

```bash
./build/flxlut PORTR800.cube --film kodak_portra_800 --input vlog --output srgb --size 33
./build/flxlut TRIXRED.cube --film kodak_tri_x_400 --filter red --input vlog --output srgb --size 33
./build/flxlut P800MXDR.cube --film kodak_portra_800 --exposure 1 --grade 134 --shadow-grade -16 \
               --input vlog --output srgb --size 33
```

The last is a "Max DR" Portra for a camera set to −1 EV: the print exposure
puts the midtones back within 2.3 L* of the normal table, and a softer print
(R134, the shadows held with a harder shadow grade) spreads the highlights from
+2 to +5 stops over 13.6 L* instead of 10.8, with channel headroom for the sun
and lamps, at a stop of shadow noise: worth it at a camera's base ISO, not at
its highest.

`python3 tools/lut/vlog_pack.py` bakes the V-Log pack that goes out with a
release: every stock this way, on its reference paper (Portra 800's pushes
aside), Tri-X through its five filters, and EXR 200T and 5251 through the
filters that convert them for daylight. Tri-X, pushed and through its filters
too, HP5 Plus and T-Max 100 print at Contrast +20 (R102), as they look flat at
R115. It writes
`build/FLX-Film-Lab-V-Log-LUTs-<version>.zip`, with a read-me for the camera,
and the release workflow attaches it to each release.

`--input flog`, `flog2`, `clog2`, `clog3`, `slog3` (S-Gamut3.Cine) and
`slog3-sgamut3` take the other cameras' log, on code values / 1023; each has
a `-video-levels` twin for a video-range file as Resolve hands it. A 65-point
table stays within dE2000 0.2–0.9 (p99) of the engine for all of them, a
33-point one within 0.5–1.0, except Canon Log 3 at 2.6: its errors gather
three to five stops under grey, where its straight shadow segment meets the
log.

```bash
./build.sh lutchecks
./build.sh motiontest
./build.sh motionapptest
```

The first checks the N-Log curve against Nikon's published values, every
other format's curve and matrix as above, the lattice order, and
interpolation: a 65-point LUT stays within dE2000 0.31
(p99, worst 0.78) of rendering each pixel through the engine on scene colours.
The second writes synthetic N-Log with exact 10-bit code values (HEVC Main10,
BT.2020 tags, a tone on the audio) and checks the decode reads the codes back,
a graded frame is the engine's print of them (worst dE 0.37), the exports
decode — the way QuickTime decodes them — to what the preview shows (worst
dE 0.24), and audio, frame order, timing, partial ranges, cancelling and
rotation survive; the same chart written in each of the other formats grades
to the engine's print of its light (worst dE 0.65), with the grey card
printing within 0.1 L* of N-Log's, and each is read for what it is from its
tags or its camera's metadata. The third opens, grades, switches and
exports clips through the app's model, including an Apple Log clip known by
its tag and a format chosen by hand. A 3840×2160 frame grades in 2.3 ms, 15 ms with all three
effects on; the preview draws it in 6 ms.

Checked on a real Zf clip as well as synthetic N-Log: full range, values out
to 1023, the darkest pixels just above black at 127. The one thing a file
cannot say is whether the BT.709 matrix tag is the matrix the camera used;
on that clip reading it as BT.2020 instead moves the graded picture by dE2000
0.4 on average, 1.2 at p99 — a frame of a colour chart would settle it.

## Windows

`windows/` is FLX Film Lab for Windows: both modes, Stills and Motion, on the
same engine and the same film data, ported to C++20 and GLSL compute on Qt
6.12, and checked against the Mac app's engine stage by stage: its prints are
within ΔE2000 0.09 of the Mac's, on Direct3D 12 and 11 as on Metal. It decodes
RAW files itself, with RawSpeed and, for what RawSpeed lacks, LibRaw, and gives
each camera Apple's colour, measured from macOS's own decoding, so a picture's
colour is the Mac app's; lens correction comes from the camera's own file, or
from Lensfun's database. `windows/README.md` says how it is built and checked.
The Mac remains the main development platform: the Windows app receives limited
testing, on a single configuration, Windows 11 with an NVIDIA RTX graphics
card.

Two compressed RAW modes it cannot read, and says so when one is opened:
Nikon's High Efficiency RAW (HE and HE★), which no open decoder reads yet, and
Sony's lossless compressed RAW at M and S size. Shoot Lossless compressed on
the Nikon, or convert its files to DNG with Adobe DNG Converter; on the Sony,
the L size opens. A camera whose colour has not been measured from macOS yet,
the Sony A7R V and A7R VI among them, gets Adobe's colour matrix instead:
close, not the same.

It asks Windows how much of the graphics card's memory it may use, and fits
in it: a 45 MP picture decodes on the GPU in about 7 GB, so where the card has
less free, the CPU decodes it, by the same arithmetic, in a few seconds. An
export whose whole print would not fit is printed in tiles, each as part of
the whole print, with margins for every blur that reaches into it, so the
tiles come out as the whole print's pixels; the loupe prints its part the same
way, with only that part on the card. On a card with 8 GB a 45 MP export
peaks near 6 GB. Bloom and glow at their widest reach thousands of pixels; on
a small card a tile or the loupe holds less, and their farthest light is
missing there. The preview's own share is its size's, about 1.6 GB at
2560 px with a crop and the effects.

## Build and run

Needs macOS 26+ on Apple Silicon, and the Command Line Tools. **Xcode is not
required** — there is no `.xcodeproj`. With Xcode and its Metal Toolchain
component (`xcodebuild -downloadComponent MetalToolchain`), the build compiles
the shaders ahead into Metal libraries the app loads; without, the app compiles
`FLXFilmLab/Resources/Shaders/flx.metal` as it starts, about half a second the
first time. With Xcode, its actool also compiles the layered icon
(`FLXFilmLab/Resources/AppIcon.icon`), which macOS draws in Liquid Glass and in
its dark, clear and tinted forms; without, the app carries the flat
`AppIcon.icns`. The build uses the SDK the releases are built with, 26.5, when
it is installed, so the app behaves here as it will for everyone.

```bash
./build.sh run
```

That produces **`FLX Film Lab.app` in this folder** and launches it — double-click
it there, or drag it to /Applications. `./build.sh install` copies it there for
you.

Other targets:

```bash
./build.sh parity
./build.sh checks
./build.sh apptest
```

The first runs the numeric parity harness against reference renders from the
real Python pipeline; the second checks the app's own defaults, which parity
cannot reach (see Verification below); the third drives the document model
through opening, editing and switching images, on generated test files.

The tools and the test suites build against one module of the shared code,
compiled once into `build/core` and again only when one of its sources
changes, so after the first each builds in seconds.

`./build.sh strict` typechecks every source as the older Swift on GitHub's
macOS runners does. A newer Swift accepts some long expressions that one gives
up on; with its newer constraint-solver shortcuts turned off, it gives up on
the same ones. It needs Swift 6.4 or newer.

With only the Command Line Tools installed, `build.sh` compiles against the
newest SDK whose SwiftUI does not need Xcode's macro plugin (the macOS 27 SDK
does), and says so when it falls back. It also names that SDK to the linker,
which otherwise recorded the toolchain's default in the binary. macOS runs an
app as the SDK it records behaves, so a build here now behaves as the release,
built on GitHub with Xcode 26, does.

## Command line

The same engine, headless:

```bash
./build.sh render
./build/flxrender in.NEF out.tif --film kodak_ektar_100 --grade 95 --shadows 0.3
```

`--list` prints the available stocks; `--dump-recipe` prints a recipe JSON you
can edit and pass back with `--recipe`. `--wb` takes a white balance by its
stored name (`"Daylight D55"`, `"Tungsten 3200 K"`, ...), `--filter` a
camera filter (`red`, `85b`, ...), and `--processing` an instant print's
processing temperature (55, 70 or 95, in F). `--long-edge 2048` writes the
print at that long edge, shrunk from the full-size print as Export shrinks it;
`--size` instead decodes the picture at that size and prints it there, as the
preview does.

## Verification

`tests/parity` is the check that this is a faithful port rather than a plausible
imitation. `tools/bake/bake_reference.py` renders fixed inputs — a grey wedge, a
ColorChecker under D55, saturated primaries at eight exposures, and 4096 random
samples — through the *real* Python pipeline in `lut_mode` (its deterministic
per-pixel regime), capturing every intermediate tap. The Swift harness runs the
same inputs through Metal and compares.

Current state, across six combinations — four through the full print chain
(including a positive slide film and a cine print film) and two through the
direct transparency path:

```
log_e_film   max |Δ| = 0.00000      (bit-exact)
cmy_film     max |Δ| = 0.00000      (bit-exact)
rgb_out      max |Δ| = 0.00060      (float32 rounding through the 81-band integral)
             max |Δ| = 0.00000      on the transparency path (bit-exact)
72/72 tap comparisons within tolerance
```

It is worth running when anything changes: it has already caught a positive-film
interpolation-axis bug, a wrong D-max in the coupler pass, and a tone-LUT axis
that let a clamped region bleed into a slide's highlights. The references carry
the app's own departures from agx (`stock_overrides.py`, and the couplers
inverted on the engine's finer grid), so what it checks is the port.

Parity can only check agx's own configuration — no metered exposure, no
light-table white balance, no gamut compression, sRGB out — so the app's
defaults need checks of their own:

```bash
./build.sh checks
```

These assert properties rather than reference values. Each of them failed
before the fix it guards.
- **Exposure and white balance:** the metered exposure reaches the film stage;
  the decode keeps the darkest light the sensor recorded; the daylight white
  balances decode at the CIE daylights, and Tungsten 3200 K at the Planckian
  3200 K; graduated exposure, linear or oval and inside or out, changes what the
  film receives, and only where it covers.
- **Filters:** every colour film takes the 81C, 812, 82A, 82C, 85 and 85B; on a
  slide a grey card keeps its lightness as they warm or cool it; the tungsten
  films, balanced for a 3200 K lamp, print daylight blue, through the 85 a
  little cool and through the 85B a little warm and as light as in their own
  light, and a 3000 K and a 2800 K lamp warm, near neutral through the 82A and
  the 82C;
  black-and-white films print a grey card the same through every filter.
- **Tone:** Brightness, Shadows and Highlights stay in their own bands; Auto
  Contrast fits the frame instead of crushing it; Temperature and Tint move
  prints and slides the same way; gamut compression leaves in-gamut colour
  alone and holds hue for the rest.
- **Films and papers:** every slide renders a grey wedge neutral, or as its
  sheet draws it (Kodak's Elite Chromes blue, Polacolor magenta), and its clear
  base white, and is as sharp as its datasheet's MTF one stop under mid-grey,
  keeping that edge effect deeper down; every colour negative built from a
  datasheet prints a full tonal range with a neutral mid-grey; the motion
  picture print films built here print any negative's greys, Fujifilm's with
  less chroma than 2383; black-and-white stocks print every pixel neutral,
  grain included, on silver paper and print film and a neutral mid-grey on
  colour paper, render a blue lighter than a red of the same luminance, and
  never print an impossible colour lighter than its luminance.
- **Instant prints:** each is its sheet's print at 55, 70 and 95 F and nothing
  between, is never printed on paper, lies on its own 4x5 frame, and is as
  sharp as its sheet's MTF on the print.
- **Grain:** every stock gives its datasheet's RMS granularity, in a pattern of
  its own; grain is the film's size whatever the pixels', so an export seen at
  the preview's size has the preview's grain and the print keeps the
  negative's coarse grain; it averages to the grain-free colour region by
  region without pushing a pixel below zero.
- **Effects and output:** Camera sharpness keeps the file's detail and the
  film's colour; bloom and glow land on their highlight and scale with the
  frame; every output space survives a 16-bit TIFF round trip through
  ColorSync.

For the crop they check the following:
- a turned, mirrored or cropped print is the frame's pixels moved, masks and
  all;
- a levelled print is printed from the levelled negative, with its grain as
  strong between the frame's pixels as on them;
- crops keep their proportions, inside the picture;
- the meters read only the crop.

## Performance

On an M4 Pro, a 45 MP Nikon NEF:

| | |
|---|---|
| Full-resolution render | 0.32 s |
| Full pipeline incl. decode and JPEG write | 1.4 s |
| Preview frame, print or tone slider (2560 px) | ~17 ms |
| Preview frame, exposure or film-character slider | ~42 ms |
| Loupe, reading the picture at full size (once) | 0.49 s |
| Loupe, each move or slider tick (600 × 600 px) | ~6 ms |

The preview is 2560 pixels on its long side. Preview size, in Settings, also
offers 1024, 2048, 3072 and 4096, and the choice is kept between launches. At
2048 the two sliders take about 12 and 27 ms, at 3072 about 23 and 61, and at
4096 about 38 and 104, for a Mac with the GPU for it. A file smaller than the
preview size is shown at its own size; the preview never enlarges it. Of
those times grain takes about 11 and 20 ms at 2560, and 0.15 s of the
full-resolution render: its three emulsion layers, and printing its mirror
image, which keeps the colour without taking the grain's coarse structure away
(*Grain*). While only the controls after the enlarger move (Brightness,
Density, Contrast, Shadows, Highlights, preflash, dodging and burning), the
light each negative passed in the enlarger is kept from the frame before, so
the print stage neither integrates the spectra again nor prints the grain's
mirror.

The preview is made from the picture decoded at its size: Core Image's
Lanczos shrinks the camera's light before the film sees it, each channel held
to the darkest and lightest light within the filter's reach, as a smaller
export is held (*Opening and exporting*). Unheld, the dark side of a bright
light rang below black: no exposure at all, which the film printed as a black
speck beside lamps at night and the sun through branches.

The preview renders on its own actor (`App/RenderEngine.swift`), never on the
main thread, so the controls stay responsive whatever a frame costs; while one
frame renders, further slider ticks collapse into one follow-up with the latest
values. The window redraws only what a change touches. A finished frame
redraws the print, the status line and the histogram; the inspector waits
for its own values (`PrintPreview`). A slider tick remakes only the
inspector's section it is in (`Redrawn`). Dragging a slider on a 24 MP frame,
the main thread spends about 8 ms a tick. Each stage is skipped when nothing it
depends on changed: the developed
negative is reused while only print controls move, the meters keep their
reading of the frame, and dodge-and-burn masks are redrawn only when their
shape changes.

Past 12 MP the intermediates drop to half precision, because ten image-sized
float32 buffers would be 7 GB at full resolution. The parity harness and the
preview stay in float32, up to a 4096-pixel preview of a 3:2 frame (11.2 MP);
one of a 4:3 frame (12.6 MP) works in half precision, as its export does.

## Building profiles from datasheets

Every profile built here is read off its manufacturer's datasheet by the
scripts in `tools/bake`: vector plots straight from the PDF's drawing commands,
calibrated on each plot's own ticks and labels, and bitmaps traced on their own
grids. A profile takes from its sheet everything the sheet gives: the
characteristic curves, the spectral sensitivities, the dye spectra or the
spectral density of a neutral and of D-min, the MTF, the granularity, the speed
and what the sheet says of its colour. A donor, one of spektrafilm's measured
profiles, supplies only what no sheet of the film or its sister stocks has, and
each profile records that split in its `datasource` field.

- `docs/profiles.md` says how each stock was built, and where a sheet disagrees
  with itself;
- `docs/building-profiles.md` holds the rules every new one is held to;
- `docs/datasheets.md` lists the sheets, by title and number, and the file name
  each is expected under in `film spec sheets/`.

The datasheets themselves are not part of this source: they are the
manufacturers' documents. The app and its tests do not need them.

Note that a film's ISO rating does not change the render. agx normalises every
stock so mid-grey lands at the same place, because the ISO is what you dial into
the meter — switching stocks should change the character of the curve, not the
exposure.

## Rebuilding the data packs

Only needed if you change what gets baked, or want to pick up new upstream
profiles.

```bash
conda create -n flx-bake python=3.13
conda activate flx-bake
pip install "numpy~=2.4" "scipy~=1.17" "colour-science~=0.4.6" "scikit-image~=0.26" \
            "matplotlib~=3.10" "opt-einsum~=3.4.0" "numba~=0.64" "pyfftw~=0.15.0" \
            "OpenImageIO~=3.1.11" "exiv2~=0.18.1" lensfunpy rawpy
pip install --no-deps -e /path/to/spektrafilm

python tools/bake/build_profiles.py   # -> profiles/  (datasheet-derived stocks)
python tools/bake/build_bw_profiles.py  # -> profiles/  (black-and-white stocks)
python tools/bake/build_print_profiles.py  # -> profiles/  (the motion picture print films)
python tools/bake/build_paper_profiles.py  # -> profiles/  (Fujifilm's Crystal Archive papers)
python tools/bake/build_instant_profiles.py  # -> profiles/  (the Polaroid instant prints)
python tools/bake/bake_packs.py       # -> FLXFilmLab/Resources/packs
python tools/bake/bake_reference.py   # -> tests/parity
python tools/icon/make_fork_icon.py   # -> macOS .icns, Windows .ico, and repository previews
```

## Layout

```
FLXFilmLab/
  App/         SwiftUI entry point and mode switch, the document model, the folder, its library and
               thumbnails, and the off-main render engine
  Engine/      Metal renderer, CPU-side model evaluation, RAW decode, export
  Effects/     bloom, glow and halation, used by both modes
  Model/       data-pack decoding, the recipe, shared constants
  UI/          canvas, inspector and its controls, the sidebar, Settings, curves, crop, mask and
               loupe overlays
  Resources/   baked packs + flx.metal (compiled ahead, or at launch)
  Motion/      the Motion mode
    App/       the clip model
    Video/     frame pipeline, playback, preview, export, look baking
    UI/        preview canvas, transport, inspector
    Resources/ motion.metal (compiled ahead, or at launch)
profiles/      film profiles this repo builds from datasheets
tools/bake/    Python: datasheet extraction, packs, parity references
tools/icon/    the app icon builders, .icns and .icon
tools/render/  headless CLI renderer
tools/lut/     flxlut: a look as a .cube for each log format the Motion mode reads
tools/optics/  the fork's lens profile generator: generate.py, the prescriptions in designs.json,
               the look models (basis.py) and their checks
windows/       FLX Film Lab for Windows (windows/README.md)
tests/parity/  numeric harness
tests/checks/  the app's defaults and invariants, which parity cannot reach
tests/app/     the document model: open, edit, switch images
tests/lut/     the LUT baker and the log curves
tests/motion/  the video path, on synthetic footage in every log format
tests/motionapp/  the grader's model: open, grade, switch, export
tests/common/  colour helpers the suites share
tools/ci/      how CI runs the suites
docs/          profiles.md how each profile is built, building-profiles.md the rules,
               datasheets.md the manufacturer sheets, images/ the screenshots
```

## Licence

The code is GPLv3, as spektrafilm's is (`LICENSE`). The film and paper data,
`FLXFilmLab/Resources/packs/` and `profiles/`, is CC BY-SA 4.0, as spektrafilm's
profiles are. spektrafilm's profiles are by Andrea Volpato; those built here, in
`profiles/`, are by Felix Jablonka, author of FLX Film Lab, in spektrafilm's
profile format and for its film model. The exceptions are the historic stocks
that this fork adds (the dry plates of 1922, the contact papers of 1920 and
the albumen paper),
which this fork derives itself from published data with the same builders
(`NOTICE.md`).
The original FLX app icon is © Felix Jablonka, all rights reserved, so
Post-Analog Film Lab uses an icon of its own. `NOTICE.md` lists everything this builds on.

Film, paper, filter, camera and format names (Kodak, Fujifilm, Agfa, Ilford,
HARMAN, Konica, Polaroid, Tiffen, Nikon, Panasonic, Apple, Canon, Sony,
Insta360 and their products) are trademarks of their owners, used here only to
say what a profile or a format models. FLX Film Lab is
not affiliated with or endorsed by any of them.

[agx]: https://github.com/andreavolpato/spektrafilm
[negpy]: https://github.com/marcinz606/NegPy
