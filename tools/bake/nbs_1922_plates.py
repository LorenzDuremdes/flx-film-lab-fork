"""Three dry plates of 1922, read off the Bureau of Standards' survey of them.

R. Davis and F. M. Walters, "Sensitometry of photographic emulsions and a
survey of the characteristics of plates and films of American manufacture",
Scientific Papers of the Bureau of Standards 18, no. 439 (1922), a work of the
US government (nvlpubs.nist.gov). It charts 86 plates and films, by kind and
not by maker: ordinary (blue-sensitive) plates 1-37, orthochromatic 38-61,
panchromatic 62-71. Each chart is a halftone of a drawing, stored as a page
image turned a quarter, chart n on the PDF's page 34 + n. It gives:

- three characteristic curves (fig. 1), for 3, 6 and 12 minutes in pyro of
  tray strength at 20 C, against log E in candle-metre-seconds (lux-seconds)
  of the Bureau's "average noon sunlight" (a Mazda lamp behind a blue glass);
  the axis is written in the bar notation of the time, 7.5 for -2.5;
- gamma against development time (fig. 2), fog against gamma (fig. 3);
- a wedge spectrogram (fig. 4) to a 100-watt tungsten lamp, through a grating,
  so wavelength runs linearly; each ruled line up the wedge is a quarter of the
  exposure of the one below (p. 24);
- filter factors to that sunlight for Wratten K1, K2, K3, G, A, B, C and F, and
  for some plates Cramer's Isos and Chromos; the Bureau's speed (10 / inertia),
  scale and resolution number.

The paper warns (p. 34) that the zinc etching lost the spectrograms' weak
regions, the yellow-green of orthochromatic plates above all, and to "judge
the color sensitiveness by the filter factors only". So:

- the spectrogram gives the shape: its outline's height, at 0.602 decades a
  ruled line, is log(S x tungsten), and tungsten (2850 K) is divided out;
- the filter factors set the levels: what lies past the blue band (from 500
  nm, blended in over 480-510) is moved by an offset, and on the panchromatic
  plate tilted, so the factors computed through Kodak's Wratten 2 curves in
  CIE illuminant B (Davis and Gibson's noon sunlight, the Bureau's own later
  standard) meet the chart's. A gap the etching left blank between the blue
  band and the sensitised one is bridged straight in log S, and may be made
  deeper, never shallower, by the fit;
- past each end of the outline, the sensitivity carries on at its final
  gradient (`build_bw_profiles` FILM_CURVE_EXTENSION does the same for curves).

Filters left out of the fit: K1 is Wratten No. 6, for which Kodak's current
range has no sheet; C, the tricolour blue of 1922, is No. 49 (later C4), also
without one, and No. 47 in its place predicts a third of the chart's factor.
The Wratten 2 dyes are today's, not 1922's.

The ordinary plate has no filter factors ("blue sensitive only"), so its
sensitivity is its spectrogram alone.

Choices: a single-coated camera plate of each kind whose 6 minute curve, the
middle development, comes near unit contrast and whose chart gives the most
filter factors: chart 4 (ordinary, B.S. speed 230), chart 47 (orthochromatic,
330, K1-G and Isos/Chromos), chart 62 (panchromatic, 80, every Wratten factor).
"""

from __future__ import annotations

from pathlib import Path

import colour
import numpy as np
import pymupdf
from PIL import Image
from scipy import ndimage
from scipy.optimize import least_squares

import datasheet as ds
import fork_credits
import lens_filters

SHEETS = Path(__file__).resolve().parents[2] / "film spec sheets"
NBS_439 = SHEETS / "NBS-439-Davis-Walters-1922.pdf"
WAVELENGTHS = np.arange(380.0, 781.0, 5.0)
DPI = 600

# Fig. 4: one ruled line up the wedge is a quarter of the exposure below it.
WEDGE_STEP = float(np.log10(4.0))
TUNGSTEN_K = 2850.0       # "a 100-watt tungsten lamp ... used without any correcting screen"

# Wratten letter -> Kodak's number, with today's Wratten 2 sheet.
WRATTEN = {"K2": "8", "K3": "9", "G": "15", "A": "25", "B": "58", "F": "29"}


def chart_image(n: int) -> np.ndarray:
    """Chart n, upright, grey, 600 dpi."""
    page = pymupdf.open(str(NBS_439))[33 + n]
    pix = page.get_pixmap(dpi=DPI, colorspace=pymupdf.csGRAY)
    im = Image.frombytes("L", (pix.width, pix.height), pix.samples).rotate(-90, expand=True)
    return np.asarray(im, dtype=float)


# Where each chart's figures lie on its 600 dpi image (the halftones are not
# placed alike on odd and even pages), and the marks they are calibrated on:
# `spectrogram` is the top left of the spectrogram's crop, `wedge_line` the
# ruled line on the wavelength scale (crop rows), `nm_ticks` the scale's long
# ticks every 50 nm (crop columns); `curves` the box around fig. 1, `start` a
# point on its middle (6 minute) curve where the three lie apart, `toe_from`
# the log E at which the toe is taken up (see `characteristic_curve`).
CHARTS = {
    4: dict(kind="ordinary", speed=230, scale=100, resolution=23, developer="Z",
            spectrogram=(592, 481), wedge_line=188,
            nm_ticks=((171.0, 400), (244.5, 450), (317.5, 500)),
            curves=(1680, 1150, 2700, 1770), start=(603, 313.0), toe_from=-0.98,
            factors={}),
    47: dict(kind="orthochromatic", speed=330, scale=30, resolution=21, developer="W",
             spectrogram=(626, 295), wedge_line=194,
             nm_ticks=((180.5, 400), (255.0, 450), (329.5, 500), (404.0, 550)),
             curves=(1730, 985, 2760, 1620), start=(656, 256.0), toe_from=-1.06,
             factors={"K1": 2.6, "K2": 4.6, "K3": 5.3, "G": 5.8},
             other_factors={"Isos I": 2.1, "Isos II": 3.0, "Isos III": 4.3, "Chromos": 12.5}),
    62: dict(kind="panchromatic", speed=80, scale=100, resolution=20, developer="Z",
             spectrogram=(677, 464), wedge_line=193,
             nm_ticks=((246.5, 450), (319.5, 500), (392.0, 550), (465.5, 600), (538.5, 650)),
             curves=(1770, 1150, 2830, 1770), start=(796, 300.0), toe_from=-0.43,
             factors={"K1": 2.4, "K2": 3.7, "K3": 4.4, "G": 5.8, "A": 11.1, "B": 13.8, "C": 14.6, "F": 18.4}),
}


# --- fig. 4, the wedge spectrogram ---------------------------------------------

SPECTROGRAM_SIZE = (790, 300)


def spectrogram_outline(n: int) -> np.ndarray:
    """(nm, log10(S x tungsten) above the scale's ruled line), one per column.

    The outline is the top of the exposed (white) area in each column, walked
    up from the ruled line over gaps of up to 6 pixels (the wedge's other ruled
    lines, specks). The ruled lines lie 46.8 pixels apart at 600 dpi."""
    c = CHARTS[n]
    x0, y0 = c["spectrogram"]
    im = chart_image(n)[y0:y0 + SPECTROGRAM_SIZE[1], x0:x0 + SPECTROGRAM_SIZE[0]]
    white = ndimage.maximum_filter(im > 140, size=(1, 9))
    k, b = np.polyfit([p for p, _ in c["nm_ticks"]], [v for _, v in c["nm_ticks"]], 1)
    line_px = 46.8
    yref = c["wedge_line"]
    out = []
    for x in range(white.shape[1]):
        y = yref - 4
        if not (white[y, x] or white[y - 1, x]):
            continue
        gap, top = 0, y
        while y > 2:
            if white[y, x]:
                gap, top = 0, y
            else:
                gap += 1
                if gap > 6:
                    break
            y -= 1
        out.append((k * x + b, (yref - top) / line_px * WEDGE_STEP))
    return np.array(out)


def outline_on_grid(n: int) -> np.ndarray:
    """The outline in 5 nm bins (median), NaN where nothing is exposed, then a
    running median over three bins: the scale's long ticks run up into the
    exposed area (600 nm on chart 62) and notch the outline where they do."""
    a = spectrogram_outline(n)
    h = np.full(WAVELENGTHS.size, np.nan)
    for i, w in enumerate(WAVELENGTHS):
        s = a[(a[:, 0] >= w - 2.5) & (a[:, 0] < w + 2.5), 1]
        if len(s) >= 2:
            h[i] = np.median(s)
    out = h.copy()
    for i in range(1, h.size - 1):
        window = h[i - 1:i + 2]
        if not np.isnan(h[i]) and not np.isnan(window).any():
            out[i] = np.median(window)
    return out


def planck(t: float) -> np.ndarray:
    lam = WAVELENGTHS * 1e-9
    e = 1.0 / (lam ** 5 * (np.exp(1.4388e-2 / (lam * t)) - 1.0))
    return e / e.max()


def sunlight() -> np.ndarray:
    """CIE illuminant B: Davis and Gibson's noon sunlight, the Bureau's own."""
    sd = colour.SDS_ILLUMINANTS["B"].copy().align(colour.SpectralShape(380, 780, 5))
    return np.asarray(sd.values) / np.max(sd.values)


def wratten(letter: str) -> np.ndarray:
    number = WRATTEN[letter]
    sheet = SHEETS / f"Kodak Wratten 2 Filter {number}.pdf"
    page = pymupdf.open(str(sheet))[0]
    if page.rotation:
        return lens_filters.transmittance(lens_filters.LensFilter(letter, letter, number))
    return upright_transmittance(sheet)


def upright_transmittance(sheet: Path) -> np.ndarray:
    """A Wratten 2 sheet drawn upright (No. 15's): wavelength along the bottom,
    density up the left, the curve one coloured path, held at the top (3.0)
    where it leaves the plot."""
    page = pymupdf.open(str(sheet))[0]
    frame = next(d["rect"] for d in page.get_drawings()
                 if d["items"][0][0] == "re" and (d.get("width") or 0) > 0.5)
    nm, dens = [], []
    for w in page.get_text("words"):
        try:
            v = float(w[4])
        except ValueError:
            continue
        cx, cy = (w[0] + w[2]) / 2, (w[1] + w[3]) / 2
        if frame.y1 + 2 < cy < frame.y1 + 20:
            nm.append((cx, v))
        elif cx < frame.x0 and frame.y0 - 8 < cy < frame.y1 + 8:
            dens.append((cy, v))
    kn, bn = np.polyfit(*zip(*nm), 1)
    kd, bd = np.polyfit(*zip(*dens), 1)
    top = max(v for _, v in dens)
    pts = []
    for d in page.get_drawings():
        seg = [i for i in d["items"] if i[0] in ("l", "c")]
        if len(seg) >= 30 and d.get("color") not in (None, (0.0, 0.0, 0.0)):
            poly = ds._flatten_path(seg)
            pts.append(np.stack([kn * poly[:, 0] + bn, kd * poly[:, 1] + bd], -1))
    p = np.concatenate(pts)
    p = p[np.argsort(p[:, 0])]
    return np.clip(10 ** -np.minimum(np.interp(WAVELENGTHS, p[:, 0], p[:, 1]), top), 0.0, 1.0)


def log_sensitivity(h: np.ndarray, offset: float = 0.0, tilt: float = 0.0, gap_depth: float = 0.0) -> np.ndarray:
    """log10 S to an equal-energy spectrum (relative) from the outline `h`."""
    ok = ~np.isnan(h)
    i0, i1 = np.where(ok)[0][[0, -1]]
    y = h - np.log10(planck(TUNGSTEN_K))
    gap = (np.arange(WAVELENGTHS.size) > i0) & (np.arange(WAVELENGTHS.size) < i1) & ~ok
    if gap.any():
        y[gap] = np.interp(WAVELENGTHS[gap], WAVELENGTHS[ok], y[ok])
        idx = np.where(gap)[0]
        y[idx] -= gap_depth * np.sin(np.linspace(0, np.pi, idx.size + 2)[1:-1])
    y[:i0] = y[i0]
    gradient = min((y[i1] - y[i1 - 2]) / 10.0, -0.01)
    y[i1 + 1:] = y[i1] + gradient * (WAVELENGTHS[i1 + 1:] - WAVELENGTHS[i1])
    blend = np.clip((WAVELENGTHS - 480.0) / 30.0, 0.0, 1.0)
    y = y + blend * (offset + tilt * (WAVELENGTHS - 550.0) / 100.0)
    return np.maximum(y, y.max() - 8.0)


def filter_factors(log_s: np.ndarray, letters=None) -> dict[str, float]:
    s = 10 ** log_s * sunlight()
    return {k: float(s.sum() / (s * wratten(k)).sum()) for k in (letters or WRATTEN)}


def fitted_sensitivity(n: int) -> tuple[np.ndarray, dict]:
    """log S on WAVELENGTHS, and a report of the fit."""
    h = outline_on_grid(n)
    target = {k: v for k, v in CHARTS[n]["factors"].items() if k in WRATTEN}
    if not target:
        log_s = log_sensitivity(h)
        return log_s, dict(params={}, factors=filter_factors(log_s), target={}, rms=None)
    if "A" in target:       # sees red: level, tilt and the blank gap
        names, p0, lo, hi = ("offset", "tilt", "gap_depth"), [0, 0, 0.3], [-1.5, -2, 0], [1, 2, 2]
    else:                   # orthochromatic: one level
        names, p0, lo, hi = ("offset",), [0.0], [-1.5], [1.0]

    def residual(p):
        f = filter_factors(log_sensitivity(h, **dict(zip(names, p))), target)
        return [np.log10(f[k] / v) for k, v in target.items()]

    fit = least_squares(residual, p0, bounds=(lo, hi))
    params = dict(zip(names, (float(v) for v in fit.x)))
    log_s = log_sensitivity(h, **params)
    rms = float(np.sqrt(np.mean(np.square(residual(fit.x)))))
    return log_s, dict(params=params, factors=filter_factors(log_s), target=target, rms=rms)


# --- fig. 1, the characteristic curves -----------------------------------------

def _clusters(idx, gap=2):
    out = []
    for x in idx:
        if out and x - out[-1][-1] <= gap:
            out[-1].append(x)
        else:
            out.append([x])
    return [float(np.mean(c)) for c in out]


def _runs(col: np.ndarray):
    idx = np.where(col)[0]
    if not len(idx):
        return []
    out = [[idx[0], idx[0]]]
    for i in idx[1:]:
        if i - out[-1][1] <= 2:
            out[-1][1] = i
        else:
            out.append([i, i])
    return [((a + b) / 2, b - a + 1) for a, b in out]


def _axes(im: np.ndarray):
    """The ruling: 51 columns, log E -3.0 (7.0) to 2.0 every 0.1; 31 rows, D
    3.0 down to 0 every 0.1. Returns the first and last column and row."""
    dark = im < 140
    cols = _clusters(np.where(dark.mean(0) > 0.55)[0])[:51]
    inside = dark[:, int(cols[0]):int(cols[-1])]
    rows = _clusters(np.where(inside.mean(1) > 0.3)[0])
    if len(cols) != 51:
        raise ValueError(f"expected 51 log E rulings, found {len(cols)}")
    return cols[0], cols[-1], rows[0], rows[-1]


def _degrid(im: np.ndarray, length: int = 45) -> np.ndarray:
    """The ink that is not ruling: the ruling is what a 45 pixel straight
    opening keeps, across or down; the curves bend away from it."""
    d = im < 125
    ruled = (ndimage.binary_opening(d, structure=np.ones((1, length)))
             | ndimage.binary_opening(d, structure=np.ones((length, 1))))
    return d & ~ndimage.binary_dilation(ruled, structure=np.ones((3, 3)))


def _follow(ink, x, y, direction, x_stop, win=6, hist=40, max_width=9):
    """Along one stroke, column by column, predicting each from the slope of
    the last 40 found and taking the nearest stroke within 6 pixels."""
    found = [(x, y)]
    while (x - x_stop) * direction < 0:
        x += direction
        m = np.array(found[-hist:])
        k = np.polyfit(m[:, 0], m[:, 1], 1)[0] if len(m) > 8 else 0.0
        yp = found[-1][1] + k * (x - found[-1][0])
        best = None
        for a, w in _runs(ink[:, x]):
            if w <= max_width and abs(a - yp) <= win and (best is None or abs(a - yp) < abs(best - yp)):
                best = a
        if best is not None:
            found.append((x, best))
        if not 0 < yp < ink.shape[0] - 1:
            break
    return np.array(found)


def _toe(ink, x_from, y_top, y_bottom):
    """Where the three developments run together and the dashed inertia lines
    leave them: row by row downward, the leftmost ink within 40 pixels left of
    the row above (the solid toe lies left of the dashed lines)."""
    lab, k = ndimage.label(ink, structure=np.ones((3, 3)))
    sizes = ndimage.sum(ink, lab, range(1, k + 1))
    ink = np.isin(lab, 1 + np.where(sizes > 25)[0])
    prev, pts = x_from, []
    for y in range(int(y_top), int(y_bottom)):
        xs = np.where(ink[y])[0]
        xs = xs[(xs >= prev - 40) & (xs <= prev + 6)]
        if len(xs):
            prev = xs.min()
            pts.append((prev, y))
    return np.array(pts, float)


def characteristic_curve(n: int, toe_density: float = 0.5) -> np.ndarray:
    """The 6 minute curve as (log E in lux-seconds, density), every 0.05.

    Above `toe_density` the middle curve, followed from a point where the
    three lie apart; below it the toe, where they run together within a few
    hundredths and the chart's dashed lines to the inertia cross them."""
    c = CHARTS[n]
    x0, y0, x1, y1 = c["curves"]
    im = chart_image(n)[y0:y1, x0:x1]
    left, right, top, bottom = _axes(im)
    ink = _degrid(im)
    to_e = lambda x: -3.0 + (x - left) / (right - left) * 5.0          # noqa: E731
    to_d = lambda y: (bottom - y) / (bottom - top) * 3.0               # noqa: E731
    from_e = lambda e: left + (e + 3.0) / 5.0 * (right - left)         # noqa: E731
    from_d = lambda d: bottom - d / 3.0 * (bottom - top)               # noqa: E731
    sx, sy = c["start"]
    curve = np.concatenate([_follow(ink, sx, sy, -1, int(left) + 2)[::-1],
                            _follow(ink, sx, sy, +1, int(right) - 3)[1:]])
    toe = _toe(ink, from_e(c["toe_from"]), from_d(toe_density), from_d(0.01))
    pts = np.concatenate([np.stack([to_e(toe[:, 0]), to_d(toe[:, 1])], -1),
                          np.stack([to_e(curve[:, 0]), to_d(curve[:, 1])], -1)])
    pts = pts[(pts[:, 1] >= 0) & ~((pts[:, 1] < toe_density) & (pts[:, 0] > to_e(toe[:, 0]).max()))]
    pts = pts[~((pts[:, 1] >= toe_density) & (pts[:, 0] <= to_e(toe[:, 0]).max()))]
    pts = pts[np.argsort(pts[:, 0])]
    e = np.arange(np.ceil(pts[0, 0] * 20) / 20, pts[-1, 0] + 1e-9, 0.05)
    d = np.array([np.median(pts[np.abs(pts[:, 0] - v) < 0.04, 1]) if (np.abs(pts[:, 0] - v) < 0.04).any()
                  else np.nan for v in e])
    ok = ~np.isnan(d)
    return np.stack([e[ok], np.maximum.accumulate(d[ok])], -1)


def straight_line_gamma(curve: np.ndarray, width: float = 0.8) -> float:
    """The steepest slope over `width` in log E: the straight line's gamma."""
    e, d = curve[:, 0], curve[:, 1]
    return float(max(np.polyfit(e[(e >= x) & (e <= x + width)], d[(e >= x) & (e <= x + width)], 1)[0]
                     for x in np.arange(e[0], e[-1] - width, 0.05)))


# --- the profiles ----------------------------------------------------------

STOCKS = {4: ("nbs_1922_ordinary_plate", "Ordinary plate (1922)"),
          47: ("nbs_1922_orthochromatic_plate", "Orthochromatic plate (1922)"),
          62: ("nbs_1922_panchromatic_plate", "Panchromatic plate (1922)")}
CREATED = "2026-12-10"


def iso_speed_point(curve: np.ndarray) -> float:
    """0.8 / H at 0.10 over the curve's lowest density, as for today's films:
    a comparison only, the Bureau's own speed being 10 / inertia."""
    net = curve[:, 1] - curve[:, 1].min()
    return float(0.8 / 10 ** np.interp(0.1, net, curve[:, 0]))


def build(n: int):
    import build_bw_profiles as bw
    c = CHARTS[n]
    stock, name = STOCKS[n]
    log_s, report = fitted_sensitivity(n)
    curve = characteristic_curve(n)
    gamma = straight_line_gamma(curve)
    iso = iso_speed_point(curve)
    film = bw.Film(stock, name, int(round(iso)),
                   f"R. Davis and F. M. Walters, Scientific Papers of the Bureau of Standards 18, no. 439 (1922), "
                   f"chart {n}, {c['kind']} plate, single coated (the charts name no maker): the 6 minute curve "
                   f"of three, pyro developer formula {c['developer']} of tray strength at 20 C, against log E in "
                   f"candle-metre-seconds of the Bureau's average noon sunlight. Straight-line gamma {gamma:.2f}"
                   + (", where the chart's own gamma-time plot gives 1.02 at 6 minutes" if n == 62 else "")
                   + f"; B.S. speed {c['speed']}, scale {c['scale']}, resolution number {c['resolution']}; "
                   f"the ISO formula's speed point (0.10 over the curve's lowest density) is ISO {iso:.0f}.")
    if report["target"]:
        fitted = ", ".join(f"{k} {report['factors'][k]:.1f} ({v})" for k, v in report["target"].items())
        note = ("Spectral sensitivity: the chart's wedge spectrogram to a tungsten lamp (2850 K) through a grating, "
                "its outline read at 0.602 decades a ruled line and the lamp divided out; past the blue band "
                "the level " + ("and tilt are" if "tilt" in report["params"] else "is")
                + " fitted so the filter factors computed through Kodak's Wratten 2 curves in CIE illuminant B "
                f"meet the chart's, as the paper advises (in brackets): {fitted}; RMS {report['rms']:.3f} in log. "
                "K1 (No. 6) and C (No. 49) have no Wratten 2 sheet and are left out. Reconstructed past the "
                "spectrogram's ends at its final gradient.")
    else:
        note = ("Spectral sensitivity: the chart's wedge spectrogram to a tungsten lamp (2850 K) through a grating, "
                "its outline read at 0.602 decades a ruled line and the lamp divided out; the chart gives no "
                "filter factors (blue sensitive only). Reconstructed past the spectrogram's ends at its final "
                "gradient.")
    spectral = np.stack([WAVELENGTHS, log_s], -1)
    profile = bw.build_film(film, spectral, curve, note, created=CREATED)
    # the fork's own profile: the fork's credit, not upstream's
    fork_credits.apply(profile.metadata)
    return profile


def main() -> None:
    import build_bw_profiles as bw
    for n in CHARTS:
        print(bw.write(build(n)))


def report() -> None:
    for n in CHARTS:
        log_s, report = fitted_sensitivity(n)
        curve = characteristic_curve(n)
        print(f"chart {n} ({CHARTS[n]['kind']}): log E {curve[0, 0]:+.2f}..{curve[-1, 0]:+.2f}, "
              f"D {curve[0, 1]:.2f}..{curve[-1, 1]:.2f}, gamma {straight_line_gamma(curve):.2f}")
        print("   fit", {k: round(v, 3) for k, v in report["params"].items()}, "rms log", report["rms"])
        print("   factors", {k: (round(v, 1), report["target"].get(k)) for k, v in report["factors"].items()})


if __name__ == "__main__":
    import sys
    report() if "--report" in sys.argv else main()
