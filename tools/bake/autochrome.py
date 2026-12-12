"""The Lumiere Autochrome plate (1907): an additive colour screen over a
panchromatic emulsion, reversed to a positive on the glass.

The plate, glass towards the lens, carries a layer of potato-starch granules
dyed orange-red, green and blue-violet, the gaps filled with powdered
charcoal and the granules crushed flat, then a varnish and a thin
panchromatic gelatino-bromide emulsion. Light reaches the emulsion through
one granule; the silver under each granule records that granule's colour.
Reversal processing (first development, the silver dissolved, the rest
exposed and developed) leaves a positive silver image, and the plate seen by
transmitted light mixes the granules' colours additively, each dimmed by the
silver behind it:

    T(lambda) = 10^-base(lambda) * sum_i a_i F_i(lambda) 10^-D_i

with a_i the share of the area a colour covers and F_i a granule's own
transmittance. The engine does that sum when it shows the plate
(print_and_scan.comp, the additive screen), and draws the granules at their
real size on the plate (6,000 to 7,000 a square millimetre).

What is measured (data/autochrome/dyes_od.csv and the literature below):

- F_i: the spectral density of the three unfaded dyes, Lavedrine and
  Gandolfo's measurement on a well-preserved plate as plotted by Ciortan,
  Arteaga and Trumpy, Eur. Phys. J. Plus 140, 384 (2025), fig. 5a (CC BY 4.0).
- a_i: counts of the granules by colour, E. J. Wall, The History of
  Three-Color Photography (1925), p. 465: A. Haddon counted 127, 170 and 129
  and 116, 155 and 108 (orange-red, green, blue-violet), approx. 30, 40 and
  30 per cent; C. Wolf-Czapek 28, 45 and 27, and von Huebl's ratio 6 : 10 : 8
  (p. 469) also put green first. Under daylight such a screen is faintly
  pink, as Mees and Pledge saw it (p. 468).
- the granules: 0.006 to 0.025 mm, mean 0.015 mm (Wall), 0.0106 mm
  (Benoist); 6,000 to 7,000 a square millimetre (Ventujol, Wall p. 467).
- the whole plate passes 7.5 per cent of the incident light (Mees and
  Pledge's photometer, Wall p. 469); Stenger found 10.

What is reconstructed, from what the literature describes:

- the emulsion's spectral sensitivity: the bromide's own band, at its
  highest near 425 nm and gone by about 510 nm, and sensitised bands at
  about 530, 565 and 615 nm (E. Stenger, Wall p. 468; von Huebl gives 450,
  550 and a limit at 650 nm), the red reaching 640 to 690 nm. The red band's
  height and the compensating filter's density are set together, so that
  behind the filter a grey in daylight exposes the silver under all three
  granule colours alike (Mees and Pledge's sixth condition and "second black
  condition", Wall p. 464).
- the compensating filter Lumiere sold with the plate, a yellow screen over
  the lens: an absorption band below 500 nm, and the native band's height so
  that this filter costs two times the exposure of the plate as a whole, each
  granule colour weighted by its share of the area (Mees and Pledge's
  "compensation factor" of 2 for the Autochrome, Wall p. 470).
- crosstalk: light that passes one granule and spreads in the emulsion
  exposes the silver under its neighbours as well. A tenth of each granule's
  light is taken to land under the mean of the screen (an estimate: a 4 um
  emulsion under 12 um granules).
- the reversal curve's level: its gradient is measured. J. Thovert, La
  photographie des couleurs (1924), plots the Autochrome emulsion's
  blackening curves (fig. 82, 83, 91 to 93) and states that with the makers'
  developer the development factor is 1 after the standard 2.5 minutes, the
  condition for a correct positive (p. 251), that reversal gives D' = A - D,
  the same slope (p. 224), and that the straight part spans at most 1 : 20,
  1.3 log E (p. 253). The curve is a straight line of gradient 1.0,
  softly limited (softness 0.25 D) by D-min 0.10 and D-max 1.90. Its level
  is a calibration: mid-grey lies at D 0.67, so that after the default
  intensification (1.3) a correctly exposed mid-grey passes 18.4 per cent
  of the clear plate's light. The range of 1.8 is read from fig. 92, where the mean relative
  densities of the low and the high plateau differ by about 1.8 (first
  development, so indicative); the ends themselves are reconstructions.
- the plate after about a century (agedTransmittance in the screen sidecar,
  for the Ageing control only): the shape of the granules' transmittance
  measured on five old plates (Trumpy and Ciortan, COLOURS repository,
  2025), scaled to the fresh dyes' highest transmittance. The measurement
  passes through silver, varnish and starch, so this is a reconstruction.
- the neutral loss of the charcoal between the granules (a tenth of the area)
  and of the varnish and the reversal's base fog, set so the clear plate
  passes 7.5 per cent of daylight.

Run with the bake environment (`bake_packs.py`); writes
profiles/autochrome_lumiere.json and profiles/screen/autochrome_lumiere.json.
"""

from __future__ import annotations

import json
from pathlib import Path

import colour
import numpy as np
from scipy.optimize import brentq

import build_bw_profiles as bw
from build_profiles import fit_cdf_model, layer_curves
from spektrafilm.profiles.io import DensityCurvesModel, Profile, ProfileData, ProfileInfo

HERE = Path(__file__).resolve().parent
STOCK = "autochrome_lumiere"
NAME = "Lumière Autochrome (1907)"
CREATED = "2026-12-11"
WAVELENGTHS = bw.WAVELENGTHS
LOG_EXPOSURE = bw.LOG_EXPOSURE
SHAPE = colour.SpectralShape(380, 780, 5)

AREA = np.array([0.30, 0.40, 0.30])     # orange-red, green, blue-violet (Haddon, Wall p. 465)
CARBON = 0.10                           # charcoal between the granules, a share of the area (estimate)
GRAINS_PER_MM2 = 6500.0                 # Ventujol: 6,000 to 7,000
PLATE_TRANSMITTANCE = 0.075             # Mees and Pledge
CROSSTALK = 0.10                        # share of a granule's light under its neighbours (estimate)
COMPENSATION_FACTOR = 2.0               # Mees and Pledge
D_MIN, D_MAX, GRADIENT = 0.10, 1.90, 1.0     # gradient and range: Thovert 1924 p. 251, fig. 92
# Calibration (reconstruction): a correctly exposed mid-grey, viewed on the
# light table at the default intensification, passes 18.4 % of the clear
# plate's light, so a picture exposed normally needs no exposure correction.
DEFAULT_INTENSIFICATION = 1.3             # Recipe::plateIntensification's default
MID_GREY_TRANSMITTANCE = 0.184
MID_DENSITY = D_MIN - np.log10(MID_GREY_TRANSMITTANCE) / DEFAULT_INTENSIFICATION
KNEE = 0.25                             # softness of the curve's ends, in density (estimate)


def dyes() -> np.ndarray:
    """F_i: each granule's transmittance, (81, 3) orange-red, green, blue-violet."""
    rows = [line.split(",") for line in (HERE / "data" / "autochrome" / "dyes_od.csv").read_text().splitlines()
            if line and not line.startswith(("#", "wavelength"))]
    table = np.array(rows, float)
    assert np.allclose(table[:, 0], WAVELENGTHS)
    return 10.0 ** -table[:, 1:]


def aged() -> np.ndarray:
    """Each granule's transmittance after about a century (aged_granules.csv):
    the measured shape, scaled so its highest value is the fresh dye's."""
    rows = [line.split(",") for line in (HERE / "data" / "autochrome" / "aged_granules.csv").read_text().splitlines()
            if line and not line.startswith(("#", "wavelength"))]
    table = np.array(rows, float)
    assert np.allclose(table[:, 0], WAVELENGTHS)
    shape = table[:, 1:] / table[:, 1:].max(axis=0)
    return shape * dyes().max(axis=0)


def light(name: str) -> np.ndarray:
    return colour.SDS_ILLUMINANTS[name].copy().align(SHAPE).values


def band(centre: float, width: float) -> np.ndarray:
    return np.exp(-0.5 * ((WAVELENGTHS - centre) / width) ** 2)


def emulsion(native: float, red: float) -> np.ndarray:
    """The emulsion's sensitivity: the bromide's own band (highest at 425 nm,
    falling to nothing by about 510) and the sensitised ones."""
    own = np.where(WAVELENGTHS <= 425, band(425, 28), band(425, 38))
    return native * own + 0.35 * band(530, 14) + 0.40 * band(567, 16) + red * 0.30 * band(615, 17)


def compensator(density: float) -> np.ndarray:
    """The yellow compensating screen: full density below 425 nm, falling off
    to nothing past 500."""
    absorption = np.where(WAVELENGTHS <= 425, 1.0, band(425, 40))
    return 10.0 ** (-density * absorption)


def granule_sensitivities(screen: np.ndarray, native: float, red: float, density: float) -> np.ndarray:
    """The silver under each colour of granule: the emulsion behind the
    compensator and that granule, with the crosstalk."""
    mixed = (1 - CROSSTALK) * screen + CROSSTALK * (screen * AREA).sum(axis=1, keepdims=True)
    return (emulsion(native, red) * compensator(density))[:, None] * mixed


def solve(screen: np.ndarray) -> dict:
    """The red band, the compensator and the native band, under daylight (D55):
    behind the compensator, the silver under all three granule colours is
    exposed alike by a grey, and the compensator lengthens the exposure of
    the plate as a whole (each colour weighted by its share of the area) by
    the compensation factor."""
    day = light("D55")
    exposure = lambda s: (day[:, None] * s).sum(axis=0)     # noqa: E731

    def balanced(native: float) -> tuple[float, float]:
        def red_for(density: float) -> float:
            return brentq(lambda r: np.log(exposure(granule_sensitivities(screen, native, r, density))[0]
                                           / exposure(granule_sensitivities(screen, native, r, density))[1]),
                          0.01, 100)

        density = brentq(lambda d: np.log(exposure(granule_sensitivities(screen, native, red_for(d), d))[2]
                                          / exposure(granule_sensitivities(screen, native, red_for(d), d))[1]),
                         0, 8)
        return red_for(density), density

    def factor(native: float) -> float:
        red, density = balanced(native)
        bare = (exposure(granule_sensitivities(screen, native, red, 0)) * AREA).sum()
        return float(bare / (exposure(granule_sensitivities(screen, native, red, density)) * AREA).sum())

    native = brentq(lambda n: factor(n) - COMPENSATION_FACTOR, 1.0, 10)
    red, density = balanced(native)
    return {"native": native, "red": red, "compensatorDensity": density, "factor": factor(native)}


def reversal_curve() -> np.ndarray:
    """Net density over D-min against agx's log exposure axis, mid-grey at 0:
    a straight line of the measured gradient, its ends rounded off into D-min
    and D-max with a softness of KNEE (a smooth minimum and maximum)."""
    line = (MID_DENSITY - D_MIN) - GRADIENT * LOG_EXPOSURE
    top = D_MAX - D_MIN
    below_top = -KNEE * np.logaddexp(-line / KNEE, -top / KNEE)
    net = KNEE * np.logaddexp(below_top / KNEE, 0.0)
    # the rounding moves mid-grey a little: put it back
    mid = np.interp(0.0, LOG_EXPOSURE, net)
    shift = (mid - (MID_DENSITY - D_MIN)) / GRADIENT
    return np.interp(LOG_EXPOSURE + shift, LOG_EXPOSURE, net)


def base_density(screen: np.ndarray) -> float:
    """The neutral density that makes the clear plate pass PLATE_TRANSMITTANCE
    of daylight (D55), with the reversal's D-min and the charcoal."""
    cmfs = colour.MSDS_CMFS["CIE 1931 2 Degree Standard Observer"].copy().align(SHAPE).values[:, 1]
    day = light("D55")
    clear = (1 - CARBON) * (screen * AREA).sum(axis=1) * 10.0 ** -D_MIN
    passed = float((day * cmfs * clear).sum() / (day * cmfs).sum())
    return float(np.log10(passed / PLATE_TRANSMITTANCE))


def build() -> tuple[Profile, dict]:
    screen = dyes()
    fit = solve(screen)
    sensitivity = granule_sensitivities(screen, fit["native"], fit["red"], fit["compensatorDensity"])
    log_s = np.log10(np.maximum(sensitivity, 1e-12))
    for c in range(3):  # an 18% grey exposes every layer to 1, as in agx
        log_s[:, c] -= np.log10(bw.neutral_mid_grey_raw(log_s[:, c], "D55"))

    net = np.repeat(reversal_curve()[:, None], 3, axis=1)
    centers, amplitudes, sigmas = fit_cdf_model(LOG_EXPOSURE, net, positive=True)
    fitted = layer_curves(LOG_EXPOSURE, centers, amplitudes, sigmas, positive=True)
    base = base_density(screen)

    info = ProfileInfo(stock=STOCK, name=NAME, type="positive", support="film", stage="filming", use="still",
                       antihalation="none", target_print=None, channel_model="color",
                       densitometer="diffuse_visual", log_sensitivity_density_over_min=1.0,
                       reference_illuminant="D55", viewing_illuminant="D50")
    datasource = (
        "The Lumiere Autochrome plate (1907), an additive screen of dyed starch granules over a panchromatic "
        "emulsion reversed to a positive. Measured: the dyes' spectral density (Lavedrine and Gandolfo, plotted "
        "by Ciortan, Arteaga and Trumpy, Eur. Phys. J. Plus 140, 384 (2025), fig. 5a, CC BY 4.0); the granules' "
        f"shares {AREA[0]:.2f}, {AREA[1]:.2f}, {AREA[2]:.2f} (Haddon), their number and the plate's "
        "transmittance of 7.5 % (E. J. Wall, The History of Three-Color Photography, 1925, pp. 465-470). "
        "Reconstructed: the emulsion's sensitivity from the bands Stenger and von Huebl describe (Wall p. 468), "
        f"its red band (scale {fit['red']:.3f}) and the compensating filter (density "
        f"{fit['compensatorDensity']:.3f} below 425 nm) set together so that behind the filter a grey exposes "
        f"the silver under all three granule colours alike, with the native band ({fit['native']:.3f}) set for an "
        f"area-weighted filter factor of {fit['factor']:.2f} (Mees and Pledge give 2); crosstalk {CROSSTALK:.2f}; the reversal curve's level, a straight line of the "
        f"gradient Thovert measured ({GRADIENT}, La photographie des couleurs, 1924, p. 251) through mid-grey at "
        f"D {MID_DENSITY:.3f} (calibrated so that after the default intensification of {DEFAULT_INTENSIFICATION} a "
        f"correctly exposed mid-grey passes {MID_GREY_TRANSMITTANCE:.1%} of the clear plate's light), rounded off into D {D_MIN:.2f} and D {D_MAX:.2f}, a range of 1.8 as in Thovert's fig. 92; a neutral base density "
        f"of {base:.3f} for the charcoal ({CARBON:.0%} of the area), the varnish and the fog. The screen's "
        "spectra are in the profile's screen sidecar; the channel densities here are neutral (a third each), "
        "the silver behind each granule.")
    data = ProfileData(
        wavelengths=WAVELENGTHS,
        log_sensitivity=log_s,
        channel_density=np.full((WAVELENGTHS.size, 3), 1.0 / 3.0),
        base_density=np.full(WAVELENGTHS.size, base + D_MIN),
        log_exposure=LOG_EXPOSURE,
        density_curves=fitted.sum(axis=1),
        density_curves_layers=fitted,
        density_curves_model=DensityCurvesModel(model_type="cdfs", centers=centers, amplitudes=amplitudes,
                                                sigmas=sigmas),
    )
    profile = Profile(metadata=bw.metadata(datasource, CREATED), info=info, data=data)
    sidecar = {
        "about": "The additive screen of the Lumiere Autochrome (tools/bake/autochrome.py).",
        "transmittance": [[float(v) for v in row] for row in screen],
        "agedTransmittance": [[float(v) for v in row] for row in aged()],
        "area": [float(v) for v in AREA * (1 - CARBON)],
        "carbon": CARBON,
        "grainsPerMM2": GRAINS_PER_MM2,
        "fit": fit,
    }
    return profile, sidecar


def main() -> None:
    profile, sidecar = build()
    path = bw.write(profile)
    screen_dir = bw.OUT_DIR / "screen"
    screen_dir.mkdir(parents=True, exist_ok=True)
    (screen_dir / f"{STOCK}.json").write_text(json.dumps(sidecar, indent=2))
    print(path, sidecar["fit"])


if __name__ == "__main__":
    main()
