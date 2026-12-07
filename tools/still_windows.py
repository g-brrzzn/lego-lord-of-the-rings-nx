"""A/B windows of a console run in time order, from frames.log: state, time span, frames, frames/s, median recorded draws,
median replay ms, mean camera turn and move (0 = still view). Find the still blocks (same draws, turn 0) and compare states
inside each block, window by window (console 245p, recipe 47).

usage: python tools/still_windows.py <frames.log> [--tail N]   (state shown as its last N characters, default 4)
"""
import sys, statistics as st
path=sys.argv[1]
tail=int(sys.argv[sys.argv.index('--tail')+1]) if '--tail' in sys.argv else 4
wins=[]; cur=None
for line in open(path, errors='replace'):
    if line.startswith('# ab '):
        parts=line.split()
        cur={'state':parts[2][-tail:], 't0':float(parts[-1]), 'rows':[]}
        wins.append(cur); continue
    if line.startswith('#') or cur is None: continue
    a=line.split('|')
    f=a[0].split()
    try:
        t=float(f[2]); draws=int(f[8]); rep=float(f[5])
        tm=a[4].split(); turn=float(tm[0]); mv=float(tm[1])
    except Exception: continue
    cur['rows'].append((t,draws,rep,turn,mv))
for w in wins:
    r=w['rows']
    if len(r)<3: continue
    ts=[x[0] for x in r]
    dur=ts[-1]-ts[0]
    fps=(len(r)-1)/dur if dur>0 else 0
    print(f"{w['state']:>5} t {ts[0]:7.1f}-{ts[-1]:7.1f} n {len(r):4d} fps {fps:5.2f} draws {st.median([x[1] for x in r]):6.0f} rep {st.median([x[2] for x in r]):5.1f} turn {st.mean([x[3] for x in r]):5.2f} move {st.mean([x[4] for x in r]):5.2f}")
