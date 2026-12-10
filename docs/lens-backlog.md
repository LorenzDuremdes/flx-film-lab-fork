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
| Super-Angulon 90 mm f/8, US 2,781,695 | Named 1954 after the patent's priority; sources only say it was sold from the mid-1950s. |
| Russar 70 mm f/8, US 2,516,724 Example II | Which sold Russar this aerial example became is not stated; named after the patent's year (1946). |
| Super-Takumar 50 mm f/1.4 (1966), US 3,451,745 | The patent's only example is an f/1.2 design (f = 100, 42 degrees); the production lens has the same seven elements in six groups but opens to f/1.4. Used at f/1.4 and marked `design-family`. |
| Canon 35 mm f/1.8 (1956), US 2,854,890 | The description and claim 2 differ in r10 (4.250 / 4.259) and in V7 (53.5 / 55.3); the description's values are used. Release year: sources give April 1956 and 1957. |

## Not available as a source

| Lens | Why |
|---|---|
| Biotar 58 mm f/2 (Helios-44's model) | DE 485,798 scan could not be reached; the Speed Panchro took its place in batch 1. |
| Mamiya Sekor SF C 150 mm f/4, Fujinon GW690 90 mm f/3.5, Fujinon GSW690 65 mm f/5.6 | Japanese patents without a PDF on Google Patents. |
| Petzval portrait lens (1840), Rapid Rectilinear (1866) | Prescriptions are probably in von Rohr 1899 (public domain), which was not reachable. |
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
