# Lens backlog

Lenses that were tried for the lens library and did not make it into the menu, with the reason and what was tried, so they can be picked up later. Each lens batch updates this list.

## Failed the lens checks

| Lens | Source | What fails | What was tried |
|---|---|---|---|
| Biogon 38 mm f/4.5 (1954), Hasselblad Super Wide | US 2,721,499, Example 2 (transcription checked against the text: 0.92f, 0.254f, 0.255f; traces to f = 100.06) | Hard flag `widerBlursLess` 0.258 (limit 0.25) at field 0.65: a wider aperture draws less blur there. | Different `clearField` values, other formats and looks: the number stays the same. Not explained; maybe the aperture nodes' interpolation, or a fault in the transcription that the stated values do not catch. |
| Nikkor-N Auto 28 mm f/2 (1970), Nikon F | US 3,736,049, the embodiment (transcription checked against the scan; the front converter traces exactly to the stated fc = 1406.3) | Render rig: the preview's spot at f/2 is 29 % larger than the export's (4.5 against 3.5 px at field 0.45), and `strayRay` reaches 8.1. The whole lens also traces to f = 99.32 and back focus 133.4 against 100.0 and 136.1 stated; no single misread value in the master lens explains both. | Stop midway in the 20.28 air space between L6 and L7 (as the patent describes); the close-range spacing kept at infinity. Not tried: other stop positions, a second reading of the master lens's values by someone else. |

## Kept, with a doubt

| Lens | Doubt |
|---|---|
| Aero-Ektar 178 mm f/2.5 (1942), US 2,343,627 | Traces to f = 99.77 and back focus 68.1 against 70.5 stated. No single misread value explains both; only a first thickness of 5.31 fits both. Kept with the printed values (noted in its `assumptions`). |
| Super-Angulon 75 mm f/5.6 (1966), US 3,376,091 Table I | Traces to f = 100.11 and back focus 67.83 against 68.46 stated; every value confirmed on a 400 dpi scan, and Table II also misses its stated back focus. Kept. |
| Protar 240 mm f/18 (1890), US 444,714 Table I | The table matches a 400 dpi scan in every value, and the two members trace to 1.126 and 3.334 against 1.127 and 3.378 stated. Traced, the example has strong coma and spherical aberration at f/18: at the edge of 4x5 inch at f/22 it resolves approx. 10 lines per mm, where a Bausch & Lomb Protar Series V of 183 mm gave 42 on film ([Perez and Thalmann](https://photosketchpad.blogspot.com/2012/03/large-format-lens-resolution-tests-from.html)). Reversing the lens or moving the stop does not improve it. Kept as the patent example, with this difference in its assumptions. |
| Angulon 90 mm f/6.8 (1930), US 1,882,530 | The table matches the scan. The example's field is wavy: halfway to the corner the sharpest image lies approx. 1.3 mm in front of the film plane, which gives approx. 14 lines per mm there at f/16 against 60 measured on film (Perez and Thalmann). The patent was matched to the Angulon by a finding aid, so the lens that was sold may be a later computation. |
| Apo-Lanthar 150 mm f/4.5 (1954), US 2,645,154 | The table matches the scan. Halfway to the corner the sagittal image lies 0.6 to 0.9 mm in front of the film plane, which gives approx. 38 lines per mm at f/11 against 67 measured on film (Perez and Thalmann). |
| Super-Angulon 90 mm f/8, US 2,781,695 | Named 1954 after the patent's priority; sources only say it was sold from the mid-1950s. |
| Russar 70 mm f/8, US 2,516,724 Example II | Which sold Russar this aerial example became is not stated; named after the patent's year (1946). |
| Super-Takumar 50 mm f/1.4 (1966), US 3,451,745 | The patent's only example is an f/1.2 design (f = 100, 42 degrees); the production lens has the same seven elements in six groups but opens to f/1.4. Used at f/1.4 and marked `design-family`. |
| Canon 35 mm f/1.8 (1956), US 2,854,890 | The description and claim 2 differ in r10 (4.250 / 4.259) and in V7 (53.5 / 55.3); the description's values are used. Release year: sources give April 1956 and 1957. |
| Petzval portrait lens 150 mm f/3.4 (1840), von Rohr 1899 p. 250 | The thicknesses of all four lenses and one air space are von Rohr's own assumptions, and the table gives only nD: the Abbe numbers (crown 60.5, flint 40.6) are FLX's choice of period glass, set so each cemented pair is achromatic. |
| Steinheil Aplanat 210 mm f/8 (1866), von Rohr 1899 p. 294 | As printed (inner lenses 1.3 thick at f=100) the inner menisci thin to nothing inside the f/8 bundle: f/8.3 on the axis and a fifth of the light in the corners, a hard fail. The inner lenses are made 1.5 thick, which moves f by 0.45 %. Only nD is given: the Abbe numbers (36.6 and 42.0) follow von Rohr's dispersion ratio 1.213 from a chosen dense flint. |

## Not available as a source

| Lens | Why |
|---|---|
| Biotar 58 mm f/2 (Helios-44's model) | DE 485,798 scan could not be reached; the Speed Panchro took its place in batch 1. |
| Mamiya Sekor SF C 150 mm f/4, Fujinon GW690 90 mm f/3.5, Fujinon GSW690 65 mm f/5.6 | Japanese patents without a PDF on Google Patents. |
| Rapid Rectilinear (Dallmeyer, 1866) | No published prescription: von Rohr 1899 has only Dallmeyer's wide-angle rectilinear (p. 214, without refractive indices, not traced) and says the rapid form came about the end of 1868 (p. 215). The Steinheil Aplanat of 1866, the same type, is in the menu in its place. |
| Trioplan, Noct-Nikkor, Noctilux, Canon 50 mm f/0.95, Pentax 67 105 mm f/2.4, Xenotar 80 mm f/2.8, Plasmat / Symmar, Imagon, Verito | No patent with a full prescription found. |
| Flektogon 20 mm f/4 (1963) | GB 978,797 has no PDF on Google Patents (batch 4). |

## Not done yet

| Lens | Source | State |
|---|---|---|
| Protar (1890), other forms | US 444,714 Tables II to IV | Only the wide-angle f/18 form of Table I is in the menu. |
| Elmar 50 mm f/3.5 (1925) | DE 343,086 | No PDF on Google Patents (Espacenet not tried). |
| Kodak f/3.5 four-element lens (1938) | US 2,165,328 (Aklin, Altman), two examples | PDF read; which Ektar it became is unclear, so not transcribed. |
| Kodak aerial M-type 10 or 12 inch f/3.5 (1958) | US 2,983,193 (Schade) | PDF read; the patent names no product, so not transcribed. |
| Kodak Petzval-type lens (1948) | US 2,500,046 (Schade) | A projection and cine lens with a field flattener; no camera lens to match it to. |
| Super-Symmar HM 120 mm f/5.6 | US 4,773,745 was given for it, but that patent is a compact wide-angle lens (Schitthof, Schneider, 1988) | Patent number to be found again. |
| Planar 80 mm f/2.8 for the Graflex XL | US 2,799,207, Embodiment I (read once) | Skipped: which product it matches is unclear, and it would repeat the Planar 80 mm already in the menu. |
| Other lenses in von Rohr 1899 | Tables with radii, thicknesses and nD (no dispersion): French landscape lens (p. 93), Dallmeyer Triple achromatic (170), Globe lens (174), Ross Doublet (177), Dallmeyer Rapid landscape lens (178), Schroeder Concentric (234), Petzval Orthoskop (250), Busch Pantoskop (281), Steinheil Aplanat 2nd form and Landschaftsaplanat (298), Portraitaplanat 1874 (301), Antiplanet (303), Mittenzwei portrait lenses (343, 344), Rudolph anastigmats (357 to 374), Goerz Doppel-Anastigmat (376), Collinear II (385) | Book read (archive.org `theorieundgesch00rohrgoog`, public domain); not transcribed. |
