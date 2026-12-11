"""Two silver chloride contact papers of about 1920, as reconstructions.

A 1922 plate was printed by contact, mostly on a "gaslight" developing-out
paper: Velox for amateurs, Azo and Artura Iris for professionals (Mees, The
Fundamentals of Photography, 1921, ch. VIII). No measured curve of these papers
is online (Jones, Nutting and Mees, Phot. J. 54, 1914, and Jones, J. Franklin
Inst. 202, 1926, have them; not found). What is published, and what these
profiles are built from:

- the exposure scale, first perceptible tint to full black: Special Velox
  1:20 (log 1.30), Artura Iris 1:60 (log 1.78) (Mees, Studio Light, Aug.
  1917, "The photographic rendering of tone values IV", and Fundamentals
  1921 p. 72-77);
- the deepest black by surface: velvet reflects 4 % (D 1.40), glossy 2 %
  (D 1.70) (same);
- "short toe, long straight line, abrupt shoulder"; Artura Iris
  "distinguished by its straight curve".

So: Ilford Multigrade FB Classic grade 1's curve shape (a baryta paper, as
these were), its densities scaled to the paper's D-max, its log-exposure
axis stretched about log E 0 so that D 0.04 over the base to 0.98 D-max spans
the paper's scale. Image tone, an estimate as in albumen_trial.py: a CIELAB
target at visual density 0.75 in D50, Velox in Elon-hydroquinone neutral to a
little cold (a* 0, b* -1.5), Artura Iris a warm black (a* +1, b* +4). Base:
FB Classic's, a baryta without optical brightener: plus 0.02 at 400 nm
falling to 0 by 500. The paper's own sensitivity (silver chloride, violet
and ultraviolet) is FB Classic's: on a neutral silver negative it makes no
difference (it would for pyro stain; not modelled).

Research 2026-12-10 (historic-processes/plates-halation-paper-formats.md in
the project files); everything but the published scale and D-max is an
estimate.
"""

from __future__ import annotations

import copy
import json
from pathlib import Path

import colour
import numpy as np
from scipy.optimize import least_squares

import fork_credits

REPO = Path(__file__).resolve().parents[2]
WL = np.arange(380.0, 781.0, 5.0)
SOURCE = REPO / "profiles" / "ilford_multigrade_fb_classic.json"
MID_GREY_DENSITY = 0.75

# stock, name, D-max, log exposure scale, CIELAB a* b* at mid-grey, source note
PAPERS = (
    ("velox_special_velvet_1920", "Velox Special, velvet (1920, reconstruction)", 1.40, 1.30, (0.0, -1.5),
     "Special Velox, velvet surface: scale 1:20 (log 1.30), D-max 1.40 (4 % reflected)"),
    ("artura_iris_glossy_1920", "Artura Iris, glossy (1920, reconstruction)", 1.70, 1.78, (1.0, 4.0),
     "Artura Iris, glossy surface: scale 1:60 (log 1.78), D-max 1.70 (2 % reflected)"),
)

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


def tone(blue: float, green: float) -> np.ndarray:
    """Spectral density of the image, unit visual density at D = 1: a neutral
    part plus a band in the blue (warmer, or colder when negative) and one in
    the green (redder)."""
    d = 1.0 + blue * np.exp(-((WL - 430) / 60) ** 2) + green * np.exp(-((WL - 540) / 45) ** 2)
    k = least_squares(lambda s: [visual(s[0] * d * MID_GREY_DENSITY) - MID_GREY_DENSITY], [1.0]).x[0]
    return k * d


def fit_tone(target) -> tuple[np.ndarray, np.ndarray]:
    def residual(p):
        _, a, b = lab(tone(*p) * MID_GREY_DENSITY)
        return [a - target[0], b - target[1]]
    fit = least_squares(residual, [0.0, 0.0], bounds=([-0.5, -0.5], [3, 3]))
    return tone(*fit.x), fit.x


def stretch(le: np.ndarray, curve: np.ndarray, d_scale: float, k: float) -> np.ndarray:
    """The curve with densities times d_scale and log exposure stretched k
    times about log E 0, on the same log-exposure grid."""
    out = np.empty_like(curve)
    flat = curve.reshape(len(le), -1)
    res = out.reshape(len(le), -1)
    for j in range(flat.shape[1]):
        res[:, j] = np.interp(le / k, le, flat[:, j]) * d_scale
    return out


def build(stock, name, dmax, scale, target, note, profile) -> dict:
    data = profile["data"]
    le = np.asarray(data["log_exposure"], float)
    curve = np.asarray(data["density_curves"], float)
    layers = np.asarray(data["density_curves_layers"], float)
    src = curve[:, 0]
    src_max = float(src.max())
    s = dmax / src_max
    # log E of the source at the levels that become D 0.04 and 0.98 D-max
    lo = float(np.interp(0.04 / s, src, le))
    hi = float(np.interp(0.98 * src_max, src, le))
    k = scale / (hi - lo)

    out = copy.deepcopy(profile)
    out["info"]["stock"], out["info"]["name"] = stock, name
    out["data"]["density_curves"] = stretch(le, curve, s, k).tolist()
    out["data"]["density_curves_layers"] = stretch(le, layers, s, k).tolist()
    model = copy.deepcopy(data["density_curves_model"])
    model["centers"] = (np.asarray(model["centers"]) * k).tolist()
    model["sigmas"] = (np.asarray(model["sigmas"]) * k).tolist()
    model["amplitudes"] = (np.asarray(model["amplitudes"]) * s).tolist()
    out["data"]["density_curves_model"] = model

    spectrum, (blue, green) = fit_tone(target)
    out["data"]["channel_density"] = np.repeat(spectrum[:, None] / 3.0, 3, axis=1).tolist()
    base = np.asarray(data["base_density"], float)
    out["data"]["base_density"] = (base + 0.02 * np.clip((500 - WL) / 100, 0, 1)).tolist()
    out["metadata"]["created"] = "2026-12-10"
    # the fork's own profile: the fork's credit, not the cloned paper's
    fork_credits.apply_json(out["metadata"])
    out["metadata"]["datasource"] = (
        f"RECONSTRUCTION. {note} (Mees, Studio Light Aug. 1917; The Fundamentals of Photography, 1921). "
        f"Curve: Ilford Multigrade FB Classic grade 1's shape, densities x{s:.3f}, log exposure stretched "
        f"x{k:.3f} about log E 0 so that D 0.04 to 0.98 D-max spans the scale. Image colour: an estimate, "
        f"blue band {blue:+.2f}, green band {green:+.2f}, sized so mid-grey reads a* {target[0]:+.1f}, "
        f"b* {target[1]:+.1f} in D50, scaled to keep visual density. Base: FB Classic's plus 0.02 at 400 nm "
        "falling to 0 at 500 nm. Built by tools/bake/contact_papers_1920.py.")
    print(f"{stock}: D-max {dmax}, scale {scale}, density x{s:.3f}, log E x{k:.3f}, blue {blue:+.3f} green {green:+.3f}")
    new = np.asarray(out["data"]["density_curves"])[:, 0]
    a, b = np.interp([0.04, 0.98 * dmax], new, le)
    print(f"  D 0.04 at log E {a:+.3f}, 0.98 D-max at {b:+.3f}: span {b - a:.3f}")
    for d in (0.1, 0.4, 0.75, 1.2, dmax):
        L, aa, bb = lab(spectrum * d + np.asarray(out["data"]["base_density"]))
        print(f"  D {d:.2f}: L* {L:5.1f}  a* {aa:+5.1f}  b* {bb:+5.1f}")
    return out


def main() -> None:
    profile = json.loads(SOURCE.read_text())
    for stock, name, dmax, scale, target, note in PAPERS:
        out = build(stock, name, dmax, scale, target, note, profile)
        (REPO / "profiles" / f"{stock}.json").write_text(json.dumps(out, indent=4, allow_nan=False))


if __name__ == "__main__":
    main()
