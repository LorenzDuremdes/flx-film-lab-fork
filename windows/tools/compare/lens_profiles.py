"""Every lens in the menu through the packaged Windows app, on a synthetic chart.

The packaged counterpart of tools/optics/render_rig.py: the whole lens stage
(highlights, gather, slices, character, diffraction) as the app exports it,
on the runner's GPU (WARP on GitHub's runners). For each current lens, wide
open and two stops down, Focus shape global with the background out of
focus, on the lens's own format and on 8x10, in one frame and in tiles:

  - the export is not blank and has no NaN or negative values
  - a flat grey patch stays flat (no bands, rings or seams)
  - tiles equal the whole frame (within 4 of 65535)
  - each point light's spot is not larger stopped down than wide open
    (a smaller aperture never blurs more); the spot's size is the RMS radius
    of the inner 80 % of its light, which leaves out the veiling glare

and writes a contact sheet per lens (PNG) into --out, which the release
workflow keeps as an artifact to look at. docs/lens-checks.md.

    python windows/tools/compare/lens_profiles.py FLXFilmLab.exe --out lens-sheets [--lenses ID ...]
"""
import argparse
import json
import math
import subprocess
import sys
from pathlib import Path
from tempfile import TemporaryDirectory

import numpy as np
import tifffile

ROOT = Path(__file__).resolve().parents[3]
WIDTH, HEIGHT = 1200, 800


def current_lenses():
    """The menu's lenses: traced designs that are not legacy, and the shipped
    atlases the app embeds (windows/CMakeLists.txt, /lens-profiles)."""
    designs = json.loads((ROOT/'tools/optics/designs.json').read_text(encoding='utf8'))
    legacy = {'tronnier-50', 'litten-triplet', 'crown-singlet', '10-tessar'}
    lenses = {k: (d['apertures'][0], d['apertures'][-1]) for k, d in designs.items() if k not in legacy}
    cmake = (ROOT/'windows/CMakeLists.txt').read_text(encoding='utf8')
    start = cmake.index('PREFIX "/lens-profiles"')
    block = cmake[start:cmake.index(')', start)]
    for line in block.split():
        if line.endswith('.flxpsf'):
            key = Path(line).stem
            p = json.loads((ROOT/'windows/engine/data/lens-profiles'/(key+'.flxpsf')).read_bytes())
            lenses[key] = (p['aperture'][0], p['aperture'][-1])
    return dict(sorted(lenses.items()))


def fixture(path, lights=True):
    """A scene-linear DNG: dark ground, a grey patch, fine checks and three
    point lights at field radii 0, 0.45 and 0.85 (left out with lights
    False, to measure their light alone)."""
    h, w = HEIGHT, WIDTH
    y, x = np.indices((h, w))
    image = np.full((h, w, 3), 900, np.uint16)
    image[:int(.46*h), int(.62*w):] = 9000
    checks = (x < .3*w) & (y > .63*h)
    image[checks] = np.where(((x//2 + y//2) % 2 == 0)[checks], 2500, 15000)[:, None]
    half = .5*math.hypot(w, h)
    points = []
    for field, angle in ((0, 0), (.45, math.radians(214)), (.85, math.radians(34))):
        px, py = int(.5*w + field*half*math.cos(angle)), int(.5*h + field*half*math.sin(angle))
        if lights:
            image[py-1:py+2, px-1:px+2] = 60000
        points.append((field, px, py))
    matrix = (17167, -3557, -2534, -6667, 16165, 158, 176, -428, 9421)
    tags = [(50706, "B", 4, (1, 4, 0, 0)), (50708, "s", 0, "Lens fixture"), (50778, "H", 1, 21),
            (50721, "2i", 9, tuple(v for n in matrix for v in (n, 10000))),
            (50728, "2I", 3, (1, 1, 1, 1, 1, 1)), (50730, "2i", 1, (2, 1)), (50717, "I", 3, (65535,)*3)]
    tifffile.imwrite(path, image, photometric=34892, planarconfig="contig", metadata=None, extratags=tags)
    grey = (int(.75*w), int(.92*w), int(.06*h), int(.24*h))
    return points, grey


def spot_size(data, ground, px, py, reach=150, share=.8):
    """RMS radius of a point light's spot in pixels, over the inner 80 % of
    its light: the pixels nearest the spot's centre that hold that share.

    The outer fifth is left out because it is not the blur of the spot. A
    lens's veiling glare lifts the whole window slightly, and the export's
    tone curve compresses a small bright spot more than a large dim one, so
    over the whole window a smaller spot measured larger (the Protar at f/36
    against f/18)."""
    y0, x0 = max(py-reach, 0), max(px-reach, 0)
    crop = (data[y0:py+reach, x0:px+reach].mean(-1) - ground[y0:py+reach, x0:px+reach].mean(-1)).clip(0)
    yy, xx = np.mgrid[y0:y0+crop.shape[0], x0:x0+crop.shape[1]]
    light, xx, yy = crop.ravel(), xx.ravel(), yy.ravel()
    total = light.sum()
    if total <= 0:
        return 0.0
    cx, cy = (light*xx).sum()/total, (light*yy).sum()/total
    for _ in range(3):
        # the centre of the inner share, found again around itself, so the
        # light far from the spot does not pull it
        distance = (xx-cx)**2 + (yy-cy)**2
        order = np.argsort(distance, kind='stable')
        inner = order[:max(int(np.searchsorted(np.cumsum(light[order]), share*total)), 1)]
        m = max(light[inner].sum(), 1e-9)
        cx, cy = (light[inner]*xx[inner]).sum()/m, (light[inner]*yy[inner]).sum()/m
    return math.sqrt((light[inner]*((xx[inner]-cx)**2 + (yy[inner]-cy)**2)).sum()/m)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('app', type=Path)
    parser.add_argument('--out', type=Path, required=True)
    parser.add_argument('--lenses', nargs='*')
    args = parser.parse_args()
    args.out.mkdir(parents=True, exist_ok=True)
    from PIL import Image, ImageDraw
    failures = []
    with TemporaryDirectory() as tmp:
        root = Path(tmp)
        source, ground_source = root/'chart.dng', root/'ground.dng'
        points, grey = fixture(source)
        fixture(ground_source, lights=False)
        controls = dict(autoExposure=False, autoDensity=False, autoGrade=False, grainEnabled=False,
                        halationEnabled=False, couplersEnabled=False, glareEnabled=False)

        def render(name, src, lens, tiled=False):
            recipe = dict(controls, lensSimulation=lens)
            path = root/(name+'.json')
            path.write_text(json.dumps(recipe))
            library = root/('lib-'+name)
            library.mkdir(exist_ok=True)
            (library/'settings.ini').write_text('[General]\nrenderInTiles=' + str(tiled).lower() + '\n')
            dest = root/(name+'.tif')
            subprocess.run([args.app, src, '--library', library, '--recipe', path, '--export', dest],
                           timeout=600, check=True)
            return tifffile.imread(dest)[:, :, :3].astype(np.float64)

        for key, (widest, narrowest) in current_lenses().items():
            if args.lenses and key not in args.lenses:
                continue
            tiles, sizes = [], {}
            for fno in (widest, min(2*widest, narrowest)):
                for fmt, film in (('own', None), ('8x10', '8x10')):
                    # Bokeh only, a tiny focus shape in the corner: the rest of the
                    # frame lies fully behind the focus
                    lens = dict(enabled=True, mode=0, amount=100, cx=1, cy=1, size=0.5, falloff=5,
                                profileId='builtin:'+key, apertureF=fno, signedDefocus=-1, highlightBoost=0, vignetting=0)
                    if film:
                        lens['format'] = film
                    label = f'{key} f/{fno:.3g} {fmt}'
                    name = f'{key}-{fno:.3g}-{fmt}'.replace('/', '')
                    data = render(name, source, lens)
                    plain = render(name+'-ground', ground_source, lens)
                    fails = []
                    if np.ptp(data) < 100:
                        fails.append('blank')
                    if not np.isfinite(data).all() or (data < 0).any():
                        fails.append('NaN or negative')
                    x0, x1, y0, y1 = grey
                    patch = plain[y0:y1, x0:x1].mean(-1)
                    ripple = patch.std()/max(patch.mean(), 1e-9)
                    if ripple > .01:
                        fails.append(f'grey patch ripples {100*ripple:.1f} %')
                    tiled = render(name+'-tiles', source, lens, tiled=True)
                    if np.abs(tiled-data).max() > 4:
                        fails.append(f'tiles differ by {np.abs(tiled-data).max():.0f}')
                    sizes[(fno, fmt)] = [spot_size(data, plain, px, py) for _, px, py in points]
                    tiles.append((label, data, fails))
                    failures += [label+': '+f for f in fails]
                    print(label, 'ok' if not fails else 'FAIL: '+'; '.join(fails), flush=True)
            stopped = min(2*widest, narrowest)
            for fmt in ('own', '8x10'):
                print(f'{key} {fmt}: spots at fields ' + ', '.join(f'{field:g}' for field, _, _ in points) + ' in px RMS: ' +
                      '; '.join(f'f/{fno:.3g} ' + ' '.join(f'{size:.1f}' for size in sizes[(fno, fmt)])
                                for fno in (widest, stopped)), flush=True)
                for (field, _, _), a, b in zip(points, sizes[(widest, fmt)], sizes[(stopped, fmt)]):
                    if b > 1.1*a + 1:
                        failures.append(f'{key} {fmt}: at field {field} f/{stopped:.3g} blurs more than f/{widest:.3g} '
                                        f'({b:.1f} vs {a:.1f} px RMS)')
            tw, th = 400, 267
            canvas = Image.new('RGB', (2*tw, 2*(th+34)+24), (24, 24, 24))
            draw = ImageDraw.Draw(canvas)
            draw.text((6, 6), key, fill=(235, 235, 235))
            for i, (label, data, fails) in enumerate(tiles):
                rgb = (np.clip(data/65535, 0, 1)*255).astype(np.uint8)
                x, y = (i % 2)*tw, 24+(i//2)*(th+34)
                canvas.paste(Image.fromarray(rgb).resize((tw, th), Image.LANCZOS), (x, y))
                draw.text((x+4, y+th+2), label, fill=(200, 200, 200))
                draw.text((x+4, y+th+16), ('FAIL: '+'; '.join(fails))[:62] if fails else 'ok',
                          fill=(255, 110, 90) if fails else (140, 210, 140))
            canvas.save(args.out/(key+'.png'))
    for f in failures:
        print('FAIL', f)
    sys.exit(1 if failures else 0)


if __name__ == '__main__':
    main()
