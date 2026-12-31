"""The Esper gambit refresh for saved games: only untouched pages change, once."""
import json
import struct
import unittest
from pathlib import Path

try:
    import lupa.lua54 as lupa
except ImportError:
    lupa = None

from ivalice_legacy.espers import foe_rules, refresh_table, whirlwind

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

    def test_every_set_falls_back_on_the_great_attack_when_hurt(self):
        for esper in PATCH['espers']:
            old, mid, new = esper['gambits']
            great = 129 + 2 * esper['member']
            self.assertEqual(new[:2], [[255, great], [256, great]])
            self.assertEqual([line for line in new if line not in ([256, great], [86, 198])], mid)
            self.assertEqual(len({json.dumps(s) for s in (old, mid, new)}), 3)

    def test_whirlwind_rises_for_the_esper_only(self):
        table = bytearray(32 + 543 * 60)
        struct.pack_into('<IHHI', table, 4, 543, 60, 0, 32)
        own, foe = 32 + 198 * 60, 32 + 276 * 60
        table[own:own + 60] = bytes(range(60))
        table[own + 0x10], table[own + 0x12], table[foe + 0x1E] = 50, 60, 0xFF
        out = whirlwind(bytes(table), PATCH)
        self.assertEqual(out[foe:foe + 60], table[own:own + 60])
        self.assertEqual({i - own: out[i] for i in range(own, own + 60) if out[i] != table[i]}, {0x10: 115, 0x12: 100})
        with self.assertRaises(ValueError):
            whirlwind(out, PATCH)

    def test_foe_rules_move_to_the_foes_row(self):
        rule = struct.pack('<Hh10H', 198, 198, *[0] * 10)
        script = bytes([2, 1] + [0] * 30) + rule * 3
        section = struct.pack('<HHII', 1, 0, 12, 12 + len(script)) + script
        out = foe_rules(section, PATCH, 'tri_q')
        self.assertEqual(out, section.replace(rule, struct.pack('<Hh10H', 276, 198, *[0] * 10)))
        with self.assertRaises(ValueError):
            foe_rules(section, PATCH, 'bds_e')

    @unittest.skipIf(lupa is None, 'lupa missing')
    def test_only_untouched_pages_change_once(self):
        block, places = bytearray(0x7400), []
        for esper in PATCH['espers']:
            m = esper['member']
            old = esper['gambits'][m % 2]
            for at in [RECORDS + m * RECORD + 0x88] + [PAGES + (m * 3 + p) * PAGE for p in range(3)]:
                block[at:at + PAGE] = page(old, 12 if m == 28 else len(old))
                places.append((at, esper))
        mine = PAGES + (27 * 3 + 1) * PAGE
        block[mine:mine + 4] = struct.pack('<HH', 0x6001, 150)
        want = bytearray(block)
        for at, esper in places:
            if at != mine:
                new = esper['gambits'][2]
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
