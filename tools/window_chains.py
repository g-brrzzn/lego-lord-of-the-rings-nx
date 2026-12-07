"""Per A/B window of a console run, from stdout.log: [GLPROF] render stages (medians of the 60-replay lines with 1900+ draws),
[THREADCPU] of render, main, sched 1, sched 7 and Mesa's worker, and [GLSPAN] GPU draws..present and idle gap. Windows in time
order, so states can be compared inside a still block (tools/still_windows.py finds the blocks; console 245p, recipe 47).

usage: python tools/window_chains.py <stdout.log> [--base STATE]   (--base: the default state's full name, shown as "def")
"""
import sys, re, statistics as st, collections
log=sys.argv[1]
wins=[]  # each: state, rep0, glprof list, threadcpu dict, chain list
cur=None; pending=None
base=sys.argv[sys.argv.index('--base')+1] if '--base' in sys.argv else 'MPSHBIkwregdqnbmyz1i375@*6<'
short=lambda s: 'def' if s==base else (s[len(base):] if s.startswith(base) else s)
for raw in open(log,'rb'):
    line=raw.decode('utf-8','replace').rstrip('\n')
    if line.startswith('[ABCYCLE] state'):
        m=re.search(r'state (\S+) from replay (\d+)',line)
        cur={'state':short(m.group(1)),'rep0':int(m.group(2)),'gl':[],'tc':None,'ch':[],'gpu':[], 'span':[]}
        wins.append(cur); continue
    if cur is None: continue
    if line.startswith('[GLPROF] per replay'):
        m=re.search(r"wall=([\d.]+)ms replay=([\d.]+) \(max ([\d.]+), other=([\d.]+)\) \|(.*) ab=(\S+)",line)
        if m:
            d={k:float(v) for k,v in re.findall(r"(\w+)=([\d.]+)",m.group(5))}
            d.update(wall=float(m.group(1)),replay=float(m.group(2)),other=float(m.group(4)))
            pending=(short(m.group(6)),d)
        continue
    if line.startswith('[WORK] per replay') and pending:
        m=re.search(r"nvc0 draws (\d+)",line)
        if m and pending[0]==cur['state']:
            pending[1]['draws']=int(m.group(1)); cur['gl'].append(pending[1])
        pending=None; continue
    if line.startswith('[THREADCPU] state'):
        m=re.search(r'state (\S+): (\d+) replays',line)
        d={k:float(v) for k,v in re.findall(r"(\S+/-?\d+) ([\d.]+)",line)}
        cur['tc']=(short(m.group(1)),int(m.group(2)),d); continue
    if line.startswith('[CHAIN]'):
        m=re.search(r'swap-to-swap ([\d.]+)/.*replay ([\d.]+)/',line)
        if m: cur['ch'].append((float(m.group(1)),float(m.group(2))))
        continue
    if line.startswith('[GLSPAN]'):
        m=re.search(r'swap-to-swap ([\d.]+)/.*draws..present ([\d.]+)/.*idle gap ([\d.]+)/',line)
        if m: cur['span'].append((float(m.group(1)),float(m.group(2)),float(m.group(3))))
keys=['replay','plan','bind','program','units','resolve','loop','state','sampler','draw','rt','fence','other']
print('idx state rep0  n draws  '+' '.join(f'{k[:6]:>6}' for k in keys)+' | render  main  sch1  sch7  mesa | gpu idle')
for i,w in enumerate(wins):
    g=[x for x in w['gl'] if x.get('draws',0)>=1900]
    if not g: continue
    med=lambda k: st.median([x.get(k,0) for x in g])
    tc=w['tc']
    tcs=''
    if tc and tc[0]==w['state']:
        d=tc[2]; tcs=f"{d.get('render/-1',0):6.1f} {d.get('guest_00000000/0',0):5.1f} {d.get('guest_82D1CB50/1',0):5.1f} {d.get('guest_8244C688/7',0):5.1f} {d.get('mesa_worker/-1',0):5.1f}"
    sp=''
    if w['span']: sp=f"{st.median([x[1] for x in w['span']]):5.1f} {st.median([x[2] for x in w['span']]):5.1f}"
    print(f"{i:3d} {w['state']:>4} {w['rep0']:5d} {len(g):2d} {med('draws'):5.0f}  "+' '.join(f'{med(k):6.2f}' for k in keys)+' | '+tcs+' | '+sp)
