"""A gold-toned albumen printing-out paper (approx. 1870), as a reconstruction.

The curve is measured on albumen paper; the colour is measured on its sister
process. No spectrum or CIELAB value of a fresh albumen print is published
(research of 2026-12-10, historic-processes/albumen-paper-measured.md in the
project files, which also holds the digitised data and the scripts behind the
numbers in data/albumen_paper_1870.json).

- Curve: Reilly, Severson and McCabe, "Image Deterioration in Albumen
  Photographic Prints", IIC Congress, Washington 1982, fig. 1: visual
  reflection density of a laboratory-made, double-coated, gold-toned albumen
  paper against relative log exposure. It is fitted with the engine's model of
  three cumulative Gaussian layers and continued to a maximum density of 1.90
  over the paper (the figure ends at 1.90, still rising). Log E 0 lies where
  the image density is 0.635 over the base, as on the other papers. Exposure
  scale, D 0.04 over the base to 90 % of D-max: 2.57 (Artura Iris 1.51).
- Image colour: the spectral density of a fresh gold-toned salted paper print
  (koraks, "Shades of grey", tinker.koraks.nl, 24 December 2023, i1Pro spectra
  of a step wedge): one spectrum at all densities, scaled to unit visual
  density in D50, which reproduces the measured steps within dE 0.8. The three
  channels are identical, so split grade, snap, toe and shoulder cannot shift
  the hue.
- Base: the highlight density of freshly made albumen prints (Reilly 1982,
  "Role of the Maillard reaction"): 0.10, rising by 0.03 towards 400 nm. The
  yellowing of aged prints is not part of the paper.
- Sensitivity: Ilford Multigrade FB Classic's. Printing-out silver chloride
  responds to ultraviolet and violet only, but on a neutral silver negative
  that makes no difference to the print (it would on a stained negative; not
  modelled).

Run by itself, like contact_papers_1920.py; it writes
profiles/albumen_gold_toned_1870.json. Then bake the pack with
bake_packs.py --only albumen_gold_toned_1870.
"""

from __future__ import annotations

import copy
import json
from pathlib import Path

import colour
import numpy as np
from scipy.stats import norm

import fork_credits

REPO = Path(__file__).resolve().parents[2]
SOURCE = REPO / "profiles" / "ilford_multigrade_fb_classic.json"
VALUES = Path(__file__).resolve().parent / "data" / "albumen_paper_1870.json"
STOCK = "albumen_gold_toned_1870"
NAME = "Albumen paper, gold-toned (approx. 1870, reconstruction)"

WL = np.arange(380.0, 781.0, 5.0)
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


def base_density() -> np.ndarray:
    return 0.10 + 0.03 * np.clip((520.0 - WL) / 90.0, 0.0, 1.0)


def main() -> None:
    values = json.loads(VALUES.read_text())
    assert np.allclose(values["wavelengths"], WL)
    model = values["density_curves_model"]
    centres, sigmas, amplitudes = (np.asarray(model[k], float) for k in ("centers", "sigmas", "amplitudes"))
    spectrum = np.asarray(values["image_spectrum_gold_toned"], float)

    profile = json.loads(SOURCE.read_text())
    out = copy.deepcopy(profile)
    out["info"]["stock"], out["info"]["name"] = STOCK, NAME
    le = np.asarray(profile["data"]["log_exposure"], float)

    # (256, layer, channel), the same three layers in each channel
    layers = amplitudes[None, :] * norm.cdf((le[:, None] - centres[None, :]) / sigmas[None, :])
    layers = np.repeat(layers[:, :, None], 3, axis=2)
    curves = layers.sum(axis=1)
    out["data"]["density_curves_layers"] = layers.tolist()
    out["data"]["density_curves"] = curves.tolist()
    out["data"]["density_curves_model"] = {
        "model_type": "cdfs",
        "centers": [centres.tolist()] * 3,
        "amplitudes": [amplitudes.tolist()] * 3,
        "sigmas": [sigmas.tolist()] * 3,
    }
    out["data"]["channel_density"] = np.repeat(spectrum[:, None] / 3.0, 3, axis=1).tolist()
    base = base_density()
    out["data"]["base_density"] = base.tolist()

    out["metadata"]["created"] = "2026-12-11"
    # the fork's own profile: the fork's credit, not the cloned paper's
    fork_credits.apply_json(out["metadata"])
    out["metadata"]["datasource"] = (
        "RECONSTRUCTION. The characteristic curve is the one measured on laboratory-made, gold-toned albumen "
        "paper by Reilly, Severson and McCabe (IIC Congress, Washington 1982, fig. 1), fitted with three layers "
        "and continued to a maximum density of 1.90 over the paper. The image colour is the spectral density "
        "measured on a fresh gold-toned salted paper print (koraks, tinker.koraks.nl, 2023), a single spectrum "
        "at all densities. The paper base follows the highlight density of freshly made albumen prints (Reilly "
        "1982): 0.10, rising by 0.03 towards 400 nm. The spectral sensitivity is that of Ilford Multigrade FB "
        "Classic. Built by tools/bake/albumen_paper.py.")

    d = curves[:, 0]
    assert np.all(np.diff(d) >= 0), "the curve must rise monotonically"
    dmax = float(d.max())
    lo, hi = np.interp([0.04, 0.9 * dmax], d, le)
    print(f"{STOCK}: density {d[0]:.3f} at log E {le[0]:+.0f}, {np.interp(0, le, d):.3f} at 0, {dmax:.3f} at {le[-1]:+.0f}")
    print(f"  D 0.04 at log E {lo:+.3f}, 90 % of D-max at {hi:+.3f}: scale {hi - lo:.2f}")
    print(f"  spectrum: visual density {visual(spectrum):.3f} at unit density")
    L, a, b = lab(base)
    print(f"  base alone: L* {L:5.1f}  a* {a:+5.1f}  b* {b:+5.1f}")
    for x in (-1.2, -0.8, -0.4, 0.0, 0.4, 0.8, 1.2, 2.0):
        image = float(np.interp(x, le, d))
        total = spectrum * image + base
        L, a, b = lab(total)
        print(f"  log E {x:+.1f}: image {image:.2f}  visual {visual(total):.2f}  L* {L:5.1f}  a* {a:+5.1f}  b* {b:+5.1f}")
    (REPO / "profiles" / f"{STOCK}.json").write_text(json.dumps(out, indent=4, allow_nan=False))


if __name__ == "__main__":
    main()
