import struct
import unittest
from pathlib import Path

from ivalice_legacy import equipment as gear, item_text

try:
    from lupa import LuaRuntime
except ImportError:
    LuaRuntime = None
try:
    import keystone
    import unicorn
    from unicorn import x86_const as X
except ImportError:
    keystone = None

ROOT = Path(__file__).resolve().parents[1]
MEMORY = '''
  local mem, ends = {}, 0x100000
  local function view(size)
    return setmetatable({}, {
      __index = function(_, at) local v = 0 for i = size - 1, 0, -1 do v = v << 8 | (mem[at + i] or 0) end return v end,
      __newindex = function(_, at, v) for i = 0, size - 1 do mem[at + i] = v >> (8 * i) & 0xFF end end})
  end
  ASSEMBLED, LOG = {}, {}
  memory = {u16 = view(2), u32 = view(4), u64 = view(8),
    alloc = function(size) local at = ends; ends = ends + size; return at end,
    readArray = function(at, count) local t = {} for i = 1, count do t[i] = mem[at + i - 1] or 0 end return t end,
    writeArray = function(at, bytes) for i = 1, #bytes do mem[at + i - 1] = bytes[i] end end,
    assemble = function(code, where) ASSEMBLED[#ASSEMBLED + 1] = {code, where}; return REFUSED and 0 or 1 end}
  message = {convert = function(s) return s end}
  function say(s) LOG[#LOG + 1] = s end
  function text(at) local t = {} while (mem[at] or 0) ~= 0 do t[#t + 1] = string.char(mem[at]); at = at + 1 end return table.concat(t) end
'''


def equipment_row(**at):
    row = bytearray(52)
    for offset, value in at.items():
        row[int(offset[1:])] = value
    return bytes(row)


class WritingTest(unittest.TestCase):
    def test_a_weapon_note_shares_the_stats_line_only_when_it_fits(self):
        sword = equipment_row(_9=1, _24=10, _25=20, _26=50, _31=100)
        self.assertEqual(item_text.equipment_text(sword, b'', 'Swords 1', 'Hits twice.'),
                         '<Category>Sword|<Type>Standard|<License>Swords 1\n'
                         '<Attack Power>50|<Hit Rate>100%|<Range>10|Hits twice.')
        long = item_text.equipment_text(sword, b'', None, 'Its hits ignore the Defense of the foe, and Strength does not raise them.')
        self.assertEqual(long.count('\n'), 2)

    def test_lines_stay_inside_the_box(self):
        row = bytearray(60)
        row[0x21], row[0x10], row[5], row[9] = 2, 99, 100, 23
        struct.pack_into('<I', row, 0x18, 0xFFFFFFFF)
        text = item_text.action_text(bytes(row), 'Black Magick 12', 'word ' * 60)
        self.assertLessEqual(max(map(item_text.width, text.split('\n'))), item_text.NOTE)

    def test_a_spell_shows_the_power_the_party_casts_with(self):
        powers = item_text.party_powers((ROOT / 'package/x64/scripts/IvaliceLegacy/magicks.lua').read_text(encoding='utf-8'))
        self.assertEqual((len(powers), powers[21], powers[24], powers[17]), (19, 27, 41, 100))
        row = bytearray(60)
        row[0x21], row[0x10], row[0x11] = 2, 37, 1
        self.assertIn('<Power>27', item_text.action_text(bytes(row), None, None, powers[21]))
        self.assertIn('<Power>37', item_text.action_text(bytes(row), None, None))

    def test_a_condition_is_no_effect(self):
        row = bytearray(60)
        row[0x21] = 7
        struct.pack_into('<I', row, 0x18, 1 << gear.STATUS.index('HP Critical'))
        self.assertNotIn('HP Critical', item_text.action_text(bytes(row), None, 'Heal a critical ally.'))

    def test_an_unknown_letter_stops_the_build(self):
        with self.assertRaises(KeyError):
            item_text.plain(b'\x22\xFD')


@unittest.skipIf(LuaRuntime is None, 'requires lupa')
class ShowingTest(unittest.TestCase):
    TEXTS = {5: 'One.', 0x11FF: '<Hit>[Sap]Sap', 0x3010: '[Fire]Fire|<Power>9\nBurns.', 0x71FF: 'Last.'}

    def setUp(self):
        self.lua = LuaRuntime(unpack_returned_tuples=True)
        self.lua.execute(MEMORY)
        self.module = self.lua.execute((ROOT / 'package/x64/scripts/IvaliceLegacy/item_text.lua').read_text(encoding='utf-8'))
        self.globals, self.memory = self.lua.globals(), self.lua.globals().memory

    def start(self, known_code=True):
        if known_code:
            for site in self.module.ICON_SITES.values():
                self.memory.writeArray(site['at'], site['was'])
        slot = 0x9000
        count = self.module.start(slot, self.lua.table_from(self.TEXTS), self.globals.say)
        return self.memory.u64[slot], count, list(self.globals.LOG.values())

    def shown(self, rows, content):
        return self.globals.text(self.memory.u64[rows + 8 * ((content >> 12) * 0x200 + (content & 0xFFF))])

    def test_each_pointer_leads_to_its_own_text(self):
        rows, count, _ = self.start()
        self.assertEqual(count, len(self.TEXTS))
        for content, text in self.TEXTS.items():
            self.assertEqual(self.shown(rows, content), self.module.expand(text, self.module.icons(True)))
        self.assertEqual(self.memory.u64[rows + 8 * 6], 0)

    def test_unknown_code_keeps_the_status_names_without_pictures(self):
        rows, _, log = self.start(known_code=False)
        self.assertEqual(len(self.globals.ASSEMBLED), 0)
        self.assertIn('no status pictures', log[0])
        self.assertNotIn('{icon', self.shown(rows, 0x11FF))
        self.assertIn('Sap', self.shown(rows, 0x11FF))
        self.assertIn('{icon:10}', self.shown(rows, 0x3010))

    def test_refused_code_touches_no_site(self):
        self.globals.REFUSED = True
        rows, _, log = self.start()
        self.assertEqual(len(self.globals.ASSEMBLED), 1)
        self.assertIn('no status pictures', log[0])
        self.assertNotIn('{icon', self.shown(rows, 0x11FF))

    def test_every_icon_the_writer_uses_exists(self):
        icons = self.module.icons(True)
        for number, name in enumerate(gear.ELEMENTS + [None] * 3 + gear.STATUS[:32], 10):
            if name:
                self.assertIn('{icon:%d}' % number, self.module.expand(f'[{name}]{name}', icons))
        with self.assertRaises(Exception):
            self.module.expand('[Nothing]Nothing', icons)

    def test_an_id_outside_the_table_is_refused(self):
        for content in (0x200, 0x8000):
            with self.assertRaises(Exception):
                self.module.load(self.lua.table_from({content: 'x'}), self.module.icons(True))

    def test_the_box_moves_only_when_the_layout_is_loaded(self):
        self.assertFalse(self.module.place())
        pack, groups = 0x5000, 0x6000
        self.memory.u64[self.module.PACKS + 8 * self.module.PACK] = pack
        self.memory.u32[pack + 0x1C], self.memory.u32[pack + 0x20] = 15, groups
        self.memory.u16[groups + 2 * 0x14 + 4] = 674
        self.assertTrue(self.module.place())
        self.assertEqual([self.memory.u16[groups + g * 0x14 + 4] for g in (1, 2, 6)], [64, 674, 184])

    @unittest.skipIf(keystone is None, 'requires keystone-engine and unicorn')
    def test_the_icon_code_goes_on_where_the_game_expects_it(self):
        def run(label, **registers):
            code, _ = keystone.Ks(keystone.KS_ARCH_X86, keystone.KS_MODE_64).asm(f'jmp {label}\n' + self.module.ICON_CODE, 0x10000000)
            uc = unicorn.Uc(unicorn.UC_ARCH_X86, unicorn.UC_MODE_64)
            for base in (0x10000000, 0x30000000, 0x240000, 0x2A0000, 0x2B0000, 0x350000, 0x390000):
                uc.mem_map(base, 0x10000)
            uc.mem_write(0x10000000, bytes(code))
            uc.reg_write(X.UC_X86_REG_RSP, 0x30008000)
            for name, value in registers.items():
                uc.reg_write(getattr(X, 'UC_X86_REG_' + name.upper()), value)
            ends = []
            uc.hook_add(unicorn.UC_HOOK_CODE, lambda u, at, *_: at < 0x1000000 and (ends.append(at), u.emu_stop()))
            uc.emu_start(0x10000000, 0, count=40)
            self.assertEqual(uc.reg_read(X.UC_X86_REG_RSP), 0x30008000)
            return ends[0], uc
        for label, stored, old, new in (('legacy_icon_message', 0x40, 0x2AE129, 0x2AE164), ('legacy_icon_line', 0x30, 0x2B181B, 0x2B1856)):
            for icon in (20, 53, 127):
                end, uc = run(label, rax=icon)
                self.assertEqual((end, uc.reg_read(X.UC_X86_REG_R9), uc.reg_read(X.UC_X86_REG_RAX)), (old, 2, icon))
            for icon in (21, 31, 52):
                end, uc = run(label, rax=icon)
                self.assertEqual((end, uc.reg_read(X.UC_X86_REG_AL), uc.reg_read(X.UC_X86_REG_RCX)), (new, icon - 21, 0x300))
                self.assertEqual((uc.reg_read(X.UC_X86_REG_R8), uc.reg_read(X.UC_X86_REG_R9)), (10, 4))
                self.assertEqual(uc.mem_read(0x30008000 + stored, 1)[0], icon - 21)
        for sheet, end in ((0, 0x39BB09), (1, 0x2441D0), (2, 0x39BB09), (3, 0x39BB09), (4, 0x35D470)):
            self.assertEqual(run('legacy_icon_sheet', rcx=sheet)[0], end)


if __name__ == '__main__':
    unittest.main()
