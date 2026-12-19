#!/usr/bin/env python3
"""LEGO The Lord of the Rings: where each of the port's shaders sits in the game's archives, for the web installer
(renut_nx_ultimate_installer's records: tools/make_release.py --records, lib/sources.js).

    python tools/lotr_shader_records.py --game <game folder> [--dump out/renut_shader_dump] [--image out/renut_image.bin]
        [--out out/lotr_shader_records.json]

A record is one file of an archive (GAME*.DAT, read by tools/lotr_files.py): its offset and stored size in the DAT, its
size, and the coding "tt_dflt" (the game's DFLT chunks: DEFLATE with block types 0 and 2 swapped, one window over the
file's chunks; the installer's lib/tt_inflate.js) or "raw". Each container is the header at `at` (`length` bytes) and
the microcode at `phys_at` (`phys_length` bytes): the archives put the microcode's size, a 4-byte word, between the two
(tools/lotr_files.py), which D3DDevice_Create*Shader never sees. Only the shaders of the dump that default.xex's image
does not hold are looked for, each in the fewest files: the files are taken greedily by how many still-missing shaders
they hold. The shaders found in no file (made by the game at run time) are listed as "nro_shaders": the release NRO
carries them (tools/renut_release_shaders.py --keep).

Game data: the output names offsets and hashes only, but it is made from the player's files; it goes in the installer's
release manifest, as every port's records do.
"""
import argparse
import glob
import hashlib
import json
import os
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from lotr_files import read_info, read_file  # noqa: E402
from renut_shader_dump import find_shader_headers  # noqa: E402

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


def image_names(image, xxh):
    names = set()
    for o in find_shader_headers(image):
        virt, phys = struct.unpack_from('>II', image, o + 4)
        blob = image[o:o + virt + phys]
        kind = 'vs' if struct.unpack_from('>I', image, o)[0] & 1 else 'ps'
        names.add(f'{kind}_{xxh(blob)}')
    return names


def main():
    import xxhash
    ap = argparse.ArgumentParser()
    ap.add_argument('--game', required=True)
    ap.add_argument('--dump', default=os.path.join(ROOT, 'out', 'renut_shader_dump'))
    ap.add_argument('--image', default=os.path.join(ROOT, 'out', 'renut_image.bin'))
    ap.add_argument('--out', default=os.path.join(ROOT, 'out', 'lotr_shader_records.json'))
    a = ap.parse_args()
    xxh = xxhash.xxh3_64_hexdigest
    wanted = {n[:-4].lower() for n in os.listdir(a.dump) if n.endswith('.bin')}
    in_image = image_names(open(a.image, 'rb').read(), xxh) & wanted
    todo = wanted - in_image
    print(f'{len(wanted)} shaders: {len(in_image)} in default.xex, {len(todo)} to find in the archives', flush=True)

    # every file holding any of them: (dat, index, entry, name, {shader name: container})
    candidates = []
    dats = {os.path.normcase(p): p for p in glob.glob(os.path.join(a.game, '*.DAT')) + glob.glob(os.path.join(a.game, '*.dat'))}
    for dat in sorted(dats.values()):
        with open(dat, 'rb') as f:
            files, names = read_info(f)
            for i, entry in enumerate(files):
                try:
                    data = read_file(f, entry)
                except Exception:  # noqa: BLE001 (lotr_files.py reads them all; a bad file holds nothing we need)
                    continue
                held = {}
                for h in find_shader_headers(data, aligned=False):
                    virt, phys = struct.unpack_from('>II', data, h + 4)
                    skip = 4 if data[h + virt:h + virt + 4] == struct.pack('>I', phys) else 0
                    blob = data[h:h + virt] + data[h + virt + skip:h + virt + skip + phys]
                    if len(blob) != virt + phys:
                        continue
                    kind = 'vs' if struct.unpack_from('>I', data, h)[0] & 1 else 'ps'
                    n = f'{kind}_{xxh(blob)}'
                    if n in todo and n not in held:
                        held[n] = {'at': h, 'length': virt, 'phys_at': h + virt + skip, 'phys_length': phys,
                                   'sha256': hashlib.sha256(blob).hexdigest()}
                if held:
                    candidates.append((os.path.basename(dat), i, entry, names.get(i, f'#{i}'), held))
        print(f'{os.path.basename(dat)}: {len(candidates)} files with shaders so far', flush=True)

    # the fewest files: greedily, the one holding the most still-missing shaders (ties: the smaller stored size)
    missing = set(todo)
    records = []
    while missing:
        best = max(candidates, key=lambda c: (len(missing & c[4].keys()), -c[2][1]), default=None)
        gain = missing & best[4].keys() if best else set()
        if not gain:
            break
        dat, _i, entry, name, held = best
        off8, stored, size, word = entry
        packed = (word & 0xFF) != 0
        records.append({'file': dat, 'name': name, 'offset': off8 << 8, 'stored': stored, 'size': size,
                        'codec': 'tt_dflt' if packed else 'raw',
                        'containers': [held[n] for n in sorted(gain)]})
        missing -= gain
    found = len(todo) - len(missing)
    stored = sum(r['stored'] for r in records)
    print(f'{found} of {len(todo)} in {len(records)} files ({stored / 1048576:.0f} MB read by the installer); '
          f'{len(missing)} in no file (the NRO keeps them)')
    out = {'records': records, 'nro_shaders': {'made by the game at run time (in no game file)': sorted(missing)}}
    with open(a.out, 'w', encoding='utf-8', newline='\n') as f:
        json.dump(out, f, indent=1)
    print(a.out)


if __name__ == '__main__':
    main()
