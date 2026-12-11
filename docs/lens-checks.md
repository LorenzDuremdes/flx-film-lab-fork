# Per-lens checks

Every lens in the menu goes through three gates before it ships. A lens that fails a **hard** limit stays out of the menu. A lens with a **soft** flag (a number that can be the lens's own character, such as a Petzval's curved field) is looked at on its contact sheet: if it is character, it goes into the menu and the reason is written next to the flag in [audit-baseline.json](../tools/optics/audit-baseline.json). The checks were added so that many lenses can be added at once without testing each one by hand; they found the fault the PR 38 fix repaired when run against the code from before it.

| Gate | Where | Runs in |
| --- | --- | --- |
| 1. Prescription | `generate.py` (`axial_gate`) and `LensTracer.cpp`, before an atlas is written | every trace, in the app too |
| 2. Numbers on the atlas | `flxlens-audit` ([main.cpp](../windows/tools/lens-audit/main.cpp)) with the renderer's own code | release build; anywhere in seconds |
| 3. Pictures through the real kernels | [render_rig.py](../tools/optics/render_rig.py) (cloud, llvmpipe) and [lens_profiles.py](../windows/tools/compare/lens_profiles.py) (packaged app) | cloud by hand; release build (lenses a PR adds or changes) and the PC (all) |

## 1. The prescription

At the widest aperture, on the axis, at every traced focus distance, the whole green bundle must reach the image. A ray lost there means the prescription does not reach its stated speed, which is either a transcription error or a patent example slower than its claim. The trace then stops with the f-number the prescription does reach. A rim ray that the clear diameters clip counts as rounding, so a result up to 2 % slower passes. A ray that only a central obstruction blocks (a mirror lens) is no loss. With a soft-focus ring the check runs at the spacing the prescription gives, for which the clear diameters are sized.

What to do when it fails:

1. Lay the prescription next to the patent scan and correct it. Transcribe a new prescription twice, independently, and compare.
2. If it matches the scan and still fails, try another example from the same patent.
3. Otherwise the example itself is slower than its name. Declare it in `designs.json`:

   ```json
   "axialLimit": { "fNumber": 1.78, "reason": "Checked against the patent scan ..." }
   ```

   The declared f-number must lie within 5 % of what the trace finds, and the reason may not be empty. The lens keeps its name; the Lens panel says, at the apertures wider than this, that it draws about as this f-number there.

`minRays` below a quarter of the rays also needs a written `minRaysReason`.

**The lens list's data.** Every lens in the menu also needs its entry in [library.json](../tools/optics/library.json): the year it came out, maker, designer, camera, `madeFor` (the `lensFormats` keys it was made for, its own first, with `madeForLabel` for a historical plate or cine size), `designType`, `traits`, elements and groups, the patent (number, example, year published), `productMatch` (how sure it is that the example is the lens sold: `stated`, `by-specification` or `design-family`; `reconstruction`, `model` or `look` for the others) and, for a base lens, `baseReason`. Where the stops of the lens itself are recorded, `ownApertures` gives its widest and smallest f-number (the same number twice for one fixed stop), and Profile aperture notes when the chosen aperture is smaller than the lens had. A traced lens is a base lens through `"base": true` in designs.json. `check_library.py` (also in `test_optics.py`) fails for a lens without them, so the list's filters and sorting never meet an empty field. Its numbers (sharpness in focus with diffraction, averaged over the picture, at the centre and in the corners, and the corner fall-off) are in [lens-index.json](../tools/optics/lens-index.json), written by `flxlens-audit --index tools/optics/lens-index.json`: run it with every new lens and every change that moves the audit's numbers.

The Sonnar 5 cm f/1.5 and the Nikkor-N 5 cm f/1.1 match their patent scans to every digit (checked 2026-12-08) and reach approx. f/1.78 and f/1.2 on the axis: both are declared.

## 2. Numbers on the atlas: `flxlens-audit`

```
flxlens-audit [--designs FILE] [--profiles DIR] [--baseline FILE] [--write-baseline] [--json FILE] [--dump DIR] [ID ...]
```

It traces every lens of `designs.json` (C++, approx. a second each) and reads the shipped atlases of the others, then samples each atlas as the app does (`psf::sliceOf`, the same code as `psf::slice`) at every aperture node and the stops between them, every focus distance and every soft-focus position. For each slice it computes the spot `lens_bokeh.comp` draws with [LensSpot](../windows/engine/LensSpot.cpp), the C++ copy of the shader's spot sizing that the Inspector's blur readout also uses, at 21 places from the centre to the corner and 41 steps from the background through the focus to the foreground, on three formats (the lens's own, 2.3 and 7.3 times its defocus, approx. 6x9 and 8x10 for a 35 mm lens) with *Maximum radius* at 12 % of the long edge. All 23 atlases take approx. 20 s.

| Check | Level | Flagged at | What it finds |
| --- | --- | --- | --- |
| `liveRays` | hard | below 25 % | a cell with so few rays that the spot falls apart into dots |
| `previewRays` | hard | below 6 | the same in the preview, which reads a quarter or half of the rays |
| `widerBlursLess` | hard | 25 % | a wider aperture drawing less blur than a smaller one, at least half out of focus and below *Maximum radius* (the fault PR 38 repaired, 48 % and more). Below 25 % it can be the real lens: old lenses with much spherical aberration focus each aperture at its own best focus (focus shift), up to 19 % in the Dagor of 1893 |
| `axisPupil` | soft | below 90 % | the share of the widest aperture's axial bundle that reaches the image, after a central obstruction |
| `widerBlursLessNearFocus` | soft | 10 % | the same near the focus, where each aperture's own best focus (focus shift) and a curved field may cause it |
| `strayRay` | soft | 4.5 | a cell's outermost ray far beyond its spread: it sets the spot's cut-off and prefilter |
| `shrinksAwayFromFocus` | soft | 10 % | the blur getting smaller moving away from the focus (a curved field crossing the focus) |
| `fieldStep` | soft | 1.6 times | a jump in blur between neighbouring places in the frame |
| `axisRmsStoppedUm` | soft | 30 µm | the centre's spot stopped down, on a 35 mm frame |
| `cornerEVOpen` | soft | below −4 EV | corner fall-off wide open |
| `vignettingRises` | soft | 0.02 | illumination rising toward the corner |
| `stoppingDarkens` | soft | 0.02 | stopping down darkening the corner |

Each flag names where its worst value lies (aperture, distance, format, place, defocus), so the contact sheet can be read there.

**The reference.** [audit-baseline.json](../tools/optics/audit-baseline.json) keeps each lens's numbers and the flags accepted for it, each with its reason. The audit fails when:

- a lens has a flag that is not accepted for it (a new lens has none accepted: every flag is looked at first), or
- a number got worse than the reference by more than its margin, also below the flag limit. So a later change to the shader or to `PsfAtlas::sample` that moves a lens's blur shows up by name, for every lens, future ones included.

A new lens without flags passes and is added with `--write-baseline`, which keeps every lens's notes and accepted flags and replaces only the numbers. After a deliberate change that moves the numbers, run it, and say in the commit why the numbers moved. A hard flag is accepted only for a lens that already shipped, with a reason (the Sonnar and Nikkor at their widest apertures).

`--dump DIR` writes, for every lens, the slices wide open and two stops down at the farthest focus, with the spot LensSpot predicts for each case of the render rig.

## 3. Pictures through the real kernels

**In the cloud: `render_rig.py`.** It runs the app's `lens_highlights.comp`, `lens_reduce.comp` and `lens_bokeh.comp`, unchanged, through OpenGL 4.5 compute on Mesa's llvmpipe (or any GPU), with the slices `flxlens-audit --dump` wrote. The chart has a dark ground, a grey patch, fine checks, and three point lights at 0, 0.45 and 0.85 of the way to the corner. It is drawn with the whole frame behind the focus, on the lens's own format and on 8x10, at Bokeh 100, 50 and 25 %, in export quality, and at 100 % also in preview quality. Each picture is also drawn without its point lights; the difference is their light alone.

```
flxlens-audit --dump /tmp/dump
python tools/optics/render_rig.py /tmp/dump --out /tmp/sheets
```

It needs numpy, moderngl and Pillow, and all 23 lenses take approx. 15 minutes on four cores. It checks that the picture is finite and not negative, that the grey patch is within 1 % and without ripple (under 0.5 %), that each point light keeps 90 to 110 % of its light (where its spot lies inside the frame), that each spot's RMS radius is 0.7 to 1.6 times LensSpot's prediction (measured 0.97 to 1.12 on the shipped lenses), and that preview and export draw the same spot within 20 %. Light and RMS are measured over the pixels nearer each point than the others, since large spots overlap; the grey patch is judged only where no spot is wider than its distance to the patch's edges.

**A point on the optical axis** (fixed). The gather turns the lens's spot, at every pixel, towards that pixel's direction from the centre. Within a spot's radius of the centre the pixels around a point turned the spot each its own way, so the point's light was not kept: in export quality within approx. 20 %, in the preview down to 53 % for the Nikkor and 15 % for the Zuiko Reflex's ring. `lens_bokeh.comp` now draws the spot unturned within one spot radius of the axis and blends to turned at five. `render_rig.py` still reports a fault at the centre point apart, as `axis:` in amber.

**Preview against export** (fixed). The preview reads a quarter of the 128 rays (half of 64). It took every fourth pair of the atlas's golden-angle spiral, which turns by 190 degrees from one to the next, so a disc of 20 to 60 px came out as a four-armed pinwheel; it now takes from each group of four pairs the one nearest a golden-angle spiral of its own. It also widened each ray's prefilter by sqrt(stride), which drew a small aberrated spot up to a third larger than the export (the Nikkor's corner at f/1.1); now by stride^(1/4). The contact sheets show the preview next to the export.

**In the release build: `lens_profiles.py`.** The packaged app exports a synthetic DNG of the same kind for every lens in the menu, wide open and two stops down, own format and 8x10, whole and in tiles, through the whole lens stage (slices, character, diffraction) on the runner's GPU. It checks that the picture is not blank and is finite, that the grey patch is flat, that tiles equal the whole frame, and that a smaller aperture never draws a larger spot. A spot's size is the RMS radius of the inner 80 % of the point light's light, so the lens's veiling glare, which lies far from the spot, does not count, and the run prints the sizes for each lens. The contact sheets are kept as the workflow's `lens-contact-sheets` artifact. On GitHub's software GPU a lens takes approx. 4 minutes, so a pull request's run draws only the lenses it adds or changes ([changed_lenses.py](../windows/tools/compare/changed_lenses.py)), a run by hand (Actions > Release > Run workflow) draws all of them, and pushes to main and tags draw none. The whole set is drawn on the PC's GPU with `windows\tools\pc\lens-sheets.cmd` (optionally followed by lens keys), into `windows\build\lens-sheets`; close the app and run no export beside it.

## Who looks

Claude looks at every contact sheet and the list of flags of a new batch; Lorenz looks at the flagged lenses and approx. ten others. Lenses are added in batches: the first ten new ones through all three gates to set the limits, then batches of about thirty.

## Not covered

- The checks compare the renderer with itself and with the atlas; they do not compare a lens with photographs taken through it.
- A change to the shared lens code (shaders, renderer) that changes no lens's data draws no contact sheet on GitHub. `flxlens-audit` and `lens_simulation.py` still run, and the sheets are then drawn on the PC.
- The render rig draws the profile's blur (highlights, gather); slices with a depth map, focus masks, lens character, diffraction and stars are only in the packaged-app check.
