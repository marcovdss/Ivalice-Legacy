from __future__ import annotations

import ctypes
import os
import struct
import unittest
from pathlib import Path

import test_coop_game_thread as gt
import test_coop_hud as th
import test_coop_hud_battle_log as tbl
import test_coop_hud_driver as thd
import test_coop_hud_menus as thm
import test_coop_hud_party_rows as tpr
import test_coop_hud_target_info as tti
import test_coop_overlay as tov
from coop_native_support import native_test
from coop_session_support import Record
from test_coop_input_service import fresh_test_dll
from test_coop_patch_engine import GAME

u8, u16, u32, u64, i32, f32 = ctypes.c_uint8, ctypes.c_uint16, ctypes.c_uint32, ctypes.c_uint64, ctypes.c_int32, ctypes.c_float
P = ctypes.POINTER
S = tov.S
Quad = tov.Quad
EPOCH, NOW = thd.EPOCH, thd.NOW
PREVIEW = os.environ.get('ILC_OVERLAY_PREVIEW')
QCAP = 6144

FeedRow = S('FeedRow', [('member', u16), ('action', u16), ('mp', ctypes.c_int16), ('mp_max', ctypes.c_int16),
                        ('flags', u8), ('gauge', u8), ('mist', u16), ('ghost', u32),
                        ('name', ctypes.c_char * 24), ('action_name', ctypes.c_char * 24), ('mist_bars', u8),
                        ('reserved', u8 * 3)])
FeedRecord = S('FeedRecord', [('epoch', u32), ('flags', u32), ('generation', u64), ('built_ms', u64), ('row_count', u8),
                              ('reserved_w', u8 * 2), ('chain_level', u8), ('chain', u16),
                              ('chain_known', u8), ('reserved', u8), ('rows', FeedRow * 4)])
Foe = S('Foe', [('handle', u32), ('flags', u8), ('broken_s', u8), ('dent_pct', u8), ('tired', u8), ('spotter_seat', u8),
                ('crown_element', u8), ('chain', u8), ('chain_s', u8)])
Word = S('Word', [('member', u16), ('kind', u8), ('value', u8)])
Proc = S('Proc', [('handle', u32), ('tag', u8), ('reserved', u8 * 3), ('at_ms', u64)])
StatesRecord = S('StatesRecord', [('epoch', u32), ('flags', u32), ('generation', u64), ('built_ms', u64),
                                  ('pushed_ms', u64), ('foe_count', u8), ('word_count', u8), ('proc_count', u8),
                                  ('reserved', u8 * 5), ('foes', Foe * 8), ('words', Word * 4), ('procs', Proc * 8)])
Header = S('Header', [('magic', u32), ('abi_version', u16), ('record_type', u16), ('size', u32), ('generation', u32)])
HudFoe = S('HudFoe', [('record', u64), ('flags', u8), ('broken_s', u8), ('dent_pct', u8), ('tired', u8),
                      ('spotter_seat', u8), ('crown_element', u8), ('chain', u8), ('chain_s', u8)])
HudWord = S('HudWord', [('member', u16), ('kind', u8), ('value', u8)])
HudProc = S('HudProc', [('record', u64), ('tag', u8), ('reserved', u8 * 3), ('age_ms', u32)])
HudStates = S('HudStates', [('header', Header), ('foe_count', u8), ('word_count', u8), ('proc_count', u8),
                            ('reserved', u8 * 5), ('foes', HudFoe * 8), ('words', HudWord * 4), ('procs', HudProc * 8)])
Output = S('Output', [('drawn', u32), ('refused', u32), ('quads', u32 * 3)])
WantIn = S('WantIn', [('now', u64), ('live_ms', u64), ('coop_on', u8), ('render_live', u8), ('pins_ok', u8),
                      ('field', u8), ('p1_ours', u8), ('leader_vanilla', u8), ('summon', u8), ('party_on', u8),
                      ('target_on', u8), ('log_on', u8), ('own_ok', u8), ('forced', u8), ('picker', u8),
                      ('unserved', u8), ('reserved', u8 * 2)])
HideStatus = S('HideStatus', [('held', u32), ('wanted', u32), ('pins', u8), ('own', u8), ('unserved', u8),
                              ('reserved', u8), ('pin_row', i32), ('overhead', u32)])
HideCounters = S('HideCounters', [('hides', u64 * 8), ('give_backs', u64 * 8), ('dropped', u64 * 8), ('pin_checks', u64),
                                  ('pin_off', u64), ('exit_restores', u64), ('kept_unreadable', u64),
                                  ('orphan_restores', u64), ('watch_deferred', u64),
                                  ('core_fault_restores', u64)])
NdEntry = S('NdEntry', [('window', u64), ('handler', u64), ('mode', u32), ('reserved', u32)])
FreezeView = S('FreezeView', [('frozen', u8), ('p1_stock', u8), ('reserved', u8 * 6), ('at_ms', u64)])
EngineIn = S('EngineIn', [(n, u8) for n in ('owned', 'readable', 'held', 'requested', 'live', 'active_mode', 'in_play',
                                            'frontend_on')] + [('frontend_reason', ctypes.c_int8), ('reserved', u8 * 3)])
EngineOut = S('EngineOut', [(n, u8) for n in ('action', 'owned', 'wanted', 'revalidated', 'borrowed')] +
              [('reserved', u8 * 3)])

VP = ctypes.c_void_p
SIG = {
    'ILCT_OhSizes': ([P(u32), u32], u32),
    'ILCT_HsCompose': ([u32, u32, VP, VP, VP, VP, VP, VP, VP, u64, u32, P(Quad), u32, P(Output), u32], u32),
    'ILCT_HsRowTop': ([u32, u32], f32), 'ILCT_HsConstants': ([P(f32)], None), 'ILCT_HsSeatRgba': ([VP, u32], u32),
    'ILCT_HideOverhead': ([], u64),
    'ILCT_HideWanted': ([P(WantIn)], u32), 'ILCT_HideMayHide': ([u64, u64, u32], i32),
    'ILCT_HsPicker': ([u32], None), 'ILCT_HsPickerRow': ([VP, u32], i32),
    'ILCT_HsPickerMember': ([u32], None), 'ILCT_HsPickerRowM': ([VP, u32, u32], i32), 'ILCT_HidePickerShown': ([u64], None),
    'ILCT_HideModeOf': ([u32], u32), 'ILCT_HideFieldUi': ([u32, u32], i32),
    'ILCT_HideForceNeverDraw': ([i32], None), 'ILCT_NdReset': ([], None), 'ILCT_NdCount': ([u32], u32),
    'ILCT_NdFind': ([u64, P(NdEntry)], i32), 'ILCT_NdLookup': ([u64, u64], u32),
    'ILCT_HideReset': ([], None), 'ILCT_HideSetBase': ([u64], None), 'ILCT_HideForcePins': ([i32], None),
    'ILCT_HideForceGate': ([i32], None), 'ILCT_HideForceP1': ([i32], None), 'ILCT_HideNote': ([u32, u64], None),
    'ILCT_HideForceLive': ([i32], None), 'ILCT_HideForceElements': ([i32], None), 'ILCT_HideSetForced': ([i32], None),
    'ILCT_HideForcePresent': ([i32], None), 'ILCT_HideForceHudUp': ([i32], None),
    'ILCT_HidePresented': ([u32], u64), 'ILCT_HideUnserved': ([u32], i32),
    'ILCT_HideTick': ([i32], None), 'ILCT_HideEsper': ([i32], i32), 'ILCT_HideStale': ([], None), 'ILCT_HideExit': ([], None),
    'ILCT_HideSample': ([u64], None), 'ILCT_HideStatus': ([P(HideStatus)], None),
    'ILCT_HideWatch': ([u64], None), 'ILCT_HideSetTickMs': ([u64], None),
    'ILCT_HideSetSignals': ([i32, u64, u64], None), 'ILCT_OvLastFrameMs': ([], u64),
    'ILCT_HideStats': ([P(HideCounters)], None),
    'ILCT_FeedGauge': ([i32, u32, u32, i32, i32], u32), 'ILCT_FeedMist': ([i32, i32, u32, u32], u32),
    'ILCT_HsMist': ([P(f32)], None), 'ILCT_ThSelectBuiltin': ([u32, ctypes.c_char_p, u32], i32),
    'ILCT_ThSelectDefault': ([], None),
    'ILCT_StTagName': ([u32], ctypes.c_char_p), 'ILCT_StChainName': ([u32], ctypes.c_char_p), 'ILCT_StWordLabel': ([u32], ctypes.c_char_p),
    'ILCT_StWordLive': ([u32, u32], i32), 'ILCT_StProcFor': ([VP, u32, u64, u64], u32),
    'ILCT_StMap': ([P(u64), P(u32), u32], None), 'ILCT_StResolve': ([P(HudStates), u64, P(StatesRecord)], i32),
    'ILCT_StReset': ([], None), 'ILCT_StPushes': ([], u64),
    'ILCT_WmLineCluts': ([P(u8), P(u8)], None), 'ILCT_WmGemTint': ([u32, P(u32)], i32),
    'ILCT_WaitFrozenAfter': ([P(EngineIn), P(EngineOut)], i32),
    'ILC_Bridge': ([u64, VP, u64, VP, u64], i32),
    'ILCT_OvWarpHud': ([VP, VP, VP, VP, VP, VP, VP, u64, u32, u32, P(tov.FrameInfo), P(Output)], i32),
    'ILCT_OvWarpQuads': ([], u32), 'ILCT_HmBuiltinHelp': ([u32], ctypes.c_char_p),
    'ILCT_MqOffset': ([u64, u64, f32, f32, f32, u32], f32),
    'ILCT_HsHpStep': ([u32, u32, u32], u32), 'ILCT_HsDropRare': ([u32, u32], i32),
    'ILCT_MqText': ([ctypes.c_char_p, f32, f32, u64, u64, i32, P(Quad), u32], u32), 'ILCT_MqClipOn': ([], i32),
}

# ABI values (bridge_abi.h)
OP_PUSH_HUD_STATES, REC_HUD_STATES = 10, 12
ABI_MAGIC = 0x42434C49
E_BAD_LENGTH, E_BAD_TYPE, E_BAD_FIELD, E_CONFLICT = -8, -9, -10, -11
FOE_BROKEN, FOE_STAGGERED, FOE_SPOTTED, FOE_KING, FOE_CROWNED = 0x01, 0x02, 0x04, 0x20, 0x40
WORD_GUARD, WORD_CADENCE, WORD_FLOW, WORD_CHAIN = 1, 2, 3, 4
CHAIN_FIRE, CHAIN_DARK, CHAIN_INFERNO, CHAIN_LUMINESCENCE, CHAIN_ARK_BLAST = 1, 8, 9, 13, 15
TAG_SUNDER, TAG_BREAK = 1, 2
EL_PARTY, EL_TARGET, EL_LOG, EL_ALL = 0, 1, 2, 4
RF_MP, RF_GAMBITS_KNOWN, RF_GAMBITS_ON, RF_ACTING, RF_CHOOSING = 0x01, 0x02, 0x04, 0x08, 0x10
ELEM_PARTY, ELEM_HELP, ELEM_TARGET, ELEM_LOG = range(4)
PIECE_PARTY, PIECE_HELP0, PIECE_HELP1, PIECE_TARGET, PIECE_LOGB, PIECE_LOGA, PIECE_CHAIN, PIECE_MINIMAP = range(8)
ALL_PIECES = 0b10111111   # every piece but the chain counter (not located: a seam, never touched)
HELD_LIVE = ALL_PIECES   # what the blocker holds while live
ND_NONE, ND_OWN, ND_SUBTREE = 0, 1, 2   # never_draw.h modes
ND_OWNER_HUD = 1
HIDDEN = (ND_SUBTREE,) * 5 + (ND_OWN,) * 2   # PARTY, HELP0, HELP1, TARGET, LOGB whole; LOGA's box (HD-01) and the minimap
NOTHING = (ND_NONE,) * 7
FAULT_CORE = 0x40000000   # patch_engine.h: the fault bit of the CORE rows (UT-01 among them)
COLOUR_SAPPHIRE, COLOUR_RUBY, COLOUR_PINK, COLOUR_EMERALD, COLOUR_GOLD, COLOUR_AMETHYST, COLOUR_BRONZE = range(7)
COLOUR_NONE = 0xFF
# The default theme's colours (Bold Modern, src/overlay/themes/legacy-bold/theme.json).
LOW_HP_CORE = tov.rgba(255, 84, 64)        # colors.hp_critical
GOLD = tov.rgba(255, 218, 112)             # colors.gold (Libra, tags)
LOW = tov.rgba(255, 108, 92)               # colors.low (Anti-Libra, the danger name)
SLOT_P4_RIGHT = 24 + 3 * (275 + 16) + 275   # scene.h: P4's window ends here


def declare(d):
    for name, (args, res) in SIG.items():
        fn = getattr(d, name)
        fn.argtypes, fn.restype = args, res
    return d


def addr(x):
    return ctypes.addressof(x) if x is not None else None


def snapshot(rows=4, seats=(1, 2, 3, 0), hp=(1834, 1402, 300, 1120), hp_max=(2210, 1650, 2480, 1390), leader=0,
             flags=thd.SNAP_WORLD | 0x02 | 0x10):
    s = thd.snapshot(flags=flags)
    s.member_count, s.tick_scale = rows, 1
    for k in range(rows):
        u = s.members[k]
        u.member, u.seat, u.flags, u.hp, u.hp_max = k, seats[k], 0x3 | (0x04 if k == leader else 0), hp[k], hp_max[k]
        u.handle = 0x100001 + k
        u.target = 0x200001 if k < 2 else 0x100001   # rows 0/1 target a foe, rows 2/3 an ally
    return s


def rows_record(colours=(COLOUR_SAPPHIRE, COLOUR_EMERALD, COLOUR_AMETHYST, COLOUR_BRONZE)):
    r = tpr.RowsRecord()
    r.epoch, r.sampled_ms, r.enabled = EPOCH, NOW, 1
    for s, c in enumerate(colours):
        r.seat_colour[s] = c
    return r


def feed_record(rows=4, acting=(1, 0, 1, 0), action_names=(b'', b'Fira', b'Cure', b''), gauge=(70, 255, 35, 255),
                chain=0, bars=(0, 0, 0, 0), mist=(0, 0, 0, 0)):
    f = FeedRecord()
    f.epoch, f.built_ms, f.row_count = EPOCH, NOW, rows
    f.chain, f.chain_level, f.chain_known = chain, 1, 1 if chain else 0
    names = (b'Vaan', b'Fran', b'Basch', b'Penelo')
    for k in range(4):
        r = f.rows[k]
        r.member, r.action, r.mp, r.mp_max, r.gauge = (k if k < rows else 0xFFFF), 0xFFFF, 100 + k, 200, gauge[k]
        r.flags = RF_MP | RF_GAMBITS_KNOWN | RF_GAMBITS_ON | (RF_ACTING if acting[k] else 0)
        r.name, r.action_name = names[k], action_names[k]
        r.mist_bars, r.mist = bars[k], mist[k]
        if acting[k]:
            r.action = 0x96 if not action_names[k] else 0x10 + k
    return f


def ti_view(flags=0x0001 | 0x0004 | 0x0008 | 0x0020 | 0x0040 | 0x4000 | 0x8000, seat_colour=None, level=21):
    v = tti.View()
    v.epoch, v.flags, v.built_ms, v.handle, v.seat, v.level = EPOCH, flags, NOW, 0x200001, 2, level
    v.seat_colour = thm.seat_rgba(COLOUR_EMERALD) if seat_colour is None else seat_colour
    v.hp, v.hp_max, v.ghost, v.weakness = 6210, 9800, 6700, 0b100
    v.name = b'Wild Saurian'
    v.status_count = 2
    v.status_id[0], v.status_flags[0], v.status_secs[0] = 15, 0x01 | 0x04, 12
    v.status_id[1], v.status_flags[1] = 11, 0x01
    v.drop_count = 3
    for k, (kind, text) in enumerate(((0, b'Wyrm Bone'), (0, b'???'), (1, b'Tyrant Bone'))):
        v.drops[k].kind, v.drops[k].text, v.drops[k].state = kind, text, 1 if text == b'???' else 0
    return v


def log_view(lines=5, now=NOW):
    v = tbl.View()
    v.epoch, v.built_ms, v.line_count = EPOCH, now, lines
    for s in range(4):
        v.seat_colour[s] = thm.seat_rgba((0, 3, 5, 6)[s])
    texts = ((1, b'Vaan', b'', b'Wild Saurian', (-212,), 0x04, 0), (3, b'Basch', b'', b'Wild Saurian', (-188, -201), 0x04, 0),
             (6, b'Wild Saurian', b'Tail Hammer', b'Basch', (-512,), 0x02, 0), (4, b'Penelo', b'Cure', b'Basch', (348,), 0, 0),
             (2, b'Fran', b'Fira', b'Hyena B', (-640,), 0, 0x02))
    for k in range(lines):
        dot, actor, body, target, amounts, flags, tags = texts[k % len(texts)]
        ln = v.lines[k]
        ln.id, ln.cls, ln.dot, ln.flags, ln.tags = k + 1, 1, dot, flags, tags
        ln.actor_name, ln.body, ln.target_name = actor, body, target
        ln.actor, ln.target, ln.target_count, ln.count = 0x100001 + k, 0x200001, 1, len(amounts)
        ln.amount_count = len(amounts)
        for j, a in enumerate(amounts):
            ln.amounts[j] = a
        ln.born_ms = ln.touched_ms = now - 100 * (lines - k)
    return v


def states_record(foes=(), words=(), procs=(), built=NOW):
    r = StatesRecord()
    r.epoch, r.built_ms, r.pushed_ms = EPOCH, built, built
    for k, f in enumerate(foes):
        r.foes[k] = f
    for k in range(4):
        r.words[k].member = 0xFFFF
    for k, w in enumerate(words):
        r.words[k] = w
    for k, p in enumerate(procs):
        r.procs[k] = p
    r.foe_count, r.word_count, r.proc_count = len(foes), len(words), len(procs)
    return r


def colours_of(qs) -> set:
    return {q.c[0] for q in qs}


def bounds(qs):
    return (min(q.x0 for q in qs), min(q.y0 for q in qs), max(q.x1 for q in qs), max(q.y1 for q in qs))


@native_test
class HudCase(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.d = declare(tov.declare(fresh_test_dll()))
        c = (f32 * 15)()
        cls.d.ILCT_HsConstants(c)
        (cls.party_x, cls.party_w, cls.party_bottom, cls.pitch, cls.row_h, cls.ti_x, cls.ti_top, cls.ti_w, cls.log_x,
         cls.log_right, cls.log_top, cls.boss_dy, *budgets) = list(c)
        cls.budgets = [int(b) for b in budgets]

    def element(self, which, budget=0, snap=None, rows=None, feed=None, menus=None, ti=None, log=None, states=None,
                now=NOW, boss=0, room=0):
        out = (Quad * QCAP)()
        o = Output()
        n = self.d.ILCT_HsCompose(which, budget or 6000, addr(snap), addr(rows), addr(feed), addr(menus), addr(ti),
                                  addr(log), addr(states), now, boss, out, QCAP, ctypes.byref(o), room)
        return list(out[:n]), o


class LayoutTest(HudCase):
    def test_struct_layouts(self):
        sizes = (u32 * 32)()
        n = self.d.ILCT_OhSizes(sizes, 32)
        self.assertEqual(list(sizes[:n]), [ctypes.sizeof(FeedRow), ctypes.sizeof(FeedRecord), ctypes.sizeof(Foe),
                                           ctypes.sizeof(Word), ctypes.sizeof(Proc), ctypes.sizeof(StatesRecord),
                                           ctypes.sizeof(HudStates), ctypes.sizeof(HudFoe), ctypes.sizeof(HudWord),
                                           ctypes.sizeof(HudProc), ctypes.sizeof(Output), ctypes.sizeof(WantIn),
                                           ctypes.sizeof(HideStatus), ctypes.sizeof(FreezeView), 16, 6144])
        self.assertEqual(ctypes.sizeof(HudStates), 296)

    def test_the_budgets_and_the_windows_fit_the_batch(self):
        windows, card = 4 * 200, 1600
        self.assertLessEqual(sum(self.budgets) + windows + card, 6144, 'every element at its budget, with headroom')


class PartyListTest(HudCase):
    def test_rows_are_bottom_anchored_and_clear_of_the_slots(self):
        for rows in (1, 2, 3, 4):
            with self.subTest(rows=rows):
                qs, o = self.element(EL_PARTY, snap=snapshot(rows=rows), rows=rows_record(), feed=feed_record(rows=rows))
                self.assertTrue(o.drawn & 1)
                x0, y0, x1, y1 = tov.visible_bounds(qs)
                self.assertGreater(x0, SLOT_P4_RIGHT + 60, 'right of P4\'s window, whatever the party size')
                self.assertLessEqual(x1, 1920)
                self.assertLessEqual(y1, 1080)
                self.assertAlmostEqual(self.d.ILCT_HsRowTop(rows - 1, rows), self.party_bottom - self.row_h)
                self.assertGreaterEqual(y0, self.party_bottom - self.row_h - (rows - 1) * self.pitch - 8)

    def test_the_action_line_never_names_the_target(self):
        s = snapshot()
        with_targets, _ = self.element(EL_PARTY, snap=s, rows=rows_record(), feed=feed_record())
        for k in range(4):
            s.members[k].target = 0
        without, _ = self.element(EL_PARTY, snap=s, rows=rows_record(), feed=feed_record())
        self.assertEqual(len(with_targets), len(without))
        self.assertEqual([(q.x0, q.y0, q.c[0]) for q in with_targets], [(q.x0, q.y0, q.c[0]) for q in without])
        self.assertNotIn('target_name', [f[0] for f in FeedRow._fields_], 'the feed carries no target name')

    def test_choosing_while_the_seats_menu_is_open(self):
        f = feed_record(acting=(0, 0, 0, 0))
        closed, _ = self.element(EL_PARTY, snap=snapshot(), rows=rows_record(), feed=f)
        v = tov.view_with({1: thm.seat_view(member=1)})
        open_, _ = self.element(EL_PARTY, snap=snapshot(), rows=rows_record(), feed=f, menus=v)
        self.assertGreater(len(open_), len(closed), 'Choosing... on P2\'s row')
        f.rows[0].flags |= RF_CHOOSING
        stock, _ = self.element(EL_PARTY, snap=snapshot(), rows=rows_record(), feed=f)
        self.assertGreater(len(stock), len(closed), 'and for P1\'s stock menu (party_rows EXTRA_CHOOSING)')

    def test_the_action_gauge_only_with_a_value(self):
        with_gauge, _ = self.element(EL_PARTY, snap=snapshot(), rows=rows_record(), feed=feed_record())
        without, _ = self.element(EL_PARTY, snap=snapshot(), rows=rows_record(),
                                  feed=feed_record(gauge=(255, 255, 255, 255)))
        self.assertGreater(len(with_gauge), len(without), 'no source: the name alone, no gauge parts')

    def test_low_hp_glows_red(self):
        qs, _ = self.element(EL_PARTY, snap=snapshot(), rows=rows_record(), feed=feed_record())
        self.assertIn(LOW_HP_CORE, colours_of(qs), 'Basch at 300 / 2480')
        qs, _ = self.element(EL_PARTY, snap=snapshot(hp=(1834, 1402, 2000, 1120)), rows=rows_record(),
                             feed=feed_record())
        self.assertNotIn(LOW_HP_CORE, colours_of(qs))

    def test_the_weapon_word_only_while_live(self):
        base, _ = self.element(EL_PARTY, snap=snapshot(), rows=rows_record(), feed=feed_record())
        dead = states_record(words=[Word(0, WORD_GUARD, 1)])
        qs, _ = self.element(EL_PARTY, snap=snapshot(), rows=rows_record(), feed=feed_record(), states=dead)
        self.assertEqual(len(qs), len(base), 'Guard with one worn step is not shown')
        live = states_record(words=[Word(0, WORD_GUARD, 3), Word(1, WORD_CADENCE, 4), Word(2, WORD_FLOW, 30)])
        qs, _ = self.element(EL_PARTY, snap=snapshot(), rows=rows_record(), feed=feed_record(), states=live)
        self.assertGreater(len(qs), len(base) + 20)

    def test_the_finisher_a_member_could_make(self):
        base, _ = self.element(EL_PARTY, snap=snapshot(), rows=rows_record(), feed=feed_record())
        element = states_record(words=[Word(0, WORD_CHAIN, CHAIN_FIRE)])
        qs, _ = self.element(EL_PARTY, snap=snapshot(), rows=rows_record(), feed=feed_record(), states=element)
        self.assertEqual(len(qs), len(base), 'an element alone is no finisher')
        for code in range(CHAIN_INFERNO, CHAIN_ARK_BLAST + 1):
            st = states_record(words=[Word(k, WORD_CHAIN, code) for k in range(4)])
            qs, o = self.element(EL_PARTY, snap=snapshot(), rows=rows_record(), feed=feed_record(), states=st)
            letters = 4 * len(self.d.ILCT_StChainName(code).replace(b' ', b''))
            self.assertGreaterEqual(len(qs), len(base) + letters, code)
            self.assertLessEqual(bounds(qs)[2], 1920, 'on the screen')

    def test_rolled_back_whole_when_it_does_not_fit(self):
        qs, o = self.element(EL_PARTY, budget=20, snap=snapshot(), rows=rows_record(), feed=feed_record())
        self.assertEqual((len(qs), o.drawn), (0, 0), 'over its budget: nothing, never half a list')
        self.assertEqual(o.refused, 1 << EL_PARTY, 'and reported')
        qs, o = self.element(EL_PARTY, snap=snapshot(), rows=rows_record(), feed=feed_record(), room=50)
        self.assertEqual(len(qs), 0, 'a full batch: nothing')
        self.assertEqual(o.refused, 1 << EL_PARTY)
        qs, o = self.element(EL_LOG, budget=2, log=log_view())
        self.assertEqual((len(qs), o.refused), (0, 1 << EL_LOG))

    def band_rows(self, qs):
        tops = [self.d.ILCT_HsRowTop(k, 4) for k in range(4)]
        x = self.party_x + 25.0 + self.party_w * 0.18
        found = set()
        for q in qs:
            if abs(q.x0 - x) < 0.5 and abs((q.x1 - q.x0) - self.party_w * 0.64) < 0.5:
                found.update(k for k, t in enumerate(tops) if abs(q.y0 - (t + 1.0)) < 0.5)
        return found

    def test_the_band_follows_the_stock_pickers_cursor(self):
        d = self.d
        s = snapshot(leader=0)
        try:
            qs, _ = self.element(EL_PARTY, snap=s, rows=rows_record(), feed=feed_record())
            self.assertEqual(self.band_rows(qs), {0}, 'control: the leader\'s row')
            d.ILCT_HsPicker(0x100003)
            qs, _ = self.element(EL_PARTY, snap=s, rows=rows_record(), feed=feed_record())
            self.assertEqual(self.band_rows(qs), {2}, 'the picker\'s cursor row only')
            self.assertEqual(d.ILCT_HsPickerRow(addr(s), 0x100003), 2)
            d.ILCT_HsPicker(0x1FFFFF)
            qs, _ = self.element(EL_PARTY, snap=s, rows=rows_record(), feed=feed_record())
            self.assertEqual(self.band_rows(qs), {0}, 'a handle on no row: the leader\'s band as before')
            self.assertEqual(d.ILCT_HsPickerRow(addr(s), 0x1FFFFF), -1)
            s.members[2].flags &= ~0x02
            self.assertEqual(d.ILCT_HsPickerRow(addr(s), 0x100003), -1, 'a row without its actor is never matched')
        finally:
            d.ILCT_HsPicker(0)

    def test_the_band_finds_a_ko_row_by_its_party_id(self):
        d = self.d
        s = snapshot(leader=0)
        s.members[2].flags &= ~0x02   # a KO body drifts off its physics position: the scan drops its actor
        s.members[2].handle = 0
        try:
            self.assertEqual(d.ILCT_HsPickerRowM(addr(s), 0x100003, 0xFFFF), -1, 'control: no party id, no match')
            self.assertEqual(d.ILCT_HsPickerRowM(addr(s), 0x100003, 2), 2, 'the KO row by its party id')
            self.assertEqual(d.ILCT_HsPickerRowM(addr(s), 0x100002, 2), 1, 'a live handle match comes first')
            self.assertEqual(d.ILCT_HsPickerRowM(addr(s), 0x100003, 9), -1, 'a party id on no row')
            d.ILCT_HsPicker(0x100003)
            d.ILCT_HsPickerMember(2)
            qs, o = self.element(EL_PARTY, snap=s, rows=rows_record(), feed=feed_record())
            self.assertEqual(self.band_rows(qs), {2}, 'the band sits on the KO row under the cursor')
        finally:
            d.ILCT_HsPicker(0)
            d.ILCT_HsPickerMember(0xFFFF)

    def test_seat_colours_follow_the_rows_record(self):
        self.assertEqual(self.d.ILCT_HsSeatRgba(addr(rows_record()), 4) & 0xFFFFFF,
                         tov.rgba(206, 128, 50) & 0xFFFFFF, 'bronze as the party palette has it (0x80 scale, doubled)')


class MistGaugeTest(HudCase):
    """The segmented Mist gauge of a party row: one segment per bar, right of the HP gauge, under the MP number."""
    THEMES = (0, 1, 2)

    @classmethod
    def setUpClass(cls):
        super().setUpClass()
        c = (f32 * 6)()
        cls.d.ILCT_HsMist(c)
        cls.mist_x, cls.seg_w, cls.seg_gap, cls.seg_h, cls.hp_x1, cls.mp_x1 = list(c)

    def tearDown(self):
        self.d.ILCT_ThSelectDefault()

    def theme(self, k):
        self.assertEqual(self.d.ILCT_ThSelectBuiltin(k, None, 0), 1)

    def party(self, f, s=None, st=None, now=NOW, menus=None):
        return self.element(EL_PARTY, snap=s or snapshot(), rows=rows_record(), feed=f, states=st, now=now,
                            menus=menus)

    @staticmethod
    def added(with_, without):
        left = [bytes(q) for q in without]
        out = []
        for q in with_:
            if bytes(q) in left:
                left.remove(bytes(q))
            else:
                out.append(q)
        assert not left, 'nothing else of the row changed'
        return out

    def gauge(self, bars, mist, now=NOW, rows=1, **kw):
        base, _ = self.party(feed_record(rows=rows, **kw), snapshot(rows=rows), now=now)
        qs, _ = self.party(feed_record(rows=rows, bars=(bars,) * 4, mist=(mist,) * 4, **kw), snapshot(rows=rows), now=now)
        return self.added(qs, base)

    def segments(self, qs):
        """The quads per segment."""
        out = {}
        for q in qs:
            out.setdefault(int(((q.x0 + q.x1) * 0.5 - self.mist_x) // (self.seg_w + self.seg_gap)), []).append(q)
        return out

    def test_no_bar_draws_nothing_and_moves_nothing(self):
        for theme in self.THEMES:
            self.theme(theme)
            base, _ = self.party(feed_record())
            qs, _ = self.party(feed_record(mist=(250, 100, 1, 0)))
            self.assertEqual([bytes(q) for q in qs], [bytes(q) for q in base], 'points without a bar are not shown')

    def test_one_segment_per_bar(self):
        for theme in self.THEMES:
            self.theme(theme)
            for bars in (1, 2, 3):
                with self.subTest(theme=theme, bars=bars):
                    segs = self.segments(self.gauge(bars, 50))
                    self.assertEqual(sorted(segs), list(range(bars)))

    def test_more_bars_than_the_game_has_are_never_drawn(self):
        self.assertEqual(self.gauge(4, 100), [])

    def test_whole_bars_are_full_and_the_next_is_partly_filled(self):
        self.theme(0)
        for mist, widths in ((0, (0, 0, 0)), (40, (0.4, 0, 0)), (100, (1, 0, 0)), (150, (1, 0.5, 0)),
                             (299, (1, 1, 0.99)), (300, (1, 1, 1))):
            with self.subTest(mist=mist):
                segs = self.segments(self.gauge(3, mist))
                track = {k: max(q.x1 - q.x0 for q in v) for k, v in segs.items()}
                for k in range(3):
                    x = self.mist_x + k * (self.seg_w + self.seg_gap)
                    fills = [q.x1 - q.x0 for q in segs[k] if abs(q.x0 - x) < 0.01]
                    self.assertAlmostEqual(max(fills, default=0.0), widths[k] * self.seg_w, delta=0.02)
                    self.assertGreater(track[k], self.seg_w, 'its trough is always whole')

    def test_a_whole_bar_is_brighter_than_a_filling_one(self):
        self.theme(0)
        light = lambda c: sum(c >> (8 * k) & 0xFF for k in range(3))
        for now in range(NOW, NOW + 2000, 250):
            segs = self.segments(self.gauge(2, 199, now=now))
            top = [max(light(q.c[0]) for q in segs[k] if q.x1 - q.x0 <= self.seg_w + 0.01 and
                       q.c[0] >> 24 == 255) for k in range(2)]
            self.assertGreater(top[0], top[1], now)

    def test_the_hp_gauges_line_weight_and_place(self):
        for theme in self.THEMES:
            self.theme(theme)
            with self.subTest(theme=theme):
                x0, y0, x1, y1 = bounds(self.gauge(3, 150))
                self.assertGreater(x0, self.hp_x1 + 8, 'apart from the HP gauge')
                self.assertLessEqual(x1, self.mp_x1 + 8, 'ends under the MP number')
                self.assertLessEqual(y1 - y0, self.seg_h + 2.01)

    def rows_worst(self, rows, bars, code, word_kind):
        """The widest texts a row can hold."""
        s = snapshot(rows=rows, seats=(1, 0, 3, 0), hp=(99999, 9999, 1, 0), hp_max=(99999, 99999, 99999, 99999))
        f = feed_record(rows=rows, acting=(1, 1, 1, 1), action_names=(b'Shades of Black', b'Darkra', b'Curaja', b'Attack'),
                        gauge=(100, 50, 0, 100), bars=(bars,) * 4, mist=(150, 300, 0, 299))
        for k in range(rows):
            u = s.members[k]
            u.status_timed = 1 << 2 | 1 << 8 | 1 << 15 | 1 << 18 | 1 << 28 | 1 << 24
            for sid in (2, 8, 15, 18, 28, 24):
                u.duration[sid] = 29999
            u.flags |= 0x20
            f.rows[k].mp, f.rows[k].mp_max = 999, 999
            f.rows[k].name = b'Balthier'
        s.members[3].status_timed |= 1   # KO keeps its row and its gauge
        return s, f, states_record(words=[Word(k, word_kind, code) for k in range(rows)])

    def test_one_place_in_every_row(self):
        for theme in self.THEMES:
            self.theme(theme)
            for rows in (1, 2, 3, 4):
                s, f, st = self.rows_worst(rows, 3, CHAIN_LUMINESCENCE, WORD_CHAIN)
                qs, o = self.party(f, s, st)
                for k in range(rows):
                    f.rows[k].mist_bars = 0
                base, _ = self.party(f, s, st)
                mine = self.added(qs, base)
                for k in range(rows):
                    top = self.d.ILCT_HsRowTop(k, rows)
                    part = [q for q in mine if top <= q.y0 < top + self.row_h]
                    x0, y0, x1, y1 = bounds(part)
                    self.assertEqual((round(y0 - top, 3), round(y1 - top, 3)), (29.0, 35.0), (theme, rows, k))
                    self.assertGreater(x0, self.hp_x1 + 8)

    def test_clear_of_target_info_the_log_and_the_seat_windows(self):
        self.theme(0)
        for rows in (1, 2, 3, 4):
            f = feed_record(rows=rows, bars=(3,) * 4, mist=(300,) * 4)
            base, _ = self.party(feed_record(rows=rows), snapshot(rows=rows))
            qs, _ = self.party(f, snapshot(rows=rows))
            x0, y0, x1, y1 = bounds(self.added(qs, base))
            self.assertGreater(x0, SLOT_P4_RIGHT)
            self.assertLess(x1, 1894)
            self.assertLess(y1, 1080)
            for boss in (0, 1):
                for el, kw in ((EL_TARGET, {'ti': ti_view()}), (EL_LOG, {'log': log_view()})):
                    other, _ = self.element(el, snap=snapshot(rows=rows), boss=boss, **kw)
                    b = tov.visible_bounds(other)
                    self.assertFalse(x0 < b[2] and b[0] < x1 and y0 < b[3] and b[1] < y1, (rows, boss, el))

    def test_the_budget_holds_the_widest_rows(self):
        for theme in self.THEMES:
            self.theme(theme)
            s, f, st = self.rows_worst(4, 3, CHAIN_LUMINESCENCE, WORD_CHAIN)
            qs, o = self.party(f, s, st)
            self.assertTrue(o.drawn & 1)
            self.assertLess(len(qs), self.budgets[0] - 100, 'with headroom')


@native_test
class MistPixelTest(unittest.TestCase):
    """The Mist bars drawn by the shipped shaders never cover a pixel of the row's texts, outlines included."""
    WORDS = [(WORD_CHAIN, code) for code in range(CHAIN_INFERNO, CHAIN_ARK_BLAST + 1)] + \
            [(WORD_GUARD, 4), (WORD_CADENCE, 9), (WORD_FLOW, 99)]
    OUTLINE = 200   # above any drop shadow, below every outline

    @classmethod
    def setUpClass(cls):
        MistGaugeTest.setUpClass()
        cls.m = MistGaugeTest()
        cls.d = MistGaugeTest.d

    def tearDown(self):
        self.d.ILCT_ThSelectDefault()
        self.d.ILCT_OvWarpFree()

    def alpha(self, w, h, s, f, st) -> bytes:
        v, info, o = tov.view_with({}), tov.FrameInfo(), Output()
        self.d.ILCT_OvWarpClear(0)
        self.assertEqual(self.d.ILCT_OvWarpHud(addr(v), addr(s), addr(rows_record()), addr(f), None, None, addr(st), NOW,
                                               0, 1, ctypes.byref(info), ctypes.byref(o)), tov.DRAWN)
        buf = (u8 * (w * h * 4))()
        self.assertEqual(self.d.ILCT_OvWarpRead(buf, len(buf)), len(buf))
        return bytes(buf)

    def test_no_text_pixel_under_the_bars(self):
        m = self.m
        for w, h in ((1366, 768), (1920, 1080), (2560, 1080), (3840, 2160)):
            if self.d.ILCT_OvWarpInit(w, h, tov.R8G8B8A8_UNORM) == 0:
                self.skipTest('no D3D11 WARP device on this machine')
            k = min(w / 1920, h / 1080)
            ox, oy = (w - 1920 * k) / 2, (h - 1080 * k) / 2
            for theme in m.THEMES:
                m.theme(theme)
                for at in range(0, len(self.WORDS), 4):
                    s, f, st = m.rows_worst(4, 0, 0, 0)
                    s.members[0].flags &= ~0x04   # the leader's band lies under the bars on purpose
                    for r in range(4):
                        st.words[r] = Word(r, *self.WORDS[(at + r) % len(self.WORDS)])
                    px = self.alpha(w, h, s, f, st)
                    for r in range(4):
                        top = self.d.ILCT_HsRowTop(r, 4)
                        x0, x1 = int(ox + (m.mist_x - 1) * k) + 1, int(ox + (m.mp_x1 + 6) * k)
                        for y in range(round(oy + (top + 30) * k), round(oy + (top + 34) * k)):
                            line = px[(y * w + x0) * 4 + 3:(y * w + x1) * 4 + 3:4]
                            self.assertLess(max(line), self.OUTLINE, (w, h, theme, at, r, y))
                        for dy in (20, 38):   # control: the MP number above and the word below are there
                            y0, y1 = int(oy + (top + dy) * k), int(oy + (top + dy + 6) * k)
                            seen = max(max(px[(y * w + x0) * 4 + 3:(y * w + x1) * 4 + 3:4]) for y in range(y0, y1))
                            self.assertGreaterEqual(seen, self.OUTLINE, (w, h, theme, at, r, dy))
            self.d.ILCT_OvWarpFree()


class TargetInfoTest(HudCase):
    def test_top_left_with_the_seat_edge_and_the_badge(self):
        qs, o = self.element(EL_TARGET, ti=ti_view())
        self.assertTrue(o.drawn & 2)
        x0, y0, x1, y1 = bounds(qs)
        self.assertLess(x1, 700)
        self.assertLess(y1, 430)
        self.assertGreaterEqual(y0, 30)
        self.assertIn(GOLD, colours_of(qs), 'Libra in gold')
        boss, _ = self.element(EL_TARGET, ti=ti_view(), boss=1)
        self.assertAlmostEqual(bounds(boss)[1] - y0, self.boss_dy, delta=1, msg='the boss gauge moves it down')

    def test_anti_libra_and_danger(self):
        qs, _ = self.element(EL_TARGET, ti=ti_view(flags=0x0001 | 0x0010 | 0x0020 | 0x0080 | 0x8000))
        self.assertIn(LOW, colours_of(qs), 'Anti-Libra and the danger name in the theme\'s red (colors.low)')
        plain, _ = self.element(EL_TARGET, ti=ti_view())
        self.assertNotIn(LOW, colours_of(plain))

    def test_the_states_line_only_with_live_states(self):
        base, _ = self.element(EL_TARGET, ti=ti_view())
        st = states_record(foes=[Foe(0x200001, FOE_BROKEN | FOE_STAGGERED, 7, 25, 2, 0, 0xFF)])
        qs, _ = self.element(EL_TARGET, ti=ti_view(), states=st)
        self.assertGreater(len(qs), len(base) + 30, 'Broken 7 . Staggered . Defense -25% . Tired')
        other = states_record(foes=[Foe(0x200099, FOE_BROKEN, 7, 0, 0, 0, 0xFF)])
        qs, _ = self.element(EL_TARGET, ti=ti_view(), states=other)
        self.assertEqual(len(qs), len(base), 'another foe\'s states are not this one\'s')

    def test_an_open_chain_on_the_states_line(self):
        base, _ = self.element(EL_TARGET, ti=ti_view())
        for code in range(CHAIN_FIRE, CHAIN_ARK_BLAST + 1):
            st = states_record(foes=[Foe(0x200001, 0, 0, 0, 0, 0, 0xFF, code, 8)])
            qs, _ = self.element(EL_TARGET, ti=ti_view(), states=st)
            letters = len(b'Chain8' + self.d.ILCT_StChainName(code).replace(b' ', b''))
            self.assertGreaterEqual(len(qs), len(base) + letters, code)

    def test_nothing_without_a_shown_view(self):
        qs, o = self.element(EL_TARGET, ti=ti_view(flags=0))
        self.assertEqual((len(qs), o.drawn), (0, 0))


class BattleLogTest(HudCase):
    def test_top_right_in_the_log_zone(self):
        qs, o = self.element(EL_LOG, log=log_view())
        self.assertTrue(o.drawn & 4)
        x0, y0, x1, y1 = bounds(qs)
        self.assertGreaterEqual(x0, 1360 - 100)
        self.assertLessEqual(x1, 1920)
        self.assertLessEqual(y1, 696)

    def test_the_chain_and_a_proc_tag(self):
        base, _ = self.element(EL_LOG, log=log_view(), feed=feed_record())
        chained, _ = self.element(EL_LOG, log=log_view(), feed=feed_record(chain=12))
        self.assertGreater(len(chained), len(base), 'Chain 12  Lv 2 in the header')
        st = states_record(procs=[Proc(0x100001 + 4, TAG_SUNDER, (0, 0, 0), NOW - 50)])
        tagged, _ = self.element(EL_LOG, log=log_view(), feed=feed_record(), states=st)
        self.assertGreater(len(tagged), len(base), 'SUNDER on its actor\'s line')

    def test_nothing_once_every_line_faded(self):
        qs, o = self.element(EL_LOG, log=log_view(), now=NOW + 60000)
        self.assertEqual((len(qs), o.drawn), (0, 0))


class ComposeTest(HudCase):
    def test_all_three_within_their_budgets(self):
        qs, o = self.element(EL_ALL, snap=snapshot(), rows=rows_record(), feed=feed_record(chain=4),
                             ti=ti_view(), log=log_view(), states=states_record(
                                 foes=[Foe(0x200001, FOE_BROKEN, 7, 25, 2, 0, 0xFF)], words=[Word(0, WORD_GUARD, 3)]))
        self.assertEqual(o.drawn, 0b111)
        self.assertEqual(o.refused, 0)
        self.assertEqual(len(self.budgets), 3, 'party, Target Info, log: no Wait budget')
        for el in range(3):
            self.assertLessEqual(o.quads[el], self.budgets[el], el)
        self.assertEqual(sum(o.quads), len(qs))


# ---- hide: the rules --------------------------------------------------------------------------------------------------------
class HideRuleTest(HudCase):
    def test_may_hide_and_the_modes(self):
        d = self.d
        self.assertEqual(d.ILCT_HideMayHide(0x29BE50, 0x29BE50, 0x82F), 1)
        self.assertEqual(d.ILCT_HideMayHide(0x29BE50, 0x29BE50, 0x82E), 1, 'bit 0 is the game\'s business')
        self.assertEqual(d.ILCT_HideMayHide(0x29BE50, 0x29BE50, 0x82F | 0x400), 0, 'being destroyed')
        self.assertEqual(d.ILCT_HideMayHide(0x123, 0x29BE50, 0x82F), 0, 'another window')
        self.assertEqual(d.ILCT_HideMayHide(0, 0, 0x82F), 0)
        self.assertEqual([d.ILCT_HideModeOf(p) for p in range(9)],
                         [ND_SUBTREE] * 5 + [ND_OWN, ND_SUBTREE, ND_OWN, ND_NONE], 'LOGA and the minimap own only; the rest whole')

    def test_the_field_gate(self):
        d = self.d
        self.assertEqual(d.ILCT_HideFieldUi(0, 0), 1)
        for fid in (1, 3, 4, 0x8001):
            self.assertEqual(d.ILCT_HideFieldUi(1, fid), 1, fid)
        for fid in (2, 0xD, 0x23):
            self.assertEqual(d.ILCT_HideFieldUi(1, fid), 0, fid)

    def test_wanted(self):
        d = self.d
        w = WantIn(now=NOW, live_ms=NOW - 50, coop_on=1, render_live=1, pins_ok=1, field=1, p1_ours=1, party_on=1,
                   target_on=1, log_on=1, own_ok=1)
        everything = ALL_PIECES | (1 << PIECE_CHAIN)
        self.assertEqual(d.ILCT_HideWanted(ctypes.byref(w)), everything, 'the chain bit is wanted; nothing touches it')
        w.p1_ours = 0
        self.assertEqual(d.ILCT_HideWanted(ctypes.byref(w)), everything & ~0b110,
                         'P1 held on the vanilla command menu: its help line stays; the stock TARGET INFO is hidden')
        w.p1_ours = 1
        w.field = 0
        self.assertEqual(d.ILCT_HideWanted(ctypes.byref(w)), everything & ~0b110,
                         'a menu opened: the main menu help (the same window) is given back at once')
        w.field = 1
        w.leader_vanilla = 1
        self.assertEqual(d.ILCT_HideWanted(ctypes.byref(w)) & (1 << PIECE_PARTY), 0,
                         'P1\'s vanilla leader select: the party panel stays')
        w.leader_vanilla = 0
        w.picker = 1
        self.assertEqual(d.ILCT_HideWanted(ctypes.byref(w)) & 0b110, 0,
                         'the stock picker up: its "Select Leader" prompt (the help slots) stays drawn')
        w.picker = 0
        w.summon = 1
        self.assertEqual(d.ILCT_HideWanted(ctypes.byref(w)) & (1 << PIECE_PARTY), 0,
                         'an Esper out: the party panel stays (no Mist pips or Esper row of ours yet)')
        self.assertEqual(d.ILCT_HideWanted(ctypes.byref(w)) & (1 << PIECE_LOGA), 1 << PIECE_LOGA,
                         "the first log window's box follows the log element only")
        w.summon = 0
        for flag, bits in (('party_on', 1 << PIECE_PARTY), ('target_on', 1 << PIECE_TARGET),
                           ('log_on', (1 << PIECE_LOGB) | (1 << PIECE_LOGA) | (1 << PIECE_CHAIN))):
            v = WantIn.from_buffer_copy(w)
            setattr(v, flag, 0)
            self.assertEqual(d.ILCT_HideWanted(ctypes.byref(v)), everything & ~bits, f'{flag} off: its vanilla piece stays')
        w.live_ms = NOW - 250
        self.assertEqual(d.ILCT_HideWanted(ctypes.byref(w)), everything, 'within the 250 ms hysteresis')
        w.live_ms = NOW - 251
        self.assertEqual(d.ILCT_HideWanted(ctypes.byref(w)), 0, 'the fail-safe: not live for over 250 ms')
        w.live_ms = 0
        self.assertEqual(d.ILCT_HideWanted(ctypes.byref(w)), 0, 'never live')
        w.live_ms = NOW
        for field in ('coop_on', 'render_live', 'pins_ok'):
            v = WantIn.from_buffer_copy(w)
            setattr(v, field, 0)
            self.assertEqual(d.ILCT_HideWanted(ctypes.byref(v)), 0, field)

    def test_an_unserved_element_gives_back_only_its_own_pieces(self):
        d = self.d
        everything = ALL_PIECES | (1 << PIECE_CHAIN)
        for forced in (0, 1):
            for element, bits in ((ELEM_PARTY, 1 << PIECE_PARTY), (ELEM_HELP, 0), (ELEM_TARGET, 1 << PIECE_TARGET),
                                  (ELEM_LOG, (1 << PIECE_LOGB) | (1 << PIECE_LOGA) | (1 << PIECE_CHAIN))):
                w = WantIn(now=NOW, live_ms=NOW, coop_on=1, render_live=1, pins_ok=1, field=1, p1_ours=1, party_on=1,
                           target_on=1, log_on=1, own_ok=1, forced=forced, unserved=1 << element)
                self.assertEqual(d.ILCT_HideWanted(ctypes.byref(w)), everything & ~bits, (forced, element))

    def test_a_log_box_pin_off_keeps_every_other_piece(self):
        d = self.d
        w = WantIn(now=NOW, live_ms=NOW - 50, coop_on=1, render_live=1, pins_ok=1, field=1, p1_ours=1, party_on=1,
                   target_on=1, log_on=1, own_ok=0)
        everything = ALL_PIECES | (1 << PIECE_CHAIN)
        self.assertEqual(d.ILCT_HideWanted(ctypes.byref(w)), everything & ~(1 << PIECE_LOGA | 1 << PIECE_MINIMAP))

    def test_forced_off_ignores_the_pins_and_the_live_check(self):
        d = self.d
        everything = ALL_PIECES | (1 << PIECE_CHAIN)
        w = WantIn(now=NOW, live_ms=0, coop_on=1, render_live=1, pins_ok=0, field=1, p1_ours=1, party_on=1,
                   target_on=1, log_on=1, own_ok=0, forced=1)
        self.assertEqual(d.ILCT_HideWanted(ctypes.byref(w)), everything, 'pins off, never live, log box pin off')
        for field in ('coop_on', 'render_live'):
            v = WantIn.from_buffer_copy(w)
            setattr(v, field, 0)
            self.assertEqual(d.ILCT_HideWanted(ctypes.byref(v)), 0, f'{field} off still gives everything back')
        w.leader_vanilla = 1
        self.assertEqual(d.ILCT_HideWanted(ctypes.byref(w)) & (1 << PIECE_PARTY), 0, "P1's vanilla leader select")


# ---- hide: on the twin ------------------------------------------------------------------------------------------------------
@native_test
@unittest.skipUnless(GAME, 'requires IVALICE_LEGACY_GAME (the image twin)')
class HideTickTest(unittest.TestCase):
    UI_MANAGER, COMMAND_ACTOR, COMMAND_FLAG = 0x209BE80, 0x2092730, 0x2092734
    HUD = 0x8FA0

    @classmethod
    def setUpClass(cls):
        cls.hw = th.world()
        cls.d = declare(tov.declare(cls.hw.d))

    def setUp(self):
        self.hw.setup()
        self.d.ILCT_SetFixedClock.argtypes = [u64]
        self.fresh()

    def fresh(self):
        d = self.d
        d.ILCT_SetFixedClock(NOW)
        d.ILCT_HideReset()
        d.ILCT_HideSetForced(0)
        d.ILCT_HideSetBase(th.TWIN_BASE)
        d.ILCT_HideForcePins(1)
        d.ILCT_HideForceGate(1)
        d.ILCT_HideForceP1(1)
        d.ILCT_HideForceLive(0)
        d.ILCT_HideForceElements(7)
        d.ILCT_HideForceNeverDraw(1)
        d.ILCT_HidePickerShown(0)   # the overlay's "shown" stamp outlives the hide reset: stale from the start
        self.windows_up()
        self.initial = self.all_flags()

    def windows_up(self):
        a = ctypes.addressof
        self.mgr = ctypes.create_string_buffer(0x11000)
        self.panel = ctypes.create_string_buffer(0x100)
        self.ti = ctypes.create_string_buffer(0x300)
        self.logb = ctypes.create_string_buffer(0x100)
        struct.pack_into('<Q', self.mgr, self.HUD, 0x2BE490)
        struct.pack_into('<Q', self.mgr, 0x10F78, a(self.panel))
        struct.pack_into('<QQ', self.panel, 0, 0x29BE50, 0)
        struct.pack_into('<I', self.panel, 0x40, 0x2082F)
        for slot in (0x0C0, 0x5C0):
            struct.pack_into('<Q', self.mgr, self.HUD + slot, 0x2BF690)
            struct.pack_into('<I', self.mgr, self.HUD + slot + 0x40, 0x2482F)
        struct.pack_into('<Q', self.mgr, self.HUD + 0x1030, a(self.ti))
        struct.pack_into('<Q', self.ti, 0, 0x2C0870)
        struct.pack_into('<I', self.ti, 0x40, 0x482F)
        struct.pack_into('<Q', self.mgr, self.HUD + 0x1078, a(self.logb))
        struct.pack_into('<Q', self.logb, 0, 0x2C0B40)
        struct.pack_into('<I', self.logb, 0x40, 0x82F)
        self.loga = ctypes.create_string_buffer(0x100)
        struct.pack_into('<Q', self.mgr, self.HUD + 0x1080, a(self.loga))
        struct.pack_into('<Q', self.loga, 0, 0x2C0BE0)
        struct.pack_into('<I', self.loga, 0x40, 0x82F)
        self.map = ctypes.create_string_buffer(0x100)
        struct.pack_into('<Q', self.map, 0, 0x3C5910)
        struct.pack_into('<I', self.map, 0x40, 0x82F)
        tw = self.hw.twin
        tw.poke(0x2B476B0, struct.pack('<Q', a(self.map)))
        tw.poke(self.UI_MANAGER, struct.pack('<Q', a(self.mgr)))
        tw.poke(self.COMMAND_ACTOR, struct.pack('<I', 0))
        tw.poke(self.COMMAND_FLAG, struct.pack('<I', 0))

    def tearDown(self):
        self.d.ILCT_HideReset()
        self.hw.twin.reset()

    def flags(self, buf, off=0x40) -> int:
        return struct.unpack_from('<I', buf, off)[0]

    def present(self, *elements, at=NOW):
        for e in elements:
            self.d.ILCT_HideNote(e, at)
        self.d.ILCT_HideForceLive(1)

    def not_live(self, at):
        self.d.ILCT_HideForceLive(0)
        self.d.ILCT_SetFixedClock(at)

    def status(self) -> HideStatus:
        s = HideStatus()
        self.d.ILCT_HideStatus(ctypes.byref(s))
        return s

    def addr(self, buf, off=0) -> int:
        return ctypes.addressof(buf) + off

    def windows(self) -> tuple:
        return (self.addr(self.panel), self.addr(self.mgr, self.HUD + 0x0C0), self.addr(self.mgr, self.HUD + 0x5C0),
                self.addr(self.ti), self.addr(self.logb), self.addr(self.loga), self.addr(self.map))

    def mode(self, window: int) -> int:
        e = NdEntry()
        return e.mode if self.d.ILCT_NdFind(window, ctypes.byref(e)) else ND_NONE

    def modes(self) -> tuple:
        return tuple(self.mode(w) for w in self.windows())

    def all_flags(self) -> tuple:
        return tuple(struct.unpack_from('<I', ctypes.string_at(w + 0x40, 4))[0] for w in self.windows())

    def assert_untouched(self):
        self.assertEqual(self.all_flags(), self.initial, 'no window flag is ever written')

    def test_a_party_wipe_keeps_the_party_panel_never_drawn(self):
        d = self.d
        a = ctypes.addressof
        d.ILCT_CtlReset()
        d.ILCT_OvReset()
        self.assertEqual(d.ILCT_OvAttach(th.TWIN_BASE), 1)
        try:
            struct.pack_into('<B', self.panel, 0xA0, 0x80)
            state = ctypes.create_string_buffer(0x6000)
            struct.pack_into('<9H', state, 0x5A48 + 0x12, 0, 2, 4, 5, *([0xFFFF] * 5))
            for m in (0, 2, 4, 5):
                struct.pack_into('<I', state, 0x08 + m * 0x1C8 + 0x64, 1)   # KO, HP 0
            tw = self.hw.twin
            tw.poke(0x2EBF190, struct.pack('<Q', a(state)))
            tw.poke(0x22C7F90, struct.pack('<I', 1 << 3))   # RENDER_FLAGS: the UI draws
            tw.poke(self.COMMAND_ACTOR, struct.pack('<I', 0x18))
            tw.poke(self.COMMAND_FLAG, struct.pack('<I', 1))
            d.ILCT_OvWipeTick()
            d.ILCT_OvSetPresented(NOW)
            d.ILCT_HideForceLive(-1)   # the real overlay_live
            self.assertEqual(d.ILCT_OvLive(NOW), 1, 'instrument: live through the wipe beat')
            d.ILCT_HideTick(1)
            st = self.status()
            self.assertTrue(st.wanted & 1 and st.held & 1, f'the party piece is wanted and held ({st.wanted:#x})')
            self.assertEqual(self.mode(self.addr(self.panel)), ND_SUBTREE)
            self.assertEqual(st.wanted & 0b110, 0, "the help pieces stay the game's (no field)")
            self.assert_untouched()
        finally:
            d.ILCT_OvReset()

    def test_every_piece_never_drawn_while_live_and_drawn_again_after(self):
        d = self.d
        self.present()
        d.ILCT_HideTick(1)
        self.assertEqual(self.modes(), HIDDEN, 'SUBTREE everywhere but the first log window (OWN: HD-01 runs inside)')
        e = NdEntry()
        self.assertEqual(d.ILCT_NdFind(self.addr(self.panel), ctypes.byref(e)), 1)
        self.assertEqual(e.handler, 0x29BE50, 'the exact window and its handler')
        self.assertEqual(self.status().held, HELD_LIVE)
        self.assertEqual(d.ILCT_NdCount(ND_OWNER_HUD), 7)
        self.assertEqual(self.overhead(), 0x2C78DC, 'no HP bar and no status icon over a head')
        self.assert_untouched()
        self.not_live(NOW + 250)
        d.ILCT_HideTick(1)
        self.assertEqual(self.modes(), HIDDEN, 'within the hysteresis')
        d.ILCT_SetFixedClock(NOW + 251)
        d.ILCT_HideTick(1)
        self.assertEqual(self.modes(), NOTHING, 'drawn again once not live for over 250 ms')
        self.assertEqual(self.overhead(), 0, 'drawn as in the game')
        self.assertEqual(self.status().held, 0)
        self.assert_untouched()

    def overhead(self) -> int:
        return self.d.ILCT_HideOverhead()

    def test_nothing_before_the_overlay_was_live(self):
        d = self.d
        d.ILCT_HideTick(1)
        self.assertEqual(self.overhead(), 0)
        self.assertEqual(self.status().held, 0)
        self.assertEqual(self.modes(), NOTHING)

    def test_the_never_draw_switch_not_armed_keeps_everything_stock(self):
        d = self.d
        d.ILCT_HideForceNeverDraw(0)
        self.present()
        d.ILCT_HideTick(1)
        self.assertEqual(self.modes(), NOTHING, 'AUTO: DN-01 not armed counts as a pin off')
        d.ILCT_HideSetForced(1)
        d.ILCT_HideForcePresent(1)
        d.ILCT_HideTick(1)
        self.assertEqual(self.modes(), HIDDEN, 'FORCED_OFF ignores the pins (an unarmed switch skips nothing anyway)')

    def test_an_unreadable_read_keeps_the_piece_held(self):
        d = self.d
        self.present(ELEM_PARTY)
        d.ILCT_HideTick(1)
        self.assertEqual(self.mode(self.addr(self.panel)), ND_SUBTREE)
        tw = self.hw.twin
        tw.poke(self.UI_MANAGER, struct.pack('<Q', 0x10))      # the manager pointer unreadable for a moment
        d.ILCT_HideTick(1)
        self.assertEqual(self.status().held & 1, 1, 'still held')
        self.assertEqual(self.mode(self.addr(self.panel)), ND_SUBTREE)
        c = HideCounters()
        d.ILCT_HideStats(ctypes.byref(c))
        self.assertGreater(c.kept_unreadable, 0)
        self.assertEqual(c.dropped[PIECE_PARTY], 0)
        tw.poke(self.UI_MANAGER, struct.pack('<Q', ctypes.addressof(self.mgr)))
        d.ILCT_HideTick(1)
        self.assertEqual(self.mode(self.addr(self.panel)), ND_SUBTREE, 'the same window once it reads again')
        self.not_live(NOW + 300)
        d.ILCT_HideTick(1)
        self.assertEqual(self.mode(self.addr(self.panel)), ND_NONE, 'leaving the set needs no read')

    def test_a_replaced_window_moves_the_entry(self):
        d = self.d
        self.present(ELEM_PARTY)
        d.ILCT_HideTick(1)
        other = ctypes.create_string_buffer(0x100)
        struct.pack_into('<QQ', other, 0, 0x29BE50, 0)
        struct.pack_into('<I', other, 0x40, 0x2082F)
        struct.pack_into('<Q', self.mgr, 0x10F78, ctypes.addressof(other))   # a new panel; the old one still readable
        d.ILCT_HideTick(1)
        self.assertEqual(self.mode(self.addr(self.panel)), ND_NONE, "the old panel is not the piece's any more")
        self.assertEqual(self.mode(ctypes.addressof(other)), ND_SUBTREE)
        c = HideCounters()
        d.ILCT_HideStats(ctypes.byref(c))
        self.assertEqual(c.dropped[PIECE_PARTY], 1)

    def test_the_watch_clears_the_set_when_the_game_thread_stops(self):
        d = self.d
        d.ILCT_HideSetSignals(1, 0, 0)   # UT-01 and the frame hook silent (never ran)
        self.present(ELEM_PARTY, ELEM_LOG)
        d.ILCT_HideTick(1)
        self.assertEqual(self.status().held, HELD_LIVE)
        d.ILCT_HideWatch(NOW + 500)
        self.assertEqual(self.modes(), HIDDEN, 'a tick 500 ms ago: still running, nothing done')
        d.ILCT_HideWatch(NOW + 1500)
        self.assertEqual(self.status().held, 0)
        self.assertEqual(self.modes(), NOTHING)
        c = HideCounters()
        d.ILCT_HideStats(ctypes.byref(c))
        self.assertEqual((c.orphan_restores, c.watch_deferred), (1, 0))
        self.assert_untouched()

    def test_the_watch_keeps_the_set_while_the_game_runs_on(self):
        d = self.d
        self.present(ELEM_PARTY, ELEM_LOG)
        d.ILCT_HideTick(1)
        later = NOW + 1500
        for label, core, frame in (('UT-01 ran 100 ms ago', later - 100, 0), ('a frame 50 ms ago', 0, later - 50),
                                   ('both recent', later - 10, later - 10)):
            with self.subTest(label):
                d.ILCT_HideSetSignals(1, core, frame)
                d.ILCT_HideWatch(later)
                self.assertEqual(self.status().held, HELD_LIVE, 'still held')
                self.assertEqual(self.modes(), HIDDEN)
        c = HideCounters()
        d.ILCT_HideStats(ctypes.byref(c))
        self.assertEqual((c.orphan_restores, c.watch_deferred), (0, 3))
        d.ILCT_HideSetSignals(1, later - 1000, later - 1200)   # both silent for the threshold
        d.ILCT_HideWatch(later)
        self.assertEqual(self.modes(), NOTHING)
        self.setUp()
        self.present(ELEM_PARTY)
        d.ILCT_HideTick(1)
        d.ILCT_HideSetSignals(1, NOW + 1400, NOW + 1400)
        d.ILCT_HideWatch(NOW + 1500)
        self.assertEqual(self.status().held & 1, 1)
        d.ILCT_HideStale()
        self.assertEqual(self.modes(), NOTHING, "UT-01's stale handler clears it")

    def test_a_core_fault_clears_the_set_once(self):
        d = self.d
        d.ILCT_PatchFault.argtypes = [u32]
        self.present(ELEM_PARTY, ELEM_TARGET, ELEM_LOG)
        d.ILCT_HideTick(1)
        later = NOW + 1500
        d.ILCT_HideSetSignals(1, later - 1000, later - 10)   # UT-01 silent, frames still presented (RENDER live)
        d.ILCT_HideWatch(later)
        self.assertEqual(self.status().held, HELD_LIVE, 'no CORE fault: the game runs on (control)')
        d.ILCT_PatchFault(FAULT_CORE)
        d.ILCT_HideWatch(later + 10)
        self.assertEqual(self.status().held, 0)
        self.assertEqual(self.modes(), NOTHING)
        c = HideCounters()
        d.ILCT_HideStats(ctypes.byref(c))
        self.assertEqual((c.core_fault_restores, c.orphan_restores, c.watch_deferred), (1, 0, 1))
        self.assertEqual(tuple(c.give_backs[:6]), (1,) * 6)
        d.ILCT_HideWatch(later + 2000)
        d.ILCT_HideStats(ctypes.byref(c))
        self.assertEqual(c.core_fault_restores, 1, 'once: nothing held, nothing more to do')

    def test_the_frame_hook_stamps_the_watchs_evidence(self):
        d = self.d
        d.ILCT_OvReset()
        self.assertEqual(d.ILCT_OvLastFrameMs(), 0)
        d.ILCT_SetFixedClock(NOW + 777)
        d.ILCT_OvCall(None, 1)
        self.assertEqual(d.ILCT_OvLastFrameMs(), NOW + 777)

    def test_the_exit_restore_owns_the_pieces_before_it_looks(self):
        src = (Path(__file__).resolve().parents[1] / 'native' / 'coop' / 'src' / 'overlay' / 'hide.cpp').read_text(
            encoding='utf-8')
        body = src[src.index('void restore_at_exit()'):src.index('bool stale_for(')]
        self.assertLess(body.index('own_wait(200)'), body.index('g_held_mask'))
        self.assertIn('own_release();\n        return;', body, 'nothing held: the ownership is released')

    def test_a_reused_address_leaves_the_set(self):
        d = self.d
        self.present(ELEM_PARTY)
        d.ILCT_HideTick(1)
        struct.pack_into('<Q', self.panel, 0, 0x2BF690)      # destroyed; the address now holds another window
        d.ILCT_HideTick(1)
        self.assertEqual(self.mode(self.addr(self.panel)), ND_NONE)
        self.assertEqual(d.ILCT_NdLookup(self.addr(self.panel), 0x2BF690), ND_NONE)
        c = HideCounters()
        d.ILCT_HideStats(ctypes.byref(c))
        self.assertEqual(c.dropped[PIECE_PARTY], 1)

    def test_a_dying_window_stays_in_the_set(self):
        d = self.d
        self.present(ELEM_PARTY)
        d.ILCT_HideTick(1)
        self.assertEqual(d.ILCT_NdLookup(self.addr(self.panel), 0x29BE50), ND_SUBTREE,
                         'kept; the draw gate skips a dying window itself')
        struct.pack_into('<I', self.panel, 0x40, 0x2082F | 0x400)
        d.ILCT_HideTick(1)
        self.assertEqual(self.mode(self.addr(self.panel)), ND_SUBTREE, 'held until it is not the piece\'s window')
        struct.pack_into('<Q', self.mgr, 0x10F78, 0)
        d.ILCT_HideTick(1)
        self.assertEqual(self.mode(self.addr(self.panel)), ND_NONE, 'gone from the HUD: dropped')
        self.assertEqual(self.flags(self.panel), 0x2082F | 0x400, 'no write')

    def picker(self, at):
        tw = self.hw.twin
        tw.poke(self.COMMAND_ACTOR, struct.pack('<I', 3))
        tw.poke(self.COMMAND_FLAG, struct.pack('<I', 1))
        self.d.ILCT_SetFixedClock(at)
        self.present(at=at)

    def picker_modes(self):
        w = self.windows()
        return self.mode(w[0]), self.mode(w[1]), self.mode(w[2]), self.mode(w[3])

    def test_the_stock_picker_panel_hides_while_ours_shows_its_cursor_with_p1_armed(self):
        d = self.d
        d.ILCT_HideForceP1(1)
        self.picker(NOW)
        d.ILCT_HideTick(1)
        self.assertEqual(self.picker_modes(), (ND_SUBTREE, ND_NONE, ND_NONE, ND_SUBTREE),
                         'the grace: panel hidden with no stamp yet; the prompt drawn; the native Target Info hidden')
        self.picker(NOW + 251)
        d.ILCT_HideTick(1)
        self.assertEqual(self.picker_modes(), (ND_NONE, ND_NONE, ND_NONE, ND_SUBTREE),
                         'the stamp stale past the grace: the picker panel comes back, nothing else does')
        d.ILCT_HidePickerShown(NOW + 251)
        d.ILCT_HideTick(1)
        self.assertEqual(self.picker_modes(), (ND_SUBTREE, ND_NONE, ND_NONE, ND_SUBTREE), 'ours shows the cursor')
        self.picker(NOW + 502)
        d.ILCT_HideTick(1)
        self.assertEqual(self.picker_modes()[0], ND_NONE, 'ours stopped showing it: the panel comes back')
        self.assert_untouched()

    def test_no_panel_blink_when_the_picker_opens(self):
        d = self.d
        d.ILCT_HideForceP1(1)
        self.present()
        d.ILCT_HideTick(1)
        party = self.windows()[0]
        self.assertEqual(self.mode(party), ND_SUBTREE, 'battle: hidden')
        gives = HideCounters()
        d.ILCT_HideStats(ctypes.byref(gives))
        before = gives.give_backs[PIECE_PARTY]
        for t in (NOW + 16, NOW + 32, NOW + 48):
            self.picker(t)
            d.ILCT_HideTick(1)
            self.assertEqual(self.mode(party), ND_SUBTREE, f'picker open, {t - NOW} ms: still hidden')
        d.ILCT_HidePickerShown(NOW + 48)
        self.picker(NOW + 280)   # past the grace (opened at +16), the stamp 232 ms old
        d.ILCT_HideTick(1)
        self.assertEqual(self.mode(party), ND_SUBTREE, 'the stamp arrived inside the grace and is fresh')
        d.ILCT_HideStats(ctypes.byref(gives))
        self.assertEqual(gives.give_backs[PIECE_PARTY], before, 'never given back in between')

    def test_a_reopened_picker_gets_a_new_grace(self):
        d = self.d
        d.ILCT_HideForceP1(1)
        self.picker(NOW)
        d.ILCT_HideTick(1)
        self.picker(NOW + 300)
        d.ILCT_HideTick(1)
        self.assertEqual(self.mode(self.windows()[0]), ND_NONE)
        tw = self.hw.twin
        tw.poke(self.COMMAND_FLAG, struct.pack('<I', 0))
        d.ILCT_SetFixedClock(NOW + 316)
        self.present(at=NOW + 316)
        d.ILCT_HideTick(1)
        self.picker(NOW + 332)
        d.ILCT_HideTick(1)
        self.assertEqual(self.mode(self.windows()[0]), ND_SUBTREE, 'the picker closed and opened again: a new grace')

    def test_the_help_line_only_while_p1s_menu_is_ours(self):
        d = self.d
        d.ILCT_HideForceP1(0)
        self.present(ELEM_HELP)
        d.ILCT_HideTick(1)
        self.assertEqual(self.mode(self.addr(self.mgr, self.HUD + 0x0C0)), ND_NONE, "P1 vanilla: the help is P1's")
        self.assertEqual(self.mode(self.addr(self.ti)), ND_SUBTREE, 'the stock TARGET INFO is never drawn all the same')
        d.ILCT_HideForceP1(1)
        d.ILCT_HideTick(1)
        self.assertEqual(self.mode(self.addr(self.mgr, self.HUD + 0x0C0)), ND_SUBTREE)

    def test_with_an_esper_out_the_games_party_list_shows(self):
        d = self.d
        self.present(ELEM_PARTY, ELEM_LOG)
        self.assertEqual(d.ILCT_HideEsper(0), 0)
        self.assertEqual(self.mode(self.addr(self.panel)), ND_SUBTREE)
        self.assertEqual(d.ILCT_HideEsper(1), 1, 'our own list stays away')
        self.assertEqual(self.mode(self.addr(self.panel)), ND_NONE)
        self.assertEqual(d.ILCT_HideEsper(0), 0)
        self.assertEqual(self.mode(self.addr(self.panel)), ND_SUBTREE)

    def test_the_main_menu_gives_everything_back(self):
        d = self.d
        self.present(ELEM_PARTY, ELEM_LOG)
        d.ILCT_HideTick(1)
        self.hw.twin.poke(self.COMMAND_FLAG, struct.pack('<I', 1))
        self.hw.twin.poke(self.COMMAND_ACTOR, struct.pack('<I', 0xD))
        self.not_live(NOW + 16)
        d.ILCT_HideTick(1)
        self.assertEqual(self.mode(self.addr(self.mgr, self.HUD + 0x0C0)), ND_NONE, 'the help: at once')
        self.assertEqual(self.mode(self.addr(self.panel)), ND_SUBTREE, 'the HUD pieces: the hysteresis')
        d.ILCT_SetFixedClock(NOW + 300)
        d.ILCT_HideTick(1)
        self.assertEqual(self.modes(), NOTHING)
        self.hw.twin.poke(self.COMMAND_ACTOR, struct.pack('<I', 0x8001))   # P1's own battle menu: still the field
        self.present()
        d.ILCT_HideTick(1)
        self.assertEqual(self.modes(), HIDDEN)

    def test_the_pause_screen_gives_the_help_back(self):
        d = self.d
        self.present()
        d.ILCT_HideTick(1)
        self.hw.twin.poke(0x209AD28, struct.pack('<Q', 0x1234))
        try:
            d.ILCT_HideTick(1)
            self.assertEqual(self.mode(self.addr(self.mgr, self.HUD + 0x0C0)), ND_NONE)
        finally:
            self.hw.twin.poke(0x209AD28, struct.pack('<Q', 0))

    def test_the_chain_counter_is_a_seam_never_touched(self):
        d = self.d
        self.present()
        d.ILCT_HideTick(1)
        s = self.status()
        self.assertTrue(s.wanted & (1 << PIECE_CHAIN), 'wanted while live')
        self.assertFalse(s.held & (1 << PIECE_CHAIN), 'no window known: never held')
        c = HideCounters()
        d.ILCT_HideStats(ctypes.byref(c))
        self.assertEqual((c.hides[PIECE_CHAIN], c.dropped[PIECE_CHAIN]), (0, 0))

    def test_forced_off_holds_through_pins_off_and_a_silent_overlay(self):
        d = self.d
        d.ILCT_HideSetForced(1)
        d.ILCT_HideForcePresent(1)
        self.present(ELEM_PARTY, ELEM_TARGET)
        d.ILCT_HideTick(1)
        self.assertEqual(self.modes(), HIDDEN)
        d.ILCT_HideForcePins(-1)
        d.ILCT_HideForceLive(0)
        d.ILCT_HideTick(1)
        self.assertEqual(self.modes(), HIDDEN, 'still never drawn')
        d.ILCT_HideForcePresent(0)
        d.ILCT_HideTick(1)
        self.assertEqual(self.modes(), NOTHING, 'the overlay stopped presenting: drawn again')
        d.ILCT_HideForcePresent(1)
        d.ILCT_HideTick(1)
        self.assertEqual(self.modes(), HIDDEN, 'presenting again')
        d.ILCT_HideForceGate(0)
        d.ILCT_HideTick(1)
        self.assertEqual(self.modes(), NOTHING, 'co-op off')
        self.assert_untouched()

    # ---- an element of ours that is not on screen ----
    def forced_hud(self, up=1):
        """The default setting (FORCED_OFF) with the overlay presenting and the HUD up."""
        d = self.d
        d.ILCT_HideSetForced(1)
        d.ILCT_HideForcePresent(1)
        d.ILCT_HideForceHudUp(up)

    def ticks(self, times, served):
        """UI ticks at NOW + each time, the elements in `served` presented just before each one; the held pieces."""
        held = []
        for t in times:
            self.d.ILCT_SetFixedClock(NOW + t)
            for e in served:
                self.d.ILCT_HideNote(e, NOW + t)
            self.d.ILCT_HideTick(1)
            held.append(self.status().held)
        return held

    def test_a_missing_element_gives_its_vanilla_pieces_back_and_no_others(self):
        served = (ELEM_PARTY, ELEM_TARGET, ELEM_LOG)
        for step in (33, 16, 8):   # 30, 60 and 120 frames a second
            for gone, pieces in ((ELEM_PARTY, 1 << PIECE_PARTY), (ELEM_TARGET, 1 << PIECE_TARGET),
                                 (ELEM_LOG, (1 << PIECE_LOGB) | (1 << PIECE_LOGA))):
                with self.subTest(step=step, gone=gone):
                    self.fresh()
                    self.forced_hud()
                    self.assertEqual(set(self.ticks(range(0, 330, step), served)), {HELD_LIVE})
                    last = range(0, 330, step)[-1]
                    rest = [e for e in served if e != gone]
                    times = range(last + step, last + 1000, step)
                    held = self.ticks(times, rest)
                    back = next(t - last for t, h in zip(times, held) if h != HELD_LIVE)
                    self.assertTrue(250 <= back <= 250 + 2 * step, f'given back after {back} ms')
                    self.assertEqual(set(held), {HELD_LIVE, HELD_LIVE & ~pieces}, 'only its own pieces')
                    self.assertEqual(self.d.ILCT_HideUnserved(gone), 1)
                    self.assertEqual(self.ticks((last + 1000 + step,), served), [HELD_LIVE], 'hidden again at once')
                    self.assertEqual(self.d.ILCT_HideUnserved(gone), 0)

    def test_a_short_gap_or_one_long_frame_never_shows_a_vanilla_piece(self):
        served = (ELEM_PARTY, ELEM_TARGET, ELEM_LOG)
        for step in (33, 16, 8):
            for missed in (1, 2, 5):
                with self.subTest(step=step, missed=missed):
                    self.fresh()
                    self.forced_hud()
                    self.ticks(range(0, 330, step), served)
                    for k in range(1, 40):
                        t = 330 + k * step
                        held = self.ticks((t,), served if k % (missed + 1) == 0 else ())
                        self.assertEqual(held, [HELD_LIVE], f'{t} ms')
        self.fresh()
        self.forced_hud()
        self.ticks(range(0, 330, 33), served)
        self.assertEqual(self.ticks((3000, 3033, 3066), ()), [HELD_LIVE] * 3, 'a load hitch: too few ticks yet')
        self.assertEqual(self.ticks((3099,), served), [HELD_LIVE])
        gives = HideCounters()
        self.d.ILCT_HideStats(ctypes.byref(gives))
        self.assertEqual(sum(gives.give_backs), 0)

    def test_nothing_is_missing_while_the_hud_is_down(self):
        served = (ELEM_PARTY, ELEM_TARGET, ELEM_LOG)
        self.forced_hud()
        self.ticks(range(0, 330, 33), served)
        self.d.ILCT_HideForceHudUp(0)      # a scene, a chest's control lock, a menu: ours is down with the game's
        self.assertEqual(set(self.ticks(range(363, 1700, 33), ())), {HELD_LIVE})
        self.d.ILCT_HideForceHudUp(1)      # back up: the hold starts here
        self.assertEqual(set(self.ticks(range(1716, 1716 + 231, 33), ())), {HELD_LIVE})
        self.assertEqual(self.ticks((1960,), served), [HELD_LIVE])

    def test_an_overlay_that_never_draws_the_element_keeps_the_vanilla_one_across_a_menu(self):
        self.forced_hud()
        self.ticks(range(0, 660, 33), (ELEM_PARTY, ELEM_LOG))
        self.assertEqual(self.status().held, HELD_LIVE & ~(1 << PIECE_TARGET))
        self.d.ILCT_HideForceHudUp(0)
        self.ticks(range(660, 990, 33), ())
        self.d.ILCT_HideForceHudUp(1)
        self.assertEqual(set(self.ticks(range(990, 1300, 33), (ELEM_PARTY, ELEM_LOG))),
                         {HELD_LIVE & ~(1 << PIECE_TARGET)}, 'no second wait without a target window')
        self.d.ILCT_HideForceGate(0)
        self.ticks((1333,), ())
        self.assertEqual(self.d.ILCT_HideUnserved(ELEM_TARGET), 0, 'co-op off forgets it')

    def test_the_hud_is_up_only_in_a_world_with_the_heartbeat(self):
        d = self.d
        self.forced_hud(up=-1)
        d.ILCT_OvReset()
        self.assertEqual(d.ILCT_OvAttach(th.TWIN_BASE), 1)
        rec = Record()
        rec.head.epoch, rec.head.flags = EPOCH, 0x0001   # GATE_WORLD
        d.ILCT_IxSessionPublish.argtypes = [P(Record)]
        try:
            for world, beat, gone in ((1, 1, True), (0, 1, False), (1, 0, False)):
                with self.subTest(world=world, beat=beat):
                    self.fresh()
                    self.forced_hud(up=-1)
                    if world:
                        d.ILCT_IxSessionPublish(ctypes.byref(rec))
                    else:
                        d.ILCT_IxSessionWithdraw()
                    held = []
                    for t in range(0, 660, 33):
                        d.ILCT_OvSetHeartbeat(NOW + t if beat else 0, 0x80)
                        held += self.ticks((t,), ())
                    self.assertEqual(held[-1] == 0b110 | 1 << PIECE_MINIMAP, gone, f'{held[-1]:#x}')
                    self.assertEqual(held[7], HELD_LIVE)
        finally:
            d.ILCT_IxSessionWithdraw()
            d.ILCT_OvReset()

    def test_stale_exit_pins_and_the_gate(self):
        d = self.d
        for name, act in (('stale', lambda: d.ILCT_HideStale()), ('exit', lambda: d.ILCT_HideExit()),
                          ('not live', lambda: d.ILCT_HideTick(0)),
                          ('gate shut', lambda: (d.ILCT_HideForceGate(0), d.ILCT_HideTick(1))),
                          ('pins off', lambda: (d.ILCT_HideForcePins(0), d.ILCT_HideTick(1))),
                          ('DN-01 off', lambda: (d.ILCT_HideForceNeverDraw(0), d.ILCT_HideTick(1)))):
            with self.subTest(name):
                self.setUp()
                self.present(ELEM_PARTY, ELEM_TARGET)
                d.ILCT_HideTick(1)
                self.assertEqual(self.modes(), HIDDEN)
                act()
                self.assertEqual((self.modes(), self.overhead()), (NOTHING, 0), name)
                self.assert_untouched()

    def test_the_pins_are_the_exes(self):
        d = self.d
        d.ILCT_HideForcePins(-1)
        d.ILCT_HideSample(NOW)
        s = self.status()
        self.assertEqual((s.pins, s.pin_row), (1, -1), 'HH-V1..HH-V8 stock on the twin')

    def test_the_first_log_window_skips_only_its_own_draw(self):
        d = self.d
        self.present(ELEM_LOG)
        d.ILCT_HideTick(1)
        self.assertEqual(self.mode(self.addr(self.loga)), ND_OWN, 'its child, the log manager, still draws (HD-01)')
        self.assertEqual(d.ILCT_NdLookup(self.addr(self.loga), 0x2C0BE0), ND_OWN)
        c = HideCounters()
        d.ILCT_HideStats(ctypes.byref(c))
        self.assertEqual(c.hides[PIECE_LOGA], 1)
        self.not_live(NOW + 300)
        d.ILCT_HideTick(1)
        self.assertEqual(self.mode(self.addr(self.loga)), ND_NONE)
        d.ILCT_HideStats(ctypes.byref(c))
        self.assertEqual((c.give_backs[PIECE_LOGA], c.dropped[PIECE_LOGA]), (1, 0))
        self.assert_untouched()

    def test_the_first_log_window_follows_the_log_element(self):
        d = self.d
        d.ILCT_HideForceElements(3)
        self.present()
        d.ILCT_HideTick(1)
        self.assertEqual((self.mode(self.addr(self.loga)), self.mode(self.addr(self.logb))), (ND_NONE, ND_NONE))
        d.ILCT_HideForceElements(7)
        d.ILCT_HideTick(1)
        self.assertEqual(self.mode(self.addr(self.loga)), ND_OWN)
        d.ILCT_HideForceElements(3)
        d.ILCT_HideTick(1)
        self.assertEqual(self.mode(self.addr(self.loga)), ND_NONE, 'out at once, still live')
        self.assertEqual(self.mode(self.addr(self.panel)), ND_SUBTREE, 'the other pieces stay')

    def test_the_first_log_window_only_on_its_own_handler(self):
        d = self.d
        for name, handler, flags in (('another window', 0x29E110, 0x82F), ('being destroyed', 0x2C0BE0, 0x82F | 0x400)):
            with self.subTest(name):
                self.setUp()
                struct.pack_into('<Q', self.loga, 0, handler)
                struct.pack_into('<I', self.loga, 0x40, flags)
                self.present()
                d.ILCT_HideTick(1)
                self.assertEqual(self.mode(self.addr(self.loga)), ND_NONE)
                self.assertFalse(self.status().held & (1 << PIECE_LOGA), 'never held')

    def test_a_replaced_first_log_window_leaves_the_set(self):
        d = self.d
        self.present(ELEM_LOG)
        d.ILCT_HideTick(1)
        self.assertEqual(self.mode(self.addr(self.loga)), ND_OWN)
        struct.pack_into('<Q', self.loga, 0, 0x29E110)
        d.ILCT_HideTick(1)
        self.assertEqual(self.mode(self.addr(self.loga)), ND_NONE)
        self.assertFalse(self.status().held & (1 << PIECE_LOGA))
        c = HideCounters()
        d.ILCT_HideStats(ctypes.byref(c))
        self.assertEqual((c.give_backs[PIECE_LOGA], c.dropped[PIECE_LOGA]), (0, 1))


# ---- the feed ---------------------------------------------------------------------------------------------------------------
class FeedTest(HudCase):
    def test_the_action_gauge_as_the_native_row(self):
        d = self.d
        self.assertEqual(d.ILCT_FeedGauge(0, 0x96, 4, 50, 100), 0xFF, 'no action set')
        self.assertEqual(d.ILCT_FeedGauge(1, 0x21F, 4, 50, 100), 0xFF, 'not a battle action')
        self.assertEqual(d.ILCT_FeedGauge(1, 0x96, 0, 50, 100), 0xFF, 'no state')
        self.assertEqual(d.ILCT_FeedGauge(1, 0x96, 2, 50, 100), 0, 'pre-charge')
        self.assertEqual(d.ILCT_FeedGauge(1, 0x96, 4, 35, 100), 35)
        self.assertEqual(d.ILCT_FeedGauge(1, 0x96, 4, 700, 1000), 70)
        self.assertEqual(d.ILCT_FeedGauge(1, 0x96, 4, 50, 0), 50, 'need 0 counts as 100')
        self.assertEqual(d.ILCT_FeedGauge(1, 0x96, 8, 200, 100), 100)
        self.assertEqual(d.ILCT_FeedGauge(1, 0x96, 9, 0, 100), 100, 'executing')

    def test_the_mist_gauge_as_the_native_row(self):
        mist = self.d.ILCT_FeedMist   # points, one bar's size, whole charges, bars
        self.assertEqual(mist(0, 120, 0, 3), 0)
        self.assertEqual(mist(60, 120, 0, 3), 50)
        self.assertEqual(mist(119, 120, 0, 3), 99, 'never whole before the game counts it')
        self.assertEqual(mist(120, 120, 1, 3), 100)
        self.assertEqual(mist(300, 120, 2, 3), 250)
        self.assertEqual(mist(360, 120, 3, 3), 300)
        self.assertEqual(mist(120, 120, 0, 0), 0, 'the game stores points before the first licence')
        self.assertEqual(mist(999, 120, 9, 2), 200, 'no more than its bars')
        self.assertEqual(mist(120, 120, 0, 1), 99, 'the charge count decides what is whole')
        self.assertEqual(mist(10, 120, 1, 2), 100, 'the maximum moved: the charge is still payable')
        for bar in (0, -5):
            self.assertEqual(mist(50, bar, 0, 2), 0, 'no size, no division')
        self.assertEqual(mist(-20, 120, 0, 2), 0)
        self.assertEqual(mist(32767, 1, 0, 3), 99)
        self.assertEqual(mist(100, 120, 0, 4), 0, 'the party panel has no fourth bar')

    @unittest.skipUnless(GAME, 'requires IVALICE_LEGACY_GAME (the exe is read)')
    def test_the_record_fields_are_the_party_panels(self):
        read = tbl.read_exe
        # The party-HUD filler: movsx eax, [r14+6]; mov [rdi+38h], eax and [r14+4Eh] -> +86h, [r14+37h] -> +87h.
        self.assertEqual(read(0x329430, 5).hex(), '410fbf4606')
        self.assertEqual(read(0x329441, 11).hex(), '410fb6464e888786000000')
        self.assertEqual(read(0x32944C, 11).hex(), '410fb64637888787000000')
        # The charge count: [rdi+6] / [rdi+28h] -> [rdi+4Eh].
        self.assertEqual(read(0x30E089, 4).hex(), '0fb74f28')
        self.assertEqual(read(0x30E0B5, 4).hex(), '0fbf4706')
        self.assertEqual(read(0x30E0BD, 2).hex(), 'f7f9')
        self.assertEqual(read(0x30E111, 3).hex(), '885f4e')


# ---- the Legacy script states -----------------------------------------------------------------------------------------------
class StatesTest(HudCase):
    def test_names_and_live_words(self):
        d = self.d
        self.assertEqual(d.ILCT_StTagName(TAG_SUNDER), b'SUNDER')
        self.assertEqual(d.ILCT_StTagName(99), b'')
        self.assertEqual([d.ILCT_StWordLabel(k) for k in (1, 2, 3)], [b'Guard', b'Cadence', b'Flow'])
        names = [d.ILCT_StChainName(k) for k in range(17)]
        self.assertEqual((names[0], names[16]), (b'', b''))
        self.assertEqual(len(set(names)), 16, 'a name of its own for every code')
        self.assertEqual([d.ILCT_StTagName(k + 3) for k in range(CHAIN_INFERNO, CHAIN_ARK_BLAST + 1)],
                         [n.upper() for n in names[CHAIN_INFERNO:16]])
        self.assertEqual([d.ILCT_StWordLive(WORD_CHAIN, v) for v in (0, 8, 9, 15, 16)], [0, 0, 1, 1, 0])
        self.assertEqual([d.ILCT_StWordLive(WORD_GUARD, v) for v in (1, 2)], [0, 1])
        self.assertEqual([d.ILCT_StWordLive(WORD_CADENCE, v) for v in (0, 1)], [0, 1])
        self.assertEqual([d.ILCT_StWordLive(WORD_FLOW, v) for v in (9, 10)], [0, 1])

    def test_resolve_through_the_record_map(self):
        d = self.d
        recs = (u64 * 3)(0xAAA0, 0xBBB0, 0xCCC0)
        hands = (u32 * 3)(0x200001, 0x200002, 0x100001)
        d.ILCT_StMap(recs, hands, 3)
        p = HudStates()
        p.foe_count, p.word_count, p.proc_count = 2, 1, 2
        p.foes[0] = HudFoe(0xAAA0, FOE_BROKEN, 7, 25, 2, 0, 255, CHAIN_INFERNO, 6)
        p.foes[1] = HudFoe(0xDEAD, FOE_BROKEN, 3, 0, 0, 0, 255)
        p.words[0] = HudWord(0, WORD_GUARD, 3)
        p.procs[0] = HudProc(0xCCC0, TAG_SUNDER, (0, 0, 0), 300)
        p.procs[1] = HudProc(0xEEEE, TAG_BREAK, (0, 0, 0), 0)
        out = StatesRecord()
        self.assertEqual(d.ILCT_StResolve(ctypes.byref(p), NOW, ctypes.byref(out)), 1)
        self.assertEqual((out.foe_count, out.foes[0].handle, out.foes[0].broken_s), (1, 0x200001, 7),
                         'an unknown record is left out')
        self.assertEqual((out.foes[0].chain, out.foes[0].chain_s), (CHAIN_INFERNO, 6))
        self.assertEqual((out.word_count, out.words[0].member, out.words[0].value), (1, 0, 3))
        self.assertEqual((out.proc_count, out.procs[0].handle, out.procs[0].at_ms), (1, 0x100001, NOW - 300))
        self.assertEqual(d.ILCT_StProcFor(addr(out), 0x100001, NOW - 400, NOW), TAG_SUNDER)
        self.assertEqual(d.ILCT_StProcFor(addr(out), 0x100001, NOW - 100, NOW), TAG_SUNDER, 'within 250 ms of the line')
        self.assertEqual(d.ILCT_StProcFor(addr(out), 0x100001, NOW, NOW), 0, 'fired 300 ms before the line: not its')
        self.assertEqual(d.ILCT_StProcFor(addr(out), 0x100001, NOW + 500, NOW + 500), 0, 'a later line: not its')
        self.assertEqual(d.ILCT_StProcFor(addr(out), 0x100001, NOW - 400, NOW + 3000), 0, 'expired')

    def push(self, p: HudStates, length=None) -> int:
        p.header = Header(ABI_MAGIC, 1, REC_HUD_STATES, ctypes.sizeof(HudStates), 1)
        n = ctypes.sizeof(HudStates) if length is None else length
        out = (u8 * 16)()
        return self.d.ILC_Bridge(OP_PUSH_HUD_STATES, ctypes.addressof(p), n, ctypes.addressof(out), 16)

    def test_the_bridge_op_validates_and_keeps_the_push(self):
        d = self.d
        d.ILCT_StReset()
        good = HudStates()
        good.foe_count, good.word_count, good.proc_count = 1, 1, 1
        good.foes[0] = HudFoe(0xAAA0, FOE_CROWNED | FOE_BROKEN, 7, 25, 2, 1, 3)
        good.words[0] = HudWord(4, WORD_CADENCE, 4)
        good.procs[0] = HudProc(0xAAA0, TAG_SUNDER, (0, 0, 0), 100)
        before = d.ILCT_StPushes()
        self.assertEqual(self.push(good), 0)
        self.assertEqual(d.ILCT_StPushes(), before + 1)

        def variant(fn):
            p = HudStates.from_buffer_copy(good)
            fn(p)
            return p
        cases = {
            'broken over 60 s': (variant(lambda p: setattr(p.foes[0], 'broken_s', 61)), E_BAD_FIELD),
            'dent over 50%': (variant(lambda p: setattr(p.foes[0], 'dent_pct', 51)), E_BAD_FIELD),
            'tired over 4': (variant(lambda p: setattr(p.foes[0], 'tired', 5)), E_BAD_FIELD),
            'an unknown chain code': (variant(lambda p: setattr(p.foes[0], 'chain', 16)), E_BAD_FIELD),
            'chain seconds without a chain': (variant(lambda p: setattr(p.foes[0], 'chain_s', 3)), E_CONFLICT),
            'a chain word for an element': (variant(lambda p: p.words.__setitem__(0, HudWord(4, WORD_CHAIN, CHAIN_DARK))),
                                            E_BAD_FIELD),
            'a foe without a record': (variant(lambda p: setattr(p.foes[0], 'record', 0)), E_BAD_FIELD),
            'an unused foe not zero': (variant(lambda p: setattr(p.foes[3], 'flags', 1)), E_BAD_FIELD),
            'foe_count over 8': (variant(lambda p: setattr(p, 'foe_count', 9)), E_BAD_FIELD),
            'a word beyond the party ids': (variant(lambda p: setattr(p.words[0], 'member', 40)), E_BAD_FIELD),
            'a word without a kind': (variant(lambda p: setattr(p.words[0], 'kind', 0)), E_BAD_FIELD),
            'a proc without a tag': (variant(lambda p: setattr(p.procs[0], 'tag', 0)), E_BAD_FIELD),
            'a proc older than 5 s': (variant(lambda p: setattr(p.procs[0], 'age_ms', 5001)), E_BAD_FIELD),
            'a reserved byte': (variant(lambda p: p.reserved.__setitem__(0, 1)), E_BAD_FIELD),
            'a crown element 9': (variant(lambda p: setattr(p.foes[0], 'crown_element', 9)), E_BAD_FIELD),
            'crowned without an element': (variant(lambda p: setattr(p.foes[0], 'crown_element', 255)), E_CONFLICT),
        }
        for name, (p, want) in cases.items():
            with self.subTest(name):
                self.assertEqual(self.push(p), want)
        self.assertEqual(self.push(good, length=ctypes.sizeof(HudStates) - 8), E_BAD_LENGTH)
        bad_type = HudStates.from_buffer_copy(good)
        out = (u8 * 16)()
        bad_type.header = Header(ABI_MAGIC, 1, 3, ctypes.sizeof(HudStates), 1)
        self.assertEqual(d.ILC_Bridge(OP_PUSH_HUD_STATES, ctypes.addressof(bad_type), ctypes.sizeof(HudStates),
                                      ctypes.addressof(out), 16), E_BAD_TYPE)
        self.assertEqual(d.ILCT_StPushes(), before + 1, 'nothing refused was kept')


# ---- the seat colours of the world marks ----------------------------------------------------------------------------------
class SeatColourTest(HudCase):
    def cluts(self, colours):
        c = (u8 * 4)(*colours)
        out = (u8 * 4)()
        self.d.ILCT_WmLineCluts(c, out)
        return list(out)

    def test_every_seat_its_own_palette_never_the_gambit_white(self):
        self.assertEqual(self.cluts([COLOUR_SAPPHIRE, COLOUR_EMERALD, COLOUR_AMETHYST, COLOUR_BRONZE]), [0, 3, 5, 4])
        # The default characters (Vaan sapphire, Ashe pink, Fran amethyst, Balthier bronze): pink cannot take purple.
        self.assertEqual(self.cluts([COLOUR_SAPPHIRE, COLOUR_PINK, COLOUR_AMETHYST, COLOUR_BRONZE]), [0, 1, 5, 4])
        self.assertEqual(self.cluts([COLOUR_PINK, COLOUR_GOLD, COLOUR_BRONZE, COLOUR_NONE]), [5, 4, 1, 0xFF])
        for combo in ([COLOUR_BRONZE] * 4, [COLOUR_PINK] * 4, list(range(4)), [3, 4, 5, 6]):
            self.assertNotIn(6, self.cluts(combo), combo)

    def test_pink_and_bronze_gems_are_tinted(self):
        rgb = (u32 * 3)()
        self.assertEqual(self.d.ILCT_WmGemTint(COLOUR_SAPPHIRE, rgb), 0)
        self.assertEqual(list(rgb), [0x80, 0x80, 0x80])
        self.assertEqual(self.d.ILCT_WmGemTint(COLOUR_PINK, rgb), 1)
        self.assertEqual(rgb[0], 0xFF, 'its strongest channel at full')
        self.assertTrue(rgb[0] > rgb[2] > rgb[1], 'pink: red over blue over green')
        self.assertEqual(self.d.ILCT_WmGemTint(COLOUR_BRONZE, rgb), 1)
        self.assertTrue(rgb[0] > rgb[1] > rgb[2], 'bronze: red over green over blue')


# ---- the Wait engine's freeze view (wait::freeze, unchanged) -----------------------------------------------------------------------------------------
class WaitFreezeTest(HudCase):
    def test_frozen_after_each_decision(self):
        d = self.d
        base = dict(readable=1, active_mode=0, in_play=1)
        for kw, action, want in ((dict(held=1), 0, 1), (dict(held=0), 1, 1), (dict(held=1), 2, 0), (dict(held=0), 0, 0),
                                 (dict(held=1, active_mode=1), 0, 0), (dict(held=1, in_play=0), 0, 0),
                                 (dict(held=1, readable=0), 0, 0)):
            i = EngineIn(**{**base, **kw})
            o = EngineOut(action=action)
            self.assertEqual(d.ILCT_WaitFrozenAfter(ctypes.byref(i), ctypes.byref(o)), want, (kw, action))


# ---- HP warning steps and rare drops (mockup v4) ---------------------------------------------------------
HP_NORMAL, HP_WARNING, HP_CRIT, HP_DOWN = range(4)
HP_WARN_C = tov.rgba(255, 222, 64)      # colors.hp_warn (Bold Modern)
DROP_RARE_C = tov.rgba(255, 140, 190)    # colors.drop_rare
ST_KO, ST_HP_CRITICAL, ST_BUBBLE = 1 << 0, 1 << 29, 1 << 28


class ReviewFixTest(HudCase):

    def test_the_party_list_switched_off_draws_nothing(self):
        qs, o = self.element(EL_PARTY, snap=snapshot(), rows=rows_record(), feed=feed_record(), boss=2)
        self.assertEqual((len(qs), o.drawn & 1), (0, 0))
        qs, o = self.element(EL_PARTY, snap=snapshot(), rows=rows_record(), feed=feed_record())
        self.assertEqual(o.drawn & 1, 1)

    def test_a_long_expanded_log_keeps_its_newest_lines(self):
        v = log_view(lines=20)
        v.flags |= tbl.VIEW_EXPANDED
        for k in range(20):
            v.lines[k].touched_ms = v.lines[k].born_ms = NOW - 1000
        budget = self.budgets[2]
        qs, o = self.element(EL_LOG, budget=budget, log=v, feed=feed_record(chain=12))
        self.assertEqual(o.drawn & 4, 4, 'the log is drawn (and stamped)')
        self.assertLessEqual(len(qs), budget)
        full, _ = self.element(EL_LOG, budget=6000, log=v, feed=feed_record(chain=12))
        self.assertGreater(len(full), budget, 'the view does not fit the budget whole')
        ys = sorted({round(q.y0) for q in qs if q.mode == tov.QM_SDF and q.y0 > 70 + self.boss_dy * 0})
        self.assertLess(min(ys), 100, 'the kept lines start at the first row (the gap closed)')

    def test_a_new_line_slides_the_full_log_up(self):
        v = log_view(lines=20)
        v.flags |= tbl.VIEW_EXPANDED
        v.expanded_lines = 5
        for k in range(20):
            v.lines[k].touched_ms = v.lines[k].born_ms = NOW - 1000
        settled, _ = self.element(EL_LOG, log=v, feed=feed_record(chain=0))
        v.lines[19].born_ms = NOW - 1
        sliding, _ = self.element(EL_LOG, log=v, feed=feed_record(chain=0))
        top = lambda qs: min(q.y0 for q in qs if q.mode == tov.QM_SDF and q.y0 > 70)
        self.assertGreater(top(sliding), top(settled) + 20, 'starts about one row lower')
        v.lines[19].born_ms = NOW - 1000
        again, _ = self.element(EL_LOG, log=v, feed=feed_record(chain=0))
        self.assertAlmostEqual(top(again), top(settled), delta=0.5)

    def test_the_log_header_reads_battle_log_left_and_the_chain_right(self):
        qs, _ = self.element(EL_LOG, log=log_view(lines=1), feed=feed_record(chain=12))
        head = [q for q in qs if q.mode == tov.QM_SDF and q.y1 < 82]
        self.assertTrue(head)
        self.assertLess(min(q.x0 for q in head), self.log_x + 20, "the title starts at the log's left edge")
        self.assertGreater(max(q.x1 for q in head), self.log_right - 20, 'the chain ends at its right edge')
        for chain in (0, 1):
            no_chain, _ = self.element(EL_LOG, log=log_view(lines=1), feed=feed_record(chain=chain))
            head = [q for q in no_chain if q.mode == tov.QM_SDF and q.y1 < 82]
            self.assertLess(max(q.x1 for q in head), self.log_x + 260, 'without a chain only the title, on the left')


class HpStepTest(HudCase):
    def test_the_thresholds(self):
        d = self.d
        self.assertEqual(d.ILCT_HsHpStep(1001, 2000, 0), HP_NORMAL)
        self.assertEqual(d.ILCT_HsHpStep(1000, 2000, 0), HP_WARNING, 'exactly half: warning')
        self.assertEqual(d.ILCT_HsHpStep(401, 2000, 0), HP_WARNING)
        self.assertEqual(d.ILCT_HsHpStep(399, 2000, 0), HP_CRIT, 'below a fifth: the critical test of the game')
        self.assertEqual(d.ILCT_HsHpStep(1500, 2000, ST_HP_CRITICAL), HP_CRIT, 'the HP Critical status itself')
        self.assertEqual(d.ILCT_HsHpStep(700, 2000, 0), HP_WARNING)
        self.assertEqual(d.ILCT_HsHpStep(700, 2000, ST_BUBBLE), HP_CRIT, 'Bubble doubles max for the critical test')
        self.assertEqual(d.ILCT_HsHpStep(0, 2000, 0), HP_DOWN)
        # One effective max: under Bubble the warning step is half of the doubled max too.
        self.assertEqual(d.ILCT_HsHpStep(1500, 2000, ST_BUBBLE), HP_WARNING, '1500 of 4000')
        self.assertEqual(d.ILCT_HsHpStep(2100, 2000, ST_BUBBLE), HP_NORMAL)
        self.assertEqual(d.ILCT_HsHpStep(500, 2000, ST_KO), HP_DOWN)

    def test_number_and_gauge_take_the_step_colour(self):
        warn, _ = self.element(EL_PARTY, snap=snapshot(hp=(1000, 1402, 2000, 1120)), rows=rows_record(),
                               feed=feed_record())
        self.assertIn(HP_WARN_C, colours_of(warn), 'Vaan at 1000 / 2210: yellow number and fill')
        self.assertNotIn(LOW_HP_CORE, colours_of(warn))
        crit, _ = self.element(EL_PARTY, snap=snapshot(hp=(1834, 1402, 300, 1120)), rows=rows_record(),
                               feed=feed_record())
        self.assertIn(LOW_HP_CORE, colours_of(crit), 'Basch critical: red with the glow')
        calm, _ = self.element(EL_PARTY, snap=snapshot(hp=(2200, 1600, 2400, 1300)), rows=rows_record(),
                               feed=feed_record())
        self.assertNotIn(HP_WARN_C, colours_of(calm))
        self.assertNotIn(LOW_HP_CORE, colours_of(calm))


class RareDropTest(HudCase):
    def test_what_rare_means(self):
        d = self.d
        self.assertEqual(d.ILCT_HsDropRare(0, 0x02), 1, 'a drop flagged rare (the rare and very rare slots 2-3)')
        self.assertEqual(d.ILCT_HsDropRare(0, 0x00), 0, 'a common drop')
        self.assertEqual(d.ILCT_HsDropRare(2, 0x00), 1, 'a special drop (Monograph, Canopic Jar)')
        self.assertEqual(d.ILCT_HsDropRare(1, 0x00), 0, 'a steal')

    def test_the_mark_and_colour_only_on_rare_drops(self):
        v = ti_view()
        plain, _ = self.element(EL_TARGET, ti=v)
        self.assertNotIn(DROP_RARE_C, colours_of(plain))
        v.drops[0].flags = 0x02
        rare, _ = self.element(EL_TARGET, ti=v)
        self.assertIn(DROP_RARE_C, colours_of(rare))
        self.assertGreater(len(rare), len(plain), 'the diamond mark')


# ---- the carousel (long names move from one side to the other) ----------------------------------------------------------
class CarouselTest(HudCase):
    SPEED, HOLD = 40.0, 1000

    def off(self, t, since=0, text_w=300.0, col_w=200.0):
        return self.d.ILCT_MqOffset(t, since, text_w, col_w, self.SPEED, self.HOLD)

    def test_short_text_never_moves(self):
        for t in (0, 500, 1500, 5000, 99999):
            self.assertEqual(self.off(t, text_w=150.0), 0.0)
            self.assertEqual(self.off(t, text_w=200.0), 0.0, 'exactly the column')

    def test_long_text_hits_both_ends_with_holds(self):
        travel, glide = 100.0, 2500   # 100 units at 40 units/s
        self.assertEqual(self.off(0), 0.0)
        self.assertEqual(self.off(999), 0.0, 'holds 1 s at the start')
        self.assertAlmostEqual(self.off(1000 + glide // 2), travel / 2, delta=0.5, msg='glides at 40 units/s')
        self.assertAlmostEqual(self.off(1000 + glide), travel, delta=0.01, msg='reaches the end')
        self.assertAlmostEqual(self.off(1000 + glide + 999), travel, delta=0.01, msg='holds 1 s at the end')
        self.assertAlmostEqual(self.off(2000 + glide + glide // 2), travel / 2, delta=0.5, msg='glides back')
        self.assertEqual(self.off(2 * 1000 + 2 * glide), 0.0, 'and starts over')
        for t in range(0, 20000, 37):
            self.assertTrue(0.0 <= self.off(t) <= travel, t)

    def test_restart_on_focus_change(self):
        self.assertGreater(self.off(3000), 0.0)
        self.assertEqual(self.off(3000, since=2500), 0.0, 'the cursor arrived 0.5 s ago: still holding the start')
        self.assertEqual(self.off(3000, since=4000), 0.0, 'a focus in the future: in place')

    def test_clipping_never_exceeds_the_column(self):
        name = b'Magicks & Technicks of the Old Kingdom'
        x, col = 400.0, 150.0
        for t, focused in ((0, 1), (1800, 1), (4000, 1), (9000, 1), (4000, 0)):
            out = (Quad * 400)()
            n = self.d.ILCT_MqText(name, x, col, t, 0, focused, out, 400)
            qs = list(out[:n])
            self.assertGreater(n, 4)
            self.assertGreaterEqual(min(q.x0 for q in qs), x - 0.01, t)
            self.assertLessEqual(max(q.x1 for q in qs), x + col + 0.01, t)
            self.assertEqual(self.d.ILCT_MqClipOn(), 0, 'the batch clip is restored')
        out = (Quad * 400)()
        n = self.d.ILCT_MqText(name, x, col, 0, 0, 0, out, 400)
        right = [q for q in out[:n] if q.x1 > x + col - 6]
        self.assertTrue(any((q.c[1] >> 24) < (q.c[0] >> 24) or (q.c[1] >> 24) < 0xE0 for q in right),
                        'unfocused: the start shows, softly faded at the clipped edge (no dots)')

    def test_a_short_name_is_plain_text(self):
        out = (Quad * 100)()
        n = self.d.ILCT_MqText(b'Cure', 400.0, 150.0, 1234, 0, 1, out, 100)
        self.assertGreater(n, 0)
        self.assertLess(max(q.x1 for q in out[:n]), 400.0 + 80.0)


# ---- the windows' built-in help lines fit the footer in every theme ------------------------------------------------------
THEMES = Path(os.environ.get('ILC_HUD_THEMES', 'missing-hud-themes'))
FOOTER_W = 235.0        # the 275-unit window's footer text width (scene.h slot_layout), with margin


def theme_measure(theme_dir: Path):
    d = (theme_dir / 'atlas' / 'theme.atlas').read_bytes()
    magic, ver, faces, icons, em, spread, w, h = struct.unpack_from('<4sHHHHHHH', d, 0)
    assert magic == b'ILCA', magic
    ng, nk, nr = struct.unpack_from('<III', d, 18)
    off = 18 + 12 + 32 + 8 * (faces + 1)
    adv = {}
    for i in range(ng):
        code, face, x, y, gw, gh, bx, by, a64 = struct.unpack_from('<IBxxxHHHHhhi', d, off + 24 * i)
        adv[(face, code)] = a64
    off += 24 * ng
    kern = {}
    for i in range(nk):
        f, left, right, k64 = struct.unpack_from('<BxxxIIi', d, off + 16 * i)
        kern[(f, left, right)] = k64

    def measure(text: str, size: float, face=0) -> float:
        total, prev = 0, None
        for ch in text:
            c = ord(ch)
            total += adv.get((face, c), adv.get((face, ord('?')), 0))
            if prev is not None:
                total += kern.get((face, prev, c), 0)
            prev = c
        return total / 64.0 * size / em
    return measure


class HelpFitTest(HudCase):
    def builtin(self):
        out, k = [], 0
        while True:
            s = self.d.ILCT_HmBuiltinHelp(k)
            if s is None:
                return out
            out.append(s.decode())
            k += 1

    def lines(self):
        texts = self.builtin()
        self.assertGreater(len(texts), 15)
        return texts   # no cost suffix: the MP column carries the charged cost

    def test_every_help_line_fits_the_footer_in_the_stand_in_font(self):
        for t in self.lines():
            w = self.d.ILCT_OvMeasure(tov.FACE_BODY, 17.0, t.encode(), len(t))
            self.assertLessEqual(w, FOOTER_W, f'{t!r}: {w:.1f}')

    @unittest.skipUnless(THEMES.is_dir(), 'set ILC_HUD_THEMES to the theme packages')
    def test_every_help_line_fits_the_footer_in_all_three_themes(self):
        import json
        for name in ('legacy-bold', 'legacy-humanist', 'legacy-crisp'):
            theme = THEMES / name
            size = json.loads((theme / 'theme.json').read_text(encoding='utf-8'))['sizes']['help']
            measure = theme_measure(theme)
            for t in self.lines():
                with self.subTest(theme=name, text=t):
                    self.assertLessEqual(measure(t, size), FOOTER_W, f'{name} {t!r} at {size}')


# ---- WARP: the whole HUD ---------------------------------------------------------------------------------------------------
@native_test
class WarpHudTest(unittest.TestCase):
    W, H = 1920, 1080

    @classmethod
    def setUpClass(cls):
        cls.d = declare(tov.declare(fresh_test_dll()))
        cls.renderer = cls.d.ILCT_OvWarpInit(cls.W, cls.H, tov.R8G8B8A8_UNORM)
        if cls.renderer == 0:
            raise unittest.SkipTest('no D3D11 WARP device on this machine')

    @classmethod
    def tearDownClass(cls):
        cls.d.ILCT_ThSelectDefault()
        cls.d.ILCT_OvWarpFree()

    # The built-in themes (Phase 8): C the default, A, B. Each render is written once per theme.
    BUILTINS = (('legacy-bold', 0), ('legacy-humanist', 1), ('legacy-crisp', 2))

    def select(self, k):
        what = ctypes.create_string_buffer(96)
        self.d.ILCT_ThSelectBuiltin.argtypes = [u32, ctypes.c_char_p, u32]
        self.d.ILCT_ThSelectBuiltin.restype = i32
        self.assertEqual(self.d.ILCT_ThSelectBuiltin(k, what, 96), 1, what.value)

    def pixels(self) -> bytes:
        buf = (u8 * (self.W * self.H * 4))()
        self.assertEqual(self.d.ILCT_OvWarpRead(buf, len(buf)), len(buf))
        return bytes(buf)

    def alpha_at(self, px, x0, y0, x1, y1) -> int:
        n = 0
        for y in range(y0, y1, 2):
            row = y * self.W * 4
            n += sum(1 for x in range(x0, x1, 2) if px[row + x * 4 + 3] != 0)
        return n

    def render(self, name, view, snap, feed, ti, log, states, p1=1):
        self.d.ILCT_OvWarpClear(0)
        info, o = tov.FrameInfo(), Output()
        r = self.d.ILCT_OvWarpHud(addr(view), addr(snap), addr(rows_record()), addr(feed), addr(ti), addr(log),
                                  addr(states), NOW, 0, p1, ctypes.byref(info), ctypes.byref(o))
        self.assertEqual(r, tov.DRAWN)
        px = self.pixels()
        if PREVIEW:
            tov.write_png(Path(PREVIEW) / name, self.W, self.H, px)
        return px, o, info

    def test_the_full_combat_hud(self):
        for theme, k in self.BUILTINS:
            with self.subTest(theme=theme):
                self.select(k)
                self.combat(f'warp-hud-combat-{theme}-1920x1080.png')
        self.select(0)
        self.combat('warp-hud-combat-1920x1080.png')

    def test_the_speed_question(self):
        for pace, yes, needed, voted, keys, name in ((2, 1, 2, 0, 0, 'ask'), (1, 1, 2, 0, 1, 'keys'), (2, 2, 3, 1, 0, 'voted')):
            with self.subTest(name=name):
                self.d.ILCT_OvWarpClear(0)
                info = tov.FrameInfo()
                self.assertEqual(self.d.ILCT_OvWarpVote((u8 * 5)(pace, yes, needed, voted, keys), 0, ctypes.byref(info)), tov.DRAWN)
                px = self.pixels()
                self.assertGreater(self.alpha_at(px, 700, 30, 1220, 130), 200)
                self.assertEqual(self.alpha_at(px, 0, 200, self.W, self.H), 0)
                if PREVIEW:
                    tov.write_png(Path(PREVIEW) / f'warp-vote-{name}.png', self.W, self.H, px)

    def combat(self, name):
        v = tov.view_with({0: thm.seat_view(member=0, toggle=True, title='Vaan', help_text='Attack with weapon in hand.'),
                           1: thm.seat_view(kind=thm.WK_TARGET, member=1, rows=3, title='P2 - Fira',
                                            help_text='Target: foes or party'),
                           3: thm.seat_view(member=3, values=True, rows=4, title='P4 - White Magicks',
                                            help_text='Restores HP to one ally.')})
        st = states_record(foes=[Foe(0x200001, FOE_BROKEN | FOE_KING, 7, 25, 2, 0, 0xFF)],
                           words=[Word(0, WORD_GUARD, 2), Word(3, WORD_CADENCE, 4)],
                           procs=[Proc(0x100001 + 1, TAG_SUNDER, (0, 0, 0), NOW - 40)])
        px, o, info = self.render(name, v, snapshot(),
                                  feed_record(chain=12, bars=(3, 2, 1, 0), mist=(150, 200, 60, 0)),
                                  ti_view(), log_view(), st)
        self.assertEqual(o.drawn, 0b111)
        self.assertLess(info.quads, 6144)
        self.assertGreater(self.alpha_at(px, 40, 40, 650, 400), 2000, 'Target Info')
        self.assertGreater(self.alpha_at(px, 1274, 40, 1900, 260), 2000, 'the battle log')
        self.assertGreater(self.alpha_at(px, 1290, 820, 1900, 1070), 3000, 'the party list')
        self.assertEqual(self.alpha_at(px, 700, 30, 1200, 110), 0, 'no Wait line in the top-centre (removed)')
        self.assertEqual(self.alpha_at(px, 700, 400, 1200, 700), 0, 'the middle stays the game\'s')

    def test_the_exploration_hud(self):
        for theme, k in self.BUILTINS:
            with self.subTest(theme=theme):
                self.select(k)
                self.exploration(f'warp-hud-exploration-{theme}-1920x1080.png')
        self.select(0)
        self.exploration('warp-hud-exploration-1920x1080.png')

    def exploration(self, name):
        f = feed_record(acting=(0, 0, 0, 0), bars=(3, 2, 1, 0), mist=(150, 200, 60, 0))
        px, o, _ = self.render(name, tov.view_with({}), snapshot(), f, None, log_view(lines=2), None)
        self.assertEqual(o.drawn & 0b0011, 0b0001, 'the party list; no Target Info without a target')
        self.assertEqual(self.alpha_at(px, 40, 40, 650, 400), 0)


if __name__ == '__main__':
    unittest.main()
