"""Where FLX Film Lab's stock parameters depart from agx's on purpose.

Applied to agx's digested parameters both when the packs are baked and when
the parity references are rendered, so the parity harness keeps checking the
port — the engine against agx given the same numbers — rather than these
choices. NOTICE.md lists each one.
"""

from __future__ import annotations

from functools import lru_cache

import numpy as np

import slide_mtf

# Each stock's inter-image colour: agx's coupler matrix for the stock, its
# inter-layer terms scaled (inhibition within a layer adds no colour, only
# edge gain). No sheet gives it as a number; each says how its colour stands
# next to a sister stock, and the rendered colour is matched to that stock's:
# CIELAB chroma on a ColorChecker in the engine, unclipped (BT.2020, no gamut
# compression), against the scene's.
COLOUR: dict[str, dict] = {
    # agx's own per-stock tuning, which the sheets' words do not contradict.
    # Measured like the matches below: Velvia 100 1.31x the scene's chroma,
    # Kodachrome 64 0.92x, Ektachrome E100 1.05x ("moderately enhanced color
    # saturation").
    "fujifilm_velvia_100": {},
    "kodak_kodachrome_64": {},
    "kodak_ektachrome_100": {},
    # Kodak E-55 says of Kodachrome 25 what it says of 64, "Reproduces subtle
    # color naturally", and of 200 "Natural colors": Kodachrome 64's colour,
    # 0.92x the scene's chroma. On 64's coupler strength, with their own sheets'
    # dyes and curves, they render 0.87x and 0.80x. Kodachrome 25's C*/L* then
    # matches 64's too (0.85x to 0.84x); Kodachrome 200's is 0.90x.
    "kodak_kodachrome_25": {"interlayer": 1.25},
    "kodak_kodachrome_200": {"interlayer": 1.6},
    # Felix's pick from side-by-sides (b5c4e09): agx's own Provia 100F had
    # rendered a ColorChecker at 0.94x the scene's chroma, where Fujifilm calls
    # it "vivid and faithful".
    "fujifilm_provia_100f": {"interlayer": 1.3},
    # "Subdued color reproduction and the softest tone reproduction among the
    # 100F films" (Fujifilm Professional Data Guide), below Provia 100F's
    # "medium", with "one of the world's highest levels of color fidelity"
    # (AF3-149E): the scene's own chroma, 1.00x. Its own purer dyes on Provia
    # 100F's coupler strength render 1.14x, above Provia 100F.
    "fujifilm_astia_100f": {"interlayer": 0.65},
    # "the world's highest color saturation equal to that of the current
    # Velvia" (AF3-0221E2), which is what Velvia 100's sheet says of it too
    # ("equal to that of Velvia (ISO50)", reached "through ... new cyan,
    # magenta and yellow couplers"): Velvia 100's saturation, which Velvia 50's
    # less pure dyes need stronger inter-image effects to reach. As chroma, the
    # a*b* distance colour reproduction is plotted by: 1.31x the scene's, as
    # Velvia 100's, where agx's strength gives 1.10x. Its darker colours put
    # C*/L* at 1.40x to Velvia 100's 1.29x; matching that instead would be 1.5.
    "fujifilm_velvia_50": {"interlayer": 1.8},
    # "Brilliant ISO 100-level color reproduction through ... Multi-Color-
    # Correcting Layer Technology", the layer used "to control the inter-image
    # effect": Provia 100F's colour, 1.04x the scene's chroma and C*/L* where
    # Provia 100F's are 1.03x and 1.05x (agx's strength gives 1.28x).
    "fujifilm_provia_400x": {"interlayer": 0.45},
    # Kodak's ELITE Chrome slides (E-126E, E-148E) keep the coupler strength of
    # E100, whose couplers they take: on it their own curves, sensitivities and
    # dyes render 1.12x and 1.08x the scene's chroma, measured with E100
    # (1.035x) and Velvia 100 (1.275x) in one harness. Extra Color's "highest
    # color saturation available today in a 100-speed consumer film" is then
    # the most of any consumer slide here, and 200's "excellent color ...
    # similar to 100-speed daylight slide films" next to E100's. Felix's pick
    # from side-by-sides (2026-11-10), which keeps them in Kodak's slide family:
    # matched to Velvia 100 instead, at 1.55 times the coupling, Extra Color
    # looked extreme.
    "kodak_elite_chrome_extra_color_100": {},
    "kodak_elite_chrome_200": {},
    # Colour negatives, measured on the print. Where a sheet places its colour
    # only in words, "restrained" or "natural" is taken at Kodak Portra 160's
    # chroma (1.06x on Portra Endura) and "high saturation" at Ektar 100's,
    # whose sheet says just that (1.20x, 1.13 times Portra 160's): the one pair
    # in agx's set whose makers' words name the two ends.
    # Agfa ranks its range: Portrait XPS 160 "restrained saturation and flat
    # contrast", Optima II "high". On X-TRA 400's couplers, the dyes its sheet
    # fits best, they printed 1.31x and 1.37x, beyond any film agx's set has
    # on Portra Endura.
    "agfa_optima_ii_100": {"interlayer": 0.7},
    "agfa_portrait_xps_160": {"interlayer": 0.48},
    # "High color saturation ... the highest contrast in the ETERNA series":
    # 1.13 times Eterna 500T's 0.99x on 2383, 1.12x. On Vision3 200T's
    # couplers it printed 1.00x, no more than Eterna 500T.
    "fujifilm_eterna_vivid_160t": {"interlayer": 1.25},
    # Kodak's Vericolor III: "moderate contrast and color saturation" and
    # "excellent flesh-to-neutral color reproduction", and Kodak names Portra
    # 160NC its successor: Portra 160's chroma on Portra Endura (1.048x the
    # scene's, measured with the films below in one harness). On agx's coupler
    # strength, with its own curves, sensitivities, base and dyes, it printed
    # 1.29x.
    "kodak_vericolor_iii_160": {"interlayer": 0.46},
    # Kodak's Royal Gold 100: its sheet puts its colour in no more words than
    # "outstanding flesh-tone and color reproduction", and the film in the Gold
    # family, processed "along with other KODAK GOLD and ROYAL GOLD Films":
    # Gold 200's chroma on the same Ektacolor Edge, 1.19x. On agx's coupler
    # strength it printed 1.36x, beyond any film agx's set has.
    "kodak_royal_gold_100": {"interlayer": 0.59},
    # Konica's CENTURIA SUPER 100: "brilliantly colored portrayals of
    # foreground subjects" with "perfect reproduction of skin tone colors",
    # "the best selection for outdoor snapshots": what Kodak says of Gold 200
    # ("Saturated colors", "Bright, colorful prints", for "general
    # picture-taking"), so Gold 200's chroma on the same Ektacolor Edge, 1.19x.
    # SUPER 1600's sheet puts its colour in no words: SUPER 100's, of the same
    # series and emulsion technologies. On the coupler strength of agx's X-TRA
    # 400, whose dyes they take, they printed 1.45x and 1.47x, beyond any film
    # agx's set has.
    "konica_centuria_super_100": {"interlayer": 0.43},
    "konica_centuria_super_1600": {"interlayer": 0.41},
    # Konica's IMPRESA 50 Professional: "subtle color tones that no other film
    # can capture with this much fidelity", "extremely fine shadings of color
    # plus delicate contrast": natural colour, Portra 160's chroma, measured on
    # the paper IMPRESA prints on, Ektacolor Edge (1.145x; 1.045x on Portra
    # Endura). On X-TRA 400's coupler strength it printed 1.35x.
    "konica_impresa_50": {"interlayer": 0.47},
}

# Each stock's reference paper, where it is not agx's `target_print`: what
# the inspector offers as "this film's reference paper", what a colour film
# moves to from black and white, and flxlut's and flxrender's default paper.
# The film's own data is unchanged. Felix's pick: Kodak Gold 200 and Ultramax
# 400 on Kodak Ektacolor Edge rather than Portra Endura; agx's
# neutral-filtration table covers both pairs.
PAPER: dict[str, str] = {
    "kodak_gold_200": "kodak_ektacolor_edge",
    "kodak_ultramax_400": "kodak_ektacolor_edge",
    # 1922 plates were contact-printed, mostly on silver chloride "gaslight"
    # paper (Mees 1921, ch. VIII). Artura Iris (1:60) prints the plates'
    # range whole (gamma 0.8 to 1.1, a scene's negative some 1.4 to 1.8);
    # Velox Special (1:20) prints it a little hard (contact_papers_1920.py).
    "nbs_1922_ordinary_plate": "artura_iris_glossy_1920",
    "nbs_1922_orthochromatic_plate": "artura_iris_glossy_1920",
    "nbs_1922_panchromatic_plate": "artura_iris_glossy_1920",
}


# Polaroid's instant peel-apart prints (`build_instant_profiles.py`): positives
# on a paper support, each carrying its curves at every processing temperature
# and its 4x5 frame (`profiles/processing/`).
INSTANT = ("polaroid_553", "polaroid_polapan_pro_100", "polaroid_polacolor_559")

# Stocks run without DIR couplers. HARMAN Phoenix 200's curves rise about 1.3
# in density a decade, twice a usual colour negative's: at agx's coupler
# strength the inhibition would take more than all of that contrast (b = 1.31,
# where agx's own negatives reach 0.45-0.67), which no development reaches, and
# a film held back as theirs are would not print that hard. It has no masking
# couplers either. Kodak's 5251 (1962) predates DIR couplers: "The couplers
# contained in the red-sensitive and green-sensitive layers are themselves
# colored to provide masking correction" (Kodak, SMPTE 1968, of 5254,
# "structurally the same"), which its equivalent dyes carry, and its film-only
# MTF never rises over 100% as an inhibitor's edge effect would make it.
# Polaroid's prints: their MTFs fall from the start, with no edge effect; dye
# developers and a silver transfer have no inhibitor of a DIR coupler's kind.
# The Autochrome's reversed silver has no coupler at all (autochrome.py).
NO_COUPLERS = {"harman_phoenix_200", "kodak_5251_50t", "autochrome_lumiere", *INSTANT}

# The light a stock is balanced for, where agx's is not its sheet's. Kodak's
# VISION3 200T and 500T sheets: "balanced for exposure with tungsten
# illumination (3200K)", the light their curves are exposed to. agx balances
# both for "T", a household incandescent bulb from NIST's tables (about 2813 K)
# that agx gives no reason for, and a 3200 K lamp then printed them blue (b* -6
# to -9). Only each layer's sensitivity level moves: set again so an 18.4% grey
# in the sheet's light exposes every layer to 1, the way agx balances its
# stocks (`reference_light`). The curves, dyes, couplers and grain are agx's.
# The stocks built on them here (EXR 200T, Eterna 500T, Eterna Vivid 160T),
# whose own sheets name the same 3200 K, take the light from them.
REFERENCE_LIGHT = {"kodak_vision3_200t": "BB3200", "kodak_vision3_500t": "BB3200"}

# Stocks whose enlarger filtration is solved at bake time for every colour
# paper and carried in the neutral-filter table (`bake_packs.bake_shared`,
# `print_neutral.neutral_filters`), as agx's own pairs are. Phoenix's unmasked
# base wants twice the usual yellow, and the engine's own solve, started at
# agx's default filtration, does not reach it on most papers. agx's table holds
# the stocks in `REFERENCE_LIGHT` at agx's light; solved again in theirs.
BAKED_FILTRATION = ("harman_phoenix_200", *REFERENCE_LIGHT)

# Films far harder than a colour negative, whose softest paper grade is scaled
# by how much (`bake_packs.softest_grade`), so that Contrast and Auto Contrast
# can print them as softly, for their contrast, as any other film: Phoenix 200
# prints 2.2 times as hard as Portra 400 about mid-grey, and at the usual
# softest grade, R180, still about 40% harder than Portra at R115.
WIDE_GRADES = ("harman_phoenix_200",)

# Films that open at a contrast of their own, as a position of the app's
# Contrast slider on the film's own grade scale (`bake_packs.default_grade`).
# Felix's pick: Phoenix a little softer than its curves print, Contrast -30
# (R200.5), short of the -49 that would print it as hard as Portra 400.
# A paper may carry one too, for the negative it needs: albumen paper's
# exposure scale (2.57) asks for a negative of a far longer density range than
# a plate or film of today, so it opens at Contrast +72 (R68, the grade that
# divides its curve by 1.70 = 2.57 / 1.51, Artura Iris's scale), the print a
# negative developed that much harder would give. The engine multiplies a
# paper's default with the film's (`SetupBuilder.h` `defaultGrade`).
DEFAULT_CONTRAST = {"harman_phoenix_200": -30, "albumen_gold_toned_1870": 72}

# Stocks the pickers list in a section of their own, after the others
# (`group` in index.json): the historic processes, apart from today's films
# and papers (Lorenz, 2026-12-10).
GROUP = {
    "nbs_1922_ordinary_plate": "Glass plates",
    "nbs_1922_orthochromatic_plate": "Glass plates",
    "nbs_1922_panchromatic_plate": "Glass plates",
    "autochrome_lumiere": "Glass plates",
    "albumen_gold_toned_1870": "Historic papers",
    "velox_special_velvet_1920": "Historic papers",
    "artura_iris_glossy_1920": "Historic papers",
}

# Glass plates sold without a backing (the NBS 1922 plates, which NBS itself
# backed for its tests): their halation is the ring the glass's back surface
# reflects (FilmRenderer::halation, glassRing in windows/engine/Filters.h) in
# place of a film base's Gaussian glow: all the light beyond the critical
# angle, the Fresnel part inside it. Index 1.52 is a camera plate's ordinary
# soda-lime glass; the thickness here only marks the plate, the app takes it
# from Plate format (Recipe::plateFormats: 1.5 mm for 9x12 cm and 4x5, an
# estimate 1.8 for 5x7, 2.2 for 8x10). The strength, the share of the
# exposure the glass sends back, is T (1 - 1/n^2), 0.567 of the light the
# emulsion lets through straight through (T) entering the glass beyond the
# critical angle; the emulsion takes up the returning light as it takes the
# direct light, so no other factor. T from McRae 1930 (Caltech thesis,
# Eastman 40 plate): 0.09 in blue, 0.35 in green; red taken as green. One
# number per plate, weighted by what exposes it in daylight: ordinary (blue
# only) 0.05, orthochromatic (about 4 blue to 1 green) 0.08, panchromatic
# (about half blue, half green and red) 0.12, each 7 % more for the Fresnel
# part inside the ring (research 2026-12-10, the weighting an estimate):
# 0.054, 0.086, 0.128. That weighting is uncertain by a factor of 2 to 3;
# the plates take its low end, a third (Lorenz 2026-12-10, so the Halation
# slider need not be lowered for every picture): 0.018, 0.029, 0.043.
# A backed plate (Film & Paper, Backing) has no ring: the backing's pigment
# reflects some 4 % (lampblack in shellac or caramel, an estimate) diffusely
# back through the glass, a soft glow of the glass's scale (glassRing,
# backed), halationBackedStrength = the unbacked strength x 0.04 / 0.608
# (0.608 of the light entering the glass makes the unbacked ring).
# Their size is Plate format in the app, 4x5 inch, the common American
# camera plate of 1922, unless chosen otherwise.
# The Autochrome is exposed through its glass, the emulsion at the back
# against a black card, so it cannot be backed: its ring comes from the
# glass's front surface and passes the screen twice. The light scattered in
# the emulsion goes back up through the granule it came through (the
# emulsion, 4 um, is thin against a 12 um granule; about 0.8 of it passes),
# and returns a millimetre or more away, under any granule: only under one of
# its own colour (a share of 0.3 to 0.4) does it pass again (about 0.8).
# About 0.3 of the panchromatic plate's ring, 0.020: 0.006 (an estimate).
GLASS_PLATES = ("nbs_1922_ordinary_plate", "nbs_1922_orthochromatic_plate", "nbs_1922_panchromatic_plate",
                "autochrome_lumiere")
GLASS_HALATION = {"halationGlassThicknessUm": 1500.0, "halationGlassIndex": 1.52}
GLASS_STRENGTH = {
    "nbs_1922_ordinary_plate": 0.018,
    "nbs_1922_orthochromatic_plate": 0.029,
    # Huse measured a panchromatic plate's transmission 5 / 12 / 23 % in blue,
    # green and red (its dyes absorb): 0.060 in full, a third 0.020
    "nbs_1922_panchromatic_plate": 0.020,
    "autochrome_lumiere": 0.006,
}
# The plates' emulsion scatter. Its edge spread is exponential with length L
# (Ross 1924, Seed 23: 6.5 to 6.9 um), MTF 1 / (1 + (2 pi L f)^2), which the
# engine's core and tail draw within 2 % to 50 c/mm as core 0.63 L, tail
# 1.11 L, weight 0.56; L scaled by the Bureau's resolution numbers 23, 21, 20:
# 7.0, 6.4, 6.1 um (research 2026-12-10, plates-grain-sharpness.md).
PLATE_SCATTER = {
    "nbs_1922_ordinary_plate": (4.4, 7.8, 0.56),
    "nbs_1922_orthochromatic_plate": (4.0, 7.1, 0.56),
    "nbs_1922_panchromatic_plate": (3.8, 6.8, 0.56),
    # The Autochrome's emulsion is 4 um thick against a plate's 25 to 30
    # (Wallace, Wall 1925 p. 468), of "very fine grain": L about 2 um, an
    # estimate. Its granules, drawn by the engine, limit it long before.
    "autochrome_lumiere": (1.3, 2.2, 0.56),
}
GLASS_BACKED_STRENGTH = {stock: round(s * 0.04 / 0.608, 4) for stock, s in GLASS_STRENGTH.items()}


def reference_light(profile):
    """An agx profile in the light its sheet balances it for (`REFERENCE_LIGHT`),
    in place; returned for chaining."""
    light = REFERENCE_LIGHT.get(profile.info.stock)
    if light is not None and profile.info.reference_illuminant != light:
        from build_profiles import balance
        profile.update_info(reference_illuminant=light)
        balance(profile, window=False)
    return profile


def colour_matrix(stock: str, dir_couplers) -> None:
    """Scale a digested `dir_couplers` in place to the stock's colour."""
    scale = COLOUR.get(stock, {})
    names = {"interlayer": ("gamma_interlayer_r_to_gb", "gamma_interlayer_g_to_rb", "gamma_interlayer_b_to_rg")}
    for which, k in scale.items():
        for name in names[which]:
            setattr(dir_couplers, name, tuple(float(v) * k for v in getattr(dir_couplers, name)))


@lru_cache(maxsize=None)
def slide_spatial(stock: str) -> dict:
    """The slide's own blur and spreading inhibition, fitted to its sheet's MTF
    on the parameters its pack is baked from (`bake_packs.digested_for`)."""
    import bake_packs
    profile = bake_packs.read_profile(stock)
    film_render = bake_packs.digested_for(profile).film_render
    colour_matrix(stock, film_render.dir_couplers)
    d = np.asarray(profile.data.density_curves, float)
    matrix = np.zeros((3, 3)) if stock in NO_COUPLERS else slide_mtf._matrix(film_render.dir_couplers)
    return slide_mtf.fit(stock, profile.data.log_exposure, d - np.nanmin(d, axis=0), matrix,
                         film_render.halation)


def apply(stock: str, profile, film_render) -> dict:
    """Set a digested `film_render` in place to the stock's departures; returns
    the pack fields agx has no parameter for.

    Any stock in `COLOUR`: its colour; in `NO_COUPLERS`: none. Stocks whose sheets plot an MTF
    (`slide_mtf.SHEET_MTF`: the slides and Vericolor III) also: the blur, the
    inhibitor's reach and the share of it that spreads, from the sheet's MTF. A scatter agx has switched off (its LUT mode, which
    the parity references run in) stays off; the colour, a single pixel's, is
    set there as well.
    """
    colour_matrix(stock, film_render.dir_couplers)
    if stock in NO_COUPLERS:
        film_render.dir_couplers.active = False
    if stock not in slide_mtf.SHEET_MTF:
        return {}
    fit = slide_spatial(stock)
    hal = film_render.halation
    if hal.active and max(hal.scatter_tail_um) > 0:
        hal.scatter_core_um = (fit["coreUm"],) * 3
        hal.scatter_tail_um = (fit["tailUm"],) * 3
        hal.scatter_tail_weight = tuple(fit["tailWeights"])
        film_render.dir_couplers.diffusion_size_um = fit["reachUm"]
    return {"edgeGainReference": slide_mtf.REFERENCE_LOG_EXPOSURE, "diffusionFraction": fit["fraction"]}
