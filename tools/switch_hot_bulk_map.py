# LOTR rebase (18 December): tools/switch_hot_bulk.py with symbols from a GNU ld map, for an LTO build whose ELF is
# stripped. python tools/switch_hot_bulk_map.py MAP PROFILE ELF [PROFILE ELF ...] [switch_hot_bulk.py options]
# (every ELF of the pairs is read through MAP: pass profiles of one build only).
import os
import re
import sys

TOOLS = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, TOOLS)
import switch_hot_bulk as shb  # noqa: E402
from map_symbols import map_symbols  # noqa: E402

mapf = sys.argv[1]
_cache = {}


_CLONE = re.compile(r'(?:\.(?:constprop|isra|lto_priv|part|cold)(?:\.\d+)?)+$')


def symbols(_elf):
    """The map's symbols, with LTO's clones of a generated function (__imp__sub_X.constprop.0, sub_X.isra.0,
    sub_X.lto_priv.0, ...) named sub_X: their samples are that function's generated code. The base's hooks have no
    clone of this form that matters here: every hooked address is named in an app source, which the list leaves out."""
    if 'syms' not in _cache:
        starts, names, by_name, in_place = map_symbols(mapf)
        out = []
        for n in names:
            base = _CLONE.sub('', n)
            if base != n or base.startswith('__imp__sub_'):
                m = re.fullmatch(r'(?:__imp__)?(sub_[0-9A-F]{8})', base)
                if m:
                    base = m.group(1)
            out.append(base)
        nb = {}
        for a, n in zip(starts, out):
            nb.setdefault(n, a)
        _cache['syms'] = (starts, out, nb, in_place)
    return _cache['syms']


shb.symbols = symbols
# --gen-pre DIR: the generated tree as tools/localize_native.py sees it (a copy of app/generated with the late steps
# taken back: post_codegen.py's --restore chain up to store_cards / stack_stores). switch_hot_bulk.py undoes the store
# cards only, and since game-code idea 16 the final tree's returns are wrapped in REX_CARD_FLUSH_G(), which
# localize_native.py's leaf-local reader stops at.
args = sys.argv[2:]
if '--gen-pre' in args:
    i = args.index('--gen-pre')
    import localize_native as ln  # noqa: E402
    ln.GEN = os.path.abspath(args[i + 1])
    del args[i:i + 2]
sys.argv = ['switch_hot_bulk.py'] + args
shb.main()
