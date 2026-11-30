#!/usr/bin/env python3
"""Print the PowerPC disassembly comments of generated functions (private/gen/output_nv).
Usage: python tools/ppcdis.py 82594788 [825BDBA0 ...]   (also: --callers ADDR lists the functions that call ADDR)"""
import glob, re, sys

ROOT = 'private/gen/output_nv'


def files():
    return sorted(glob.glob(ROOT + '/ppc_recomp.*.cpp'))


def dis(addr):
    head = 'PPC_FUNC_IMPL(__imp__sub_%s)' % addr.upper()
    for p in files():
        t = open(p, encoding='latin1').read()
        i = t.find(head)
        if i < 0:
            continue
        j = t.find('PPC_FUNC_IMPL(', i + len(head))
        body = t[i:j if j > 0 else len(t)]
        out = []
        for line in body.splitlines():
            s = line.strip()
            if s.startswith('// '):
                out.append('  ' + s[3:])
            elif re.match(r'^loc_[0-9A-F]+:', s):
                out.append(s)
        return '=== %s (%s)\n' % (addr, p) + '\n'.join(out)
    return '=== %s not found' % addr


def callers(addr):
    pat = re.compile(r'// bl? 0x%s\b' % addr.lower())
    res = []
    for p in files():
        cur = None
        for line in open(p, encoding='latin1'):
            m = re.match(r'PPC_FUNC_IMPL\(__imp__sub_([0-9A-F]+)\)', line)
            if m:
                cur = m.group(1)
            elif pat.search(line):
                res.append(cur)
    return sorted(set(res))


if __name__ == '__main__':
    a = sys.argv[1:]
    if a and a[0] == '--callers':
        for x in a[1:]:
            print(x, '<-', ' '.join(callers(x)))
    else:
        for x in a:
            print(dis(x))
