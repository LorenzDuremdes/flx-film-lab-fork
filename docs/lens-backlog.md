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
| Protar (1890) | US 444,714 | PDF downloaded, not transcribed (old patent with several tables). |
| Unar (1899) | US 660,202 | PDF downloaded, not transcribed. |
| Planar 80 mm f/2.8 for the Graflex XL | US 2,799,207, Embodiment I (read once) | Skipped: which product it matches is unclear, and it would repeat the Planar 80 mm already in the menu. |
