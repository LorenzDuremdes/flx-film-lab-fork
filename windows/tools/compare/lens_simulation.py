"""Exercise the packaged Windows Stills renderer on synthetic scene-linear DNGs."""
import argparse
import json
import hashlib
import sys
from pathlib import Path
import subprocess
from tempfile import TemporaryDirectory
from time import perf_counter

import numpy as np
import tifffile

sys.path.insert(0, str(Path(__file__).resolve().parents[3] / 'tools' / 'optics'))
from test_optics import asymmetric_fixture
from pack_raster import pack


def fixture(path):
    # Odd dimensions, a sloping grey field, high-contrast detail in the focus
    # area, and sparse neutral and saturated reflections across tile boundaries.
    h, w = 137, 2243
    y, x = np.indices((h, w))
    gray = 600 + (x // 6) + 60 * ((x // 3 + y // 3) % 2)
    image = np.stack([gray, gray, gray], -1).astype("uint16")
    for pos in (40, 510, 1024, 1121, 1535, 2047, 2190):
        image[62:67, pos-2:pos+3] = [51000, 33000, 24000]
    matrix = (17167,-3557,-2534,-6667,16165,158,176,-428,9421)
    tags = [(50706,"B",4,(1,4,0,0)), (50708,"s",0,"Optics fixture"), (50778,"H",1,21),
            (50721,"2i",9,tuple(v for n in matrix for v in (n,10000))),
            (50728,"2I",3,(1,1,1,1,1,1)), (50730,"2i",1,(2,1)), (50717,"I",3,(65535,)*3)]
    tifffile.imwrite(path, image, photometric=34892, planarconfig="contig", metadata=None, extratags=tags)


def check(app, root):
    source = root / "point-field.dng"
    fixture(source)
    controls = dict(autoExposure=False, autoDensity=False, autoGrade=False, grainEnabled=False,
                    halationEnabled=False, couplersEnabled=False, glareEnabled=False)
    # mode 0: Bokeh only, as a saved edit records it; without a mode a
    # recipe opens at the default, Entire image.
    lens = dict(enabled=True, mode=0, amount=100, radius=0.65, size=48, aspect=2,
                falloff=110, shape=1, blades=6, curve=5)

    def render(name, optics=None, tiled=False, installed=None, **edits):
        recipe = dict(controls, **edits)
        if optics is not None:
            recipe["lensSimulation"] = optics
        path = root / (name + ".json")
        path.write_text(json.dumps(recipe))
        library = root / ("lib-" + name)
        library.mkdir()
        if installed is not None:
            profiles = library / 'lens-profiles'
            profiles.mkdir()
            (profiles / (hashlib.sha256(installed).hexdigest()+'.flxpsf')).write_bytes(installed)
        (library / "settings.ini").write_text("[General]\nrenderInTiles=" + str(tiled).lower() + "\n")
        dest = root / (name + ".tif")
        start = perf_counter()
        subprocess.run([app, source, "--library", library, "--recipe", path, "--export", dest],
                       timeout=240, check=True)
        data = tifffile.imread(dest)[:, :, :3].astype(np.int32)
        assert np.ptp(data) > 100, name + " is blank"
        print(f"{name}: {perf_counter()-start:.2f} s including startup and TIFF", flush=True)
        return data

    legacy = render("legacy")
    np.testing.assert_array_equal(legacy, render("disabled", dict(lens, enabled=False, boost=4)))
    neutral = render("optical", lens)
    boosted = render("boosted", dict(lens, boost=2))
    # The simple boost adapts to the picture: off at 0 %, visible at 100 %,
    # and the same in tiles because the frame is measured once.
    np.testing.assert_array_equal(neutral, render("simple-off", dict(lens, highlightBoost=0)))
    simple = render("simple-boost", dict(lens, highlightBoost=100))
    assert np.abs(simple.astype(np.int64)-neutral).max() > 20
    np.testing.assert_allclose(render("simple-tiles", dict(lens, highlightBoost=100), tiled=True), simple, atol=4, rtol=0)
    np.testing.assert_array_equal(boosted[54:80,1105:1137], legacy[54:80,1105:1137])
    assert np.abs(neutral[:,495:525]-legacy[:,495:525]).max() > 20
    assert (boosted[:,480:540]-neutral[:,480:540]).max() > 20
    tiles = render("tiles", dict(lens, boost=2), tiled=True)
    np.testing.assert_allclose(tiles, boosted, atol=4, rtol=0)
    profile = dict(lens, profileId="builtin:04-ultra-fast", apertureF=3.2, focusMetres=2.3,
                   signedDefocus=-0.7, boost=1)
    atlas = render("profile", profile)
    assert np.abs(atlas-neutral).max() > 20
    np.testing.assert_array_equal(atlas[54:80,1105:1137], legacy[54:80,1105:1137])
    np.testing.assert_allclose(atlas, render("profile-tiles",profile,tiled=True), atol=4, rtol=0)
    # The same central reflection stays sharp in Bokeh only and responds to
    # whole-frame optics even with a stored inverted linear mask.
    whole = dict(profile, mode=2, focusShape=1, inverted=True)
    full = render("profile-entire-image", whole)
    protected = np.s_[54:80, 1105:1137]
    assert np.abs(full[protected] - atlas[protected]).max() > 20
    np.testing.assert_allclose(full, render("profile-entire-image-tiles", whole, tiled=True), atol=4, rtol=0)

    # Film grain must follow the same coordinates across tile boundaries, and
    # finishing must use the assembled print, including its optical highlights.
    finishing = dict(grainEnabled=True, effects={
        "bloom": {"enabled": True, "amount": 30, "size": 45, "threshold": 50},
        "glow": {"enabled": True, "amount": 95, "size": 40, "threshold": 20},
    }, curves={"rgb": [{"x": 0, "y": 0}, {"x": .5, "y": .62}, {"x": 1, "y": 1}]})
    reference = render("optics-grain-finish", whole, **finishing)
    assert np.max(np.abs(reference - full)) > 20
    tiled_print = render("optics-grain-finish-tiles", whole, tiled=True, **finishing)
    np.testing.assert_allclose(tiled_print, reference, atol=4, rtol=0)
    # Entire image keeps the elliptical mask with a profile: the sharp area
    # receives the in-focus PSF. Entire image also applies the lens's
    # frame-wide characteristics (vignetting, distortion, lateral colour,
    # bloom, cast, diffraction and stars). Bokeh only applies them outside the
    # sharp area too, distortion excepted. With those at 0 % the background
    # matches Bokeh only, and at their defaults it does not.
    frame_off = dict(distortionGain=0, chromaticGain=0, glareGain=0, castGain=0,
                     diffractionGain=0, starGain=0, vignetting=0)
    bokeh_only_off = render("profile-frame-off", dict(profile, **frame_off))
    np.testing.assert_array_equal(bokeh_only_off[protected], legacy[protected])
    in_focus = dict(profile, mode=2, focusShape=0, **frame_off)
    character = render("profile-in-focus-character", in_focus)
    assert np.abs(character[protected] - legacy[protected]).max() > 2
    np.testing.assert_allclose(character[:, :200], bokeh_only_off[:, :200], atol=4, rtol=0)
    np.testing.assert_allclose(character, render("profile-in-focus-character-tiles", in_focus, tiled=True),
                               atol=4, rtol=0)
    framed = render("profile-entire-image-character", dict(profile, mode=2, focusShape=0))
    assert np.abs(framed[:, :200] - bokeh_only_off[:, :200]).max() > 20
    near = render("profile-foreground",dict(profile,signedDefocus=0.7))
    assert np.abs(near-atlas).max() > 20
    # At zero nominal defocus, the portrait model keeps both a sharp core
    # and a halo. Bokeh-only coverage still protects the focused subject.
    portrait = dict(lens, profileId="builtin:05-soft-focus", apertureF=2.8,
                    focusMetres=1.5, signedDefocus=0)
    portrait_full = render("portrait-in-focus", dict(portrait, mode=2))
    portrait_masked = render("portrait-masked", portrait)
    np.testing.assert_array_equal(portrait_masked[protected], legacy[protected])
    assert np.abs(portrait_full[protected] - legacy[protected]).max() > 20
    # Exercise asymmetric, single-distance, monochromatic user profiles too.
    installed = json.dumps(pack(asymmetric_fixture())).encode()
    imported = dict(lens,profileId=hashlib.sha256(installed).hexdigest(),signedDefocus=1)
    custom = render("imported",imported,installed=installed)
    assert np.abs(custom-neutral).max() > 20
    np.testing.assert_array_equal(custom[54:80,1105:1137],legacy[54:80,1105:1137])


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("app", type=Path)
    args = parser.parse_args()
    with TemporaryDirectory() as tmp:
        check(args.app.resolve(), Path(tmp))
