"""Stutters by cause from a session's stdout.log (recipe 53). 8 December 2026.

    python tools/hitch_causes.py <stdout.log> [...]

Each [HITCH] line is put under the largest part of its replay (program, fence, plan, gpuwait, resolve, texup, ...); the time
lost is "ms since the last" minus the normal frame. Loads are included.
"""
import re,sys,collections
for p in sys.argv[1:]:
    tot=collections.Counter(); n=collections.Counter(); allms=0; cnt=0
    for l in open(p,errors='replace'):
        if not l.startswith('[HITCH] replay'): continue
        m=re.search(r'(\d+) ms since the last \(normal (\d+)\)',l)
        if not m: continue
        lost=int(m.group(1))-int(m.group(2))
        parts=re.search(r'\| replay [\d.]+: (.*?) \|',l)
        comps=re.findall(r'([a-z]+) ([\d.]+)',parts.group(1)) if parts else []
        top=max(comps,key=lambda c:float(c[1]))[0] if comps else 'none (outside the replay)'
        if 'gpu wait' in l and comps and top=='gpuwait': top='gpuwait'
        tot[top]+=lost; n[top]+=1; allms+=lost; cnt+=1
    print(p.split('/')[-2], f'{cnt} hitches, {allms/1000:.1f} s lost')
    for k,v in tot.most_common(8): print(f'   {k:28s} {n[k]:4d} hitches  {v/1000:5.1f} s ({100*v/allms:.0f} %)')
