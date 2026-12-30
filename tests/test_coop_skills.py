"""Class skills on the Quickening rows (SK-01): the action step 0x304850 on the exe's own bytes, through the real jump."""
from __future__ import annotations

import ctypes
import re
import struct
import unittest

import test_coop_menu as tm
import test_coop_patch_engine as pe
import test_coop_submit as ts
from coop_native_support import SCHEMA as S, Bridge, native_test, quiet_faulthandler
from coop_session_support import Image, Record

try:
    import unicorn
    from unicorn import x86_const as X
except ImportError:
    unicorn = None

STEP, SITE, HITS_ARGS, AFTER = 0x304EE7, 0x304F00, 0x304F10, 0x304F5F
LOCK, LOCK_SITE, LOCK_DONE = 0x23B0CA, 0x23B0E6, 0x23B0ED
MOTION, HOLDS = 1 << 46, 1 << 13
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
        lock = rows['SK-02']
        self.assertEqual((lock['rva'], lock['length'], lock['kind'], lock['policy'], lock['subsystem'], lock['hook_len'],
                          lock['flags']), (0x11B0E6, 7, 'DETOUR', 'PATCH', 'CORE', 7, 0x08))

    def test_no_untagged_address_constant(self):
        for src in (pe.COOP / 'src' / 'skills').iterdir():
            bad = [(n, line) for n, line in enumerate(src.read_text(encoding='utf-8').splitlines(), 1)
                   if pe.untagged_constants(line)]
            self.assertEqual(bad, [], src.name)

    def test_boot_attaches_it(self):
        boot = (pe.COOP / 'src' / 'boot' / 'boot.cpp').read_text(encoding='utf-8')
        self.assertEqual(len(re.findall(r'skills::attach\(g_host\.image_base\);', boot)), 1)
        order = [boot.index(s) for s in ('submit::attach(', 'skills::attach(', 'skills::attach_use(', 'gtq::seal();')]
        self.assertEqual(order, sorted(order))
        self.assertEqual(boot.count('skills::use_step();'), 1)


@unittest.skipUnless(pe.NATIVE and pe.GAME and unicorn is not None and pe.capstone is not None,
                     'requires the pinned MSYS2 g++, IVALICE_LEGACY_GAME, unicorn and capstone')
class ActionStepTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.twin = pe.Twin.get()
        cls.twin.reset()
        d = cls.d = cls.twin.dll
        d.ILCT_SkAttach.argtypes = [ctypes.c_uint64]
        for name in ('ILCT_SkAttach', 'ILCT_SkLive', 'ILCT_SkRow', 'ILCT_SkLockRow'):
            getattr(d, name).restype = ctypes.c_int32
        d.ILCT_LogCaptured.argtypes = [ctypes.c_char_p, ctypes.c_uint32, ctypes.POINTER(ctypes.c_uint32)]
        d.ILCT_LogReset()
        d.ILCT_LogCapture(1)
        cls.unhooked = d.ILCT_SkAttach(pe.TWIN_BASE), d.ILCT_SkLive()
        cls.unhooked_log = cls.log_lines()
        report = cls.twin.call('ILCT_PatchInstall')
        if report.result != pe.OK:
            raise AssertionError(f'install failed: {report.result} at row {report.site}')
        d.ILCT_LogReset()
        d.ILCT_LogCapture(1)
        cls.attached = d.ILCT_SkAttach(pe.TWIN_BASE), d.ILCT_SkLive()
        cls.attached_log = cls.log_lines()
        d.ILCT_LogReset()
        cls.row = d.ILCT_SkRow()
        cls.stock = pe.checked(cls.twin.rows[cls.row])[:5]
        cls.lock_row = d.ILCT_SkLockRow()
        cls.lock_stock = pe.checked(cls.twin.rows[cls.lock_row])
        with quiet_faulthandler():
            cls.emu = pe.Emulator(cls.twin)
        cls.patched = bytes(cls.emu.uc.mem_read(SITE, 5))
        cls.lock_patched = bytes(cls.emu.uc.mem_read(LOCK_SITE, 7))

    @classmethod
    def log_lines(cls):
        cls.d.ILCT_LogDrain()
        out = ctypes.create_string_buffer(8192)
        n = cls.d.ILCT_LogCaptured(out, 8192, None)
        return [x for x in out.raw[:n].decode('latin-1').split('\0') if 'SK-02' in x]

    def test_a_missing_lock_is_logged(self):
        self.assertEqual((len(self.unhooked_log), self.attached_log), (1, []))

    @classmethod
    def tearDownClass(cls):
        cls.d.ILCT_SkReset()
        cls.twin.reset()

    def status(self):
        return S.decode('ilc_status', Bridge(self.d).call(S.e('op', 'GET_STATUS'))[1])

    def test_status_names_the_members_people_control(self):
        d = self.d
        d.ILCT_IxSessionPublish.argtypes = [ctypes.POINTER(Record)]
        ready, manual, none = 0x0001, 0x0003, 0xFFFF
        cases = [('co-op off', 2, {0: (ready, 4)}, 0b000100), ('no leader', none, {}, 0), ('a guest leads', 9, {}, 0),
                 ('two guests', 0, {0: (ready, 0), 1: (manual, 3), 2: (manual, 5)}, 0b101001),
                 ('one parked, one benched', 1, {1: (ready, 3), 2: (manual, none)}, 0b000010)]
        for name, leader, seats, want in cases:
            r = Record()
            r.head.epoch, r.leader = 1, leader
            for k in range(4):
                r.seat[k].flags, r.seat[k].member = seats.get(k, (0, none))
            d.ILCT_IxSessionPublish(ctypes.byref(r))
            with self.subTest(name):
                self.assertEqual(self.status()['human_members'], want)
        d.ILCT_IxSessionWithdraw()
        self.assertEqual(self.status()['human_members'], 0)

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
            self.assertEqual((self.d.ILCT_SkLive(), self.status()['ready_mask']), (1, 3))
        finally:
            self.d.ILCT_PatchSetArmed(0)
        self.assertEqual((self.d.ILCT_SkLive(), self.status()['ready_mask']), (0, 1))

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

    def run_lock(self, flags, action, hooked=True, earlier=0):
        """The leader's stick lock from its flag test to the next call; ebx = -1 locks stick, menu and turning."""
        emu, uc = self.emu, self.emu.uc
        uc.mem_write(ACTOR, bytes(0x800))
        uc.mem_write(ACTOR, struct.pack('<Q', flags))
        uc.mem_write(ACTOR + 0x714, struct.pack('<H', action))
        uc.mem_write(0x2089340, bytes(4))
        emu.write_code(LOCK_SITE, self.lock_patched if hooked else self.lock_stock)
        emu.force_gate(self.lock_row, hooked)
        uc.mem_write(self.twin.addresses.liveness, struct.pack('<IIQ', 1, 7, 1))
        emu.set_clock(1_000_005)
        gpr = {n: 0x1100 + 0x11 * k for k, n in enumerate(pe.GPRS)}
        gpr.update(RDI=ACTOR, RSI=earlier, RBP=0x100003, R14=0xFFFFFFFF, RSP=pe.STACK + 0x80000)
        state = {'gpr': gpr, 'xmm': [0x1234567890 + k for k in range(16)], 'rflags': 0x202}
        lo, hi = pe.TWIN_BASE, pe.TWIN_BASE + pe.TWIN_SIZE
        out = emu.run(LOCK, lambda x: not lo <= x < hi or LOCK <= x < LOCK_DONE, state)
        emu.write_code(LOCK_SITE, self.lock_patched)
        emu.force_gate(self.lock_row, False)
        self.assertEqual((out['exit'], out['gpr']['RSP']), (LOCK_DONE, pe.STACK + 0x80000))
        out['args'] = []
        return out

    def test_the_leader_is_locked_for_the_whole_of_its_class_skill(self):
        self.assertEqual(self.run_lock(HOLDS, 0xD3, hooked=False)['gpr']['RBX'], 0, 'the game lets it walk')
        for action in QUICKENINGS:
            for flags in (HOLDS, HOLDS | MOTION, HOLDS | 0x40000):
                with self.subTest(action=hex(action), flags=hex(flags)):
                    self.assertEqual(self.run_lock(flags, action)['gpr']['RBX'], 0xFFFFFFFF)

    def test_the_lock_is_the_game_s_own_for_everything_else(self):
        cases = [(0, 0xD3), (0x1000, 0xD3), (MOTION, 0xD3), (~HOLDS & (1 << 64) - 1, 0xD3)]
        cases += [(f, a) for f in (0, HOLDS, MOTION) for a in (0, 0x96, 0xCF, 0xE2, 0x11E, 0xFFFF)]
        for flags, action in cases:
            for earlier in (0, 0xFFFFFFFF):
                with self.subTest(action=hex(action), flags=hex(flags), earlier=earlier):
                    self.same(self.run_lock(flags, action, False, earlier), self.run_lock(flags, action, True, earlier), 'lock')

    def test_a_late_coop_thread_changes_nothing(self):
        for beat in ((1, 7, 1), (1, 0, 0)):   # stale, and no world epoch yet
            out = self.run_step(0xD4, 0, beat=beat)
            self.assertEqual([a[0] for a in out['args']], [HITS, PLAIN], beat)

    def test_from_the_instruction_that_loads_the_id(self):
        out = self.run_step(0xD8, 0, start=STEP)
        self.assertEqual([a[:3] for a in out['args']][:2], [(SETUP, ACTOR, 0xD8), (HITS, ACTOR, ROW)])


USE = S.enums['use_result']
SKILL = 0xD0
REASONS_HELD = 0x1FD46D4
ACCEPTED, NOT_READY, BUSY = 0, S.e('error', 'NOT_READY'), S.e('error', 'BUSY')


@native_test
@unittest.skipUnless(pe.GAME, 'requires IVALICE_LEGACY_GAME (the image twin)')
class UseSkillTest(ts.HostCase):
    """Member 0 leads, member 1 is a guest's, member 2 is nobody's."""

    def setUp(self):
        super().setUp()
        d = self.d
        d.ILCT_SkAttach.argtypes = [ctypes.c_uint64]
        d.ILCT_SkUseReset()
        d.ILCT_GtqReset()
        self.assertEqual(d.ILCT_SkAttach(pe.TWIN_BASE), 1)
        d.ILCT_SubSetImageBase(pe.TWIN_BASE)
        self.assertEqual(d.ILCT_SubAttach(pe.TWIN_BASE), 1)
        self.assertEqual(d.ILCT_SkUseAttach(), 1)
        d.ILCT_GtqSeal()
        d.ILCT_GtqSetGeneration(ts.GEN)
        d.ILCT_SubSetImageBase(self.img.base)
        self.gw.leader(0)
        self.img.put_global(REASONS_HELD, bytes(4))
        self.heap = tm.LowHeap(1 << 20)
        rows = [tm.action_row() for _ in range(0x21F)]
        rows[SKILL] = tm.action_row(cost=1, targeting=0x88, kind=6, rules=0x500, content=0xC000)
        self.rows = tm.place_tables(self.img, self.heap, {tm.T_ACTIONS: tm.st2e(rows, 60)})[tm.T_ACTIONS][1]
        self.bridge = Bridge(d)
        self.request = 100
        self.results()

    def tearDown(self):
        self.d.ILCT_SkUseReset()
        self.d.ILCT_SkReset()
        self.heap.close()
        super().tearDown()

    def post(self, member=2, action=SKILL, target=None, seat=0):
        self.request += 1
        target = self.handle(self.foe) if target is None else target
        return self.bridge.call(S.e('op', 'COMMAND'), bytes(S.encode('ilc_command', {
            'header': S.header('COMMAND', S.size('ilc_command'), self.request), 'command': S.e('command', 'USE_SKILL'),
            'seat': seat, 'arg0': member | action << 16, 'arg1': target})))[0]

    def results(self):
        """(request, b) of every COMMAND_RESULT waiting."""
        out = []
        while True:
            status, raw = self.bridge.call(S.e('op', 'POP_EVENTS'))
            self.assertGreaterEqual(status, 0)
            head = S.decode('ilc_events_reply', raw[:status] + bytes(S.size('ilc_events_reply') - status))
            batch = head['events'][:head['count']]
            out += [(e['generation'], e['b']) for e in batch
                    if e['kind'] == S.e('event_kind', 'COMMAND_RESULT') and e['a'] == S.e('command', 'USE_SKILL')]
            if not batch:
                return out

    def outcome(self, **kw):
        self.assertEqual(self.post(**kw), ACCEPTED)
        self.drain()
        self.d.ILCT_SkUseStep()
        got = self.results()
        self.assertEqual([r for r, _ in got], [self.request])
        return got[0][1]

    def test_a_free_member_gets_the_order(self):
        self.assertEqual(self.outcome(), USE['SENT'])
        me, foe = self.handle(self.party[2]), self.handle(self.foe)
        self.assertEqual(self.g.calls, [('available', 2, SKILL), ('admission', self.party[2].actor, SKILL),
                                        ('submit', me, foe, SKILL, 0)])
        self.assertEqual(struct.unpack('<I', ctypes.string_at(self.party[2].actor + 0x08, 4))[0], me, 'the handle is the u32 at actor + 0x08')

    def test_it_runs_with_every_co_op_subsystem_off(self):
        self.d.ILCT_PatchApplySubsystems(0)
        self.assertEqual(self.outcome(), USE['SENT'])

    def test_refusals_call_nothing_on_the_game(self):
        ally, foe = self.party[2], self.foe
        cases = [
            ('the leader', dict(member=0), None, 'HUMAN'),
            ("a guest's", dict(member=1), None, 'HUMAN'),
            ('led since the last beat', {}, lambda: self.gw.leader(2), 'HUMAN'),
            ('not in the party', dict(member=4), None, 'NOT_IN_PARTY'),
            ('KO', {}, lambda: ally.set_status(1), 'DOWN'),
            ('no HP', {}, lambda: ally.set_hp(0), 'DOWN'),
            ('Stone', {}, lambda: ally.set_status(2), 'DOWN'),
            ('Sleep', {}, lambda: ally.set_status(0, 0x10), 'STATUS'),
            ('Berserk', {}, lambda: ally.set_status(1 << 27), 'STATUS'),
            ('executing', {}, lambda: self.acting(0x96, 9), 'ACTING'),
            ('an order waits', {}, lambda: Image.put(ally.actor, struct.pack('<Q', 0x4000)), 'ACTING'),
            ('a vanilla row', {}, lambda: Image.put(self.rows + SKILL * 60 + 0x0F, b'\x40'), 'NOT_A_SKILL'),
            ('a row on no page', {}, lambda: Image.put(self.rows + SKILL * 60 + 0x1E, b'\xFF'), 'NOT_A_SKILL'),
            ('the target is KO', {}, lambda: foe.set_status(1), 'TARGET'),
            ('the target is gone', {}, lambda: self.gw.remove_actor(foe.index), 'TARGET'),
            ('no content or licence', {}, lambda: setattr(self.g, 'available_value', 0), 'NOT_OWNED'),
            ('no charges', {}, lambda: setattr(self.g, 'admission_code', 0x14), 'ADMISSION'),
            ('another epoch', {}, lambda: self.publish(epoch=ts.EPOCH + 1), 'NO_FIELD'),
            ('a cutscene', {}, self.cutscene, 'NO_FIELD'),
            ('a native menu', {}, lambda: self.menu(7), 'NO_FIELD'),
            ('a modal', {}, lambda: self.menu(8), 'NO_FIELD'),
            ('a Wait pause', {}, lambda: self.img.put_global(REASONS_HELD, struct.pack('<I', 1)), 'NO_FIELD'),
            ("the player's own order charges", {}, self.own_order, 'ACTING'),
            ('a party member as the target', dict(target=self.handle(self.party[0])), None, 'TARGET'),
        ]
        for name, kw, change, want in cases:
            with self.subTest(name):
                self.tearDown()
                self.setUp()
                ally, foe = self.party[2], self.foe
                self.assertEqual(self.post(**kw), ACCEPTED)
                if change:
                    change()
                self.drain()
                self.d.ILCT_SkUseStep()
                got = self.results()[-1][1]
                self.assertEqual(got, USE[want] | (0x1400 if want == 'ADMISSION' else 0))
                self.assertNotIn('submit', self.g.names())

    def acting(self, action, phase):
        Image.put(self.party[2].actor + 0x714, struct.pack('<H', action))
        Image.put(self.party[2].actor + 0x6B4, bytes([phase]))

    def cutscene(self):
        self.rec.phase = 3
        self.d.ILCT_TownSessionPublish(ctypes.byref(self.rec))

    def menu(self, reason):
        self.rec.phase, self.rec.reason = 4, reason
        self.d.ILCT_TownSessionPublish(ctypes.byref(self.rec))

    def own_order(self, action=0x96):
        self.acting(action, 5)
        actor = self.party[2].actor
        Image.put(actor + 0x708, struct.pack('<Q', actor + 0xBA0))

    def test_an_order_that_ran_out_no_longer_protects_the_member(self):
        self.own_order(0xFFFF)
        self.assertEqual(self.outcome(), USE['SENT'])

    def test_p1s_battle_menu_and_another_skill_stop_nobody(self):
        self.menu(0)
        self.assertEqual(self.outcome(), USE['SENT'])
        self.img.put_global(REASONS_HELD, struct.pack('<I', 1 << 10))
        self.assertEqual(self.outcome(), USE['SENT'])

    def test_a_charging_or_idle_member_is_taken(self):
        for action, phase in ((0x96, 8), (0xFFFF, 0), (0x4021, 9), (0x4124, 200)):
            with self.subTest(action=hex(action), phase=phase):
                self.acting(action, phase)
                self.assertEqual(self.outcome(), USE['SENT'])

    def test_the_game_refusing_the_order(self):
        self.g.submit_value = -2
        self.assertEqual(self.outcome(), USE['REFUSED'])

    def test_one_order_a_member_until_its_result(self):
        self.assertEqual(self.post(), ACCEPTED)
        self.assertEqual(self.post(), BUSY)
        self.drain()
        self.assertEqual(self.post(), BUSY, 'the result was not reported yet')
        self.d.ILCT_SkUseStep()
        self.assertEqual(self.post(), ACCEPTED)

    def test_an_order_no_tick_took_in_time_is_dropped(self):
        self.assertEqual(self.post(), ACCEPTED)
        self.step(401)
        self.drain()
        self.d.ILCT_SkUseStep()
        self.assertEqual([b for _, b in self.results()], [USE['EXPIRED']])
        self.assertEqual(self.g.calls, [])

    def test_not_ready_without_the_site_and_after_a_disarm(self):
        self.assertEqual(self.post(), ACCEPTED)
        self.d.ILCT_SkReset()
        self.drain()
        self.d.ILCT_SkUseStep()
        self.assertEqual([b for _, b in self.results()], [USE['NOT_LIVE']])
        self.assertEqual(self.post(), NOT_READY)
        self.assertEqual(self.g.calls, [])

    def test_the_queues_own_results(self):
        self.d.ILCT_SkUseOutcome.restype = ctypes.c_uint32
        want = {-1: 'NOT_LIVE', -2: 'NO_FIELD', -3: 'NO_FIELD', -4: 'EXPIRED', -5: 'NOT_LIVE', -6: 'UNKNOWN', -8: 'NO_FIELD'}
        self.assertEqual({k: self.d.ILCT_SkUseOutcome(k) for k in want}, {k: USE[v] for k, v in want.items()})


if __name__ == '__main__':
    unittest.main()
