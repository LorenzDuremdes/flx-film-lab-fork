"""Original geometric pupil models for the Windows Stills lens collection.

All displacements are in sensor millimetres. Coefficients describe a look;
they are not fitted measurements of the reference lenses.
"""
import base64
import hashlib
import math
import struct
from dataclasses import dataclass

DISTANCES = (1.5, 4)
FIELD = (0, 0.5, 1)
DEFOCUS = (-1, -0.5, 0, 0.5, 1)
WAVES = (460, 550, 630)
TAPS = 96


@dataclass(frozen=True)
class Family:
    key: str
    name: str
    focal: float
    stops: tuple
    source: str
    reference: str
    behaviour: str
    category: str = "artistic"
    # Fractions of the wide-open defocus disc at the reference distance.
    spherical: float = 0
    field_curve: float = 0
    astigmatism: float = 0
    coma: float = 0
    colour: float = 0
    clipping: float = 0


ZEISS = "https://lenspire.zeiss.com/photo/en/article/distagon-sonnar-tessar"
FAMILIES = (
    Family("01-apodized-stf", "Apodized / Smooth Trans Focus", 135, (2.8, 4, 8),
           "https://www.sony.com/electronics/support/articles/00347982", "Minolta 135 mm f/2.8 STF",
           "A graded pupil dims the rim of the defocus disc.", "generic-design"),
    Family("02-soap-bubble", "Trioplan / Soap Bubble", 100, (2.8, 4, 8),
           "https://www.meyer-optik-goerlitz.com/en/stories-friends/tips/trioplan-100-f2.8-ii-how-the-soap-bubble-bokeh-is-created",
           "Meyer-Optik Trioplan 100 mm f/2.8", "A luminous rim surrounds a filled disc. The rim is strongest behind the focus plane.",
           spherical=0.07),
    Family("03-petzval", "Classic Petzval", 85, (2.2, 4, 8),
           "https://www.lomography.com/school/what-is-the-petzval-effect-fa-redda2e5", "Petzval portrait family",
           "A curved field and radially compressed off-axis spots produce tangential swirl.",
           field_curve=0.32, astigmatism=0.73, clipping=0.25),
    Family("04-ultra-fast", "Ultra-fast Vintage", 50, (1, 2, 4),
           "https://leica-camera.com/en-US/photography/understanding-leica-lenses", "Vintage 50 mm f/1 class",
           "Strong off-axis pupil clipping, coma and residual colour at full aperture.",
           spherical=0.24, coma=0.18, colour=0.045, clipping=0.90),
    Family("05-soft-focus", "Soft Focus Portrait", 135, (2.8, 4, 8),
           "https://global.canon/en/c-museum/product/ef268.html", "Canon EF 135 mm f/2.8 Soft Focus",
           "Central pupil rays retain a sharp core. Marginal rays form a broad halo even at zero defocus."),
    Family("06-modern-apo", "Modern APO / Neutral", 85, (1.4, 2.8, 8),
           "https://www.zeiss.com/photonics-and-optics/en/photography/products/lenses-for-slr-cameras/otus-lenses.html",
           "Well-corrected apochromatic family", "Ideal circular pupil with coincident RGB centroids and a sharp focus plane.",
           "generic-design"),
    Family("07-anamorphic", "Anamorphic Cinema", 50, (2, 4, 8),
           "https://cookeoptics.com/news-and-events/an-introduction-to-anamorphic-lenses/", "2x anamorphic cinema optics",
           "A fixed sensor-axis pupil gives vertical 2:1 oval bokeh in a desqueezed image.", "generic-design"),
    Family("08-mirror", "Catadioptric / Mirror Lens", 500, (8,),
           "https://imaging.nikon.com/imaging/information/story/0013/index.html", "Reflex-Nikkor 500 mm f/8",
           "A fixed annular pupil with a modelled 52% linear central obstruction produces hollow rings.", "generic-design"),
    Family("09-sonnar", "Classic Sonnar", 85, (2, 4, 8), ZEISS, "Classic Zeiss Sonnar 85 mm f/2",
           "Modest spherical undercorrection, subtle coma and a gentler rear defocus edge than the front.",
           spherical=-0.13, field_curve=0.06, coma=0.055, colour=0.009, clipping=0.13),
)


def pupil_samples():
    for i in range(TAPS // 2):
        r = math.sqrt((i + 0.5) / (TAPS // 2))
        angle = i * math.pi * (3 - math.sqrt(5))
        x, y = r * math.cos(angle), r * math.sin(angle)
        yield r, x, y
        yield r, -x, -y


def node(model, distance, aperture, field, signed, wavelength):
    opening = model.stops[0] / aperture
    f = model.focal
    # Thin-lens circle of confusion for object vergence (1+signed)/distance.
    scale = f*f / (2 * aperture * (1000*distance - f))
    # Geometric aberrations at focus have a sensor-plane scale independent
    # of the chosen object distance in this approximation.
    reference = f*f / (2 * model.stops[0] * (1500-f))
    field2 = field*field
    chroma = (wavelength - 550) / 90
    # A positive lens's Petzval surface curves toward the lens: off axis the
    # best image lies in front of the sensor, as a farther object's does
    # (negative signed). So field curvature adds to the background's blur at
    # the edges and takes from the foreground's.
    shift = reference * (-model.field_curve*field2 + model.colour*chroma) * opening
    for r, x, y in pupil_samples():
        weight = 1.0
        blur = scale*signed + shift + reference*model.spherical*opening**3*(r*r-0.45)
        dx = x*blur*(1-model.astigmatism*field2*opening)
        dy = y*blur
        dx += reference*model.coma*field*opening**2*(3*x*x+y*y-1)
        dy += reference*model.coma*field*opening**2*2*x*y
        if model.clipping:
            edge = math.hypot(x + model.clipping*field*opening, y)
            weight *= max(0, min(1, (1.04-edge)/0.08))
        if model.key == "01-apodized-stf":
            weight *= math.exp(-3.2*(r*opening)**2)
        elif model.key == "1999-minolta-stf-135":
            weight *= math.exp(-STF_APODIZATION*(r*opening)**2)
        elif model.key == "02-soap-bubble":
            # Transport energy into a finite bright rim with a filled interior.
            rim = 0.77*opening**2*(0.78-0.22*signed)
            dilation = (1-rim) + rim*(1-(1-r)**4)/r
            dx *= dilation
            dy *= dilation
        elif model.key == "05-soft-focus":
            marginal = max(0, (r*r - 0.68)/0.32)
            halo = reference * opening**3 * marginal**1.25
            dx += x*halo
            dy += y*halo
        elif model.key == "07-anamorphic":
            dx *= 0.5
        elif model.key == "08-mirror":
            weight *= float(r > 0.52)
        yield dx, dy, weight


def generate_family(model, release=None):
    """release: (key, name, description, extra metadata) of a current menu
    entry that reuses a legacy model; None for the legacy file itself."""
    distances = (6, 20) if model.key == "08-mirror" else DISTANCES
    samples = [tap for focus in distances for aperture in model.stops for field in FIELD
               for signed in DEFOCUS for wave in WAVES
               for tap in node(model, focus, aperture, field, signed, wave)]
    support = max(math.hypot(x, y) for x, y, weight in samples if weight)
    packed = b''.join(struct.pack('<hhH', round(32767*x/support) if weight else 0,
                                  round(32767*y/support) if weight else 0, round(65535*weight/TAPS))
                      for x, y, weight in samples)
    profile = dict(format="flx-psf-atlas", version=1, name=model.name, category=model.category,
                   source=model.source, attribution="FLX Film Lab fork | " + model.reference + " (reference)",
                   license="GPL-3.0-only (original FLX model and generated atlas)",
                   assumptions=model.behaviour + " Original pupil model, no measured commercial lens data.",
                   focalLengthMm=model.focal, fieldDegrees=round(math.degrees(math.atan(math.hypot(36,24)/(2*model.focal))), 9),
                   supportMm=round(support, 9), focusM=distances, aperture=model.stops, field=FIELD, signedDefocus=DEFOCUS,
                   wavelengthNm=WAVES, taps=TAPS, payloadSha256=hashlib.sha256(packed).hexdigest(),
                   payload=base64.b64encode(packed).decode())
    if model.key == "07-anamorphic":
        profile['offsetFrame'] = 'sensor'
    if model.key == "05-soft-focus":
        profile['preserveCore'] = True
    if release:
        profile.update(release)
    return profile


def _stf_apodization(transmission):
    """Gaussian coefficient a whose pupil mean (1-exp(-a))/a equals the
    transmission between the marked f-number and the T-number."""
    lo, hi = 1e-6, 20
    for _ in range(80):
        mid = (lo+hi)/2
        lo, hi = (mid, hi) if (1-math.exp(-mid))/mid > transmission else (lo, mid)
    return (lo+hi)/2


# Minolta STF 135 mm f/2.8 [T4.5]: the apodization element passes
# (2.8/4.5)^2 = 38.7% of the light at full aperture.
STF_APODIZATION = _stf_apodization((2.8/4.5)**2)

STF = Family("1999-minolta-stf-135", "STF 135 mm f/2.8 [T4.5] (1999)", 135, (2.8, 4, 5.6, 8),
             "https://patents.google.com/patent/US3843235A/en", "Minolta STF 135 mm f/2.8 [T4.5]",
             "An ideal pupil with a Gaussian apodization filter whose strength follows from the lens's published "
             "f/2.8 and T4.5: it passes 38.7% of the light wide open and weakens as the iris closes.",
             "generic-design")
OTUS = Family("2013-zeiss-otus-55", "Otus 55 mm f/1.4 (2013)", 55, (1.4, 2, 2.8, 4, 8),
              "https://www.zeiss.com/content/dam/consumer-products/downloads/photography/datasheets/en/otus-lenses/datasheet-zeiss-otus-1455.pdf",
              "Zeiss Otus 1.4/55",
              "An ideal, fully corrected circular pupil with coincident RGB responses. No Otus prescription is "
              "public; this models the correction the lens is known for, not its data.", "generic-design")

# Current menu entries built on the original pupil models, oldest first;
# the legacy keys stay readable for existing edits.
LEGACY_KEYS = {m.key for m in FAMILIES}
RELEASES = (
    (STF, None, dict(
        attribution="FLX Film Lab fork | Minolta STF 135 mm f/2.8 [T4.5], apodization fitted to its published T-number",
        description="A lens of 1999 by Minolta. Known for its apodization filter, a grey element whose density rises toward the rim, "
                    "so out-of-focus highlights fade smoothly instead of ending in a hard edge. Marked f/2.8, it passes "
                    "light like a T4.5 lens.",
        assumptions="Ideal circular pupil. Gaussian amplitude filter at the stop fitted so that its pupil-averaged "
                    "transmission at f/2.8 equals (2.8/4.5)^2. The prescription is not public, so aberrations are not "
                    "modelled. Clear focus at all apertures.",
        character=dict(veilingGlare=0.00106, coating='multi',
                       pupil=dict(blades=9, curvature=0.7, apodization=round(STF_APODIZATION, 6), apodizationF=2.8,
                                  source='9 rounded blades in automatic aperture (10 with the manual STF ring), '
                                         'https://mhohner.de/sony-minolta/onelens/af135f28stf'),
                       method='Veiling glare from 6 groups (12 air-glass surfaces) at 0.4 % reflectance each '
                              '(multicoating); the prescription is not public, so there is no distortion or lateral '
                              'colour data.'))),
    (OTUS, None, dict(
        attribution="FLX Film Lab fork | Zeiss Otus 1.4/55 (reference)",
        description="A lens of 2013 by Carl Zeiss. Known as one of the most highly corrected 50 mm-class lenses: apochromatic, "
                    "sharp to the corners wide open, with neutral, evenly lit bokeh. Idealized model, no Otus data.",
        character=dict(veilingGlare=0.00304, coating='multi',
                       pupil=dict(blades=9, curvature=0.7,
                                  source='9 rounded diaphragm blades, '
                                         'https://imaging-resource.com/lenses/carl-zeiss/55mm-f1.4-otus-1.455/specifications'),
                       method='Veiling glare from 10 groups (20 air-glass surfaces) at 0.4 % reflectance each '
                              '(multicoating); the prescription is not public, so there is no distortion or lateral '
                              'colour data.'))),
    (FAMILIES[2], "art-1-petzval", dict(
        name="Petzval portrait look (artistic)",
        source="https://en.wikipedia.org/wiki/Petzval_lens",
        assumptions="A curved field and radially compressed off-axis spots produce tangential swirl. Original pupil model, "
                    "no measured commercial lens data. Basis: the Petzval design trades astigmatism, corrected by the stop "
                    "position, for field curvature and vignetting (Wikipedia, Petzval lens); measured out-of-focus spots of the "
                    "Lomography 58 mm f/1.9 Petzval show strong off-axis occlusion of the aperture "
                    "(https://blog.kasson.com/the-last-word/lomography-58-mm-petzval-psfs). Field curvature, astigmatism and "
                    "clipping strengths are chosen by FLX.",
        description="Based on Joseph Petzval's portrait lens of 1840, the first fast portrait lens. Known for "
                    "swirling background blur from field curvature and astigmatism. Original look model, not a traced design.")),
    (FAMILIES[1], "art-2-trioplan", dict(
        name="Trioplan soap-bubble look (artistic)",
        source="https://phillipreeve.net/blog/meyer-trioplan-100mm-28-review-sony-a7/",
        assumptions="A luminous rim surrounds a filled disc. The rim is strongest behind the focus plane. Original pupil model, "
                    "no measured commercial lens data. Basis: the Trioplan 100 mm f/2.8 is a triplet (3 elements in 3 groups) "
                    "with very strong outlining of background highlights at f/2.8 and smooth bokeh at f/4 (Phillip Reeve's "
                    "review); a spherically over-corrected lens draws a bright ring on blur discs behind the focus plane and a "
                    "soft-edged disc in front (H. H. Nasse, Depth of Field and Bokeh, Carl Zeiss, March 2010, pp. 36-38, "
                    "https://lenspire.zeiss.com/photo/app/uploads/2018/02/cln35_en_web_special_bokeh.pdf). The amount of "
                    "spherical aberration is chosen by FLX.",
        description="Based on the Meyer-Optik Trioplan triplets, known for soap-bubble highlights: a bright rim "
                    "around a filled disc, strongest behind the subject. Original look model, not a traced design.")),
    (FAMILIES[6], "art-3-anamorphic", dict(
        name="Anamorphic 2x look (artistic)",
        source="https://patents.google.com/patent/US2821110A/en",
        assumptions="A fixed sensor-axis pupil gives vertical 2:1 oval bokeh in a desqueezed image. Original pupil model, "
                    "no measured commercial lens data. Basis: an anamorphic attachment is an afocal system of cylindrical lenses "
                    "in front of a normal lens; G. H. Cook's design for Taylor, Taylor & Hobson (US 2,821,110, 1958) has two "
                    "cylindrical doublets with a telescopic power of 2.0 in its examples 1, 2 and 5. It changes the focal "
                    "length in one direction only, so the entrance pupil seen from the subject, and with it every blur disc, "
                    "is twice as tall as wide after desqueeze. Flare and the desqueeze itself are not modelled.",
        description="Based on 2x anamorphic cinema lenses such as CinemaScope (1953). Known for vertical oval "
                    "highlights in the desqueezed image. Original look model; flare and desqueeze are not included.")),
)
