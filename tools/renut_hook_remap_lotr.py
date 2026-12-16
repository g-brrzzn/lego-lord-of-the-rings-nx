#!/usr/bin/env python3
"""LOTR on the base: Renut's D3D hooks (written at Beautiful Katamari's addresses, XDK 2.0.5632) moved to LOTR's
(XDK 2.0.21119, title 5752081D).

The map is name -> LOTR address, from three files under out/sig/ (working files, not tracked):
  - found.json: the base's signature tables (tools/xdk_sigmatch.py find), exact matches;
  - state_map.json: the render / sampler state accessors paired by index between the two state tables
    (Katamari 0x82AD8E48 / 0x82AD9308, LOTR 0x82F12EF0 / 0x82F133B0);
  - manual.json: functions placed by their callers, the kernel imports they call and the device fields they write
    (docs/ultimate-rebase-plan.md, "Renut at LOTR's Direct3D").
A hook line names its function in its comment (`// D3DDevice_X`), or, for the state accessors, by its Katamari address.

Each BANJO_RENUT_HOOK / _RAW line in app/src/renut_engine/gpu/d3d/hooks/*.cpp:
  - with a LOTR address: its sub_ becomes LOTR's, and `// lotr: Katamari sub_X` is added (idempotence);
  - without one: it becomes BANJO_RENUT_UNHOOKED_HOOK / _RAW (the handler compiles, nothing is registered).
Every other `sub_<Katamari address>` in the GPU tree is listed, not changed.

  python tools/renut_hook_remap_lotr.py [--check]
"""
import argparse
import glob
import json
import os
import re

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
HOOKS = os.path.join(ROOT, 'app', 'src', 'renut_engine', 'gpu', 'd3d', 'hooks')
SIG = os.path.join(ROOT, 'out', 'sig')
LINE = re.compile(r'^(\s*)BANJO_RENUT_HOOK(_RAW)?(_SHARED)?\(sub_([0-9A-F]{8})')
NAME = re.compile(r'//\s*(D3D\w+|Direct3D\w+|XG\w+)')
DONE = re.compile(r'// lotr: Katamari sub_([0-9A-F]{8})')


def load_map():
    m = {n: v[0] for n, v in json.load(open(os.path.join(SIG, 'found.json'))).items()}
    kat = {}
    for n, (k, a) in json.load(open(os.path.join(SIG, 'state_map.json'))).items():
        m.setdefault(n, a)
        kat[k.replace('sub_', '')] = n
    m.update(json.load(open(os.path.join(SIG, 'manual.json'))))
    return m, kat


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--check', action='store_true', help='report only')
    a = ap.parse_args()
    names, kat_names = load_map()
    moved, unhooked, seen = 0, [], {}
    for path in sorted(glob.glob(os.path.join(HOOKS, '*.cpp'))):
        raw = open(path, encoding='utf-8', newline='').read()
        nl = '\r\n' if '\r\n' in raw else '\n'
        lines = raw.split(nl)
        for i, l in enumerate(lines):
            m = LINE.match(l)
            if not m or DONE.search(l):
                continue
            ind, rawf, shared, kat = m.groups()
            nm = NAME.search(l)
            name = nm.group(1) if nm else kat_names.get(kat)
            lotr = names.get(name)
            if lotr:
                if lotr in seen:
                    print(f'two hooks at sub_{lotr}: {seen[lotr]} and {name}: the second left unhooked')
                    lotr = None
                else:
                    seen[lotr] = name
            if lotr:
                l = l.replace(f'sub_{kat}', f'sub_{lotr}', 1) + f'  // lotr: Katamari sub_{kat}'
                moved += 1
            else:
                l = l.replace('BANJO_RENUT_HOOK', 'BANJO_RENUT_UNHOOKED_HOOK', 1) + f'  // lotr: Katamari sub_{kat}, no LOTR address'
                unhooked.append(f'{os.path.basename(path)}:{i + 1} {name}')
            lines[i] = l
        if not a.check:
            open(path, 'w', encoding='utf-8', newline='').write(nl.join(lines))
    print(f'{moved} hooks moved to LOTR, {len(unhooked)} unhooked')
    for u in unhooked:
        print('  unhooked', u)


if __name__ == '__main__':
    main()
