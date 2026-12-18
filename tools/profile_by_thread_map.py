# LOTR rebase (18 December): tools/profile_by_thread.py with symbols from a GNU ld map, for an LTO build whose ELF is
# stripped. python tools/profile_by_thread_map.py tools MAP PROFILE ELF [profile_by_thread.py options]
import os
import runpy
import sys

tools = sys.argv[1]
mapf = sys.argv[2]
sys.path.insert(0, tools)
import switch_hot_bulk as shb  # noqa: E402
from map_symbols import map_symbols  # noqa: E402

shb.symbols = lambda _elf: map_symbols(mapf)
sys.argv = ['profile_by_thread.py'] + sys.argv[3:]
runpy.run_path(os.path.join(tools, 'profile_by_thread.py'), run_name='__main__')
