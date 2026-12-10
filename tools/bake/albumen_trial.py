"""TRIAL, not for release: can a black-and-white paper print a coloured silver image?

A gold-toned albumen print's silver is purple-brown, not neutral. The profile
format carries a paper's image as three identical channels of one spectral
density (`channel_density`, a third each); the engine sums them per
wavelength, multiplies by the viewing light and integrates against the CIE
observer (windows/engine SetupBuilder, `print_and_scan.comp`). Nothing there
assumes the spectrum is flat, so a tinted spectrum should give a tinted print
with no engine change. This builds one to check that on the PC.

Everything here except the curve is a reconstruction (no open numeric data for
albumen; Lorenz decided 2026-12-10 to ask no one for measurements):

- the curve is Ilford Multigrade RC Deluxe's grade 1, unchanged, so that the
  only difference from it is the colour of the image;
- the image's spectral density is a neutral part plus two bands, photolytic
  silver's (absorbs violet and blue, about 420 nm) and gold toning's (about
  540 nm); their sizes are set so that mid-grey (visual density 0.75) reads
  CIELAB a* +6, b* +10 in D50, a warm purple-brown. Those two numbers are a
  guess at a well-kept gold-toned print, not a measurement;
- the spectrum is scaled so its visual density (CIE Y in D50) equals the flat
  spectrum's: the curve keeps its meaning as visual density;
- the base is Multigrade's, a little denser in the blue (0.03 at 400 nm,
  falling to nothing by 500): the albumen layer's cream, shown as new.
"""

from __future__ import annotations

import copy
import json
from pathlib import Path

import colour
import numpy as np
from scipy.optimize import least_squares

REPO = Path(__file__).resolve().parents[2]
WL = np.arange(380.0, 781.0, 5.0)
SOURCE = REPO / "profiles" / "ilford_multigrade_rc_deluxe.json"
STOCK, NAME = "albumen_gold_toned_trial", "Albumen paper, gold-toned (trial)"
TARGET_AB = (6.0, 10.0)
MID_GREY_DENSITY = 0.75

SHAPE = colour.SpectralShape(380, 780, 5)
D50 = colour.SDS_ILLUMINANTS["D50"].copy().align(SHAPE).values
CMFS = colour.MSDS_CMFS["CIE 1931 2 Degree Standard Observer"].copy().align(SHAPE).values
WHITE = (D50[:, None] * CMFS).sum(0)


def lab(density: np.ndarray) -> np.ndarray:
    xyz = ((10 ** -density * D50)[:, None] * CMFS).sum(0) / WHITE[1]
    return colour.XYZ_to_Lab(xyz, colour.XYZ_to_xy(WHITE / WHITE[1]))


def visual(density: np.ndarray) -> float:
    y = (10 ** -density * D50 * CMFS[:, 1]).sum() / (D50 * CMFS[:, 1]).sum()
    return float(-np.log10(y))


def tone(silver: float, gold: float) -> np.ndarray:
    """Spectral density of the image, unit visual density at D = 1."""
    d = 1.0 + silver * np.exp(-((WL - 420) / 70) ** 2) + gold * np.exp(-((WL - 540) / 45) ** 2)
    # scale so that a density of 0.75 reads 0.75 visually
    k = least_squares(lambda s: [visual(s[0] * d * MID_GREY_DENSITY) - MID_GREY_DENSITY], [1.0]).x[0]
    return k * d


def fit_tone() -> np.ndarray:
    def residual(p):
        L, a, b = lab(tone(*p) * MID_GREY_DENSITY)
        return [a - TARGET_AB[0], b - TARGET_AB[1]]
    fit = least_squares(residual, [0.3, 0.2], bounds=([0, 0], [3, 3]))
    return tone(*fit.x), fit.x


def main() -> None:
    profile = json.loads(SOURCE.read_text())
    spectrum, (silver, gold) = fit_tone()
    out = copy.deepcopy(profile)
    out["info"]["stock"], out["info"]["name"] = STOCK, NAME
    out["data"]["channel_density"] = np.repeat(spectrum[:, None] / 3.0, 3, axis=1).tolist()
    base = np.asarray(profile["data"]["base_density"], float)
    out["data"]["base_density"] = (base + 0.03 * np.clip((500 - WL) / 100, 0, 1)).tolist()
    out["metadata"]["created"] = "2026-12-10"
    out["metadata"]["datasource"] = (
        "TRIAL, a reconstruction. Curve: Ilford Multigrade RC Deluxe grade 1, unchanged. Image colour: a "
        f"neutral part plus photolytic silver's band (420 nm, {silver:.2f}) and gold toning's (540 nm, "
        f"{gold:.2f}), sized so mid-grey reads a* {TARGET_AB[0]:+.0f}, b* {TARGET_AB[1]:+.0f} in D50 (a guess at "
        "a gold-toned albumen print, not a measurement), scaled to keep visual density. Base: Multigrade's, "
        "plus 0.03 at 400 nm falling to 0 at 500 nm. Built by tools/bake/albumen_trial.py.")
    path = REPO / "profiles" / f"{STOCK}.json"
    path.write_text(json.dumps(out, indent=4, allow_nan=False))
    print(path, f"silver {silver:.3f} gold {gold:.3f}")
    for d in (0.1, 0.4, 0.75, 1.2, 1.8):
        L, a, b = lab(spectrum * d + np.asarray(out["data"]["base_density"]))
        print(f"  D {d:.2f}: L* {L:5.1f}  a* {a:+5.1f}  b* {b:+5.1f}")


if __name__ == "__main__":
    main()
