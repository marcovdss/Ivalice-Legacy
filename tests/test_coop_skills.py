"""Class skills on the Quickening rows (SK-01): the action step 0x304850 on the exe's own bytes, through the real jump."""
from __future__ import annotations

import ctypes
import re
import struct
import unittest

import test_coop_patch_engine as pe
from coop_native_support import quiet_faulthandler

try:
    import unicorn
    from unicorn import x86_const as X
except ImportError:
    unicorn = None

STEP, SITE, HITS_ARGS, AFTER = 0x304EE7, 0x304F00, 0x304F10, 0x304F5F
SETUP, HITS, FLASH, CINEMATIC, PLAIN = 0x305430, 0x303830, 0x305640, 0x306760, 0x30FE10
ROW_FLAGS, CINEMATIC_BIT = 0x0C, 1 << 30
ACTOR, STATE, ROW = pe.SCRATCH + 0x100000, pe.SCRATCH + 0x110000, pe.SCRATCH + 0x120000
QUICKENINGS = range(0xD0, 0xE2)


class SkillSiteTest(unittest.TestCase):
    def test_the_rows(self):
        rows = {r['id']: r for r in pe.site_rows()}
        site, gate = rows['SK-01'], rows['SK-V1']
        self.assertEqual((site['rva'], site['length'], site['kind'], site['policy'], site['subsystem'], site['hook_len'],
                          site['flags']), (0x1E4F00, 16, 'DETOUR', 'PATCH', 'CORE', 5, 0x08))
        self.assertEqual((gate['rva'], gate['length'], gate['policy'], gate['gate']),
                         (0x1E4F10, 18, 'GATE', str(pe.site_rows().index(site))))

    def test_no_untagged_address_constant(self):
        for src in (pe.COOP / 'src' / 'skills').iterdir():
            bad = [(n, line) for n, line in enumerate(src.read_text(encoding='utf-8').splitlines(), 1)
                   if pe.untagged_constants(line)]
            self.assertEqual(bad, [], src.name)

    def test_boot_attaches_it(self):
        boot = (pe.COOP / 'src' / 'boot' / 'boot.cpp').read_text(encoding='utf-8')
        self.assertEqual(len(re.findall(r'skills::attach\(g_host\.image_base\);', boot)), 1)
        order = [boot.index(s) for s in ('submit::attach(', 'skills::attach(', 'gtq::seal();')]
        self.assertEqual(order, sorted(order))


@unittest.skipUnless(pe.NATIVE and pe.GAME and unicorn is not None and pe.capstone is not None,
                     'requires the pinned MSYS2 g++, IVALICE_LEGACY_GAME, unicorn and capstone')
class ActionStepTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.twin = pe.Twin.get()
        cls.twin.reset()
        d = cls.d = cls.twin.dll
        d.ILCT_SkAttach.argtypes = [ctypes.c_uint64]
        for name in ('ILCT_SkAttach', 'ILCT_SkLive', 'ILCT_SkRow'):
            getattr(d, name).restype = ctypes.c_int32
        cls.unhooked = d.ILCT_SkAttach(pe.TWIN_BASE), d.ILCT_SkLive()
        report = cls.twin.call('ILCT_PatchInstall')
        if report.result != pe.OK:
            raise AssertionError(f'install failed: {report.result} at row {report.site}')
        cls.attached = d.ILCT_SkAttach(pe.TWIN_BASE), d.ILCT_SkLive()
        cls.row = d.ILCT_SkRow()
        cls.stock = pe.checked(cls.twin.rows[cls.row])[:5]
        with quiet_faulthandler():
            cls.emu = pe.Emulator(cls.twin)
        cls.patched = bytes(cls.emu.uc.mem_read(SITE, 5))

    @classmethod
    def tearDownClass(cls):
        cls.d.ILCT_SkReset()
        cls.twin.reset()

    def run_step(self, action, flags, gate=True, beat=(1, 7, 1_000_000), start=SITE):
        """gate None: the exe's own bytes; else the jump with the row's gate open or closed."""
        emu, uc = self.emu, self.emu.uc
        uc.mem_write(ROW, bytes(60))
        uc.mem_write(ROW + ROW_FLAGS, struct.pack('<I', flags))
        uc.mem_write(STATE, bytes(0x200))
        uc.mem_write(ACTOR, bytes(0x100))
        emu.write_code(SITE, self.stock if gate is None else self.patched)
        emu.force_gate(self.row, bool(gate))
        uc.mem_write(self.twin.addresses.liveness, struct.pack('<IIQ', *beat))
        emu.set_clock(1_000_005)
        gpr = {n: 0x1100 + 0x11 * k for k, n in enumerate(pe.GPRS)}
        gpr.update(RDI=ACTOR, RSI=STATE, R15=ROW, R13=0xABCD_0000_0000 | action, R14=0,
                   RSP=pe.STACK + 0x80000)
        state = {'gpr': gpr, 'xmm': [0x1234567890 + k for k in range(16)], 'rflags': 0x202}
        args = []

        def callee(_uc, at):
            args.append((at, uc.reg_read(X.UC_X86_REG_RCX), uc.reg_read(X.UC_X86_REG_RDX),
                         uc.reg_read(X.UC_X86_REG_R8)))

        # The skipped call's callee decides nothing here: every callee returns at once with rax unchanged.
        lo, hi = pe.TWIN_BASE, pe.TWIN_BASE + pe.TWIN_SIZE
        out = emu.run(start, lambda x: not lo <= x < hi or STEP <= x < AFTER, state, on_callee=callee)
        emu.write_code(SITE, self.patched)
        emu.force_gate(self.row, False)
        out['args'] = args
        return out

    def same(self, a, b, what):
        for key in ('exit', 'args', 'gpr', 'xmm', 'rflags'):
            self.assertEqual(a[key], b[key], f'{what}: {key}')

    def test_it_is_live_only_when_hooked(self):
        self.assertEqual((self.unhooked, self.attached), ((0, 0), (1, 0)), 'attached, and closed until the layer is armed')
        self.d.ILCT_PatchSetArmed(1)
        try:
            self.assertEqual(self.d.ILCT_PatchMode(), 0, 'no settings record yet')
            self.assertEqual(self.d.ILCT_SkLive(), 1, 'co-op off and dry-armed: the site acts')
            self.d.ILCT_PatchApplySubsystems(0)
            self.assertEqual(self.d.ILCT_SkLive(), 1)
        finally:
            self.d.ILCT_PatchSetArmed(0)
        self.assertEqual(self.d.ILCT_SkLive(), 0)

    def test_stock_skips_the_hits_of_a_converted_row(self):
        for gate in (None, False):
            out = self.run_step(0xD0, 0, gate)
            self.assertEqual([a[0] for a in out['args']], [PLAIN], 'no targets and no hits without the site')

    def test_a_converted_row_gets_targets_and_hits(self):
        for action in (*QUICKENINGS, 0xE2, 0xF1):
            with self.subTest(action=hex(action)):
                out = self.run_step(action, 0x0020_0000)
                self.assertEqual([a[0] for a in out['args']], [HITS, PLAIN])
                self.assertEqual(out['args'][0], (HITS, ACTOR, ROW, STATE + 0xC8))
                self.assertEqual(out['gpr']['R13'], 0xABCD_0000_0000 | (action - 0xD0), 'as the skipped sub leaves it')
                self.assertEqual((out['exit'], out['gpr']['RSP']), (AFTER, pe.STACK + 0x80000))

    def test_a_converted_row_runs_like_any_plain_action(self):
        plain = self.run_step(0x9E, 0x0020_0000, None)
        skill = self.run_step(0xD5, 0x0020_0000)
        for out in (plain, skill):
            out['gpr'].pop('R13')
        self.same(plain, skill, 'a technick and a converted row')

    def test_every_other_action_runs_the_stock_path(self):
        cases = [(a, CINEMATIC_BIT) for a in (*QUICKENINGS, 0xE2, 0xEF, 0xF1)]
        cases += [(a, f) for a in (0, 1, 0x9E, 0xCF, 0xF2, 0x115, 0x21F, 0xFFFF) for f in (0, CINEMATIC_BIT)]
        cases += [(a, 0xBFFF_FFFF) for a in (0x9E, 0xCF, 0xF2)] + [(0xD0, 0xFFFF_FFFF)]
        for action, flags in cases:
            with self.subTest(action=hex(action), flags=hex(flags)):
                stock = self.run_step(action, flags, None)
                self.same(stock, self.run_step(action, flags), 'site open')
                want = [CINEMATIC] if 0xD0 <= action <= 0xF1 else [HITS, FLASH, CINEMATIC] if flags & CINEMATIC_BIT \
                    else [HITS, PLAIN]
                self.assertEqual([a[0] for a in stock['args']], want)

    def test_a_late_coop_thread_changes_nothing(self):
        for beat in ((1, 7, 1), (1, 0, 0)):   # stale, and no world epoch yet
            out = self.run_step(0xD4, 0, beat=beat)
            self.assertEqual([a[0] for a in out['args']], [HITS, PLAIN], beat)

    def test_from_the_instruction_that_loads_the_id(self):
        out = self.run_step(0xD8, 0, start=STEP)
        self.assertEqual([a[:3] for a in out['args']][:2], [(SETUP, ACTOR, 0xD8), (HITS, ACTOR, ROW)])


if __name__ == '__main__':
    unittest.main()
