"""Game frames/s by draw-count band, for comparing sessions in different places (recipe 51). 7 December 2026.

    python tools/fps_by_draws.py <frames.log> [<frames.log> ...]

Per band of 500 draws: frame serials over time, from 60 s on, steps longer than 0.5 s (loads, hitches) left out.
"""
import sys
def load(p):
    rows=[]
    for l in open(p,errors='replace'):
        if l.startswith('#'): continue
        q=l.split()
        try: rows.append((float(q[2]),int(q[1]),int(q[8])))
        except: pass
    return rows
for p in sys.argv[1:]:
    rows=load(p); bins={}
    for a,b in zip(rows,rows[1:]):
        if a[0]<60: continue
        dt=b[0]-a[0]; ds=b[1]-a[1]
        if dt<=0 or dt>0.5: continue   # drop loads/hitches
        k=min(b[2]//500*500,5000)
        x=bins.setdefault(k,[0,0]); x[0]+=dt; x[1]+=ds
    print(p.split('/')[-2])
    for k in sorted(bins):
        t,s=bins[k]
        if t>10: print(f"  draws {k:4d}-{k+499}: {s/t:5.1f} frames/s over {t:5.0f} s")
