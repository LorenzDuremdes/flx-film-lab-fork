"""The lens list's data (library.json, lens-index.json) against the menu.

Every lens in the menu needs the fields the list shows and filters on; a lens
without them does not reach the menu (docs/lens-checks.md, gate 1). Run on its
own or through test_optics.py. No external dependencies.

    python tools/optics/check_library.py
"""
import json
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
SHIPPED = HERE.parent.parent/'windows/engine/data/lens-profiles'

# PsfAtlas.cpp psf::isLegacy: earlier entries, readable but not in the menu
LEGACY = {'tronnier-50', 'litten-triplet', 'crown-singlet', '01-apodized-stf', '02-soap-bubble', '03-petzval',
          '04-ultra-fast', '05-soft-focus', '06-modern-apo', '07-anamorphic', '08-mirror', '09-sonnar', '10-tessar'}
# LensSimulation.h lensFormats
FORMATS = ['110', 'half-frame', '35mm', '645', '6x6', '6x7', '6x9', '4x5', '5x7', '8x10']
DESIGN_TYPES = {'landscape', 'chevalier', 'petzval', 'globe', 'aplanat', 'anastigmat', 'triplet', 'tessar', 'heliar',
                'dagor', 'plasmat', 'double-gauss', 'sonnar', 'ernostar', 'biogon', 'topogon', 'hypergon', 'russar',
                'retrofocus', 'hologon', 'tele', 'mirror', 'soft-focus', 'apodization', 'anamorphic', 'meniscus'}
TRAITS = {'neutral', 'soft-focus', 'swirl', 'soap-bubble', 'donut', 'cat-eye', 'glow', 'curved-field',
          'smooth-blur', 'oval-blur', 'wide-angle-falloff', 'distortion'}
# How sure it is that the example is the lens sold, by category
MATCHES = {
    'patent-simulation': {'stated', 'by-specification', 'design-family'},
    'published-prescription': {'stated', 'by-specification', 'design-family'},
    'historical-reconstruction': {'reconstruction'},
    'generic-design': {'model', 'look'},
    'artistic': {'look'},
}


def menu():
    """The menu's lenses: id -> (category, base from designs.json or None)."""
    designs = json.loads((HERE/'designs.json').read_bytes())
    out = {}
    for key, d in designs.items():
        if key not in LEGACY:
            out[key] = (d['category'], bool(d.get('base')), d['name'])
    for path in SHIPPED.glob('*.flxpsf'):
        if path.stem not in LEGACY and path.stem not in out:
            p = json.loads(path.read_bytes())
            out[path.stem] = (p['category'], None, p['name'])
    return out


def problems():
    library = json.loads((HERE/'library.json').read_bytes())
    library.pop('_comment', None)
    index = json.loads((HERE/'lens-index.json').read_bytes())['lenses']
    found = []
    lenses = menu()
    names = {}
    for key, (category, base, name) in sorted(lenses.items()):
        def bad(text):
            found.append(f'{key}: {text}')
        if name in names:
            bad(f'same name as {names[name]}')
        names[name] = key
        e = library.get(key)
        if e is None:
            bad('no entry in library.json')
            continue
        if category not in MATCHES:
            bad(f'unknown category {category}')
            continue
        if not isinstance(e.get('year'), int) and category != 'artistic':
            bad('no year')
        made = e.get('madeFor')
        if not made or any(f not in FORMATS for f in made):
            bad(f'madeFor must list lensFormats keys: {made}')
        if e.get('designType') not in DESIGN_TYPES:
            bad(f'designType {e.get("designType")!r} not in the list')
        traits = e.get('traits')
        if not traits or any(t not in TRAITS for t in traits):
            bad(f'traits must come from the list: {traits}')
        if e.get('productMatch') not in MATCHES[category]:
            bad(f'productMatch {e.get("productMatch")!r} does not fit {category}')
        if category == 'patent-simulation':
            patent = e.get('patent') or {}
            if not patent.get('number') or not patent.get('example') or not isinstance(patent.get('published'), int):
                bad('patent needs number, example and published')
        if category == 'published-prescription' and not e.get('publication'):
            bad('a published prescription needs its publication')
        for count in ('elements', 'groups'):
            if count in e and (not isinstance(e[count], int) or e[count] < 1):
                bad(f'{count} must be a positive whole number')
        own = e.get('ownApertures')
        if own is not None and not (isinstance(own, list) and len(own) == 2 and all(isinstance(f, (int, float)) for f in own)
                                    and 0 < own[0] <= own[1]):
            bad('ownApertures must be the widest and smallest f-number the lens itself had')
        if base is not None and 'base' in e:
            bad('a traced lens is a base lens through designs.json, not library.json')
        is_base = base if base is not None else bool(e.get('base'))
        if is_base and not e.get('baseReason'):
            bad('a base lens needs baseReason')
        if key not in index:
            bad('not in lens-index.json (flxlens-audit --index tools/optics/lens-index.json)')
    for key in library:
        if key not in lenses:
            found.append(f'{key}: in library.json but not in the menu')
    return found


if __name__ == '__main__':
    found = problems()
    for line in found:
        print(line)
    print(f'{len(menu())} lenses, {len(found)} problem(s)')
    sys.exit(1 if found else 0)
