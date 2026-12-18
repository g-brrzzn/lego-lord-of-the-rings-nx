# LOTR rebase (18 December): symbols from a GNU ld map, in the form switch_hot_bulk.symbols() returns them, for an LTO
# build whose ELF is stripped. Used by tools/profile_by_thread_map.py and tools/switch_hot_bulk_map.py.
import re


def map_symbols(mapf):
    syms = {}
    pend = None
    for line in open(mapf, encoding='utf-8', errors='replace'):
        m = re.match(r'^ \.text(?:\.hot|\.unlikely|\.startup)?\.(\S+)\s*$', line)
        if m:
            pend = m.group(1)
            continue
        m = re.match(r'^ \.text(?:\.hot|\.unlikely|\.startup)?\.(\S+)\s+0x([0-9a-f]+)\s+0x([0-9a-f]+)', line)
        if m:
            a = int(m.group(2), 16)
            if a:
                syms.setdefault(a, m.group(1))
            pend = None
            continue
        if pend:
            m = re.match(r'^\s+0x([0-9a-f]+)\s+0x([0-9a-f]+)\s', line)
            if m:
                a = int(m.group(1), 16)
                if a:
                    syms.setdefault(a, pend)
            pend = None
        m = re.match(r'^\s+0x([0-9a-f]{16})\s+([A-Za-z_][\w.$]*)\s*$', line)
        if m:
            a = int(m.group(1), 16)
            if a:
                syms[a] = m.group(2)  # a global symbol wins over its section's name
    starts = sorted(syms)
    names = [syms[a] for a in starts]
    by_name = {}
    for a, n in zip(starts, names):
        by_name.setdefault(n, a)
    # Copies in place leave a record banjo::hot::g_in_place_XXXXXXXX (switch_hot_bulk.IN_PLACE).
    in_place = set()
    for n in by_name:
        r = re.search(r'g_in_place_([0-9A-F]{8})', n)
        if r:
            in_place.add('sub_' + r.group(1))
    return starts, names, by_name, in_place
