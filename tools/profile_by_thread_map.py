# LOTR rebase (18 December): tools/profile_by_thread.py with symbols from a GNU ld map, for an LTO build whose ELF is
# stripped. python tools/profile_by_thread_map.py tools MAP PROFILE ELF [profile_by_thread.py options]
# Runs tools/profile_by_thread.py with symbols read from a GNU ld map (an LTO build's stripped ELF has none).
import re, sys, os
tools = sys.argv[1]; mapf = sys.argv[2]
sys.path.insert(0, tools)
import switch_hot_bulk as shb
def symbols(_elf):
    syms = {}
    sec = None
    pend = None
    for line in open(mapf, encoding='utf-8', errors='replace'):
        m = re.match(r'^ \.text(?:\.hot|\.unlikely|\.startup)?\.(\S+)\s*$', line)
        if m: pend = m.group(1); continue
        m = re.match(r'^ \.text(?:\.hot|\.unlikely|\.startup)?\.(\S+)\s+0x([0-9a-f]+)\s+0x([0-9a-f]+)', line)
        if m:
            a = int(m.group(2), 16)
            if a: syms.setdefault(a, m.group(1))
            pend = None; continue
        if pend:
            m = re.match(r'^\s+0x([0-9a-f]+)\s+0x([0-9a-f]+)\s', line)
            if m:
                a = int(m.group(1), 16)
                if a: syms.setdefault(a, pend)
            pend = None
        m = re.match(r'^\s+0x([0-9a-f]{16})\s+([A-Za-z_][\w.$]*)\s*$', line)
        if m:
            a = int(m.group(1), 16)
            if a: syms[a] = m.group(2)  # a global symbol wins over its section's name
    starts = sorted(syms); names = [syms[a] for a in starts]
    by_name = {}
    for a, n in zip(starts, names): by_name.setdefault(n, a)
    return starts, names, by_name, set()
shb.symbols = symbols
sys.argv = ['profile_by_thread.py'] + sys.argv[3:]
import runpy
runpy.run_path(os.path.join(tools, 'profile_by_thread.py'), run_name='__main__')
