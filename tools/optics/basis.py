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
    shift = reference * (model.field_curve*field2 + model.colour*chroma) * opening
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


def generate_family(model):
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
    if model.key == "04-ultra-fast":
        profile['defaultPupilShading'] = 85
    if model.key == "07-anamorphic":
        profile['offsetFrame'] = 'sensor'
    if model.key == "05-soft-focus":
        profile['preserveCore'] = True
    return profile
