#!/usr/bin/env python3
"""LOTR on the base: Renut's hard-coded Direct3D device offsets, from Beautiful Katamari's layout (XDK 2.0.5632) to
LOTR's (XDK 2.0.21119, the layout docs/xdk-notes.md gives for 2.0.20871).

Each zone below is read off LOTR's own functions (docs/ultimate-rebase-plan.md, "The device layout"):
  - the sampler bytes: SetSamplerState_MaxAnisotropy / MagFilterZ store at +0x2A70 / +0x2A8A + sampler (Katamari
    0x2E8C / 0x2EDA), MaxMipLevel / MinMipLevel at +0x3044 / +0x305E (Katamari 0x2EA6 / 0x2EC0), and
    SetRenderState_HighPrecisionBlendEnable at +0x3078 (Katamari 0x2EF4);
  - the fence block, Katamari + 0x80: ReleaseThreadOwnership clears +0x2B08 (Katamari's creation thread 0x2A88),
    BlockOnFence reads +0x2B10 / +0x2B1C (0x2A90 / 0x2A9C), InitializeApiState writes +0x2B34 / +0x2B38 and the flag
    bytes +0x2B3C-0x2B3F (0x2AB4 / 0x2AB8 / 0x2ABC);
  - the cached render states, Katamari + 0x1B8: SrcBlend / AlphaBlendEnable +0x2FF8 / +0x2FFC, ScissorTestEnable
    +0x3000, ColorWriteEnable +0x3004, ZEnable +0x3014, StencilEnable +0x3018, PointSpriteEnable +0x301C, PointSize
    +0x3024; the vertex declaration +0x2FD0 (SetVertexDeclaration);
  - the declaration record, the bound objects, viewport, scissor, predication and tiling, Katamari + 0x180:
    kDeviceDeclarationOffset +0x3118 (InitializeApiState), SetIndices +0x320C, SetRenderTarget +0x3210,
    SetDepthStencilSurface +0x3220 and the pitch +0x34EC, SetScissorRect +0x32E0 / +0x32FC, predication
    +0x331C-0x3324, BeginTiling's count +0x3344, ClearF's tiling extent +0x34F4;
  - from the vertices ring on, Katamari + 0x1AC: the command buffer +0x3660, PresentInterval +0x36B0
    (SetRenderState_PresentInterval), Swap's +0x36BC / +0x36DC / +0x3730, InitializePresentationParameters'
    +0x3B7C-0x3B84 (Katamari's 0x39D0-0x39D8), the side buffer +0x42EC;
  - the display block, Katamari + 0x1B0 (InitializePresentationParameters +0x55C0-0x55C8), and the behaviour flags
    + 0x850 (Direct3D_CreateDevice stores them at +0x5F48, Katamari 22264); the allocation 0x5700 -> 0x6080.
Literals in code (not comments) of the GPU tree from 0x2A84 to 0x56FF are mapped; masks and sizes in that range
(NOT_OFFSETS) and the files whose numbers are not device offsets (SKIP_FILES) are left. Values no zone covers are
listed for a look by hand. A changed line gets `// lotr: <Katamari values>` (a second run skips it).

  python tools/renut_device_offsets_lotr.py [--dry-run]
"""
import argparse
import os
import re

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
GPU = os.path.join(ROOT, 'app', 'src', 'renut_engine', 'gpu')
NUM = re.compile(r'(?<![0-9A-Za-z_.])(0x[0-9A-Fa-f]+|\d+)((?:u|U)?)(?![0-9A-Za-z_.])')

EXPLICIT = {
    0x2E8C: 0x2A70, 0x2EDA: 0x2A8A, 0x2EA6: 0x3044, 0x2EC0: 0x305E, 0x2EF4: 0x3078,
    0x2E24: 0x2FD0, 0x5700: 0x6080,
}
ZONES = [
    (0x2A84, 0x2AC3, 0x80),
    (0x2E40, 0x2E7F, 0x1B8),
    (0x2F93, 0x33AF, 0x180),
    (0x3404, 0x37FF, 0x1AC),
    (0x3801, 0x3BFF, 0x1AC),
    (0x4001, 0x41FF, 0x1AC),
    (0x5401, 0x54FF, 0x1B0),
    (0x56E0, 0x56FF, 0x850),
]
NOT_OFFSETS = {0x2B00, 0x2C00, 0x3400, 0x3800, 0x3C00, 0x3FFF, 0x4000, 0x4400, 0x4800, 0x4C00, 0x4E20, 0x5000,
               0x5400, 0x5800, 0x5C00}
SKIP_FILES = {'banjo_renut_tuning.cpp', 'render/pipeline.cpp', 'render/surfaces.cpp', 'banjo_renut_record.cpp',
              'backend/video.cpp'}
SKIP_DIRS = ('shaders/',)
LO, HI = 0x2A84, 0x56FF
# Renut's own Device struct (d3d.h): its public part is the generic layout, already LOTR's (m_MaxAnisotropy 0x2A70,
# m_ZFilter 0x2A8A, the private part from 0x2B00).
KEEP_LINE = re.compile(r'pad_2AA4|offsetof\(Device, m_|m_ZFilter|m_MaxAnisotropy')


def lotr(v):
    if v in EXPLICIT:
        return EXPLICIT[v]
    for lo, hi, d in ZONES:
        if lo <= v <= hi:
            return v + d
    return None


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--dry-run', action='store_true')
    a = ap.parse_args()
    changed, unknown = [], []
    for dirpath, _, files in os.walk(GPU):
        for name in sorted(files):
            if not name.endswith(('.cpp', '.h', '.inc')):
                continue
            path = os.path.join(dirpath, name)
            rel = os.path.relpath(path, GPU).replace('\\', '/')
            if rel in SKIP_FILES or rel.startswith(SKIP_DIRS):
                continue
            raw = open(path, encoding='utf-8', newline='').read()
            nl = '\r\n' if '\r\n' in raw else '\n'
            lines = raw.split(nl)
            dirty = False
            for i, line in enumerate(lines):
                if '// lotr:' in line:
                    continue
                code, sep, comment = line.partition('//')
                if not code.strip() or code.lstrip().startswith(('*', '/*', '#include', '"')):
                    continue
                if KEEP_LINE.search(code):
                    continue
                olds = []

                def sub(m):
                    t = m.group(1)
                    v = int(t, 16) if t.lower().startswith('0x') else int(t, 10)
                    if not (LO <= v <= HI) or v in NOT_OFFSETS:
                        return m.group(0)
                    n = lotr(v)
                    if n is None:
                        unknown.append(f'{rel}:{i + 1}: {m.group(1)}  {line.strip()[:120]}')
                        return m.group(0)
                    olds.append(m.group(1))
                    text = f'{n:#X}'.replace('0X', '0x') if m.group(1).lower().startswith('0x') else str(n)
                    return text + m.group(2)
                new_code = NUM.sub(sub, code)
                if olds:
                    note = 'lotr: Katamari ' + ', '.join(olds)
                    lines[i] = new_code + sep + comment + (f'; {note}' if sep else f'  // {note}')
                    changed.append(f'{rel}:{i + 1}: {", ".join(olds)}')
                    dirty = True
            if dirty and not a.dry_run:
                open(path, 'w', encoding='utf-8', newline='').write(nl.join(lines))
    print(f'{len(changed)} lines moved to LOTR\'s layout, {len(unknown)} literals with no zone:')
    for u in unknown:
        print('  ', u)
    if a.dry_run:
        for c in changed:
            print('  moved', c)


if __name__ == '__main__':
    main()
