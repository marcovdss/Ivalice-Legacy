from __future__ import annotations

import ctypes
import functools
import json
import os
import random
import re
import struct
import subprocess
import sys
import unittest
from pathlib import Path

from coop_native_support import native_test
from coop_session_support import GATE, PHASE, Record
from test_coop_input_service import fresh_test_dll

try:
    import unicorn
    from unicorn import x86_const as X
except ImportError:
    unicorn = None

try:
    from lupa.lua55 import LuaRuntime
except ImportError:  # pragma: no cover
    try:
        from lupa import LuaRuntime
    except ImportError:
        LuaRuntime = None

u8, u16, u32, u64, i16, i32, f32t = (ctypes.c_uint8, ctypes.c_uint16, ctypes.c_uint32, ctypes.c_uint64, ctypes.c_int16,
                                     ctypes.c_int32, ctypes.c_float)
P = ctypes.POINTER
ROOT = Path(__file__).resolve().parents[1]
COOP = ROOT / 'native' / 'coop'
COOP_SRC = COOP / 'src'
LUA_COOP = ROOT / 'package' / 'x64' / 'scripts' / 'IvaliceLegacy' / 'coop'
LEGACY_SITES = COOP / 'tools' / 'sites_legacy.json'
GAME = os.environ.get('IVALICE_LEGACY_GAME')
GRADES = os.environ.get('ILC_GROWTH_GRADES')
NATIVE_SERIES = os.environ.get('ILC_GROWTH_NATIVE')
REQUIRE = os.environ.get('ILC_REQUIRE_GAME_TESTS') == '1'   # the pre-kit gate: a missing input fails, never skips
IMAGE_VA, IMAGE_SIZE = 0x120000, 0x2F76000
KEEP_BASE_PTR, KEEP_FIRST, KEEP_STRIDE = 0x2EBF190, 0x08, 0x1C8
TEMPLATE_STRIDE = 0x40
JOBS, MEMBERS, ROWS, LEVELS = 12, 6, 78, 100
NO_JOB = 0xFF
WHITE_MAGE, LANCER, KNIGHT, BLACK_MAGE = 0, 1, 4, 9
SLOT_SESSION, E_BUSY = 2, -15   # testsupport/slot_tests.cpp
STEP_NATIVE, STEP_CURRENT, STEP_RECORDED, STEP_UNTRACKED, STEP_LOOSE, STEP_BROKEN = 0, 1, 2, 3, 4, 5
RESET, LOAD, ATTACHED, ON = 1, 2, 4, 8
OP_GET_GROWTH, OP_SET_GROWTH, REC_GROWTH = 12, 13, 14
ABI_MAGIC = 0x42434C49
CAP_BITS = 0x42C7FFFF
NAMES = ['Vaan', 'Ashe', 'Fran', 'Balthier', 'Basch', 'Penelo']


def needs(ok, why):
    if ok or not REQUIRE:
        return unittest.skipUnless(ok, why)

    def fail(*_args, **_kw):
        raise AssertionError(f'ILC_REQUIRE_GAME_TESTS=1: {why}')

    def wrap(obj):
        if isinstance(obj, type):
            obj.setUpClass = classmethod(fail)
            return obj
        return functools.wraps(obj)(fail)
    return wrap


def S(name, fields):
    return type(name, (ctypes.Structure,), {'_fields_': fields})


RowMods = S('RowMods', [('str', u8), ('mag', u8), ('vit', u8), ('spd', u8), ('hp_permille', u16), ('mp_permille', u16)])
Tmpl = S('Tmpl', [('hp', u16), ('mp', u16), ('hp_ext', u8), ('hp_mult', u8), ('mp_mult', u8), ('reserved', u8),
                  ('base', u8 * 4), ('mod', u8 * 4)])
Accs = S('Accs', [('hp', u32), ('mp', i16), ('reserved', u16), ('stat', f32t * 4)])
Carry = S('Carry', [('hp', u16), ('mp', u16)])
History = S('History', [('known', u8), ('tracked_from', u8), ('max', u8), ('replay', u8), ('replay_max', u8),
                        ('replay_last', u8), ('c', Carry), ('jobs', (u8 * 2) * LEVELS), ('fp', Accs)])
Character = S('Character', [('hp', u16), ('mp', u16), ('hp_mult', u8), ('mp_mult', u8), ('hp_zero', u16),
                            ('mp_zero', u16), ('base', u8 * 4), ('mod', u8 * 4)])
Member = S('Member', [('valid', u8), ('tracked_from', u8), ('max_level', u8), ('fp_level', u8), ('carry_hp', u16),
                      ('carry_mp', u16), ('fp_hp', u32), ('fp_mp', u16), ('reserved', u8 * 2), ('fp_stat', u32 * 4),
                      ('jobs', u8 * 200)])
Header = S('Header', [('magic', u32), ('abi_version', u16), ('record_type', u16), ('size', u32), ('generation', u32)])
Growth = S('Growth', [('header', Header), ('flags', u32), ('reserved', u8 * 4), ('members', Member * MEMBERS)])
Status = S('Status', [('attached', u8), ('setting', u8), ('known', u8), ('awaiting', u8), ('tracked_from', u8 * 6),
                      ('max', u8 * 6)])
COUNTER_NAMES = ('steps', 'graded', 'changed', 'native', 'replays', 'recorded', 'untracked', 'not_main',
                 'template_differs', 'unreadable', 'write_failed', 'no_snapshot', 'busy', 'adopted', 'fallbacks',
                 'mismatches', 'sets', 'gets', 'gets_busy')
Counters = S('Counters', [(n, u64) for n in COUNTER_NAMES])

SIG = {
    'ILCT_GaSizes': ([P(u32), u32], u32), 'ILCT_GaReset': ([], None), 'ILCT_GaRowOf': ([u32, u32], i32),
    'ILCT_GaValidPair': ([u32, u32], i32), 'ILCT_GaStatStep': ([u32, u32], u32),
    'ILCT_GaGrade': ([u32, i32, P(Tmpl), P(Accs), P(Accs), P(Carry)], i32),
    'ILCT_GaRowEntry': ([u32, u32, P(RowMods)], None), 'ILCT_GaCharacter': ([u32, P(Character)], None),
    'ILCT_GaRowName': ([i32], ctypes.c_char_p), 'ILCT_GaJobName': ([u32], ctypes.c_char_p),
    'ILCT_GaDigest': ([], ctypes.c_char_p), 'ILCT_GaSetTable': ([ctypes.c_void_p], None),
    'ILCT_GaSetSetting': ([i32], None), 'ILCT_GaSetAttached': ([i32], None), 'ILCT_GaBase': ([u64], None),
    'ILCT_GaDecide': ([P(History), i32, u32, u32, u32, i32, P(u32)], i32), 'ILCT_GaSettle': ([P(History)], None),
    'ILCT_GaAdopt': ([P(History), P(Member), u32, P(Accs)], i32), 'ILCT_GaExport': ([P(History), P(Member)], None),
    'ILCT_GaHookRows': ([P(i32), P(i32)], i32), 'ILCT_GaHandler': ([u32, P(u64)], i32),
    'ILCT_GaConfigure': ([u32], None), 'ILCT_GaDefaultSetting': ([], u32), 'ILCT_GaTick': ([u32], None),
    'ILCT_GaStep': ([u64], None), 'ILCT_GaStats': ([P(Counters)], None), 'ILCT_GaStatus': ([P(Status)], None),
    'ILCT_GaHistory': ([u32, P(History)], i32), 'ILCT_GaSetHistory': ([u32, P(History)], i32),
    'ILCT_SlotHold': ([u32, i32], None),
    'ILCT_GaGet': ([P(Growth)], i32), 'ILCT_GaSet': ([P(Growth)], i32),
    'ILCT_IxSessionPublish': ([P(Record)], None), 'ILCT_IxSessionWithdraw': ([], None),
    'ILCT_LogCapture': ([i32], None), 'ILCT_LogCaptured': ([ctypes.c_char_p, u32, P(u32)], u32),
    'ILCT_LogReset': ([], None), 'ILCT_LogDrain': ([], u32), 'ILCT_LogSetVerbose': ([i32], None),
    'ILC_Bridge': ([u64, ctypes.c_void_p, u64, ctypes.c_void_p, u64], i32),
}

# The section 16 template rows of the six mains (stock, equal to the deployed section 16).
TEMPLATES = {
    0: dict(hp=46, mp=20, hp_mult=147, mp_mult=134, base=(23, 22, 24, 24), mod=(72, 67, 48, 18)),
    1: dict(hp=40, mp=30, hp_mult=136, mp_mult=146, base=(21, 24, 23, 23), mod=(68, 70, 44, 17)),
    2: dict(hp=41, mp=27, hp_mult=137, mp_mult=136, base=(22, 20, 26, 23), mod=(64, 63, 47, 18)),
    3: dict(hp=50, mp=21, hp_mult=143, mp_mult=128, base=(24, 18, 24, 24), mod=(67, 59, 45, 19)),
    4: dict(hp=61, mp=18, hp_mult=148, mp_mult=117, base=(25, 20, 20, 23), mod=(69, 56, 36, 16)),
    5: dict(hp=39, mp=22, hp_mult=132, mp_mult=152, base=(20, 21, 23, 24), mod=(65, 72, 48, 16)),
}


def f32(x):
    return struct.unpack('<f', struct.pack('<f', x))[0]


def bits(x):
    return struct.unpack('<I', struct.pack('<f', x))[0]


def from_bits(b):
    return struct.unpack('<f', struct.pack('<I', b))[0]


def stat_step_ref(acc, mod):
    x = f32(f32(float(mod)) * f32(0.0078125))
    x = f32(x + acc)
    return from_bits(CAP_BITS) if x > 100.0 else x


def stat_int_ref(base, mod, level):   # the integer formula the grades were designed with
    x = base * 128 + level * mod
    return 99 if x >= 12800 else x // 128


def gain_ref(native, zero, permille):
    return native if permille == 1000 else native + int((permille - 1000) * (native - zero) / 1000)


def pair_row(a, b):
    lo, hi = min(a, b), max(a, b)
    return 12 + lo * 11 - lo * (lo - 1) // 2 + (hi - lo - 1)


def row_of(a, b):
    va, vb = a < JOBS, b < JOBS
    if va and vb and a != b:
        return pair_row(a, b)
    return a if va else b if vb else -1


def template_bytes(member, **over):
    t = dict(TEMPLATES[member], **over)
    raw = bytearray(TEMPLATE_STRIDE)
    struct.pack_into('<H', raw, 0x16, t['hp'])
    raw[0x18] = t.get('hp_ext', 0)
    raw[0x19] = t['hp_mult']
    struct.pack_into('<H', raw, 0x1A, t['mp'])
    raw[0x1D] = t['mp_mult']
    for s in range(4):
        raw[0x1E + 3 * s] = t['base'][s]
        raw[0x1F + 3 * s] = t['mod'][s]
    return bytes(raw)


def tmpl_of(member, **over):
    t = dict(TEMPLATES[member], **over)
    return Tmpl(t['hp'], t['mp'], t.get('hp_ext', 0), t['hp_mult'], t['mp_mult'], 0, (u8 * 4)(*t['base']),
                (u8 * 4)(*t['mod']))


def accs(hp, mp, stats):
    return Accs(hp, mp, 0, (f32t * 4)(*stats))


def accs_tuple(a):
    return (a.hp, a.mp, tuple(bits(a.stat[s]) for s in range(4)))


def native_accs(member, level, hp_steps=None):
    """The accumulators a member has at `level` after native steps with hp/mp gains (10 + L, 3) and no rolls."""
    t = TEMPLATES[member]
    hp, mp = t['hp'], t['mp']
    st = [f32(float(b)) for b in t['base']]
    for L in range(level):
        hp += 10 + L
        mp += 3
        st = [stat_step_ref(st[s], t['mod'][s]) for s in range(4)]
    return accs(hp, mp, st)


def record_bytes(member, level, job1, job2, a, kind=0):
    raw = bytearray(KEEP_STRIDE)
    raw[4], raw[5] = member, kind
    struct.pack_into('<Ih', raw, 0x08, a.hp, a.mp)
    struct.pack_into('<4f', raw, 0x10, *a.stat)
    raw[0x1C2], raw[0x1C3], raw[0x1C4] = level, job1, job2
    return raw


class Dll:
    _d = None

    @classmethod
    def get(cls):
        if cls._d is None:
            d = fresh_test_dll()
            for name, (args, res) in SIG.items():
                fn = getattr(d, name)
                fn.argtypes, fn.restype = args, res
            cls._d = d
        return cls._d


class Base(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.d = Dll.get()

    def setUp(self):
        self.d.ILCT_GaReset()
        self._keep = []

    def tearDown(self):
        self.d.ILCT_GaReset()
        self.d.ILCT_IxSessionWithdraw()

    def stats(self):
        c = Counters()
        self.d.ILCT_GaStats(ctypes.byref(c))
        return c

    def status(self):
        s = Status()
        self.d.ILCT_GaStatus(ctypes.byref(s))
        return s

    def row_entry(self, member, row):
        m = RowMods()
        self.d.ILCT_GaRowEntry(member, row, ctypes.byref(m))
        return (m.str, m.mag, m.vit, m.spd, m.hp_permille, m.mp_permille)

    def native_table(self):
        rows = (RowMods * (MEMBERS * ROWS))()
        for m in range(MEMBERS):
            for r in range(ROWS):
                rows[m * ROWS + r] = RowMods(*TEMPLATES[m]['mod'], 1000, 1000)
        self._keep.append(rows)
        return rows

    def history(self, member):
        h = History()
        self.assertEqual(self.d.ILCT_GaHistory(member, ctypes.byref(h)), 1)
        return h

    def grade(self, member, row, old, stepped, carry, t=None):
        out, c = Accs.from_buffer_copy(stepped), Carry(carry[0], carry[1])
        r = self.d.ILCT_GaGrade(member, row, ctypes.byref(t or tmpl_of(member)), ctypes.byref(old), ctypes.byref(out),
                                ctypes.byref(c))
        return r, out, (c.hp, c.mp)

    def grade_ref(self, member, row, old, stepped, carry):
        """One step in Python: stats by the row's modifier, HP/MP as the native step times the per mille."""
        if row < 0:
            return accs_tuple(stepped), carry
        e = self.row_entry(member, row)
        t = TEMPLATES[member]
        st = [bits(stepped.stat[s]) if e[s] == t['mod'][s] else bits(stat_step_ref(old.stat[s], e[s])) for s in range(4)]
        hp, mp, (chp, cmp_) = stepped.hp, stepped.mp, carry
        if e[4] != 1000 and stepped.hp >= old.hp:
            q, chp = divmod((stepped.hp - old.hp) * e[4] + carry[0], 1000)
            hp = old.hp + q
        if e[5] != 1000 and stepped.mp >= old.mp:
            q, cmp_ = divmod((stepped.mp - old.mp) * e[5] + carry[1], 1000)
            mp = old.mp + q
        return (hp, mp, tuple(st)), (chp, cmp_)


def decide(d, h, live, t, j1, j2, on=True):
    k = u32()
    r = d.ILCT_GaDecide(ctypes.byref(h), 1 if live else 0, t, j1, j2, 1 if on else 0, ctypes.byref(k))
    return r, k.value


def fresh_history(tracked_from, max_level, fp=None):
    h = History()
    h.known, h.tracked_from, h.max = 1, tracked_from, max_level
    for t in range(LEVELS):
        h.jobs[t][0] = h.jobs[t][1] = NO_JOB
    if fp is not None:
        h.fp = fp
    return h


def jobs_of(h, t):
    return (h.jobs[t][0], h.jobs[t][1])


# ---- layout, table and the pure rules --------------------------------------------------------------------------
@native_test
class LayoutTest(Base):
    def test_sizes(self):
        out = (u32 * 12)()
        self.assertEqual(self.d.ILCT_GaSizes(out, 12), 12)
        self.assertEqual(list(out), [ctypes.sizeof(RowMods), ctypes.sizeof(Tmpl), ctypes.sizeof(Accs),
                                     ctypes.sizeof(History), ctypes.sizeof(Status), ctypes.sizeof(Counters),
                                     ctypes.sizeof(Character), ROWS, ctypes.sizeof(Member), ctypes.sizeof(Growth),
                                     History.jobs.offset, History.fp.offset])
        self.assertEqual((ctypes.sizeof(Member), ctypes.sizeof(Growth)), (232, 1416))

    def test_the_setting_defaults_on(self):
        self.assertEqual(self.d.ILCT_GaDefaultSetting(), 1)

    def test_the_embedded_characters_are_the_stock_templates(self):
        for m in range(MEMBERS):
            ch, t = Character(), TEMPLATES[m]
            self.d.ILCT_GaCharacter(m, ctypes.byref(ch))
            self.assertEqual((ch.hp, ch.mp, ch.hp_mult, ch.mp_mult, tuple(ch.base), tuple(ch.mod)),
                             (t['hp'], t['mp'], t['hp_mult'], t['mp_mult'], t['base'], t['mod']))

    def test_row_of_and_valid_pairs(self):
        d = self.d
        for a in range(JOBS):
            self.assertEqual(d.ILCT_GaRowOf(a, NO_JOB), a)
            self.assertEqual(d.ILCT_GaRowOf(NO_JOB, a), a, 'a second job alone is that job')
            for b in range(JOBS):
                if a != b:
                    self.assertEqual(d.ILCT_GaRowOf(a, b), pair_row(a, b))
                    self.assertEqual(d.ILCT_GaValidPair(a, b), 1)
            self.assertEqual(d.ILCT_GaValidPair(a, a), 0, 'the same job twice is not a pair')
            self.assertEqual(d.ILCT_GaValidPair(a, NO_JOB), 1)
        self.assertEqual(sorted({d.ILCT_GaRowOf(a, b) for a in range(JOBS) for b in range(JOBS)}), list(range(ROWS)))
        self.assertEqual(d.ILCT_GaValidPair(NO_JOB, NO_JOB), 1)
        for bad in (12, 0x7F, 0xFE):
            self.assertEqual(d.ILCT_GaRowOf(bad, NO_JOB), -1)
            self.assertEqual(d.ILCT_GaValidPair(bad, NO_JOB), 0)
            self.assertEqual(d.ILCT_GaValidPair(KNIGHT, bad), 0)

    def test_names(self):
        self.assertEqual(self.d.ILCT_GaJobName(KNIGHT), b'Knight')
        self.assertEqual(self.d.ILCT_GaRowName(pair_row(KNIGHT, WHITE_MAGE)), b'Paladin')
        self.assertEqual(self.d.ILCT_GaRowName(-1), b'native')

    def test_the_stat_step_is_0x2f9bd0(self):
        rnd = random.Random(11)
        for _ in range(30000):
            acc, mod = f32(rnd.uniform(0.0, 101.0)), rnd.randrange(0, 256)
            self.assertEqual(self.d.ILCT_GaStatStep(bits(acc), mod), bits(stat_step_ref(acc, mod)), (acc, mod))
        self.assertEqual(self.d.ILCT_GaStatStep(bits(99.5), 64), bits(100.0), 'exactly 100.0 is kept')
        self.assertEqual(self.d.ILCT_GaStatStep(bits(99.5), 65), CAP_BITS, 'above 100.0: 99.99999')
        self.assertEqual(self.d.ILCT_GaStatStep(CAP_BITS, 0), CAP_BITS)


@native_test
class TableTest(Base):
    def test_the_digest_is_the_generated_one(self):
        inc = (COOP_SRC / 'growth' / 'growth_table.inc').read_text(encoding='utf-8')
        self.assertIn(f'#define ILC_GROWTH_TABLE_DIGEST "{self.d.ILCT_GaDigest().decode()}"', inc)
        self.assertTrue(inc.startswith('// GENERATED by native/coop/tools/gen_growth_table.py'))

    def test_every_row_keeps_the_budget(self):
        w = (1, 1, 1, 2)
        for m in range(MEMBERS):
            native = sum(w[s] * TEMPLATES[m]['mod'][s] for s in range(4))
            for r in range(ROWS):
                e = self.row_entry(m, r)
                self.assertEqual(sum(w[s] * e[s] for s in range(4)), native, 'Str + Mag + Vit + 2 Spd as native')
                self.assertEqual((e[4] - 1000) + (e[5] - 1000) / 2, 0, 'the HP/MP pool: one HP permille = two MP')

    @needs(GRADES, 'requires ILC_GROWTH_GRADES (the grades JSON)')
    def test_the_table_is_grades_json(self):
        doc = json.loads(Path(GRADES).read_text(encoding='utf-8'))
        for m, name in enumerate(NAMES):
            for a in range(JOBS):
                for b in [None] + list(range(a + 1, JOBS)):
                    key = str(a) if b is None else f'{a}+{b}'
                    row = a if b is None else pair_row(a, b)
                    g = doc['baked'][name][key]
                    self.assertEqual(self.row_entry(m, row), (g['strMod'], g['magMod'], g['vitMod'], g['spdMod'],
                                                              g['hpGainPermille'], g['mpGainPermille']), (name, key))

    @needs(GRADES, 'requires ILC_GROWTH_GRADES (the grades JSON)')
    def test_the_generator_reports_no_drift(self):
        r = subprocess.run([sys.executable, str(COOP / 'tools' / 'gen_growth_table.py'), '--grades', GRADES, '--check'],
                           capture_output=True, text=True)
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)


# ---- one step's maths ------------------------------------------------------------------------------------------
@native_test
class GradeTest(Base):
    def step(self, member, level, gain=(30, 5)):
        old = native_accs(member, level)
        t = TEMPLATES[member]
        stepped = accs(old.hp + gain[0], old.mp + gain[1], [stat_step_ref(old.stat[s], t['mod'][s]) for s in range(4)])
        return old, stepped

    def test_native_and_a_native_equal_table_are_the_identity(self):
        old, stepped = self.step(0, 40)
        r, out, c = self.grade(0, -1, old, stepped, (0, 0))
        self.assertEqual((r, accs_tuple(out), c), (0, accs_tuple(stepped), (0, 0)))
        self.d.ILCT_GaSetTable(self.native_table())
        for row in (KNIGHT, pair_row(KNIGHT, WHITE_MAGE), 77):
            r, out, c = self.grade(0, row, old, stepped, (123, 456))
            self.assertEqual((r, accs_tuple(out), c), (1, accs_tuple(stepped), (123, 456)), row)

    def test_against_the_python_model(self):
        rnd = random.Random(5)
        for _ in range(3000):
            m, level, row = rnd.randrange(MEMBERS), rnd.randrange(0, 99), rnd.randrange(ROWS)
            old, stepped = self.step(m, level, (rnd.randrange(0, 400), rnd.randrange(0, 60)))
            carry = (rnd.randrange(1000), rnd.randrange(1000))
            r, out, c = self.grade(m, row, old, stepped, carry)
            self.assertEqual(r, 1)
            self.assertEqual((accs_tuple(out), c), self.grade_ref(m, row, old, stepped, carry), (m, level, row))

    def test_a_different_template_or_out_of_range_values_stay_native(self):
        old, stepped = self.step(1, 30)
        r, out, c = self.grade(1, KNIGHT, old, stepped, (9, 9), t=tmpl_of(1, hp=41))
        self.assertEqual((r, accs_tuple(out), c), (0, accs_tuple(stepped), (9, 9)), 'another mod changed section 16')
        r, out, c = self.grade(1, -1, old, stepped, (9, 9))
        self.assertEqual(r, 0)
        mp_hi = Accs.from_buffer_copy(stepped)
        old_hi = Accs.from_buffer_copy(old)
        old_hi.mp, mp_hi.mp = 32700, 32767
        e = self.row_entry(1, LANCER)
        r, out, c = self.grade(1, LANCER, old_hi, mp_hi, (0, 999))
        if e[5] > 1000:
            self.assertEqual(out.mp, 32767, 'an MP accumulator past s16 keeps the native value')
        shrink = Accs.from_buffer_copy(stepped)
        shrink.hp = old.hp - 1
        r, out, c = self.grade(1, KNIGHT, old, shrink, (5, 5))
        self.assertEqual((out.hp, c[0]), (old.hp - 1, 5), 'a step that lowers HP stays native')

    def test_budget_and_grade_sweep_every_member_row_level_and_roll(self):
        """92,664 cases: each row from level 1 to 99 with the min and max roll, against the Python carry model,
        and within 3 HP/MP of the grades' design formula (the per mille applied to totals); stats equal the integer formula."""
        rows9 = [(10 + L, 3 + L // 10) for L in range(99)]
        self.assertTrue(NATIVE_SERIES or not REQUIRE, 'ILC_REQUIRE_GAME_TESTS=1: requires ILC_GROWTH_NATIVE')
        if NATIVE_SERIES:
            g = json.loads(Path(NATIVE_SERIES).read_text(encoding='utf-8'))
            rows9 = [(r['hp'], r['mp']) for r in g['growthTable_section9']['rows'][:99]]
        n, worst_hp, worst_mp = 0, 0, 0
        for m in range(MEMBERS):
            t, ch = TEMPLATES[m], Character()
            self.d.ILCT_GaCharacter(m, ctypes.byref(ch))
            for row in range(ROWS):
                e = self.row_entry(m, row)
                for roll in (0, 1):
                    cur = accs(t['hp'], t['mp'], [f32(float(b)) for b in t['base']])
                    nat_hp, nat_mp, carry = t['hp'], t['mp'], (0, 0)
                    for L in range(1, 100):
                        h, mm = rows9[L - 1]
                        dh, dm = h + (h // 5 if roll else 0), mm + (max(mm - 1, 0) if roll else 0)
                        nat_hp, nat_mp = nat_hp + dh, nat_mp + dm
                        stepped = accs(cur.hp + dh, cur.mp + dm,
                                       [stat_step_ref(cur.stat[s], t['mod'][s]) for s in range(4)])
                        want, want_c = self.grade_ref(m, row, cur, stepped, carry)
                        r, out, carry = self.grade(m, row, cur, stepped, carry)
                        self.assertEqual((accs_tuple(out), carry), (want, want_c), (m, row, roll, L))
                        cur = out
                        for s in range(4):
                            self.assertEqual(int(cur.stat[s]), stat_int_ref(t['base'][s], e[s], L), (m, row, L, s))
                        a_hp, a_mp = cur.hp * t['hp_mult'] // 100, cur.mp * t['mp_mult'] // 100
                        b_hp = gain_ref(nat_hp * t['hp_mult'] // 100, ch.hp_zero, e[4])
                        b_mp = gain_ref(nat_mp * t['mp_mult'] // 100, ch.mp_zero, e[5])
                        worst_hp, worst_mp = max(worst_hp, abs(a_hp - b_hp)), max(worst_mp, abs(a_mp - b_mp))
                        n += 1
        self.assertEqual(n, 92664)
        self.assertLessEqual((worst_hp, worst_mp), (3, 3), 'the carry keeps HP/MP within 3 of the design')


# ---- the history rules -----------------------------------------------------------------------------------------
@native_test
class DecideTest(Base):
    def test_live_steps_record_the_jobs_held_and_off_records_native(self):
        d, h = self.d, fresh_history(10, 10)
        self.assertEqual(decide(d, h, True, 11, KNIGHT, NO_JOB), (KNIGHT, STEP_CURRENT))
        self.assertEqual(decide(d, h, True, 12, KNIGHT, WHITE_MAGE), (pair_row(KNIGHT, WHITE_MAGE), STEP_CURRENT))
        self.assertEqual(decide(d, h, True, 13, KNIGHT, WHITE_MAGE, on=False), (-1, STEP_NATIVE))
        self.assertEqual(decide(d, h, True, 14, NO_JOB, NO_JOB), (-1, STEP_NATIVE))
        self.assertEqual(h.max, 14)
        self.assertEqual([jobs_of(h, t) for t in range(11, 15)],
                         [(KNIGHT, NO_JOB), (KNIGHT, WHITE_MAGE), (NO_JOB, NO_JOB), (NO_JOB, NO_JOB)])

    def test_unknown_history_grows_with_the_jobs_held_but_records_nothing(self):
        d, h = self.d, History()
        self.assertEqual(decide(d, h, True, 21, LANCER, NO_JOB), (LANCER, STEP_LOOSE))
        self.assertEqual(decide(d, h, True, 22, NO_JOB, NO_JOB), (-1, STEP_UNTRACKED))
        self.assertEqual(decide(d, h, False, 1, LANCER, NO_JOB), (-1, STEP_UNTRACKED), 'a replay without history is native')
        self.assertEqual((h.known, h.max), (0, 0))

    def test_gaps_and_lowered_levels_outside_our_steps(self):
        d, h = self.d, fresh_history(5, 10)
        self.assertEqual(decide(d, h, True, 14, KNIGHT, NO_JOB)[1], STEP_CURRENT)
        self.assertEqual([jobs_of(h, t) for t in (11, 12, 13, 14)], [(NO_JOB, NO_JOB)] * 3 + [(KNIGHT, NO_JOB)],
                         'levels gained where no step was seen are native')
        decide(d, h, True, 4, BLACK_MAGE, NO_JOB)
        self.assertEqual((h.tracked_from, h.max, jobs_of(h, 4), jobs_of(h, 14)), (3, 4, (BLACK_MAGE, NO_JOB),
                                                                                    (NO_JOB, NO_JOB)))

    @staticmethod
    def penelo():
        """Native to 10, Knight 11..20, Knight + White Mage 21..30."""
        h = fresh_history(10, 30)
        for t in range(11, 31):
            h.jobs[t][0], h.jobs[t][1] = (KNIGHT, NO_JOB) if t <= 20 else (KNIGHT, WHITE_MAGE)
        return h

    def test_the_replay_rule(self):
        d, h = self.d, self.penelo()
        got = [decide(d, h, False, t, BLACK_MAGE, NO_JOB) for t in range(1, 35)]
        self.assertEqual(got[:10], [(-1, STEP_NATIVE)] * 10, 'before the history: native')
        self.assertEqual(got[10:20], [(KNIGHT, STEP_RECORDED)] * 10)
        self.assertEqual(got[20:30], [(pair_row(KNIGHT, WHITE_MAGE), STEP_RECORDED)] * 10)
        self.assertEqual(got[30:], [(BLACK_MAGE, STEP_CURRENT)] * 4, 'above her old level: the jobs held now')
        d.ILCT_GaSettle(ctypes.byref(h))
        self.assertEqual((h.tracked_from, h.max, h.replay), (10, 34, 0))
        self.assertEqual(jobs_of(h, 33), (BLACK_MAGE, NO_JOB))
        self.assertEqual(jobs_of(h, 25), (KNIGHT, WHITE_MAGE), 'the replay keeps the recorded jobs')

    def test_off_in_a_replay_keeps_recorded_levels_and_adds_native_ones(self):
        d, h = self.d, self.penelo()
        got = [decide(d, h, False, t, BLACK_MAGE, NO_JOB, on=False) for t in range(1, 33)]
        self.assertEqual(got[15], (KNIGHT, STEP_RECORDED), 'Off affects only future levels')
        self.assertEqual(got[31], (-1, STEP_NATIVE))
        self.assertEqual(jobs_of(h, 32), (NO_JOB, NO_JOB))

    def test_a_replay_to_a_lower_level_cuts_the_record(self):
        d, h = self.d, self.penelo()
        for t in range(1, 26):
            decide(d, h, False, t, BLACK_MAGE, NO_JOB)
        d.ILCT_GaSettle(ctypes.byref(h))
        self.assertEqual((h.tracked_from, h.max), (10, 25))
        self.assertEqual((jobs_of(h, 25), jobs_of(h, 26), jobs_of(h, 30)),
                         ((KNIGHT, WHITE_MAGE), (NO_JOB, NO_JOB), (NO_JOB, NO_JOB)))
        for t in range(1, 6):
            decide(d, h, False, t, BLACK_MAGE, NO_JOB)
        d.ILCT_GaSettle(ctypes.byref(h))
        self.assertEqual((h.tracked_from, h.max), (5, 5), 'below the history: tracked_from follows down')
        self.assertEqual(decide(d, h, True, 6, BLACK_MAGE, NO_JOB), (BLACK_MAGE, STEP_CURRENT))

    def test_a_broken_replay_keeps_the_recorded_jobs(self):
        d, h = self.d, self.penelo()
        h.c.hp = 500
        for t in range(1, 15):
            decide(d, h, False, t, BLACK_MAGE, NO_JOB)
        self.assertEqual(decide(d, h, False, 16, BLACK_MAGE, NO_JOB), (-1, STEP_BROKEN), 'a step was skipped')
        self.assertEqual([decide(d, h, False, t, BLACK_MAGE, NO_JOB) for t in range(17, 31)], [(-1, STEP_UNTRACKED)] * 14,
                         'reported once, native to the end')
        d.ILCT_GaSettle(ctypes.byref(h))
        old = self.penelo()
        self.assertEqual((h.known, h.tracked_from, h.max, h.replay, h.c.hp), (1, 10, 30, 0, 0))
        self.assertEqual([jobs_of(h, t) for t in range(LEVELS)], [jobs_of(old, t) for t in range(LEVELS)])
        got = [decide(d, h, False, t, BLACK_MAGE, NO_JOB) for t in range(1, 31)]
        self.assertEqual(got[10:20], [(KNIGHT, STEP_RECORDED)] * 10, 'the next rebuild grows them as recorded')
        self.assertEqual(decide(d, h, True, 31, BLACK_MAGE, NO_JOB), (BLACK_MAGE, STEP_CURRENT))

    def test_a_replay_whose_first_step_was_missed_keeps_the_recorded_jobs(self):
        d, h = self.d, self.penelo()
        self.assertEqual(decide(d, h, False, 2, BLACK_MAGE, NO_JOB), (-1, STEP_BROKEN))
        self.assertEqual(decide(d, h, False, 3, BLACK_MAGE, NO_JOB), (-1, STEP_UNTRACKED))
        self.assertEqual(decide(d, h, False, 2, BLACK_MAGE, NO_JOB), (-1, STEP_BROKEN), 'another rebuild')
        self.assertEqual((h.tracked_from, h.max, jobs_of(h, 15), jobs_of(h, 30)),
                         (10, 30, (KNIGHT, NO_JOB), (KNIGHT, WHITE_MAGE)))
        self.assertEqual(decide(d, h, False, 1, BLACK_MAGE, NO_JOB), (-1, STEP_NATIVE), 'a full rebuild follows again')
        self.assertEqual(h.replay_max, 30)

    def test_a_replay_resets_the_carry(self):
        d, h = self.d, self.penelo()
        h.c.hp, h.c.mp = 700, 300
        decide(d, h, False, 1, NO_JOB, NO_JOB)
        self.assertEqual((h.c.hp, h.c.mp), (0, 0))


@native_test
class RecordTest(Base):
    def test_export_then_adopt_round_trips(self):
        d = self.d
        fp = native_accs(5, 34)
        h = DecideTest.penelo()
        h.max, h.fp, h.c.hp, h.c.mp = 30, native_accs(5, 30), 17, 940
        m = Member()
        d.ILCT_GaExport(ctypes.byref(h), ctypes.byref(m))
        self.assertEqual((m.valid, m.tracked_from, m.max_level, m.fp_level, m.carry_hp, m.carry_mp), (1, 10, 30, 30, 17, 940))
        self.assertEqual((m.jobs[2 * 15], m.jobs[2 * 15 + 1], m.jobs[2 * 31], m.jobs[2 * 10]), (KNIGHT, NO_JOB, NO_JOB, NO_JOB))
        back = History()
        self.assertEqual(d.ILCT_GaAdopt(ctypes.byref(back), ctypes.byref(m), 30, ctypes.byref(native_accs(5, 30))), 1)
        self.assertEqual(bytes(back), bytes(h))
        self.assertEqual(d.ILCT_GaAdopt(ctypes.byref(back), ctypes.byref(m), 30, ctypes.byref(fp)), 0,
                         'another save: the fingerprint differs')
        self.assertEqual((back.known, back.tracked_from, back.max, back.c.hp, accs_tuple(back.fp)),
                         (1, 30, 30, 0, accs_tuple(fp)), 'the fallback starts at the current level')

    def test_every_malformed_record_falls_back(self):
        d = self.d
        h = DecideTest.penelo()
        h.fp = native_accs(5, 30)
        good = Member()
        d.ILCT_GaExport(ctypes.byref(h), ctypes.byref(good))
        now = native_accs(5, 30)

        def mutated(fn):
            m = Member.from_buffer_copy(good)
            fn(m)
            return m

        cases = {
            'absent': mutated(lambda m: setattr(m, 'valid', 0)),
            'level': mutated(lambda m: setattr(m, 'max_level', 31)),
            'fp level': mutated(lambda m: setattr(m, 'fp_level', 29)),
            'tracked past max': mutated(lambda m: setattr(m, 'tracked_from', 31)),
            'carry': mutated(lambda m: setattr(m, 'carry_hp', 1000)),
            'fp hp': mutated(lambda m: setattr(m, 'fp_hp', m.fp_hp + 1)),
            'fp float': mutated(lambda m: m.fp_stat.__setitem__(2, m.fp_stat[2] ^ 1)),
            'bad job': mutated(lambda m: m.jobs.__setitem__(2 * 15, 12)),
            'same job twice': mutated(lambda m: m.jobs.__setitem__(2 * 15 + 1, KNIGHT)),
            'job outside': mutated(lambda m: m.jobs.__setitem__(2 * 5, KNIGHT)),
        }
        for why, m in cases.items():
            back = History()
            self.assertEqual(d.ILCT_GaAdopt(ctypes.byref(back), ctypes.byref(m), 30, ctypes.byref(now)), 0, why)
            self.assertEqual((back.known, back.tracked_from, back.max), (1, 30, 30), why)
        self.assertEqual(d.ILCT_GaAdopt(ctypes.byref(History()), None, 30, ctypes.byref(now)), 0, 'no record')


# ---- the handlers on host memory -------------------------------------------------------------------------------
class Keep:
    def __init__(self, member, level, jobs=(NO_JOB, NO_JOB), a=None, kind=0):
        self.buf = ctypes.create_string_buffer(bytes(record_bytes(member, level, *jobs, a or native_accs(member, level),
                                                                  kind)), KEEP_STRIDE)
        self.tpl = ctypes.create_string_buffer(template_bytes(min(member, 5)), TEMPLATE_STRIDE)

    @property
    def addr(self):
        return ctypes.addressof(self.buf)

    def accs(self):
        hp, mp = struct.unpack_from('<Ih', self.buf.raw, 0x08)
        return accs(hp, mp, struct.unpack_from('<4f', self.buf.raw, 0x10))

    def level(self):
        return self.buf.raw[0x1C2]

    def native_step(self, gain=(40, 6)):
        """What 0x30C650's step body does between GA-01 and GA-02 (the level byte is incremented after GA-02)."""
        a, m = self.accs(), self.buf.raw[4]
        t = TEMPLATES[min(m, 5)]
        b = accs(a.hp + gain[0], a.mp + gain[1], [stat_step_ref(a.stat[s], t['mod'][s]) for s in range(4)])
        struct.pack_into('<Ih', self.buf, 0x08, b.hp, b.mp)
        struct.pack_into('<4f', self.buf, 0x10, *b.stat)
        return a, b

    def bump_level(self):
        self.buf[0x1C2] = min(self.buf.raw[0x1C2] + 1, 99)


@native_test
class HandlerTest(Base):
    def setUp(self):
        super().setUp()
        self.d.ILCT_GaSetAttached(1)

    def run_step(self, k, live=True, gain=(40, 6), pre=True):
        regs = (u64 * 3)(k.addr, ctypes.addressof(k.tpl) - 0, 1 if live else 0)
        if pre:
            self.assertEqual(self.d.ILCT_GaHandler(1, regs), 0)
        old, stepped = k.native_step(gain)
        self.assertEqual(self.d.ILCT_GaHandler(2, regs), 0, 'always the original')
        k.bump_level()
        return old, stepped

    def test_a_live_step_grows_with_the_jobs_held_and_is_recorded(self):
        d = self.d
        d.ILCT_GaSetHistory(0, fresh_history(40, 40, native_accs(0, 40)))
        k = Keep(0, 40, (KNIGHT, NO_JOB))
        old, stepped = self.run_step(k)
        want, carry = self.grade_ref(0, KNIGHT, old, stepped, (0, 0))
        self.assertEqual(accs_tuple(k.accs()), want)
        h = self.history(0)
        self.assertEqual((h.max, jobs_of(h, 41), (h.c.hp, h.c.mp), accs_tuple(h.fp)), (41, (KNIGHT, NO_JOB), carry, want))
        self.assertEqual((self.stats().steps, self.stats().graded), (1, 1))

    def test_off_no_job_guests_espers_and_other_kinds_stay_native(self):
        d = self.d
        d.ILCT_GaSetHistory(0, fresh_history(40, 40, native_accs(0, 40)))
        d.ILCT_GaSetSetting(0)
        k = Keep(0, 40, (KNIGHT, NO_JOB))
        old, stepped = self.run_step(k)
        self.assertEqual(accs_tuple(k.accs()), accs_tuple(stepped))
        self.assertEqual(jobs_of(self.history(0), 41), (NO_JOB, NO_JOB), 'Off is recorded as native')
        d.ILCT_GaSetSetting(1)
        k = Keep(0, 41, (NO_JOB, NO_JOB), a=k.accs())
        _, stepped = self.run_step(k)
        self.assertEqual(accs_tuple(k.accs()), accs_tuple(stepped))
        for member, kind in ((7, 0), (0x1B, 0), (2, 1)):
            k = Keep(member, 20, (KNIGHT, NO_JOB), a=native_accs(min(member, 5), 20), kind=kind)
            _, stepped = self.run_step(k)
            self.assertEqual(accs_tuple(k.accs()), accs_tuple(stepped), (member, kind))
        self.assertEqual(self.stats().not_main, 6, 'GA-01 and GA-02 both pass ids above 5 and kind != 0')

    def test_unattached_handlers_read_nothing(self):
        self.d.ILCT_GaSetAttached(0)
        regs = (u64 * 3)(0x10, 0x20, 1)
        self.assertEqual((self.d.ILCT_GaHandler(1, regs), self.d.ILCT_GaHandler(2, regs)), (0, 0))
        c = self.stats()
        self.assertEqual((c.unreadable, c.no_snapshot, c.steps), (0, 0, 0))

    def test_ga02_without_ga01_does_nothing(self):
        k = Keep(1, 30, (KNIGHT, NO_JOB))
        _, stepped = self.run_step(k, pre=False)
        self.assertEqual(accs_tuple(k.accs()), accs_tuple(stepped))
        self.assertEqual(self.stats().no_snapshot, 1)
        k2 = Keep(1, 30, (KNIGHT, NO_JOB))
        regs = (u64 * 3)(k.addr, ctypes.addressof(k.tpl), 1)
        self.d.ILCT_GaHandler(1, regs)
        regs2 = (u64 * 3)(k2.addr, ctypes.addressof(k2.tpl), 1)
        k2.native_step()
        self.d.ILCT_GaHandler(2, regs2)
        self.assertEqual(self.stats().no_snapshot, 2, 'a snapshot of another record')

    def test_a_native_equal_table_leaves_every_byte(self):
        self.d.ILCT_GaSetTable(self.native_table())
        k = Keep(3, 50, (BLACK_MAGE, WHITE_MAGE))
        k_ref = Keep(3, 50, (BLACK_MAGE, WHITE_MAGE))
        for _ in range(10):
            self.run_step(k)
            k_ref.native_step()
            k_ref.bump_level()
        self.assertEqual(k.buf.raw, k_ref.buf.raw)

    def test_a_section_16_another_mod_changed_stays_native(self):
        k = Keep(4, 33, (KNIGHT, NO_JOB))
        k.tpl[0x1F] = 70
        _, stepped = self.run_step(k)
        self.assertEqual(accs_tuple(k.accs()), accs_tuple(stepped))
        self.assertEqual(self.stats().template_differs, 1)

    def test_the_handlers_write_nothing_but_the_six_accumulators(self):
        self.d.ILCT_GaSetHistory(2, fresh_history(10, 10, native_accs(2, 10)))
        k = Keep(2, 10, (LANCER, BLACK_MAGE))
        before = bytearray(k.buf.raw)
        self.run_step(k)
        after = k.buf.raw
        changed = {i for i in range(KEEP_STRIDE) if before[i] != after[i]}
        self.assertTrue(changed <= set(range(0x08, 0x0E)) | set(range(0x10, 0x20)) | {0x1C2}, sorted(changed))


# ---- the tick: validation, reconciliation and the bridge record ------------------------------------------------
class World:
    """Six keep records behind a fake image's keep pointer, and the session record."""

    def __init__(self, test, levels=None, jobs=None):
        self.t, self.d = test, test.d
        self.keeps = ctypes.create_string_buffer(KEEP_FIRST + MEMBERS * KEEP_STRIDE + 0x100)
        self.ptr = ctypes.create_string_buffer(8)
        struct.pack_into('<Q', self.ptr, 0, ctypes.addressof(self.keeps))
        self.d.ILCT_GaBase((ctypes.addressof(self.ptr) - (KEEP_BASE_PTR - IMAGE_VA)) & (2 ** 64 - 1))
        self.levels = levels or [20, 21, 22, 23, 24, 25]
        jobs = jobs or [(NO_JOB, NO_JOB)] * MEMBERS
        for m in range(MEMBERS):
            ctypes.memmove(self.at(m), bytes(record_bytes(m, self.levels[m], *jobs[m], native_accs(m, self.levels[m]))),
                           KEEP_STRIDE)
        self.session = 1

    def at(self, m):
        return ctypes.addressof(self.keeps) + KEEP_FIRST + m * KEEP_STRIDE

    def accs(self, m):
        raw = ctypes.string_at(self.at(m), KEEP_STRIDE)
        hp, mp = struct.unpack_from('<Ih', raw, 0x08)
        return accs(hp, mp, struct.unpack_from('<4f', raw, 0x10))

    def set_member(self, m, level, a):
        ctypes.memmove(self.at(m), bytes(record_bytes(m, level, NO_JOB, NO_JOB, a)), KEEP_STRIDE)

    def publish(self, phase, world=1, gate=True):
        r = Record()
        r.head.epoch, r.head.flags, r.head.generation = self.session, GATE['WORLD'] if gate else 0, 1
        r.world_epoch, r.phase = world, PHASE[phase]
        self.d.ILCT_IxSessionPublish(ctypes.byref(r))


def growth_record(flags, members=None):
    g = Growth()
    g.header.magic, g.header.abi_version, g.header.record_type, g.header.size = ABI_MAGIC, 1, REC_GROWTH, ctypes.sizeof(g)
    g.flags = flags
    for i, m in (members or {}).items():
        g.members[i] = m
    return g


def member_of(h):
    m = Member()
    Dll.get().ILCT_GaExport(ctypes.byref(h), ctypes.byref(m))
    return m


@native_test
class TickTest(Base):
    def world(self, **kw):
        w = World(self, **kw)
        self.d.ILCT_GaSetAttached(1)
        self._keep.append(w)
        return w

    def events(self):
        d = self.d
        d.ILCT_LogReset()
        d.ILCT_LogCapture(1)
        d.ILCT_GaStep(0)
        d.ILCT_LogDrain()
        buf, lines = ctypes.create_string_buffer(16384), u32()
        n = d.ILCT_LogCaptured(buf, len(buf), ctypes.byref(lines))
        d.ILCT_LogReset()
        return [t[1:].decode().rstrip() for t in buf.raw[:n].split(b'\0') if t]

    def test_the_first_world_without_a_record_starts_everyone_at_their_level(self):
        w = self.world()
        w.publish('NO_WORLD', world=0, gate=False)
        self.d.ILCT_GaTick(1)
        self.assertEqual(self.status().known, 0, 'nothing before a world')
        w.publish('FIELD')
        self.d.ILCT_GaTick(1)
        s = self.status()
        self.assertEqual((s.known, s.awaiting, list(s.tracked_from), list(s.max)), (0x3F, 0, w.levels, w.levels))
        self.assertEqual(self.stats().fallbacks, 6)
        text = self.events()
        self.assertIn('Ivalice Legacy Co-op: job growth: Penelo level 25: no history in the save; levels from now on '
                      'are recorded', text)

    def test_a_loaded_record_is_checked_at_the_first_world(self):
        w = self.world()
        h = DecideTest.penelo()
        h.tracked_from, h.max = 10, 25
        for t in range(26, LEVELS):
            h.jobs[t][0] = h.jobs[t][1] = NO_JOB
        h.fp = native_accs(5, 25)
        bad = fresh_history(3, 20, native_accs(0, 19))
        w.publish('NO_WORLD', world=0, gate=False)
        self.assertEqual(self.d.ILCT_GaSet(ctypes.byref(growth_record(LOAD, {5: member_of(h), 0: member_of(bad)}))), 0)
        self.d.ILCT_GaTick(1)
        self.assertEqual(self.status().awaiting, 0x3F)
        w.publish('LOADING', world=2, gate=False)
        self.d.ILCT_GaTick(1)
        self.assertEqual(self.status().awaiting, 0x3F, 'still loading')
        w.publish('FIELD', world=2)
        self.d.ILCT_GaTick(1)
        s = self.status()
        self.assertEqual((s.known, s.awaiting, s.tracked_from[5], s.max[5], s.tracked_from[0]), (0x3F, 0, 10, 25, 20))
        self.assertEqual(jobs_of(self.history(5), 15), (KNIGHT, NO_JOB))
        c = self.stats()
        self.assertEqual((c.adopted, c.fallbacks, c.mismatches), (1, 5, 1))
        text = self.events()
        self.assertTrue(any('Penelo level 25: history loaded with the save (native to level 10)' in t for t in text))
        self.assertTrue(any("Vaan level 20: the save's history does not match the party record" in t for t in text))

    def test_a_record_that_arrives_in_a_world_waits_for_the_next_one(self):
        w = self.world()
        w.publish('FIELD', world=4)
        self.d.ILCT_GaTick(1)
        self.d.ILCT_GaSet(ctypes.byref(growth_record(LOAD)))
        self.d.ILCT_GaTick(1)
        self.assertEqual(self.status().awaiting, 0x3F, 'the image is not restored yet')
        w.publish('FIELD', world=5)
        self.d.ILCT_GaTick(1)
        self.assertEqual(self.status().awaiting, 0)

    def penelo_load(self, level=30, jobs=(KNIGHT, WHITE_MAGE)):
        """A save with Penelo at `level`: native to 10, then `jobs`."""
        h = fresh_history(10, level)
        for t in range(11, level + 1):
            h.jobs[t][0], h.jobs[t][1] = jobs
        h.fp = native_accs(5, level)
        return growth_record(LOAD, {5: member_of(h)})

    def late_load(self, w, load, world):
        w.publish('FIELD', world=world)
        self.d.ILCT_GaTick(1)
        self.assertEqual(self.d.ILCT_GaSet(ctypes.byref(load)), 0)
        self.d.ILCT_GaTick(1)

    def test_a_load_that_arrives_late_is_adopted_in_its_own_world(self):
        w = self.world(levels=[20, 21, 22, 23, 24, 30])
        self.late_load(w, self.penelo_load(), 4)
        h = self.history(5)
        self.assertEqual((h.known, h.tracked_from, h.max, jobs_of(h, 20)), (1, 10, 30, (KNIGHT, WHITE_MAGE)))
        self.assertEqual((self.status().known, self.status().awaiting), (0x20, 0x1F), 'the others wait as before')
        saved = Growth()
        self.assertEqual(self.d.ILCT_GaGet(ctypes.byref(saved)), 0)
        self.assertEqual((saved.members[5].valid, saved.members[5].tracked_from), (1, 10), 'a save now writes it back')
        tpl = ctypes.create_string_buffer(template_bytes(5), TEMPLATE_STRIDE)
        self._keep.append(tpl)
        self.replay_step(w, 5, tpl, live=True)
        self.d.ILCT_GaTick(1)
        for world in (5, 6):
            w.publish('FIELD', world=world)
            self.d.ILCT_GaTick(1)
            h = self.history(5)
            self.assertEqual((h.tracked_from, h.max, jobs_of(h, 20), jobs_of(h, 31)),
                             (10, 31, (KNIGHT, WHITE_MAGE), (NO_JOB, NO_JOB)), 'a level gained since then is kept')
        self.assertEqual((self.status().awaiting, self.stats().mismatches), (0, 0))

    def test_a_load_from_a_world_with_another_party_waits_for_its_own(self):
        w = self.world(levels=[20, 21, 22, 23, 24, 25])
        self.late_load(w, self.penelo_load(), 4)
        self.assertEqual((self.status().known, self.status().awaiting, self.stats().adopted), (0, 0x3F, 0))
        w.set_member(5, 30, native_accs(5, 30))
        w.publish('FIELD', world=5)
        self.d.ILCT_GaTick(1)
        h = self.history(5)
        self.assertEqual((h.tracked_from, h.max, jobs_of(h, 20)), (10, 30, (KNIGHT, WHITE_MAGE)))
        self.assertEqual(self.stats().adopted, 1)

    def test_a_match_in_the_world_being_left_never_reaches_another_party(self):
        # The old party equals the loaded record; the save's own party does not. `early`: its image is in before the
        # world changes; `level`: with a level the history covers.
        for early in (False, True):
            for level in (30, 25, 33):
                with self.subTest(early=early, level=level):
                    self.d.ILCT_GaReset()
                    w = self.world(levels=[20, 21, 22, 23, 24, 30])
                    self.late_load(w, self.penelo_load(), 4)
                    self.assertEqual(self.history(5).max, 30)
                    other = native_accs(5, level)
                    other.hp += 7
                    w.set_member(5, level, other)
                    if early:
                        for _ in range(3):
                            self.d.ILCT_GaTick(1)
                        self.assertEqual((self.status().known, self.status().awaiting), (0, 0x3F))
                    w.publish('FIELD', world=5)
                    self.d.ILCT_GaTick(1)
                    h = self.history(5)
                    self.assertEqual((h.tracked_from, h.max), (level, level), 'native: no recorded job is taken over')
                    self.assertEqual({jobs_of(h, t) for t in range(LEVELS)}, {(NO_JOB, NO_JOB)})

    def missed_level(self, w, m, levels=1, counted=True, hp=30):
        """Native level-ups with GA-01 and GA-02 left stock by the dispatcher."""
        a, t = w.accs(m), TEMPLATES[m]
        level = ctypes.string_at(w.at(m), KEEP_STRIDE)[0x1C2]
        st = list(a.stat)
        for _ in range(levels):
            st = [stat_step_ref(st[s], t['mod'][s]) for s in range(4)]
            if counted:
                self.d.ILCT_GaStockStep()
        w.set_member(m, level + levels, accs(a.hp + hp * levels, a.mp + 4 * levels, st))

    def test_a_level_missed_after_a_late_load_keeps_the_history(self):
        for levels in (1, 3):
            with self.subTest(levels=levels):
                self.d.ILCT_GaReset()
                w = self.world(levels=[20, 21, 22, 23, 24, 30])
                self.late_load(w, self.penelo_load(), 4)
                self.missed_level(w, 5, levels)
                for world in (4, 4, 5, 6):
                    w.publish('FIELD', world=world)
                    self.d.ILCT_GaTick(1)
                    h = self.history(5)
                    self.assertEqual((h.known, h.tracked_from, h.max, jobs_of(h, 20), jobs_of(h, 31)),
                                     (1, 10, 30 + levels, (KNIGHT, WHITE_MAGE), (NO_JOB, NO_JOB)), world)
                self.assertEqual((self.status().awaiting, self.stats().mismatches), (0, 0))

    def test_a_higher_level_is_another_party_unless_the_missed_steps_explain_it(self):
        cases = {'no step was missed': dict(counted=False), 'fewer HP': dict(hp=-1)}
        for name, how in cases.items():
            with self.subTest(name):
                self.d.ILCT_GaReset()
                w = self.world(levels=[20, 21, 22, 23, 24, 30])
                self.late_load(w, self.penelo_load(), 4)
                self.missed_level(w, 5, 3, **how)
                self.d.ILCT_GaTick(1)
                self.assertEqual((self.status().known, self.status().awaiting), (0, 0x3F))
        for name, steps, image in (('fewer missed steps than levels', 2, native_accs(5, 33)),
                                   ('other stats', 3, native_accs(4, 33))):
            with self.subTest(name):
                self.d.ILCT_GaReset()
                w = self.world(levels=[20, 21, 22, 23, 24, 30])
                self.late_load(w, self.penelo_load(), 4)
                for _ in range(steps):
                    self.d.ILCT_GaStockStep()
                image.hp += 1000
                w.set_member(5, 33, image)
                self.d.ILCT_GaTick(1)
                self.assertEqual((self.status().known, self.status().awaiting), (0, 0x3F))
                w.publish('FIELD', world=5)
                self.d.ILCT_GaTick(1)
                self.assertEqual((self.history(5).tracked_from, self.history(5).max), (33, 33))

    def test_the_saves_image_after_a_missed_level_ends_with_the_saves_history(self):
        w = self.world(levels=[20, 21, 22, 23, 24, 30])
        self.late_load(w, self.penelo_load(), 4)
        self.missed_level(w, 5)
        self.d.ILCT_GaTick(1)
        self.assertEqual(self.history(5).max, 31)
        w.set_member(5, 30, native_accs(5, 30))
        self.d.ILCT_GaTick(1)
        w.publish('FIELD', world=5)
        self.d.ILCT_GaTick(1)
        h = self.history(5)
        self.assertEqual((h.tracked_from, h.max, jobs_of(h, 30)), (10, 30, (KNIGHT, WHITE_MAGE)))

    def test_a_reload_of_the_party_in_play_ends_with_the_saves_history(self):
        w = self.world(levels=[20, 21, 22, 23, 24, 30])
        self.late_load(w, self.penelo_load(), 4)
        tpl = ctypes.create_string_buffer(template_bytes(5), TEMPLATE_STRIDE)
        self._keep.append(tpl)
        self.replay_step(w, 5, tpl, live=True)   # a level gained after the load was posted, then the image goes in
        w.set_member(5, 30, native_accs(5, 30))
        w.publish('FIELD', world=5)
        self.d.ILCT_GaTick(1)
        h = self.history(5)
        self.assertEqual((h.tracked_from, h.max, jobs_of(h, 30)), (10, 30, (KNIGHT, WHITE_MAGE)))
        self.assertEqual(self.status().awaiting, 0)

    def test_a_reset_forgets_an_early_match(self):
        w = self.world(levels=[20, 21, 22, 23, 24, 30])
        self.late_load(w, self.penelo_load(), 4)
        self.d.ILCT_GaSet(ctypes.byref(growth_record(RESET)))
        self.d.ILCT_GaTick(1)
        h = self.history(5)
        self.assertEqual((h.tracked_from, h.max), (30, 30))

    def test_a_load_whose_session_read_tears_is_busy_and_changes_nothing(self):
        d = self.d
        w = self.world()
        w.publish('FIELD', world=4)
        d.ILCT_GaTick(1)
        h = DecideTest.penelo()
        h.fp = native_accs(5, 30)
        load = growth_record(LOAD, {5: member_of(h)})
        d.ILCT_SlotHold(SLOT_SESSION, 1)
        try:
            self.assertEqual(d.ILCT_GaSet(ctypes.byref(load)), E_BUSY)
        finally:
            d.ILCT_SlotHold(SLOT_SESSION, 0)
        d.ILCT_GaTick(1)
        self.assertEqual((self.status().awaiting, self.stats().sets), (0, 0))
        self.assertEqual(d.ILCT_GaSet(ctypes.byref(load)), 0, 'the lock was given back')
        d.ILCT_GaTick(1)
        self.assertEqual(self.status().awaiting, 0x3F, 'not judged against the party of the world being left')
        w.set_member(5, 30, native_accs(5, 30))
        w.publish('FIELD', world=5)
        d.ILCT_GaTick(1)
        self.assertEqual((self.history(5).tracked_from, self.history(5).max), (10, 30))

    def test_a_reset_is_taken_although_its_session_read_tears(self):
        d = self.d
        w = self.world(levels=[20, 21, 22, 23, 24, 30])
        self.late_load(w, self.penelo_load(), 4)
        d.ILCT_SlotHold(SLOT_SESSION, 1)
        try:
            self.assertEqual(d.ILCT_GaSet(ctypes.byref(growth_record(RESET))), 0)
            d.ILCT_GaTick(1)
        finally:
            d.ILCT_SlotHold(SLOT_SESSION, 0)
        self.assertEqual((self.status().known, self.status().awaiting), (0, 0x3F), 'dropped at the next tick')
        d.ILCT_GaTick(1)
        self.assertEqual((self.history(5).tracked_from, self.history(5).max), (30, 30))

    def test_reset_drops_every_history(self):
        w = self.world()
        w.publish('FIELD')
        self.d.ILCT_GaTick(1)
        self.d.ILCT_GaSet(ctypes.byref(growth_record(RESET)))
        w.publish('NO_WORLD', world=1, gate=False)
        self.d.ILCT_GaTick(1)
        self.assertEqual((self.status().known, self.status().awaiting), (0, 0x3F))

    def test_a_changed_record_at_a_new_world_falls_back_and_an_unchanged_one_is_kept(self):
        w = self.world()
        w.publish('FIELD', world=1)
        self.d.ILCT_GaTick(1)
        h = self.history(2)
        h.jobs[22][0] = KNIGHT
        h.tracked_from = 21
        self.d.ILCT_GaSetHistory(2, h)
        w.set_member(3, 23, native_accs(3, 22))     # same level, other accumulators: another save
        w.publish('FIELD', world=2)
        self.d.ILCT_GaTick(1)
        self.assertEqual(self.history(2).tracked_from, 21, 'unchanged: kept across the zone change')
        self.assertEqual(self.history(3).tracked_from, 23)
        self.assertEqual(self.stats().mismatches, 1)
        self.assertTrue(any('Balthier level 23: the party record changed outside a level-up' in t for t in self.events()))

    def test_levels_gained_or_lost_outside_our_steps(self):
        w = self.world()
        w.publish('FIELD')
        self.d.ILCT_GaTick(1)
        w.set_member(1, 24, native_accs(1, 24))
        w.set_member(4, 12, native_accs(4, 12))
        self.d.ILCT_GaTick(1)
        h1, h4 = self.history(1), self.history(4)
        self.assertEqual((h1.tracked_from, h1.max, jobs_of(h1, 23)), (21, 24, (NO_JOB, NO_JOB)))
        self.assertEqual((h4.tracked_from, h4.max), (12, 12))
        self.assertEqual(accs_tuple(h1.fp), accs_tuple(native_accs(1, 24)))

    def test_not_attached_or_no_world_does_nothing(self):
        w = self.world()
        self.d.ILCT_GaSetAttached(0)
        w.publish('FIELD')
        self.d.ILCT_GaTick(1)
        self.assertEqual(self.status().known, 0)
        self.d.ILCT_GaSetAttached(1)
        w.publish('CUTSCENE', gate=False)
        self.d.ILCT_GaTick(1)
        self.assertEqual(self.status().known, 0)

    def test_get_leaves_out_members_whose_record_moved_and_the_round_trip(self):
        w = self.world()
        w.publish('FIELD')
        self.d.ILCT_GaTick(1)
        out = Growth()
        self.assertEqual(self.d.ILCT_GaGet(ctypes.byref(out)), 0)
        self.assertEqual(out.flags, ATTACHED | ON)
        self.assertEqual([out.members[m].valid for m in range(MEMBERS)], [1] * 6)
        self.assertEqual((out.members[5].max_level, out.members[5].fp_hp), (25, native_accs(5, 25).hp))
        w.set_member(0, 21, native_accs(0, 21))
        self.assertEqual(self.d.ILCT_GaGet(ctypes.byref(out)), 0)
        self.assertEqual(out.members[0].valid, 0, 'the keep record moved since the last tick')
        self.assertEqual(bytes(out.members[0]), bytes(Member()))

    def replay_step(self, w, m, tpl, live=False, skip=0):
        at = w.at(m)
        raw = bytearray(ctypes.string_at(at, KEEP_STRIDE))
        raw[0x1C2] += skip
        ctypes.memmove(at, bytes(raw), KEEP_STRIDE)
        regs = (u64 * 3)(at, ctypes.addressof(tpl), 1 if live else 0)
        self.d.ILCT_GaHandler(1, regs)
        a, t = w.accs(m), TEMPLATES[m]
        hp, mp = a.hp + 30, a.mp + 4
        st = [stat_step_ref(a.stat[s], t['mod'][s]) for s in range(4)]
        struct.pack_into('<Ih', raw, 0x08, hp, mp)
        struct.pack_into('<4f', raw, 0x10, *st)
        ctypes.memmove(at, bytes(raw), KEEP_STRIDE)
        self.d.ILCT_GaHandler(2, regs)
        raw = bytearray(ctypes.string_at(at, KEEP_STRIDE))
        raw[0x1C2] += 1
        ctypes.memmove(at, bytes(raw), KEEP_STRIDE)

    def broken_replay(self, seen):
        """Penelo rebuilt from level 1 to 30; steps outside `seen` run without the hooks."""
        w = self.world(levels=[20, 21, 22, 23, 24, 30])
        w.publish('FIELD', world=1)
        self.d.ILCT_GaTick(1)
        h = DecideTest.penelo()
        h.fp = native_accs(5, 30)
        self.d.ILCT_GaSetHistory(5, h)
        t = TEMPLATES[5]
        w.set_member(5, 0, accs(t['hp'], t['mp'], [f32(float(b)) for b in t['base']]))
        tpl = ctypes.create_string_buffer(template_bytes(5), TEMPLATE_STRIDE)
        self._keep.append(tpl)
        for lv in range(1, 31):
            if lv in seen:
                self.replay_step(w, 5, tpl)
            else:
                a = w.accs(5)
                w.set_member(5, lv, accs(a.hp + 30, a.mp + 4,
                                         [stat_step_ref(a.stat[s], t['mod'][s]) for s in range(4)]))
        self.d.ILCT_GaTick(1)
        return w

    def test_a_rebuild_with_a_missed_step_saves_and_loads_the_recorded_jobs(self):
        old = DecideTest.penelo()
        want = [jobs_of(old, t) for t in range(LEVELS)]
        for name, seen in (('middle', set(range(1, 31)) - {15}), ('first', set(range(2, 31))),
                           ('last', set(range(1, 28)))):
            with self.subTest(name):
                self.d.ILCT_GaReset()
                w = self.broken_replay(seen)
                got = self.history(5)
                self.assertEqual((got.tracked_from, got.max), (10, 30))
                self.assertEqual([jobs_of(got, t) for t in range(LEVELS)], want)
                self.assertEqual(accs_tuple(got.fp), accs_tuple(w.accs(5)))
                text = [x for x in self.events() if 'missed a step' in x]
                self.assertEqual(len(text), 1, text)
                saved = Growth()
                self.assertEqual(self.d.ILCT_GaGet(ctypes.byref(saved)), 0)
                self.d.ILCT_GaSet(ctypes.byref(growth_record(LOAD, {5: saved.members[5]})))
                w.publish('FIELD', world=2)
                self.d.ILCT_GaTick(1)
                self.assertEqual([jobs_of(self.history(5), t) for t in range(LEVELS)], want)

    def test_a_broken_replay_to_a_lower_level_is_not_another_save(self):
        w = self.world()
        w.publish('FIELD', world=1)
        self.d.ILCT_GaTick(1)
        h = DecideTest.penelo()
        h.fp = native_accs(5, 30)
        self.d.ILCT_GaSetHistory(5, h)
        t = TEMPLATES[5]
        w.set_member(5, 0, accs(t['hp'], t['mp'], [f32(float(b)) for b in t['base']]))
        tpl = ctypes.create_string_buffer(template_bytes(5), TEMPLATE_STRIDE)
        self._keep.append(tpl)
        self.replay_step(w, 5, tpl)
        self.replay_step(w, 5, tpl, skip=1)
        self.replay_step(w, 5, tpl)
        got = self.history(5)
        self.assertEqual((got.tracked_from, got.max, jobs_of(got, 15)), (10, 30, (KNIGHT, NO_JOB)))
        self.assertEqual(accs_tuple(got.fp), accs_tuple(w.accs(5)))
        text = self.events()
        self.assertTrue(any('Penelo level 30: a level rebuild missed a step; those levels grew natively, the recorded '
                            'jobs are kept' in x for x in text), text)
        w.publish('FIELD', world=2)
        self.d.ILCT_GaTick(1)
        self.assertEqual(self.stats().mismatches, 0, 'not taken for another save at the next map')
        self.assertEqual(self.history(5).tracked_from, 4)

    def test_a_live_step_right_after_a_replay_logs_its_end(self):
        w = self.world()
        w.publish('FIELD', world=1)
        self.d.ILCT_GaTick(1)
        h = DecideTest.penelo()
        h.fp = native_accs(5, 30)
        self.d.ILCT_GaSetHistory(5, h)
        t = TEMPLATES[5]
        w.set_member(5, 0, accs(t['hp'], t['mp'], [f32(float(b)) for b in t['base']]))
        tpl = ctypes.create_string_buffer(template_bytes(5), TEMPLATE_STRIDE)
        self._keep.append(tpl)
        for _ in range(3):
            self.replay_step(w, 5, tpl)
        self.replay_step(w, 5, tpl, live=True)
        got = self.history(5)
        self.assertEqual((got.replay, got.tracked_from, got.max), (0, 3, 4))
        text = self.events()
        self.assertTrue(any('Penelo rebuilt to level 3 (history to level 30, native to level 3)' in x for x in text),
                        text)

    def test_the_counters_are_logged_once_per_save_or_load(self):
        w = self.world()
        w.publish('FIELD')
        self.d.ILCT_GaTick(1)
        self.events()
        self.assertEqual([x for x in self.events() if 'job growth: steps' in x], [], 'quiet without a save or load')
        out = Growth()
        self.d.ILCT_GaGet(ctypes.byref(out))
        text = self.events()
        self.assertEqual(len([x for x in text if 'job growth: steps 0 graded 0' in x]), 1, text)
        self.assertEqual(len([x for x in text if 'job growth: no_snapshot 0 busy 0 template_differs 0 write_failed 0'
                              in x and x.endswith('sets 0 gets 1')]), 1, text)
        self.assertEqual([x for x in self.events() if 'job growth: steps' in x], [], 'once')

    def test_save_and_load_round_trip_of_the_record(self):
        w = self.world()
        w.publish('FIELD', world=1)
        self.d.ILCT_GaTick(1)
        h = self.history(5)
        for t in (22, 23, 24, 25):
            h.jobs[t][0], h.jobs[t][1] = KNIGHT, WHITE_MAGE
        h.tracked_from, h.c.hp, h.c.mp = 21, 311, 802
        self.d.ILCT_GaSetHistory(5, h)
        self.d.ILCT_GaTick(1)
        saved = Growth()
        self.assertEqual(self.d.ILCT_GaGet(ctypes.byref(saved)), 0)
        # The title, then the same save loaded: the record comes back through SET_GROWTH.
        self.d.ILCT_GaSet(ctypes.byref(growth_record(RESET)))
        w.publish('NO_WORLD', world=1, gate=False)
        self.d.ILCT_GaTick(1)
        load = growth_record(LOAD, {m: saved.members[m] for m in range(MEMBERS)})
        self.assertEqual(self.d.ILCT_GaSet(ctypes.byref(load)), 0)
        w.publish('FIELD', world=2)
        self.d.ILCT_GaTick(1)
        back = self.history(5)
        self.assertEqual((back.tracked_from, back.max, back.c.hp, back.c.mp, jobs_of(back, 23)),
                         (21, 25, 311, 802, (KNIGHT, WHITE_MAGE)))
        self.assertEqual(self.stats().adopted, 6)

    def test_a_visit_to_a_hosts_world_leaves_the_history_alone(self):
        w = self.world()
        self.addCleanup(self.d.ILCT_VisitAway, 0)
        w.publish('FIELD', world=1)
        self.d.ILCT_GaTick(1)
        h = self.history(5)
        h.jobs[25][0], h.jobs[25][1] = KNIGHT, WHITE_MAGE
        h.tracked_from, h.c.hp = 24, 311
        self.d.ILCT_GaSetHistory(5, h)
        self.d.ILCT_GaTick(1)
        own = [ctypes.string_at(w.at(m), KEEP_STRIDE) for m in range(MEMBERS)]
        before = [bytes(self.history(m)) for m in range(MEMBERS)]
        self.d.ILCT_VisitAway(1)
        for m in range(MEMBERS):
            w.set_member(m, 40 + m, native_accs(m, 40 + m))
        w.publish('FIELD', world=2)
        self.d.ILCT_GaTick(1)
        tpl = ctypes.create_string_buffer(template_bytes(5), TEMPLATE_STRIDE)
        self._keep.append(tpl)
        self.replay_step(w, 5, tpl, live=True)
        self.d.ILCT_GaTick(1)
        for m in range(MEMBERS):
            ctypes.memmove(w.at(m), own[m], KEEP_STRIDE)
        w.publish('FIELD', world=3)
        self.d.ILCT_VisitAway(0)
        self.d.ILCT_GaTick(1)
        self.assertEqual([bytes(self.history(m)) for m in range(MEMBERS)], before)
        self.assertEqual((self.stats().mismatches, self.stats().steps), (0, 0))


# ---- the bridge ops --------------------------------------------------------------------------------------------
@native_test
class BridgeOpTest(Base):
    def call_set(self, g, size=None):
        raw = bytes(g)
        buf = ctypes.create_string_buffer(raw, len(raw))
        out = ctypes.create_string_buffer(64)
        return self.d.ILC_Bridge(OP_SET_GROWTH, ctypes.addressof(buf), size or len(raw), ctypes.addressof(out), 64)

    def test_get_and_set_through_the_bridge(self):
        out = Growth()
        r = self.d.ILC_Bridge(OP_GET_GROWTH, None, 0, ctypes.addressof(out), ctypes.sizeof(out))
        self.assertEqual(r, ctypes.sizeof(Growth))
        self.assertEqual((out.header.magic, out.header.record_type, out.header.size), (ABI_MAGIC, REC_GROWTH, 1416))
        small = ctypes.create_string_buffer(64)
        self.assertEqual(self.d.ILC_Bridge(OP_GET_GROWTH, None, 0, ctypes.addressof(small), 64), -6, 'OUT_TOO_SMALL')
        self.assertEqual(self.call_set(growth_record(RESET)), 0)
        self.assertEqual(self.call_set(growth_record(LOAD)), 0)
        self.assertEqual(self.stats().sets, 2)

    def test_set_refuses_malformed_records(self):
        h = DecideTest.penelo()
        h.fp = native_accs(5, 30)
        good = member_of(h)
        self.assertEqual(self.call_set(growth_record(LOAD, {5: good})), 0)
        self.assertEqual(self.call_set(growth_record(RESET | LOAD)), -11, 'one mode')
        self.assertEqual(self.call_set(growth_record(0)), -11)
        self.assertEqual(self.call_set(growth_record(LOAD | ATTACHED)), -10, 'out-only flags')
        self.assertEqual(self.call_set(growth_record(RESET, {5: good})), -10, 'RESET carries no member')
        for fn, code in ((lambda m: setattr(m, 'fp_level', 29), -11), (lambda m: setattr(m, 'tracked_from', 31), -11),
                         (lambda m: setattr(m, 'carry_mp', 1000), -10), (lambda m: m.jobs.__setitem__(30, 12), -10),
                         (lambda m: m.jobs.__setitem__(2 * 40, KNIGHT), -10), (lambda m: setattr(m, 'valid', 2), -10)):
            m = Member.from_buffer_copy(good)
            fn(m)
            self.assertEqual(self.call_set(growth_record(LOAD, {5: m})), code)
        absent = Member()
        absent.carry_hp = 1
        self.assertEqual(self.call_set(growth_record(LOAD, {1: absent})), -10, 'an absent member is all zero')
        self.assertEqual(self.call_set(growth_record(LOAD), size=1415), -8)
        self.assertEqual(self.stats().sets, 1)


# ---- the real level-up loop's bytes ----------------------------------------------------------------------------
_k32 = ctypes.WinDLL('kernel32', use_last_error=True) if os.name == 'nt' else None
if _k32 is not None:
    _k32.VirtualAlloc.argtypes = [ctypes.c_void_p, ctypes.c_size_t, ctypes.c_uint32, ctypes.c_uint32]
    _k32.VirtualAlloc.restype = ctypes.c_void_p
SHARED_SIZE = 0x10000
LOOP, PRE, POST = 0x30C650, 0x30C723, 0x30C7A7
TEMPLATE_HDR_PTR, SEC9_HDR_PTR, TABLE_BIAS = 0x2EBF130, 0x2EBF108, 0x1F83530
STUB_ZERO = (0x31B860, 0x30FED0, 0x46A690)   # the battle chr lookup, the refresh, the level-up notice
RAND = 0x379CD0
ROW_STRIDE, SEC9_STRIDE = 0x60, 8


def load_image(uc, exe: Path):
    b = exe.read_bytes()
    p = struct.unpack_from('<I', b, 60)[0]
    count, opt = struct.unpack_from('<H', b, p + 6)[0], struct.unpack_from('<H', b, p + 20)[0]
    uc.mem_map(IMAGE_VA, IMAGE_SIZE)
    uc.mem_write(IMAGE_VA, b[:0x1000])
    for i in range(count):
        s = p + 24 + opt + 40 * i
        vsize, rva, rsize, off = struct.unpack_from('<4I', b, s + 8)
        uc.mem_write(IMAGE_VA + rva, b[off:off + min(rsize, max(vsize, rsize))])


@needs(GAME and unicorn is not None, 'requires IVALICE_LEGACY_GAME (exe read-only) and unicorn')
@native_test
class LoopTest(Base):
    """0x30C650 runs from entry to return on the real bytes (0x2F9A60, 0x2F9B20, 0x2F9BD0 included, rand stubbed);
    at 0x30C723 and 0x30C7A7 the real GA-01/GA-02 handlers run on the same memory."""

    @classmethod
    def setUpClass(cls):
        super().setUpClass()
        cls.shared = None
        for want in (0x10000000, 0x20000000, 0x30000000, 0x40000000, 0x50000000, 0x60000000):
            got = _k32.VirtualAlloc(want, SHARED_SIZE, 0x3000, 0x04)
            if got == want:
                cls.shared = got
                break
        if cls.shared is None:
            raise unittest.SkipTest('no free low address for the shared emulator memory')
        uc = cls.uc = unicorn.Uc(unicorn.UC_ARCH_X86, unicorn.UC_MODE_64)
        load_image(uc, Path(GAME) / 'x64' / 'FFXII_TZA.exe')
        uc.mem_map_ptr(cls.shared, SHARED_SIZE, unicorn.UC_PROT_ALL, cls.shared)
        cls.keep, cls.hdr16, cls.hdr9 = cls.shared + 0x1000, cls.shared + 0x2000, cls.shared + 0x2100
        cls.rows16, cls.rows9, cls.top = cls.shared + 0x3000, cls.shared + 0x4000, cls.shared + 0xF000
        cls.hooks_on = True
        cls.trace = []
        cls.rolls = []
        uc.hook_add(unicorn.UC_HOOK_CODE, cls._on_code, begin=IMAGE_VA, end=IMAGE_VA + IMAGE_SIZE)

    @classmethod
    def _ret(cls, uc, value):
        rsp = uc.reg_read(X.UC_X86_REG_RSP)
        uc.reg_write(X.UC_X86_REG_RAX, value)
        uc.reg_write(X.UC_X86_REG_RIP, struct.unpack('<Q', bytes(uc.mem_read(rsp, 8)))[0])
        uc.reg_write(X.UC_X86_REG_RSP, rsp + 8)

    @classmethod
    def _on_code(cls, uc, address, size, user):
        if address in STUB_ZERO:
            cls._ret(uc, 0)
        elif address == RAND:
            cls._ret(uc, cls.rolls.pop(0) if cls.rolls else 0x1234567)
        elif address in (PRE, POST):
            regs = (u64 * 3)(uc.reg_read(X.UC_X86_REG_RDI), uc.reg_read(X.UC_X86_REG_RBP),
                             uc.reg_read(X.UC_X86_REG_R13))
            if address == POST:
                cls.trace.append(bytes(uc.mem_read(regs[0], KEEP_STRIDE)))
            if cls.hooks_on:
                Dll.get().ILCT_GaHandler(1 if address == PRE else 2, regs)

    def setUp(self):
        super().setUp()
        self.d.ILCT_GaSetAttached(1)

    def prepare(self, member, level, jobs, a=None, kind=0, rolls=()):
        ctypes.memset(self.shared, 0, SHARED_SIZE)
        rec = record_bytes(member, level, *jobs, a or native_accs(min(member, 5), level), kind)
        ctypes.memmove(self.keep, bytes(rec), KEEP_STRIDE)
        for m in range(0x30):
            row = bytearray(template_bytes(min(m, 5))) + bytes(ROW_STRIDE - TEMPLATE_STRIDE)
            ctypes.memmove(self.rows16 + m * ROW_STRIDE, bytes(row), ROW_STRIDE)
        for L in range(100):
            ctypes.memmove(self.rows9 + L * SEC9_STRIDE, bytes([10 + L * 2, 3 + L // 8]) + bytes(SEC9_STRIDE - 2),
                           SEC9_STRIDE)
        struct.pack_into('<HHI', (ctypes.c_char * 8).from_address(self.hdr16 + 8), 0, ROW_STRIDE, 0, self.rows16)
        struct.pack_into('<HHI', (ctypes.c_char * 8).from_address(self.hdr9 + 8), 0, SEC9_STRIDE, 0, self.rows9)
        self.uc.mem_write(TEMPLATE_HDR_PTR, struct.pack('<Q', self.hdr16))
        self.uc.mem_write(SEC9_HDR_PTR, struct.pack('<Q', self.hdr9))
        self.uc.mem_write(TABLE_BIAS, struct.pack('<Q', 0))
        type(self).rolls = list(rolls)
        type(self).trace = []

    def run_loop(self, target, flags, hooks=True):
        uc = self.uc
        type(self).hooks_on = hooks
        rsp = self.top - 8
        uc.mem_write(rsp, struct.pack('<Q', 0xDEAD0000))
        for reg in (X.UC_X86_REG_RAX, X.UC_X86_REG_RBX, X.UC_X86_REG_RBP, X.UC_X86_REG_RSI, X.UC_X86_REG_RDI,
                    X.UC_X86_REG_R9, X.UC_X86_REG_R10, X.UC_X86_REG_R11, X.UC_X86_REG_R12, X.UC_X86_REG_R13,
                    X.UC_X86_REG_R14, X.UC_X86_REG_R15):
            uc.reg_write(reg, 0)
        uc.reg_write(X.UC_X86_REG_RSP, rsp)
        uc.reg_write(X.UC_X86_REG_RCX, self.keep)
        uc.reg_write(X.UC_X86_REG_RDX, target)
        uc.reg_write(X.UC_X86_REG_R8, flags)
        uc.emu_start(LOOP, 0xDEAD0000, count=400000)
        self.assertEqual(uc.reg_read(X.UC_X86_REG_RIP), 0xDEAD0000)
        return ctypes.string_at(self.keep, KEEP_STRIDE)

    def native_run(self, member, level, jobs, target, flags, a=None, rolls=()):
        """The stock loop's per-step accumulators (before, after) as the same rolls give them."""
        self.prepare(member, level, jobs, a, rolls=rolls)
        start = ctypes.string_at(self.keep, KEEP_STRIDE)
        end = self.run_loop(target, flags, hooks=False)
        steps, before = [], start
        for after in self.trace:
            steps.append((Keep.accs_of(before), Keep.accs_of(after)))
            before = after
        return end, steps

    def expected(self, member, steps, rows, carry=(0, 0)):
        cur = None
        for (old, stepped), row in zip(steps, rows):
            if cur is not None:
                delta = (stepped.hp - old.hp, stepped.mp - old.mp)
                stepped = accs(cur.hp + delta[0], cur.mp + delta[1],
                               [stat_step_ref(cur.stat[s], TEMPLATES[member]['mod'][s]) for s in range(4)])
                old = cur
            want, carry = self.grade_ref(member, row, old, stepped, carry)
            cur = accs(want[0], want[1], [from_bits(b) for b in want[2]])
        return accs_tuple(cur), carry

    def test_the_loop_reaches_both_sites_with_the_registers_ga_reads(self):
        self.prepare(0, 40, (KNIGHT, NO_JOB))
        seen = []

        def spy(uc, address, size, user):
            if address in (PRE, POST):
                seen.append((address, uc.reg_read(X.UC_X86_REG_RDI), uc.reg_read(X.UC_X86_REG_RBP),
                             uc.reg_read(X.UC_X86_REG_R13)))
        h = self.uc.hook_add(unicorn.UC_HOOK_CODE, spy, begin=PRE, end=POST)
        try:
            self.run_loop(42, 0, hooks=False)
            row = self.rows16
            self.assertEqual(seen, [(PRE, self.keep, row, 1), (POST, self.keep, row, 1)] * 2)
            seen.clear()
            self.prepare(0, 0, (NO_JOB, NO_JOB))
            self.run_loop(2, 2, hooks=False)
            self.assertEqual([s[3] for s in seen], [0] * 4, 'init (flags 2) replays with r13d = 0')
        finally:
            self.uc.hook_del(h)

    def test_off_and_a_native_equal_table_run_bit_for_bit_like_stock(self):
        rolls = [17, 3, 99, 41, 5, 64, 12, 7] * 4
        stock, _ = self.native_run(4, 60, (KNIGHT, WHITE_MAGE), 66, 0, rolls=rolls)
        self.d.ILCT_GaSetSetting(0)
        self.prepare(4, 60, (KNIGHT, WHITE_MAGE), rolls=rolls)
        self.assertEqual(self.run_loop(66, 0), stock)
        self.d.ILCT_GaSetSetting(1)
        self.d.ILCT_GaSetTable(self.native_table())
        self.prepare(4, 60, (KNIGHT, WHITE_MAGE), rolls=rolls)
        self.assertEqual(self.run_loop(66, 0), stock)
        self.assertEqual(self.stats().graded, 6)

    def test_live_level_ups_through_the_real_bytes(self):
        rolls = [9, 77, 31, 2, 58, 13] * 8
        for member, level, jobs, target in ((0, 40, (KNIGHT, NO_JOB), 45), (5, 12, (LANCER, NO_JOB), 20),
                                            (2, 70, (LANCER, BLACK_MAGE), 74), (3, 97, (WHITE_MAGE, NO_JOB), 99)):
            self.d.ILCT_GaReset()
            self.d.ILCT_GaSetAttached(1)
            self.d.ILCT_GaSetHistory(member, fresh_history(level, level, native_accs(member, level)))
            stock, steps = self.native_run(member, level, jobs, target, 1, rolls=rolls)
            self.assertEqual(len(steps), target - level)
            want, carry = self.expected(member, steps, [row_of(*jobs)] * len(steps))
            self.prepare(member, level, jobs, rolls=rolls)
            end = self.run_loop(target, 1)
            self.assertEqual(end[0x1C2], target)
            self.assertEqual(accs_tuple(Keep.accs_of(end)), want, (member, jobs))
            h = self.history(member)
            self.assertEqual((h.max, jobs_of(h, target), (h.c.hp, h.c.mp)), (target, jobs, carry))
            self.assertEqual(end[0x20:0x1C2], stock[0x20:0x1C2], 'nothing else in the record moved')

    def test_level_99_espers_and_other_kinds_run_stock(self):
        for member, level, kind, target in ((0, 99, 0, 99), (0x1B, 30, 0, 40), (1, 30, 1, 40)):
            self.prepare(member, level, (KNIGHT, NO_JOB), kind=kind)
            stock = self.run_loop(target, 0, hooks=False)
            self.prepare(member, level, (KNIGHT, NO_JOB), kind=kind)
            self.assertEqual(self.run_loop(target, 0), stock, member)
            self.assertEqual(stock[0x1C2], max(level, target), 'the loop still levels them')
        self.assertEqual(self.stats().graded, 0)
        self.assertEqual(self.stats().not_main, 10 * 2 + 10, 'the Esper at both sites, kind 1 at GA-02 only')
        self.assertEqual(self.stats().steps, 0)

    def test_penelos_init_replay_follows_the_record_then_the_jobs_held(self):
        """Native to 10, Knight 11..20, Knight + White Mage 21..30; she rejoins at 34 holding Black Mage."""
        h = DecideTest.penelo()
        h.fp = native_accs(5, 30)
        rolls = [21, 8, 63, 40, 11, 95, 3, 57] * 20
        zero = accs(TEMPLATES[5]['hp'], TEMPLATES[5]['mp'], [f32(float(b)) for b in TEMPLATES[5]['base']])
        for on, tail in ((1, [BLACK_MAGE] * 4), (0, [-1] * 4)):
            self.d.ILCT_GaReset()
            self.d.ILCT_GaSetAttached(1)
            self.d.ILCT_GaSetSetting(on)
            self.d.ILCT_GaSetHistory(5, h)
            _, steps = self.native_run(5, 0, (BLACK_MAGE, NO_JOB), 34, 2, a=zero, rolls=rolls)
            rows = [-1] * 10 + [KNIGHT] * 10 + [pair_row(KNIGHT, WHITE_MAGE)] * 10 + tail
            want, _ = self.expected(5, steps, rows)
            self.prepare(5, 0, (BLACK_MAGE, NO_JOB), a=zero, rolls=rolls)
            end = self.run_loop(34, 2)
            self.assertEqual(accs_tuple(Keep.accs_of(end)), want, on)
            got = self.history(5)
            self.assertEqual((got.max, got.replay, jobs_of(got, 15), jobs_of(got, 25), jobs_of(got, 32)),
                             (34, 1, (KNIGHT, NO_JOB), (KNIGHT, WHITE_MAGE),
                              (BLACK_MAGE, NO_JOB) if on else (NO_JOB, NO_JOB)))
            self.assertEqual(self.stats().recorded, 20)


def _accs_of(raw):
    hp, mp = struct.unpack_from('<Ih', raw, 0x08)
    return accs(hp, mp, struct.unpack_from('<4f', raw, 0x10))


Keep.accs_of = staticmethod(_accs_of)


# ---- the Lua side ----------------------------------------------------------------------------------------------
@needs(LuaRuntime is not None, 'requires lupa')
class LuaGrowthTest(unittest.TestCase):
    def setUp(self):
        self.lua = LuaRuntime(unpack_returned_tuples=True)
        self.load = self.lua.eval('function(src, name) return assert(load(src, "@" .. name, "t", _ENV))() end')
        schema = self.load((LUA_COOP / 'schema_data.lua').read_text(encoding='utf-8'), 'schema_data')
        self.C = self.load((LUA_COOP / 'codec.lua').read_text(encoding='utf-8'), 'codec').new(schema)
        self.mod = self.load((LUA_COOP / 'growth.lua').read_text(encoding='utf-8'), 'growth')
        self.lua.globals().C, self.lua.globals().G = self.C, self.mod

    def member_bytes(self, tracked, top, runs):
        jobs = bytearray([NO_JOB] * 200)
        for t in range(tracked + 1, top + 1):
            a, b = runs(t)
            jobs[2 * t], jobs[2 * t + 1] = a, b
        return bytes(jobs)

    def test_the_saved_shape_round_trips_to_the_wire_record(self):
        L = self.lua
        jobs = self.member_bytes(10, 30, lambda t: (KNIGHT, NO_JOB) if t <= 20 else
                                 (NO_JOB, NO_JOB) if t <= 22 else (KNIGHT, WHITE_MAGE))
        L.globals().jobs = jobs
        out = L.execute('''
          local m = {valid = 1, tracked_from = 10, max_level = 30, fp_level = 30, carry_hp = 5, carry_mp = 999,
                     fp_hp = 4000000000, fp_mp = 65535, fp_stat = {1, 2, 3, 0x42C7FFFF}, jobs = jobs}
          local j = G.to_json(m)
          local back = assert(G.from_json(j))
          local rec = {header = C.header('GROWTH', C.size('ilc_growth'), 0), flags = 2, members = {[6] = back}}
          local enc = C.encode('ilc_growth', rec)
          return j.runs, back.jobs == jobs, #enc, C.range_errors('ilc_growth', rec, '', {})
        ''')
        runs, same, size, errs = out
        self.assertEqual([tuple(runs[k][i] for i in range(1, 5)) for k in range(1, len(runs) + 1)],
                         [(11, KNIGHT, NO_JOB, 1), (21, NO_JOB, NO_JOB, 0), (23, KNIGHT, WHITE_MAGE, 1)])
        self.assertTrue(same)
        self.assertEqual(size, 1416)
        self.assertEqual(len(errs), 0)

    def test_from_json_refuses_what_is_not_a_history(self):
        L = self.lua
        cases = L.execute('''
          local function base()
            return {fp = {level = 30, hp = 100, mp = 20, stat = {1, 2, 3, 4}}, tracked_from = 10, max = 30,
                    carry = {hp = 0, mp = 0}, runs = {{11, 4, 255, 1}, {21, 4, 0, 1}}}
          end
          local out = {}
          local function try(name, fn) local j = base(); fn(j); local r, why = G.from_json(j); out[name] = r == nil end
          try('ok', function() end)
          try('order', function(j) j.runs[2][1] = 9 end)
          try('first', function(j) j.runs[1][1] = 12 end)
          try('job', function(j) j.runs[1][2] = 12 end)
          try('twice', function(j) j.runs[2][3] = 4 end)
          try('levels', function(j) j.fp.level = 29 end)
          try('tracked', function(j) j.tracked_from = 31 end)
          try('carry', function(j) j.carry.mp = 1000 end)
          try('float', function(j) j.fp.stat[2] = 1.5 end)
          try('past max', function(j) j.runs[3] = {31, 4, 255, 1} end)
          try('shape', function(j) j.runs = 'x' end)
          try('no runs', function(j) j.runs = nil end)
          try('empty at max', function(j) j.tracked_from = 30; j.runs = {} end)
          try('null at max', function(j) j.tracked_from = 30; j.runs = nil end)
          try('object at max', function(j) j.tracked_from = 30; j.runs = 'null' end)
          return out
        ''')
        self.assertFalse(cases['ok'])
        for k in ('order', 'first', 'job', 'twice', 'levels', 'tracked', 'carry', 'float', 'past max', 'shape',
                  'no runs'):
            self.assertTrue(cases[k], k)
        for k in ('empty at max', 'null at max', 'object at max'):
            self.assertFalse(cases[k], f'{k}: a history with no tracked levels is readable')

    def test_handlers_reset_and_the_retry_queue(self):
        L = self.lua
        r = L.execute('''
          local sent, ready, timers, logs, attached = {}, false, {}, {}, false
          local bridge = {
            is_ready = function() return ready end,
            set_growth = function(rec) sent[#sent + 1] = {flags = rec.flags, n = rec.members[6] and 1 or 0} return {} end,
            get_growth = function()
              local m = {valid = 1, tracked_from = 3, max_level = 4, fp_level = 4, carry_hp = 0, carry_mp = 0,
                         fp_hp = 9, fp_mp = 8, fp_stat = {1, 2, 3, 4}, jobs = string.rep('\\255', 8) .. '\\4\\255' ..
                         string.rep('\\255', 190)}
              return {flags = attached and 12 or 8,
                      members = {{valid = 0}, {valid = 0}, {valid = 0}, {valid = 0}, {valid = 0}, m}}
            end}
          local g = G.create({bridge = bridge, codec = C, after = function(ms, fn) timers[#timers + 1] = fn end,
                              log = function(t) logs[#logs + 1] = t end})
          local handlers = {}
          local ev = {registerSaveHandler = function(n, f) handlers.save = {n, f} return true end,
                      registerLoadHandler = function(n, f) handlers.load = {n, f} return true end,
                      registerEventSync = function(n, f) handlers[n] = f return true end,
                      registerEventAsync = function(n, f) handlers[n] = f return true end}
          local ok = g.register(ev)
          local saved_not_ready = handlers.save[2]()
          handlers.onMapJump(12)
          local queued = #sent
          ready = true
          timers[#timers]()
          local saved_unhooked = handlers.save[2]()
          attached = true
          local saved = handlers.save[2]()
          handlers.load[2]('x/LEGCY_000', saved)
          handlers.load[2]('x/LEGCY_001', nil)
          handlers.onMapJump(40)
          return ok, handlers.save[1], saved_not_ready, queued, sent, saved, logs, saved_unhooked
        ''')
        ok, name, not_ready, queued, sent, saved, logs, unhooked = r
        self.assertIsNone(unhooked, 'GA-01/GA-02 not hooked: the sidecar on disk is kept')
        self.assertTrue(ok)
        self.assertEqual(name, 'IvaliceLegacyGrowth')
        self.assertIsNone(not_ready, 'no answer while the module is not ready: the loader writes nothing')
        self.assertEqual(queued, 0)
        self.assertEqual([(sent[k].flags, sent[k].n) for k in range(1, len(sent) + 1)],
                         [(RESET, 0), (LOAD, 1), (LOAD, 0)], 'reset at the title, then each load; map 40 is not a reset')
        self.assertEqual(saved.schema, 1)
        self.assertEqual(saved.members.Penelo.max, 4)
        self.assertIsNone(saved.members.Vaan)
        self.assertEqual(len(logs), 0)

    GROWTH_ENV = '''
      local env = {sent = {}, timers = {}, logs = {}, fail = {}, valid = 0}
      local function entry()
        return {fp = {level = 4, hp = 9, mp = 8, stat = {1, 2, 3, 4}}, tracked_from = 3, max = 4,
                carry = {hp = 0, mp = 0}, runs = {{4, 4, 255, 1}}}
      end
      env.entry = entry
      env.bridge = {
        is_ready = function() return true end,
        set_growth = function(rec)
          local f = table.remove(env.fail, 1)
          if f then return nil, tostring(f), f end
          env.sent[#env.sent + 1] = {flags = rec.flags, n = rec.members[6] and 1 or 0}
          return {}
        end,
        get_growth = function()
          local m = {valid = env.valid, tracked_from = 4, max_level = 5, fp_level = 5, carry_hp = 0, carry_mp = 0,
                     fp_hp = 9, fp_mp = 8, fp_stat = {1, 2, 3, 4}, jobs = string.rep('\\255', 10) .. '\\4\\255' ..
                     string.rep('\\255', 188)}
          return {flags = 12, members = {{valid = 0}, {valid = 0}, {valid = 0}, {valid = 0}, {valid = 0}, m}}
        end}
      env.g = G.create({bridge = env.bridge, codec = C, after = function(ms, fn) env.timers[#env.timers + 1] = fn end,
                        log = function(t) env.logs[#env.logs + 1] = t end})
      env.load = function() env.g.on_load('x/LEGCY_000', {schema = 1, members = {Penelo = entry()}}) end
      env.run = function() local fn = table.remove(env.timers, 1); if fn then fn() end end
      return env
    '''

    def test_an_error_that_may_pass_keeps_the_history_and_tries_again(self):
        E = self.C.enums.error
        for code in ('refused', 'write failed', 'bad reply length', 'read failed', E.FAULT, E.NOT_READY, E.BUSY,
                     E.NOT_AVAILABLE):
            with self.subTest(code=code):
                env = self.lua.execute(self.GROWTH_ENV)
                env.fail[1] = code
                env.load()
                self.assertEqual(len(env.sent), 0)
                self.assertTrue(env.g.pending())
                env.run()
                self.assertEqual([(env.sent[1].flags, env.sent[1].n)], [(LOAD, 1)], 'the retry carries the history')
                self.assertEqual((env.g.refused, len(env.logs)), (0, 0))

    def test_an_error_that_judges_the_record_drops_the_history(self):
        E = self.C.enums.error
        for code in (E.BAD_FIELD, E.BAD_LENGTH, E.BAD_TYPE, E.BAD_HEADER, E.ABI_MISMATCH, E.CONFLICT):
            with self.subTest(code=code):
                env = self.lua.execute(self.GROWTH_ENV)
                env.fail[1] = code
                env.load()
                env.run()
                self.assertEqual([(env.sent[1].flags, env.sent[1].n)], [(LOAD, 0)])
                self.assertEqual((env.g.refused, len(env.logs)), (1, 1))
                self.assertIsNone(env.g.on_save().members.Penelo, 'a refused history is not written back')

    def test_a_save_before_the_module_answers_writes_the_loaded_history_back(self):
        env = self.lua.execute(self.GROWTH_ENV)
        env.fail[1] = self.C.enums.error.BUSY
        env.load()
        self.assertTrue(env.g.pending())
        early = env.g.on_save()
        self.assertEqual(early.members.Penelo.max, 4, 'the loaded entry, not an empty history')
        self.assertIsNone(early.members.Vaan)
        env.run()
        self.assertFalse(env.g.pending())
        self.assertEqual(env.g.on_save().members.Penelo.max, 4, 'sent but not yet adopted: still the loaded entry')
        env.valid = 1
        self.assertEqual(env.g.on_save().members.Penelo.max, 5, "the module's own record wins once it has one")
        env.valid = 0
        self.assertIsNone(env.g.on_save().members.Penelo, 'the loaded entry is not brought back afterwards')

    def test_a_reset_or_another_load_forgets_the_loaded_history(self):
        env = self.lua.execute(self.GROWTH_ENV)
        env.load()
        env.g.reset()
        self.assertIsNone(env.g.on_save().members.Penelo)
        env.load()
        env.g.on_load('x/LEGCY_001', None)
        self.assertIsNone(env.g.on_save().members.Penelo)

    def test_the_retries_run_out_without_losing_the_loaded_history(self):
        env = self.lua.execute(self.GROWTH_ENV)
        for k in range(1, self.mod.RETRIES + 1):
            env.fail[k] = 'refused'
        env.load()
        for _ in range(self.mod.RETRIES):
            env.run()
        self.assertFalse(env.g.pending())
        self.assertEqual(len(env.sent), 0)
        self.assertEqual(env.g.on_save().members.Penelo.max, 4)


class EnvironmentTest(unittest.TestCase):
    @needs(REQUIRE, 'the pre-kit gate (ILC_REQUIRE_GAME_TESTS=1) is off')
    def test_the_pre_kit_inputs_are_present(self):
        for name, value in (('IVALICE_LEGACY_GAME', GAME), ('ILC_GROWTH_GRADES', GRADES),
                            ('ILC_GROWTH_NATIVE', NATIVE_SERIES)):
            self.assertTrue(value and Path(value).exists(), f'{name} is not set or does not exist')
        self.assertTrue((Path(GAME) / 'x64' / 'FFXII_TZA.exe').is_file())
        self.assertIsNotNone(unicorn, 'unicorn')
        self.assertIsNotNone(LuaRuntime, 'lupa')


# ---- static ----------------------------------------------------------------------------------------------------
class StaticTest(unittest.TestCase):
    def rows(self):
        doc = json.loads(LEGACY_SITES.read_text(encoding='utf-8'))
        return [s for s in doc['sites'] if s['id'].startswith('GA-')]

    def test_the_rows(self):
        rows = self.rows()
        by = {r['id']: r for r in rows}
        self.assertEqual([r['id'] for r in rows], ['GA-01', 'GA-02', *[f'GA-V{k}' for k in range(1, 7)]])
        self.assertEqual((by['GA-01']['va'], by['GA-01']['length'], by['GA-01']['expected']),
                         ('0x30c723', 7, '0f b6 8f c2 01 00 00'))
        self.assertEqual((by['GA-02']['va'], by['GA-02']['length'], by['GA-02']['expected']),
                         ('0x30c7a7', 7, '0f b6 87 c2 01 00 00'))
        self.assertTrue(all(r['signature']['hits_in_text'] == 1 for r in rows))
        self.assertTrue(all(r['length'] <= 128 for r in rows), "the patch engine's check buffer")
        self.assertEqual(int(by['GA-V2']['va'], 16) + by['GA-V2']['length'], 0x30C723, 'GA-V2 ends where GA-01 starts')
        self.assertEqual(int(by['GA-V3']['va'], 16), 0x30C72A, 'GA-V3 starts where GA-01 ends')
        self.assertEqual(int(by['GA-V3']['va'], 16) + by['GA-V3']['length'], 0x30C7A7, 'and ends at GA-02')
        self.assertEqual(int(by['GA-V4']['va'], 16), 0x30C7AE, 'GA-V4 starts where GA-02 ends')
        self.assertIn('41 b8 02 00 00 00', by['GA-V6']['expected'], 'the flags = 2 literal')

    def test_the_generated_rows(self):
        inc = (COOP_SRC / 'patch' / 'sites.inc').read_text(encoding='utf-8')
        for rid, rva in (('GA-01', '1EC723'), ('GA-02', '1EC7A7')):
            self.assertRegex(inc, rf'X\("{rid}", 0x{rva}u, 7, ILC_SITE_KIND_DETOUR, ILC_SITE_POLICY_PATCH, '
                                  r'ILC_SITE_SUBSYS_CORE, 0x08, ILC_SITE_NO_GATE, "[^"]*", 7, "", ')
        for k in range(1, 7):
            self.assertRegex(inc, rf'X\("GA-V{k}", 0x[0-9A-F]+u, \d+, ILC_SITE_KIND_VERIFY, ILC_SITE_POLICY_GATE, '
                                  rf'ILC_SITE_SUBSYS_CORE, 0x0[01], \d+,')
        self.assertNotIn('"GR-', inc, "the old refresh-time rows")

    def test_the_wiring(self):
        tick = (COOP_SRC / 'runtime' / 'tick.cpp').read_text(encoding='utf-8')
        ut01 = tick[tick.index('int32_t ut01(patch::ctx* c'):tick.index('int32_t ut01_stale(')]
        live = ut01[ut01.index('if (patch::current_mode() == patch::MODE_LIVE) {'):]
        self.assertIn('growth::tick(epoch);', ut01)
        self.assertNotIn('growth::tick', live[:live.index('}')], 'the history runs in any mode')
        self.assertNotIn('growth::stale', tick)
        self.assertIn('same_id(id, "GA-01") || same_id(id, "GA-02")', tick)
        boot = (COOP_SRC / 'boot' / 'boot.cpp').read_text(encoding='utf-8')
        self.assertEqual(boot.count('growth::configure_from_settings('), 2, 'at arm time and on every applied record')
        self.assertLess(boot.index('growth::attach(g_host.image_base);'), boot.index('patch::set_armed(true);'))
        self.assertIn('growth::step(now);', boot)
        cpp = (COOP_SRC / 'growth' / 'growth.cpp').read_text(encoding='utf-8')
        handlers = cpp[cpp.index('int32_t ga01(ctx* c'):cpp.index('int32_t row_pre()')]
        self.assertNotIn('log::', handlers, 'no logging in the level-up loop')
        self.assertNotIn('memcpy(', handlers.replace('__builtin_memcpy(', ''), 'no UCRT calls mid-function')
        self.assertEqual(handlers.count('return RUN_ORIGINAL;'), handlers.count('return '), 'always the original')
        build = (COOP / 'build.py').read_text(encoding='utf-8')
        self.assertIn("'-ffp-contract=off'", build, "the stat step's two roundings")
        lua = (ROOT / 'package' / 'x64' / 'scripts' / 'IvaliceLegacyCoop.lua').read_text(encoding='utf-8')
        self.assertIn("load('growth').create(", lua)
        self.assertIn('g.register(event)', lua)
        self.assertIn('local grown, growth = pcall(function()', lua, 'a growth failure leaves the co-op page running')

    def test_address_constants_are_tagged(self):
        for n, line in enumerate((COOP_SRC / 'growth' / 'growth_facts.h').read_text(encoding='utf-8').splitlines(), 1):
            for lit in re.findall(r'\b0[xX][0-9A-Fa-f]{5,}\b', line.split('//')[0]):
                self.assertRegex(line, r'//.*\b(VA|NOTADDR)\b', f'growth_facts.h:{n} {lit}')


if __name__ == '__main__':
    unittest.main()
