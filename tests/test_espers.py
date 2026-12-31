"""The Esper gambit refresh for saved games: only untouched pages change, once."""
import json
import struct
import unittest
from pathlib import Path

try:
    import lupa.lua54 as lupa
except ImportError:
    lupa = None

from ivalice_legacy.espers import refresh_table

ROOT = Path(__file__).resolve().parent.parent
SOURCE = (ROOT / 'prototypes' / 'esper_gambits.lua').read_text(encoding='utf-8')
PATCH = json.loads((ROOT / 'patches' / 'espers.json').read_text(encoding='utf-8'))
BLOCK, PAGES, PAGE, RECORDS, RECORD = 1 << 32, 0x5B10, 0x34, 8, 0x1C8
FAKE = '''
local function view(get, set) return setmetatable({}, {__index = function(_, a) return get(a) end, __newindex = function(_, a, v) set(a, v) end}) end
memory = {u8 = view(get1, set1), u16 = view(get2, set2), u64 = {[0x02EBF190] = 1 << 32}, arg = {void = 0}, execute = function(f) call(f) end}
'''


def page(lines, slots):
    pairs = [struct.pack('<HH', 0x6000 + t, a) for t, a in lines] + [b'\xff' * 4] * (12 - len(lines))
    return b''.join(pairs) + struct.pack('<HBB', (1 << len(lines)) - 1, slots, 0)


class EsperRefreshTest(unittest.TestCase):
    def test_the_table_is_the_patch(self):
        self.assertIn('\n'.join(refresh_table(PATCH)), SOURCE.replace('\r\n', '\n'))

    @unittest.skipIf(lupa is None, 'lupa missing')
    def test_only_untouched_pages_change_once(self):
        block, places = bytearray(0x7400), []
        for esper in PATCH['espers']:
            m, old = esper['member'], esper['gambits'][0]
            for at in [RECORDS + m * RECORD + 0x88] + [PAGES + (m * 3 + p) * PAGE for p in range(3)]:
                block[at:at + PAGE] = page(old, 12 if m == 28 else len(old))
                places.append((at, esper))
        mine = PAGES + (27 * 3 + 1) * PAGE
        block[mine:mine + 4] = struct.pack('<HH', 0x6001, 150)
        want = bytearray(block)
        for at, esper in places:
            if at != mine:
                new = esper['gambits'][1]
                want[at:at + PAGE] = page(new, max(block[at + 0x32], len(new)))
        calls, lua = [], lupa.LuaRuntime()
        for size in (1, 2):
            lua.globals()[f'get{size}'] = lambda a, n=size: int.from_bytes(block[a - BLOCK:a - BLOCK + n], 'little')
            lua.globals()[f'set{size}'] = lambda a, v, n=size: block.__setitem__(slice(a - BLOCK, a - BLOCK + n), int(v).to_bytes(n, 'little'))
        lua.globals().call = calls.append
        lua.execute(FAKE)
        refresh = lua.execute(SOURCE).refresh
        self.assertEqual(refresh(), len(places) - 1)
        self.assertEqual(block, want)
        self.assertEqual((refresh(), calls), (0, [0x327F80]))


if __name__ == '__main__':
    unittest.main()
