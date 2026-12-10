"""The lenses whose data a change touches, for lens_profiles.py --lenses.

Compares tools/optics/designs.json and the shipped atlases
(windows/engine/data/lens-profiles/*.flxpsf) at BASE with the working tree
and prints the keys of the lenses that are new or changed, one line, space
separated (empty when none). A pull request's release run draws contact
sheets for these lenses only; the whole set is drawn on the PC with
windows\\tools\\pc\\lens-sheets.cmd (docs/lens-checks.md).

    python windows/tools/compare/changed_lenses.py BASE
"""
import json
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
DESIGNS = 'tools/optics/designs.json'
ATLASES = 'windows/engine/data/lens-profiles'


def at_base(base, path):
    shown = subprocess.run(['git', 'show', f'{base}:{path}'], cwd=ROOT, capture_output=True)
    return shown.stdout if shown.returncode == 0 else None


def main():
    base = sys.argv[1]
    changed = set()
    old = at_base(base, DESIGNS)
    old = json.loads(old) if old else {}
    new = json.loads((ROOT/DESIGNS).read_text(encoding='utf8'))
    changed |= {k for k, d in new.items() if old.get(k) != d}
    for atlas in sorted((ROOT/ATLASES).glob('*.flxpsf')):
        if at_base(base, f'{ATLASES}/{atlas.name}') != atlas.read_bytes():
            changed.add(atlas.stem)
    print(' '.join(sorted(changed)))


if __name__ == '__main__':
    main()
