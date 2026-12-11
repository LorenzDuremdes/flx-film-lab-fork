"""A reference renderer for the Autochrome, against which the app's fast model
is checked (audit point 7, 2026-12-11). Not part of the app.

The real plate samples the scene twice through the same screen: at exposure,
light passes a granule and exposes the emulsion behind it, spreads a little in
the emulsion, is developed and reversed there; at viewing, the light table's
light passes the same silver and the same granule. This script does exactly
that on a 1 um grid of a small piece of plate:

1. a jittered-grid screen of granules (12.4 um apart, shares 30/40/30,
   charcoal in the bands between them), as print_and_scan.comp draws it;
2. the scene's spectral reflectance under D55, through the compensating
   filter and each granule's own dye onto the bare emulsion
   (tools/bake/autochrome.py, without its averaged crosstalk);
3. a Gaussian spread in the emulsion (SIGMA_UM), the physical crosstalk;
4. the reversal curve and the intensification, pixel by pixel;
5. viewing under D50 through the same granules, averaged over each output
   pixel.

The fast model is the app's: the scene averaged over each output pixel, the
three granule sensitivities with the averaged crosstalk of the profile, one
density per colour per pixel, and the pixel's own granule shares at viewing.

Run from tools/bake with the bake environment:
    python3 ../autochrome/reference_render.py OUTDIR
It writes comparison sheets and prints CIELAB differences at the plate's
scale (50 um pixels, a 2400 px render of a 4x5 plate) and at the loupe's
(6 um).
"""

from __future__ import annotations

import sys
from pathlib import Path

import colour
import numpy as np
from scipy.ndimage import gaussian_filter
from scipy.spatial import cKDTree

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "bake"))
import autochrome as ac  # noqa: E402

WL = ac.WAVELENGTHS
SPACING_UM = 1000 / np.sqrt(ac.GRAINS_PER_MM2)
SIGMA_UM = 1.5          # spread in a 4 um emulsion (an estimate)
EDGE = ac.CARBON / 2.4  # charcoal band, in spacings, as print_and_scan.comp
K = 1.6                 # intensification
SIZE_UM = 600
rng = np.random.default_rng(7)


def screen_map(size: int) -> np.ndarray:
    """Granule colour (0, 1, 2; 3 the charcoal) of each 1 um cell."""
    n = int(size / SPACING_UM) + 3
    cells = np.stack(np.meshgrid(np.arange(n), np.arange(n), indexing="ij"), -1).reshape(-1, 2)
    sites = cells + rng.random(cells.shape)
    shares = ac.AREA / ac.AREA.sum()
    colours = rng.choice(3, size=len(sites), p=shares)
    tree = cKDTree(sites)
    xs = (np.arange(size) + 0.5) / SPACING_UM + 1
    q = np.stack(np.meshgrid(xs, xs, indexing="ij"), -1).reshape(-1, 2)
    d, i = tree.query(q, k=2)
    g = colours[i[:, 0]]
    g[(d[:, 1] - d[:, 0]) < EDGE] = 3
    return g.reshape(size, size)


def reflectance(kind: str) -> np.ndarray:
    s = lambda c, w: 1 / (1 + np.exp(-(WL - c) / w))  # noqa: E731
    if kind.startswith("grey"):
        return np.full(WL.size, float(kind[4:]))
    return {"red": 0.04 + 0.66 * s(600, 12), "green": 0.04 + 0.30 * np.exp(-0.5 * ((WL - 550) / 35) ** 2),
            "yellow": 0.05 + 0.75 * s(505, 12), "blue": 0.05 + 0.45 * (1 - s(490, 15))}[kind]


def scene(name: str, size: int) -> tuple[np.ndarray, list[str]]:
    """An index image into a list of reflectances."""
    y, x = np.mgrid[0:size, 0:size]
    idx = np.zeros((size, size), int)
    if name == "edge":          # oblique black and white edge
        kinds = ["grey0.03", "grey0.90"]
        idx[x + 0.35 * y > size * 0.6] = 1
    elif name == "branches":    # dark twigs, 15 and 40 um, on a bright sky
        kinds = ["grey0.60", "grey0.04"]
        for c, w in [(150, 15), (300, 40), (450, 8)]:
            idx[np.abs(x - c - 0.2 * y) < w / 2] = 1
    elif name == "flower":      # red disc on foliage
        kinds = ["green", "red"]
        idx[(x - size / 2) ** 2 + (y - size / 2) ** 2 < (size * 0.3) ** 2] = 1
    else:                       # flat patches: grey, red, yellow, blue
        kinds = ["grey0.18", "red", "yellow", "blue"]
        idx = (x * 2 // size) + 2 * (y * 2 // size)
    return idx, kinds


def setup():
    screen = ac.dyes()
    fit = ac.solve(screen)
    day = ac.light("D55")
    view = ac.light("D50")
    bare = (ac.emulsion(fit["native"], fit["red"]) * ac.compensator(fit["compensatorDensity"]))[:, None] * screen
    mixed = ac.granule_sensitivities(screen, fit["native"], fit["red"], fit["compensatorDensity"])
    grey = np.full(WL.size, 0.184)
    norm_bare = (grey[:, None] * day[:, None] * bare).sum(0)
    norm_mixed = (grey[:, None] * day[:, None] * mixed).sum(0)
    curve = ac.reversal_curve()
    cmfs = colour.MSDS_CMFS["CIE 1931 2 Degree Standard Observer"].copy().align(ac.SHAPE).values
    base = ac.base_density(screen) + ac.D_MIN
    white = (view[:, None] * cmfs).sum(0)
    clear = ((view * 10 ** -base * (screen * ac.AREA).sum(1) * (1 - ac.CARBON))[:, None] * cmfs).sum(0) / white[1]
    return dict(screen=screen, day=day, view=view, bare=bare, mixed=mixed, nb=norm_bare, nm=norm_mixed,
                curve=curve, cmfs=cmfs, base=base, white=white, clear=clear)


def density(logE, S):
    return K * np.interp(logE, ac.LOG_EXPOSURE, S["curve"])


def xyz_of(T_spec, S):
    return T_spec @ (S["view"][:, None] * S["cmfs"]) / S["white"][1]


def reference(idx, kinds, g, S, px):
    refl = np.array([reflectance(k) for k in kinds])                # (n, 81)
    expo_all = (refl * S["day"]) @ S["bare"] / S["nb"]               # (n, 3): exposure per granule colour
    E = np.zeros(idx.shape)
    for c in range(3):
        E[g == c] = expo_all[idx[g == c], c]
    # spread in the emulsion: the light under each granule reaches its neighbours
    E = gaussian_filter(E, SIGMA_UM)
    D = density(np.log10(np.maximum(E, 1e-6)), S)
    T = np.zeros(idx.shape + (3,))
    for c in range(3):
        m = g == c
        # XYZ of granule c at full transmission, times the silver
        fx = xyz_of(10 ** -S["base"] * S["screen"][:, c][None, :] / 1, S)[0]
        T[m] = fx * (10 ** -D[m])[:, None]
    return block(T, px)


def fast(idx, kinds, g, S, px):
    refl = np.array([reflectance(k) for k in kinds])
    expo_all = (refl * S["day"]) @ S["mixed"] / S["nm"]
    n = idx.shape[0] // px
    # the scene averaged over each output pixel, as the app sees it
    onehot = np.stack([(idx == i) for i in range(len(kinds))], -1).astype(float)
    frac = block(onehot, px)                                          # (n, n, kinds)
    spec = frac @ refl                                                # mean reflectance per pixel
    E = (spec * S["day"]) @ S["mixed"] / S["nm"]
    D = density(np.log10(np.maximum(E, 1e-6)), S)
    w = np.stack([block((g == c).astype(float), px) for c in range(3)], -1)
    out = np.zeros((n, n, 3))
    for c in range(3):
        fx = xyz_of(10 ** -S["base"] * S["screen"][:, c][None, :], S)[0]
        out += (w[..., c] * 10 ** -D[..., c])[..., None] * fx
    return out


def block(a, px):
    n = a.shape[0] // px
    a = a[: n * px, : n * px]
    return a.reshape(n, px, n, px, *a.shape[2:]).mean((1, 3))


def lab(xyz, S):
    wp = colour.XYZ_to_xy(S["clear"] / S["clear"][1])
    return colour.XYZ_to_Lab(xyz / S["clear"][1], wp)


def to_srgb(xyz, S):
    rgb = colour.XYZ_to_sRGB(xyz / S["clear"][1], colour.XYZ_to_xy(S["clear"] / S["clear"][1]))
    return (np.clip(rgb, 0, 1) * 255).astype(np.uint8)


def main(out: Path):
    out.mkdir(parents=True, exist_ok=True)
    S = setup()
    g = screen_map(SIZE_UM)
    from PIL import Image
    rows = []
    for name in ["flat", "flower", "edge", "branches"]:
        idx, kinds = scene(name, SIZE_UM)
        for px in [50, 6]:
            r, f = reference(idx, kinds, g, S, px), fast(idx, kinds, g, S, px)
            Lr, Lf = lab(r, S), lab(f, S)
            dE = np.linalg.norm(Lr - Lf, axis=-1)
            # colour along a neutral edge: chroma where the reference should be grey
            Cr, Cf = np.hypot(Lr[..., 1], Lr[..., 2]), np.hypot(Lf[..., 1], Lf[..., 2])
            print(f"{name:9s} {px:3d} um  dE mean {dE.mean():5.2f} p95 {np.percentile(dE, 95):5.2f}  "
                  f"L mean ref {Lr[..., 0].mean():5.1f} fast {Lf[..., 0].mean():5.1f}  "
                  f"C mean ref {Cr.mean():5.1f} fast {Cf.mean():5.1f}")
            if px == 6:
                rows.append(np.concatenate([to_srgb(r, S), np.full((r.shape[0], 4, 3), 255, np.uint8),
                                            to_srgb(f, S)], 1))
    sheet = np.concatenate([np.pad(r, ((0, 4), (0, 0), (0, 0)), constant_values=255) for r in rows], 0)
    Image.fromarray(sheet).resize((sheet.shape[1] * 4, sheet.shape[0] * 4), Image.NEAREST).save(
        out / "reference-vs-fast-loupe.png")


if __name__ == "__main__":
    main(Path(sys.argv[1] if len(sys.argv) > 1 else "reference-out"))
