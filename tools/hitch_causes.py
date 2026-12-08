"""Stutters by cause from a session's stdout.log (recipe 53). 8 December 2026.

    python tools/hitch_causes.py <stdout.log> [...]

Each [HITCH] line is put under the largest part of its replay (program, fence, plan, gpuwait, resolve, texup, ...); the time
lost is "ms since the last" minus the normal frame. Loads are included.

Build 257+ lines also carry the plan's three parts and what the interval made (nvc0 translations, buffers, textures,
programs): for each cause, the mean of those over its hitches is printed, and the share of its hitches that made new nvc0
translations (a fence waits for the glthread worker, which translates shaders at their first draw).
"""
import re,sys,collections
for p in sys.argv[1:]:
    tot=collections.Counter(); n=collections.Counter(); allms=0; cnt=0
    made=collections.defaultdict(lambda: collections.Counter()); with_nvc0=collections.Counter(); has_made=False
    for l in open(p,errors='replace'):
        if not l.startswith('[HITCH] replay'): continue
        m=re.search(r'(\d+) ms since the last \(normal (\d+)\)',l)
        if not m: continue
        lost=int(m.group(1))-int(m.group(2))
        parts=re.search(r'\| replay [\d.]+: (.*?) \|',l)
        comps=re.findall(r'([a-z]+) ([\d.]+)',parts.group(1)) if parts else []
        top=max(comps,key=lambda c:float(c[1]))[0] if comps else 'none (outside the replay)'
        if 'gpu wait' in l and comps and top=='gpuwait': top='gpuwait'
        # Build 259: a replay much shorter than the time lost did not cause the hitch (run 466: 'resolve 2.5' in 193 ms lost,
        # with the game's streaming thread busy and MB read from files); those go under 'outside the replay'.
        rp=re.search(r'\| replay ([\d.]+):',l)
        if rp and comps and float(rp.group(1)) < 0.3*lost:
            top='outside the replay (game)'
        tot[top]+=lost; n[top]+=1; allms+=lost; cnt+=1
        d=re.search(r'plan parts dead ([\d.]+), clears ([\d.]+), untile ([\d.]+) \| made: nvc0 (\d+) \((\d+) from disk\), '
                    r'buffers (\d+), textures (\d+), programs (\d+)',l)
        if d:
            has_made=True
            for k,v in zip(('dead','clears','untile','nvc0','nvc0disk','buffers','textures','programs'),d.groups()):
                made[top][k]+=float(v)
            if int(d.group(4))>int(d.group(5)): with_nvc0[top]+=1
    print(p.split('/')[-2] if '/' in p else p, f'{cnt} hitches, {allms/1000:.1f} s lost')
    for k,v in tot.most_common(8):
        line=f'   {k:28s} {n[k]:4d} hitches  {v/1000:5.1f} s ({100*v/max(allms,1):.0f} %)'
        if has_made and n[k]:
            mk=made[k]; c=n[k]
            line+=(f' | plan dead {mk["dead"]/c:.1f} clears {mk["clears"]/c:.1f} untile {mk["untile"]/c:.1f} ms'
                   f' | made per hitch: nvc0 {mk["nvc0"]/c:.1f} ({mk["nvc0disk"]/c:.1f} from disk), buffers {mk["buffers"]/c:.1f},'
                   f' textures {mk["textures"]/c:.1f}, programs {mk["programs"]/c:.1f}; new nvc0 in {100*with_nvc0[k]/c:.0f} %')
        print(line)
