from __future__ import annotations

import ctypes
import json
import math
import re
import struct
import threading
import time
import unittest
from pathlib import Path

import test_coop_hud as th
import test_coop_overlay as tov
from coop_native_support import native_test
from coop_page_support import LuaRuntime, PageEnv
from test_coop_input_service import fresh_test_dll
from test_coop_patch_engine import GAME, TWIN_BASE

u8, u16, u32, u64, i8, i16, i32, f32 = (ctypes.c_uint8, ctypes.c_uint16, ctypes.c_uint32, ctypes.c_uint64,
                                        ctypes.c_int8, ctypes.c_int16, ctypes.c_int32, ctypes.c_float)
P = ctypes.POINTER
S = tov.S
Quad = tov.Quad
NOW = 5_000_000
QCAP = 6144

LABELS_MAX, LABEL_CHARS, ACTIVE_MAX, RESERVE_MAX, PICKS, NAME_CHARS = 12, 24, 4, 5, 6, 20
Head = [('epoch', u32), ('flags', u32), ('generation', u64)]
Labels = S('Labels', Head + [('built_ms', u64), ('list', u64), ('count', u8), ('reserved', u8 * 7),
                             ('text_id', u16 * LABELS_MAX), ('text', (ctypes.c_char * LABEL_CHARS) * LABELS_MAX)])
Card = S('Card', [('member', u16), ('flags', u8), ('seat', u8), ('colour', u32), ('level', u8), ('slot', u8),
                  ('pick_count', u8), ('jobs', u8), ('hp', u32), ('hp_max', u32), ('mp', i16), ('mp_max', i16),
                  ('lp', u32), ('status', u32), ('name', ctypes.c_char * NAME_CHARS)])
Pick = S('Pick', [('id', u8), ('group', u8), ('seconds', i16)])
Active = S('Active', [('m', Card), ('picks', Pick * PICKS)])
Party = S('Party', Head + [('built_ms', u64), ('active_count', u8), ('reserve_count', u8), ('reserved', u8 * 6),
                           ('active', Active * ACTIVE_MAX), ('reserve', Card * RESERVE_MAX)])
State = S('State', [('count', u8), ('cursor', u8), ('focus', u8), ('member_cursor', i8), ('page', u8),
                    ('marked', i8), ('reserved', u8 * 2), ('opened_ms', u64)])
HELP_CHARS = 112
Footer = S('Footer', Head + [('built_ms', u64), ('gil', u32), ('steps', u32), ('hours', u16), ('minutes', u8),
                             ('seconds', u8), ('flags', u8), ('reserved', u8 * 3), ('help_at', u64),
                             ('help', ctypes.c_char * HELP_CHARS)])
FT_GIL, FT_STEPS, FT_TIME, FT_HELP = 1, 2, 4, 8
WantIn = S('WantIn', [('now', u64), ('drawn_ms', u64), ('focus_ms', u64), ('opened_ms', u64), ('option_on', u8),
                      ('coop_on', u8),
                      ('render_live', u8), ('pins_ok', u8), ('gate', u8), ('records', u8), ('other_focus', u8),
                      ('reserved', u8)])
Status = S('Status', [('held', u32), ('why', u32), ('open', u8), ('drawing', u8), ('focus', u8), ('reserved', u8),
                      ('entries', u8), ('reserved3', u8), ('reserved2', u16)])
PIECES = 3
Counters = S('Counters', [('frames', u64), ('hides', u64 * PIECES), ('give_backs', u64 * PIECES),
                          ('silent_restores', u64), ('exit_restores', u64), ('labels_built', u64), ('party_built', u64),
                          ('label_misses', u64), ('footer_hides', u64 * 4), ('footer_give_backs', u64 * 4),
                          ('footer_built', u64)])
NdEntry = S('NdEntry', [('window', u64), ('handler', u64), ('mode', u32), ('reserved', u32)])
NdCounters = S('NdCounters', [('skipped_own', u64), ('skipped_subtree', u64), ('stale', u64), ('publishes', u64)])
Output = S('Output', [('quads', u32), ('rows', u8), ('clusters', u8), ('cards', u8), ('highlight', u8),
                      ('highlight_y', f32), ('parts', u8 * ACTIVE_MAX), ('statuses', u8 * ACTIVE_MAX),
                      ('card_parts', u8 * RESERVE_MAX), ('refused', u8), ('footer', u8), ('hints', u8),
                      ('marked', u16), ('help_x', f32), ('meta_right', f32), ('hints_left', f32)])

VP = ctypes.c_void_p
SIG = {
    'ILCT_DioSizes': ([P(u32), u32], u32),
    'ILCT_DioGate': ([u32, u32, u32, u64, u64, u64], i32), 'ILCT_DioFocus': ([u32, u32, i32], u32),
    'ILCT_DioPresentable': ([P(WantIn)], i32), 'ILCT_DioWanted': ([P(WantIn)], u32),
    'ILCT_DioReset': ([], None), 'ILCT_DioSetBase': ([u64], None), 'ILCT_DioForceGate': ([i32], None),
    'ILCT_DioForcePins': ([i32], None), 'ILCT_DioSetEnabled': ([i32], None), 'ILCT_DioConfigure': ([u32], i32),
    'ILCT_DioDefaultMainMenu': ([], u32), 'ILCT_DioPublish': ([VP, VP], None),
    'ILCT_DioBegin': ([u64, P(State), P(Labels), P(Party)], i32), 'ILCT_DioNoteDrawn': ([u64], None),
    'ILCT_DioWatch': ([u64], None), 'ILCT_DioExit': ([], None), 'ILCT_DioStatus': ([P(Status)], None),
    'ILCT_DioStats': ([P(Counters)], None), 'ILCT_DioSample': ([u64, P(Labels), P(Party)], i32),
    'ILCT_DioCompose': ([P(State), P(Labels), P(Party), u64, P(Quad), u32, P(Output)], u32),
    'ILCT_DioRowTop': ([u32], f32), 'ILCT_DioClusterX': ([u32], f32), 'ILCT_DioCardTop': ([u32], f32),
    'ILCT_DioUpper': ([ctypes.c_char_p, ctypes.c_char_p, u32], u32), 'ILCT_DioFade': ([u64, u64], f32),
    'ILCT_DioConstants': ([P(f32)], None),
    'ILCT_DioFooterPieces': ([u32], u32), 'ILCT_DioHelpTextOf': ([u64, u64, u64, u32, u64], u64),
    'ILCT_DioTargetedMask': ([P(i16), P(u32)], u64), 'ILCT_DioSampleFooter': ([u64, P(Footer)], i32),
    'ILCT_DioPublishFooter': ([VP], None), 'ILCT_DioReadFooter': ([u64, P(Footer)], i32),
    'ILCT_DioComposeFooter': ([P(State), P(Labels), P(Party), VP, u64, P(Quad), u32, P(Output)], u32),
    'ILCT_DioComposeWindow': ([P(State), P(Labels), P(Party), VP, u64, u32, u32, P(Quad), u32, P(Output)], u32),
    'ILCT_DioDrawingNow': ([u64, u64], i32),
    'ILCT_DioHints': ([u32, u32, i32, P(u8)], u32), 'ILCT_DioPlayTime': ([u32, u32, u32, ctypes.c_char_p, u32], u32),
    'ILCT_DioCommandHelp': ([u32], ctypes.c_char_p), 'ILCT_DioPartyHelp': ([], ctypes.c_char_p),
    'ILCT_DioSwapPrompt': ([VP, i32, ctypes.c_char_p, u32], u32),
    'ILCT_HideReset': ([], None), 'ILCT_HideForcePins': ([i32], None), 'ILCT_HideSetForced': ([i32], None),
    'ILCT_NdReset': ([], None), 'ILCT_NdDecide': ([VP, u64], u32), 'ILCT_NdSet': ([u32, VP, u32], i32),
    'ILCT_NdClear': ([u32], None), 'ILCT_NdCount': ([u32], u32), 'ILCT_NdFind': ([u64, P(NdEntry)], i32),
    'ILCT_NdLookup': ([u64, u64], u32), 'ILCT_NdPokeSeq': ([u32, u32], None), 'ILCT_NdSeq': ([u32], u32),
    'ILCT_NdForceReady': ([i32], None), 'ILCT_NdSetBase': ([u64], None), 'ILCT_NdHandler': ([u64, P(u64)], i32),
    'ILCT_NdStats': ([P(NdCounters)], None),
}

FOCUS_NONE, FOCUS_LIST, FOCUS_PARTY = 0, 1, 2
# Back buffers: 16:9 (within a pixel), 16:10, 21:9, 43:18 and 32:9.
WINDOWS_16_9 = ((1366, 768), (1920, 1080), (2560, 1440), (3840, 2160))
WINDOWS_OTHER = ((1920, 1200), (2560, 1080), (3440, 1440), (5120, 1440))


def window_px(w, h, x, y):
    """A canvas point in the window: the 1920x1080 canvas centred, as batch.cpp make_space."""
    s = min(w / 1920, h / 1080)
    return (w - 1920 * s) / 2 + x * s, (h - 1080 * s) / 2 + y * s
PART_SEAT, PART_NAME, PART_LEVEL, PART_HP, PART_MP, PART_LP, PART_SELECTED = 1, 2, 4, 8, 0x10, 0x20, 0x40
MF_PRESENT, MF_LEADER, MF_GAMBITS, MF_LP, MF_MP, MF_TARGETED = 1, 2, 4, 8, 0x10, 0x20
PART_TARGETED = 0x80
FB_HELP_GAME, FB_HELP_OURS, FB_RULE, FB_GIL, FB_STEPS, FB_TIME, FB_HINTS = 1, 2, 4, 8, 0x10, 0x20, 0x40
PAGE_BUSY, PAGE_TOP, PAGE_PICK, PAGE_PARTY = 0, 1, 2, 3
KEY_A, KEY_B, KEY_Y, KEY_LR, KEY_X = 1, 2, 3, 4, 5
HL_SELECT, HL_BACK, HL_CLOSE, HL_TOGGLE, HL_SWAP, HL_CANCEL, HL_REMOVE = 1, 2, 3, 4, 5, 6, 7
PIECES_ALL = 0b111
FOCUS, OPENING, DYING = 0x10, 0x200, 0x400
ND_NONE, ND_OWN, ND_SUBTREE = 0, 1, 2
ND_OWNER_DIORAMA, ND_OWNER_HUD, ND_SLOTS_PER_OWNER = 0, 1, 8
WHY_GATE, WHY_LABELS, WHY_FOCUS, WHY_GPU = 0x08, 0x10, 0x40, 0x100
SHADE_RGB = 4 | 6 << 8 | 12 << 16
# The footer facts (overlay/diorama.h).
MENU_MANAGER, MGR_TIME_BOX, TIME_HANDLER, GIL_BOX_PTR, GIL_HANDLER = 0x209AC30, 0x278, 0x2CF940, 0x209C4C8, 0x2A1FB0
HUD_HELP0, HUD_HELP1, HELP_HANDLER, HELP_PENDING, HELP_SHOWN, HELP_TEXT = 0x0C0, 0x5C0, 0x2BF690, 0x10D0, 0x1048, 0x4F0
GIL_VA, STEPS_VA, HOURS_VA, MINUTES_VA, SECONDS_VA = 0x2164288, 0x216428C, 0x2164298, 0x216429A, 0x216429B
MGR_INFO, INFO_TARGETED = 0xAC8, 0x20000
HIDE_HELP0, HIDE_HELP1 = 1, 2
NAMES = (b'Party', b'Status', b'Equip', b'Licenses', b'Gambits', b'World Map', b'Inventory', b'Clan Primer',
         b'Config', b'Mod Config')
# The facts (overlay/diorama.h).
GAME_MODE, FRONTEND_ID, FRONTEND_FLAG, LIST_PTR, UI_MANAGER = 0x2064AD3, 0x2092730, 0x2092734, 0x209AD38, 0x209BE80
BATTLE_STATE = 0x2EBF190
LIST_HANDLER, FRAMED_HANDLER, PANEL_HANDLER, SHADE_HANDLER, INFO_HANDLER = 0x280DE0, 0x2D2DB0, 0x285290, 0x29E110, 0x2CF940
ROW_HANDLER, ROW_EXTRA_HANDLER, PORTRAIT_HANDLER, STATS_HANDLER = 0x2CD170, 0x2D1420, 0x284450, 0x283BB0
HUD_HANDLER, UI_HUD = 0x2BE490, 0x8FA0


def declare(d):
    for name, (args, res) in SIG.items():
        fn = getattr(d, name)
        fn.argtypes, fn.restype = args, res
    return d


def st2e(text: bytes) -> bytes:
    out = bytearray()
    for ch in text.decode():
        if 'A' <= ch <= 'Z':
            out.append(32 + ord(ch) - ord('A'))
        elif 'a' <= ch <= 'z':
            out.append(58 + ord(ch) - ord('a'))
        elif ch == ' ':
            out.append(2)
        else:
            raise ValueError(ch)
    return bytes(out) + b'\0'


def labels(count=10, built=NOW, list_window=0x1234000):
    r = Labels()
    r.built_ms, r.list, r.count = built, list_window, count
    for k in range(count):
        r.text_id[k] = 0x4B3 + k
        r.text[k].value = NAMES[k % len(NAMES)]
    return r


def party(active=4, reserve=2, built=NOW, statuses=3):
    r = Party()
    r.built_ms, r.active_count, r.reserve_count = built, active, reserve
    names = (b'Vaan', b'Basch', b'Ashe', b'Penelo', b'Balthier', b'Fran')
    seats = (1, 2, 0, 3)
    for k in range(active):
        a = r.active[k]
        m = a.m
        m.member, m.slot, m.seat, m.level = k, k, seats[k], 20 + k
        m.flags = MF_PRESENT | MF_LP | MF_MP
        m.colour = tov.rgba(80, 140, 255) if seats[k] else 0
        m.hp, m.hp_max, m.mp, m.mp_max, m.lp = 1834 - 300 * k, 2210, 120, 200, 45 + k
        m.name = names[k]
        a.m.pick_count = statuses
        for i in range(statuses):
            a.picks[i].id, a.picks[i].group, a.picks[i].seconds = 15 + i, 1, 12
    for k in range(reserve):
        m = r.reserve[k]
        m.member, m.slot, m.level, m.flags = 4 + k, 4 + k, 18, MF_PRESENT | MF_MP
        m.hp, m.hp_max, m.mp, m.mp_max = 900, 1000, 50, 80
        m.name = names[4 + k]
    return r


def want(**kw):
    w = WantIn()
    w.now, w.drawn_ms, w.focus_ms = NOW, NOW - 16, NOW - 16
    w.option_on = w.coop_on = w.render_live = w.pins_ok = w.gate = w.records = 1
    for k, v in kw.items():
        setattr(w, k, v)
    return w


@native_test
class DioramaCase(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.d = declare(fresh_test_dll())


class LayoutTest(DioramaCase):
    def test_struct_layouts(self):
        sizes = (u32 * 16)()
        n = self.d.ILCT_DioSizes(sizes, 16)
        expect = (ctypes.sizeof(Labels), ctypes.sizeof(Party), ctypes.sizeof(Card), ctypes.sizeof(Active),
                  ctypes.sizeof(State), ctypes.sizeof(WantIn), ctypes.sizeof(Status), ctypes.sizeof(Counters),
                  ctypes.sizeof(Output), ctypes.sizeof(Footer))
        self.assertEqual(tuple(sizes[:len(expect)]), expect)
        self.assertEqual(n, len(expect) + 1)
        self.assertLessEqual(ctypes.sizeof(Party), 640, 'a record_slot copy')
        self.assertLessEqual(ctypes.sizeof(Footer), 640, 'a record_slot copy')
        self.assertEqual(sizes[n - 1], 3580, 'the settings record: the backdrop focus, menu AA and 2 pad bytes appended')


class RuleTest(DioramaCase):
    def test_the_gate(self):
        g = self.d.ILCT_DioGate
        self.assertEqual(g(3, 2, 1, 0x1000, LIST_HANDLER, LIST_HANDLER), 1)
        self.assertEqual(g(3, 0x8002, 1, 0x1000, LIST_HANDLER, LIST_HANDLER), 1, 'the id is masked 0x7FFF')
        for args in ((2, 2, 1, 0x1000, LIST_HANDLER), (4, 2, 1, 0x1000, LIST_HANDLER), (3, 6, 1, 0x1000, LIST_HANDLER),
                     (3, 2, 0, 0x1000, LIST_HANDLER), (3, 2, 1, 0, LIST_HANDLER), (3, 2, 1, 0x1000, 0x2D2DB0),
                     (3, 2, 1, 0x1000, 0)):
            self.assertEqual(g(*args, LIST_HANDLER), 0, args)

    def test_focus(self):
        f = self.d.ILCT_DioFocus
        self.assertEqual(f(0x3F, 0x2F, 1), FOCUS_LIST)
        self.assertEqual(f(0x2002F, 0x2003F, 1), FOCUS_PARTY, 'the Party screen moves bit 0x10 to the panel')
        self.assertEqual(f(0x3F, 0, 0), FOCUS_LIST)
        self.assertEqual(f(0x2F, 0x2F, 1), FOCUS_NONE)
        self.assertEqual(f(0x3F, 0x3F, 1), FOCUS_NONE, 'both focused: an unknown state')
        self.assertEqual(f(0x2F, 0x3F, 0), FOCUS_NONE)

    def test_presentable_and_wanted(self):
        d = self.d
        self.assertEqual(d.ILCT_DioPresentable(want()), 1)
        self.assertEqual(d.ILCT_DioWanted(want()), PIECES_ALL)
        for field in ('option_on', 'coop_on', 'render_live', 'pins_ok', 'gate', 'records'):
            w = want(**{field: 0})
            self.assertEqual((d.ILCT_DioPresentable(w), d.ILCT_DioWanted(w)), (0, 0), field)
        w = want(other_focus=1)
        self.assertEqual((d.ILCT_DioPresentable(w), d.ILCT_DioWanted(w)), (0, 0), 'a sub-screen holds the focus')
        self.assertEqual(d.ILCT_DioPresentable(want(focus_ms=NOW - 200)), 1)
        self.assertEqual(d.ILCT_DioPresentable(want(focus_ms=NOW - 201)), 0, 'unfocused past 200 ms: another screen')
        self.assertEqual(d.ILCT_DioPresentable(want(focus_ms=0)), 0)
        w = want(drawn_ms=0)
        self.assertEqual((d.ILCT_DioPresentable(w), d.ILCT_DioWanted(w)), (1, 0), 'no frame taken yet')
        w = want(drawn_ms=0, opened_ms=NOW - 250)
        self.assertEqual(d.ILCT_DioWanted(w), PIECES_ALL, 'the first frames of an open: at once')
        w = want(drawn_ms=0, opened_ms=NOW - 251)
        self.assertEqual(d.ILCT_DioWanted(w), 0, 'opened 251 ms ago and no frame taken')
        self.assertEqual(d.ILCT_DioWanted(want(drawn_ms=NOW - 251)), 0, 'no frame taken for 250 ms')

    def test_the_option(self):
        d = self.d
        self.assertEqual(d.ILCT_DioDefaultMainMenu(), 0, 'DIORAMA is the default')
        self.assertEqual(d.ILCT_DioConfigure(1), 0, 'VANILLA')
        self.assertEqual(d.ILCT_DioConfigure(0), 1, 'DIORAMA')


class NeverDrawTest(DioramaCase):

    def setUp(self):
        self.d.ILCT_NdReset()
        self.d.ILCT_NdSetBase(0x120000)

    def tearDown(self):
        self.d.ILCT_NdReset()

    def entry(self, window, handler, mode):
        return NdEntry(window, handler, mode, 0)

    def put(self, who, *entries):
        arr = (NdEntry * max(1, len(entries)))(*entries)
        return self.d.ILCT_NdSet(who, arr, len(entries))

    def test_the_decision(self):
        d = self.d
        own, sub = self.entry(0x1000, LIST_HANDLER, ND_OWN), self.entry(0x1000, LIST_HANDLER, ND_SUBTREE)
        self.assertEqual(d.ILCT_NdDecide(ctypes.byref(own), LIST_HANDLER), ND_OWN)
        self.assertEqual(d.ILCT_NdDecide(ctypes.byref(sub), LIST_HANDLER), ND_SUBTREE, 'bit 0 is not its business')
        self.assertEqual(d.ILCT_NdDecide(ctypes.byref(sub), PANEL_HANDLER), ND_NONE, 'another window there now')
        self.assertEqual(d.ILCT_NdDecide(None, LIST_HANDLER), ND_NONE)
        bad = self.entry(0x1000, LIST_HANDLER, 7)
        self.assertEqual(d.ILCT_NdDecide(ctypes.byref(bad), LIST_HANDLER), ND_NONE)
        zero = self.entry(0x1000, 0, ND_SUBTREE)
        self.assertEqual(d.ILCT_NdDecide(ctypes.byref(zero), 0), ND_NONE)

    def test_the_table_hit_miss_and_owners(self):
        d = self.d
        self.assertEqual(d.ILCT_NdLookup(0x1000, LIST_HANDLER), ND_NONE, 'empty: stock')
        self.assertEqual(self.put(ND_OWNER_DIORAMA, self.entry(0x1000, LIST_HANDLER, ND_SUBTREE),
                                  self.entry(0x2000, PANEL_HANDLER, ND_OWN)), 1)
        self.assertEqual(self.put(ND_OWNER_HUD, self.entry(0x3000, 0x29BE50, ND_SUBTREE)), 1)
        self.assertEqual((d.ILCT_NdCount(ND_OWNER_DIORAMA), d.ILCT_NdCount(ND_OWNER_HUD)), (2, 1))
        self.assertEqual(d.ILCT_NdLookup(0x1000, LIST_HANDLER), ND_SUBTREE)
        self.assertEqual(d.ILCT_NdLookup(0x2000, PANEL_HANDLER), ND_OWN)
        self.assertEqual(d.ILCT_NdLookup(0x3000, 0x29BE50), ND_SUBTREE)
        self.assertEqual(d.ILCT_NdLookup(0x1008, LIST_HANDLER), ND_NONE, 'the exact pointer only')
        self.assertEqual(d.ILCT_NdLookup(0x1000, 0x2D2DB0), ND_NONE, 'a stale handler is a miss')
        self.assertEqual(self.put(ND_OWNER_DIORAMA, self.entry(0x2000, PANEL_HANDLER, ND_OWN)), 1)
        self.assertEqual(d.ILCT_NdLookup(0x1000, LIST_HANDLER), ND_NONE, 'replaced: the list left the set')
        self.assertEqual(d.ILCT_NdLookup(0x3000, 0x29BE50), ND_SUBTREE, "the other owner's set untouched")
        too_many = [self.entry(0x100 * (k + 1), LIST_HANDLER, ND_OWN) for k in range(ND_SLOTS_PER_OWNER + 1)]
        self.assertEqual(self.put(ND_OWNER_DIORAMA, *too_many), 0, 'more than the owner holds: refused')
        self.assertEqual(d.ILCT_NdCount(ND_OWNER_DIORAMA), 0, 'and the set cleared')
        d.ILCT_NdClear(ND_OWNER_HUD)
        self.assertEqual(d.ILCT_NdLookup(0x3000, 0x29BE50), ND_NONE)

    def test_a_slot_mid_write_reads_as_absent(self):
        d = self.d
        self.put(ND_OWNER_HUD, self.entry(0x3000, 0x29BE50, ND_SUBTREE))
        k = ND_SLOTS_PER_OWNER * ND_OWNER_HUD
        seq = d.ILCT_NdSeq(k)
        self.assertEqual(seq & 1, 0, 'stable after a publish')
        d.ILCT_NdPokeSeq(k, seq + 1)
        self.assertEqual(d.ILCT_NdLookup(0x3000, 0x29BE50), ND_NONE, 'odd: the writer is inside')
        d.ILCT_NdPokeSeq(k, seq + 2)
        self.assertEqual(d.ILCT_NdLookup(0x3000, 0x29BE50), ND_SUBTREE)
        before = d.ILCT_NdSeq(k)
        self.put(ND_OWNER_HUD, self.entry(0x3000, 0x29BE50, ND_SUBTREE))
        self.assertEqual(d.ILCT_NdSeq(k), before, 'an unchanged slot is not rewritten')
        self.put(ND_OWNER_HUD, self.entry(0x3000, 0x29BE50, ND_OWN))
        self.assertEqual(d.ILCT_NdSeq(k), before + 2, 'one write: odd, then even')

    def test_the_detour_resumes_past_the_draw(self):
        d = self.d
        win = ctypes.create_string_buffer(0x100)
        a = ctypes.addressof(win)
        struct.pack_into('<Q', win, 0, LIST_HANDLER)
        struct.pack_into('<I', win, 0x40, 0x3F)
        resume = u64()
        self.assertEqual(d.ILCT_NdHandler(a, ctypes.byref(resume)), 0, 'empty table: the original runs')
        self.put(ND_OWNER_DIORAMA, self.entry(a, LIST_HANDLER, ND_SUBTREE))
        self.assertEqual(d.ILCT_NdHandler(a, ctypes.byref(resume)), 1)
        self.assertEqual(resume.value, 0x2463BE, 'own draw, children and message 5 skipped')
        self.put(ND_OWNER_DIORAMA, self.entry(a, LIST_HANDLER, ND_OWN))
        self.assertEqual(d.ILCT_NdHandler(a, ctypes.byref(resume)), 1)
        self.assertEqual(resume.value, 0x24635C, 'the child loop')
        self.assertEqual(d.ILCT_NdHandler(a + 0x10, ctypes.byref(resume)), 0, 'another window: stock')
        struct.pack_into('<Q', win, 0, PANEL_HANDLER)
        self.assertEqual(d.ILCT_NdHandler(a, ctypes.byref(resume)), 0, 'the address reused: stock')
        c = NdCounters()
        d.ILCT_NdStats(ctypes.byref(c))
        self.assertEqual((c.skipped_own, c.skipped_subtree, c.stale), (1, 1, 1))
        self.assertEqual(struct.unpack_from('<I', win, 0x40)[0], 0x3F, 'nothing written')


class SceneTest(DioramaCase):
    @classmethod
    def setUpClass(cls):
        super().setUpClass()
        c = (f32 * 9)()
        cls.d.ILCT_DioConstants(c)
        (cls.list_x, cls.list_top, cls.pitch, cls.cluster_top, cls.cluster_w, cls.cluster_h, cls.card_x, cls.card_w,
         cls.band_w) = list(c)

    def compose(self, state, lab, par, now=NOW):
        out = (Quad * QCAP)()
        o = Output()
        n = self.d.ILCT_DioCompose(ctypes.byref(state), ctypes.byref(lab), ctypes.byref(par), now, out, QCAP,
                                   ctypes.byref(o))
        return list(out[:n]), o

    def state(self, cursor=0, focus=FOCUS_LIST, member=-1, count=10, opened=NOW - 1000):
        s = State()
        s.count, s.cursor, s.focus, s.member_cursor, s.opened_ms = count, cursor, focus, member, opened
        s.marked = -1
        return s

    def test_every_command_row_and_the_highlight_follows_the_cursor(self):
        for cursor in range(10):
            qs, o = self.compose(self.state(cursor=cursor), labels(), party())
            self.assertEqual(o.rows, 10)
            self.assertEqual(o.highlight, cursor)
            self.assertAlmostEqual(o.highlight_y, self.d.ILCT_DioRowTop(cursor))
            bar = [q for q in qs if abs(q.y0 - (o.highlight_y + 8)) < 0.01 and abs(q.x0 - self.list_x) < 0.01]
            self.assertTrue(bar, 'the gold bar sits on the cursor row')
        qs, o = self.compose(self.state(count=7), labels(count=7), party())
        self.assertEqual(o.rows, 7)

    def test_the_rows_keep_the_native_gap_after_the_fifth(self):
        t = [self.d.ILCT_DioRowTop(k) for k in range(10)]
        self.assertAlmostEqual(t[1] - t[0], self.pitch)
        self.assertAlmostEqual(t[5] - t[4], self.pitch + 14)
        self.assertGreater(t[0], 188.0, 'below the native help line (y 60..188)')

    def test_clusters_carry_seat_name_level_hp_mp_lp_and_statuses(self):
        qs, o = self.compose(self.state(), labels(), party(statuses=3))
        self.assertEqual((o.clusters, o.cards), (4, 2))
        full = PART_SEAT | PART_NAME | PART_LEVEL | PART_HP | PART_MP | PART_LP
        for k in range(4):
            self.assertEqual(o.parts[k], full, k)
            self.assertEqual(o.statuses[k], 3, k)
        for k in range(2):
            self.assertEqual(o.card_parts[k], PART_NAME | PART_LEVEL | PART_HP | PART_MP)
        p = party(statuses=6)
        p.active[1].m.flags = MF_PRESENT
        qs, o = self.compose(self.state(), labels(), p)
        self.assertEqual(o.parts[1], PART_SEAT | PART_NAME | PART_LEVEL | PART_HP, 'no MP or LP read: not shown')
        self.assertEqual(o.statuses[0], 5, 'five marks; the overflow cycles through the last')

    def test_the_party_screen_marks_the_member_under_its_cursor(self):
        for slot in range(6):
            qs, o = self.compose(self.state(focus=FOCUS_PARTY, member=slot), labels(), party())
            marked = [k for k in range(4) if o.parts[k] & PART_SELECTED]
            cards = [k for k in range(2) if o.card_parts[k] & PART_SELECTED]
            self.assertEqual(marked, [slot] if slot < 4 else [])
            self.assertEqual(cards, [slot - 4] if slot >= 4 else [])
        qs, o = self.compose(self.state(focus=FOCUS_LIST, member=2), labels(), party())
        self.assertFalse(any(o.parts[k] & PART_SELECTED for k in range(4)), 'only while the panel has the input')

    def footer(self, flags=FT_GIL | FT_STEPS | FT_TIME | FT_HELP, help_text=b'Assign members to the party.'):
        f = Footer()
        f.built_ms, f.flags = NOW, flags
        f.gil, f.steps, f.hours, f.minutes, f.seconds = 9767, 171082, 16, 10, 46
        f.help = help_text
        return f

    def compose_footer(self, state, lab, par, foot, now=NOW):
        out = (Quad * QCAP)()
        o = Output()
        n = self.d.ILCT_DioComposeFooter(ctypes.byref(state), ctypes.byref(lab), ctypes.byref(par),
                                         ctypes.byref(foot) if foot is not None else None, now, out, QCAP,
                                         ctypes.byref(o))
        return list(out[:n]), o

    def test_inside_the_screen_and_the_bottom_shade_is_full_width(self):
        qs, o = self.compose_footer(self.state(), labels(), party(statuses=6), self.footer())
        self.assertEqual(o.refused, 0)
        shade = [q for q in qs if q.c[0] & 0xFFFFFF == SHADE_RGB]
        body = [q for q in qs if q.c[0] & 0xFFFFFF != SHADE_RGB]
        self.assertTrue(shade)
        bottom = [q for q in shade if q.y1 >= 1080.0 - 0.01]
        self.assertTrue(any(q.x0 <= 0.01 and q.x1 >= 1920.0 - 0.01 for q in bottom),
                        'the bottom gradient spans the whole width: no hole for a native box')
        for q in body:
            self.assertGreaterEqual(q.x0, 0.0)
            self.assertLessEqual(q.x1, 1920.0)
            self.assertLessEqual(q.y1, 1080.0)
        self.assertLess(self.d.ILCT_DioCardTop(RESERVE_MAX - 1) + 100, self.cluster_top,
                        'the reserve cards end above the clusters')
        self.assertGreater(self.d.ILCT_DioClusterX(0), 1840 / 4, 'the first cluster starts right of the command band')

    def shades(self, w, h):
        out, o = (Quad * QCAP)(), Output()
        n = self.d.ILCT_DioComposeWindow(ctypes.byref(self.state()), ctypes.byref(labels()), ctypes.byref(party()), None,
                                         NOW, w, h, out, QCAP, ctypes.byref(o))
        self.assertEqual(o.refused, 0)
        return bytes(out)[:n * ctypes.sizeof(Quad)], [q for q in out[:n] if q.c[0] & 0xFFFFFF == SHADE_RGB]

    def test_the_darkening_reaches_the_windows_edges(self):
        for w, h in WINDOWS_16_9 + WINDOWS_OTHER:
            with self.subTest(window=f'{w}x{h}'):
                boxes = [(*window_px(w, h, q.x0, q.y0), *window_px(w, h, q.x1, q.y1), q) for q in self.shades(w, h)[1]]

                def under(x, y):
                    return [q for x0, y0, x1, y1, q in boxes if x0 <= x < x1 and y0 <= y < y1]
                for k in range(101):
                    y = 0.5 + (h - 1.0) * k / 100
                    left = [q for q in under(0.5, y) if q.c[0] >> 24 == 184 and q.c[2] >> 24 == 184]
                    self.assertEqual(len(left), 1, f'the left edge at y {y:.0f} has the full side darkening once')
                    x = 0.5 + (w - 1.0) * k / 100
                    self.assertTrue(any(q.c[2] >> 24 == 209 or q.c[3] >> 24 == 209 for q in under(x, h - 0.5)),
                                    f'the bottom edge at x {x:.0f}')
                self.assertEqual(len(under(0.5, h - 0.5)), 2, 'the corner: side and bottom, as on the canvas')

    def test_the_darkening_is_the_same_picture_at_16_9(self):
        want = self.shades(0, 0)[0]
        for w, h in WINDOWS_16_9:
            self.assertEqual(self.shades(w, h)[0], want, f'{w}x{h}')
        self.assertNotEqual(self.shades(1920, 1200)[0], want)

    def test_the_footer_help_line_rule_meta_row_and_hints(self):
        st = self.state()
        st.page = PAGE_TOP
        qs, o = self.compose_footer(st, labels(), party(), self.footer())
        self.assertEqual(o.footer, FB_HELP_GAME | FB_RULE | FB_GIL | FB_STEPS | FB_TIME | FB_HINTS)
        self.assertEqual(o.hints, 3, 'A Select, B Back, Y Close on the top page')
        self.assertAlmostEqual(o.help_x, 70.0 + 32.0 + 12.0)
        self.assertGreater(o.meta_right, 300.0)
        self.assertLess(o.meta_right, o.hints_left, 'the meta row ends before the hints')
        self.assertGreater(o.hints_left, 1300.0)
        rule = [q for q in qs if abs(q.y0 - 1000.0) < 0.01 and abs(q.y1 - 1002.0) < 0.01 and abs(q.x0 - 70.0) < 0.01]
        self.assertTrue(rule, 'the rule under the help line, from x 70')
        tag = [q for q in qs if abs(q.x0 - 70.0) < 0.01 and abs(q.y0 - 958.0) < 0.01 and abs(q.x1 - 102.0) < 0.01]
        self.assertTrue(tag, 'the gold "?" tag')
        caps = [q for q in qs if abs(q.y0 - 1010.0) < 0.01 and abs(q.y1 - 1040.0) < 0.01 and q.x0 >= o.hints_left - 0.01]
        self.assertEqual(len(caps), 3, 'one keycap per hint')
        self.assertLessEqual(max(q.x1 for q in caps), 1850.0 + 0.01)
        qs2, o2 = self.compose_footer(st, labels(), party(), self.footer(flags=FT_GIL | FT_STEPS | FT_TIME))
        self.assertEqual(o2.footer & (FB_HELP_GAME | FB_HELP_OURS), FB_HELP_OURS,
                         'no game help: the built-in help of the command under the cursor')

    def test_without_a_footer_record_only_the_built_in_help_and_the_hints(self):
        qs, o = self.compose_footer(self.state(cursor=0), labels(), party(), None)
        self.assertEqual(o.footer, FB_HELP_OURS | FB_HINTS)
        self.assertEqual(o.meta_right, 0.0)
        qs, o = self.compose_footer(self.state(cursor=9), labels(), party(), None)
        self.assertEqual(o.footer, FB_HINTS, 'a command with no built-in help: no help line')
        qs, o = self.compose_footer(self.state(focus=FOCUS_PARTY, member=1), labels(), party(), None)
        self.assertEqual(o.footer, FB_HINTS, 'the member pick: only the game help')
        qs, o = self.compose(self.state(), labels(), party())
        self.assertEqual(o.footer & FB_HINTS, FB_HINTS, 'the old entry point still draws the hints')

    def test_the_hints_follow_the_driver_page(self):
        def hints(page, focus, marked=0):
            buf = (u8 * 8)()
            n = self.d.ILCT_DioHints(page, focus, marked, buf)
            return [(buf[2 * k], buf[2 * k + 1]) for k in range(n)]
        self.assertEqual(hints(PAGE_TOP, FOCUS_LIST), [(KEY_A, HL_SELECT), (KEY_B, HL_BACK), (KEY_Y, HL_CLOSE)])
        self.assertEqual(hints(PAGE_TOP, FOCUS_PARTY), [(KEY_A, HL_SELECT), (KEY_B, HL_BACK)],
                         'the Licenses member pick: Y backs out like B')
        self.assertEqual(hints(PAGE_PICK, FOCUS_PARTY), [(KEY_A, HL_SELECT), (KEY_B, HL_BACK)])
        self.assertEqual(hints(PAGE_PARTY, FOCUS_PARTY), [(KEY_A, HL_SELECT), (KEY_X, HL_REMOVE), (KEY_B, HL_BACK)],
                         'the Party page: A selects a member, X removes one, B leaves')
        self.assertEqual(hints(PAGE_PARTY, FOCUS_PARTY, 1), [(KEY_A, HL_SWAP), (KEY_B, HL_CANCEL)],
                         'a member marked: A swaps, B cancels the mark')
        self.assertEqual(hints(PAGE_BUSY, FOCUS_LIST), [(KEY_A, HL_SELECT), (KEY_B, HL_BACK)])
        st = self.state(focus=FOCUS_PARTY, member=1)
        st.page = PAGE_PARTY
        qs, o = self.compose_footer(st, labels(), party(), None)
        self.assertEqual(o.hints, 3, 'an active card under the cursor: X Remove')
        p = party()
        st.member_cursor = p.reserve[0].slot
        qs, o = self.compose_footer(st, labels(), p, None)
        self.assertEqual(o.hints, 2, 'a reserve card: no X hint')

    def party_state(self, member=-1, marked=-1):
        st = self.state(focus=FOCUS_PARTY, member=member)
        st.page, st.marked = PAGE_PARTY, marked
        return st

    def test_the_marked_member_keeps_a_mark_on_its_own_card(self):
        for slot, clusters, cards in ((1, 0b0010, 0), (5, 0, 0b010)):
            qs, o = self.compose(self.party_state(member=0, marked=slot), labels(), party())
            self.assertEqual(o.marked, clusters | cards << 4, slot)
            self.assertEqual([k for k in range(4) if o.parts[k] & PART_SELECTED], [0], 'the cursor stays its own')
        rule_y = self.cluster_top + self.cluster_h + 2
        x0 = self.d.ILCT_DioClusterX(2)
        rule = lambda qs: [q for q in qs if abs(q.y0 - rule_y) < 0.01 and x0 <= q.x0 <= x0 + self.cluster_w]
        qs0, o0 = self.compose(self.party_state(member=0), labels(), party())
        qs1, o1 = self.compose(self.party_state(member=0, marked=2), labels(), party())
        self.assertEqual((o0.marked, rule(qs0)), (0, []))
        self.assertEqual(len(rule(qs1)), 1, 'the seat-colour rule under the marked cluster')
        st = self.party_state(member=0, marked=2)
        st.page = PAGE_PICK
        self.assertEqual(self.compose(st, labels(), party())[1].marked, 0, 'only the Party page marks')

    def help_of(self, st, foot):
        qs, o = self.compose_footer(st, labels(), party(), foot)
        return o.footer & (FB_HELP_GAME | FB_HELP_OURS)

    def prompt(self, par, marked):
        buf = ctypes.create_string_buffer(64)
        n = self.d.ILCT_DioSwapPrompt(ctypes.byref(par), marked, buf, 64)
        return n, buf.value

    def test_the_party_page_help_asks_for_the_partner(self):
        game = self.footer()
        self.assertEqual(self.help_of(self.party_state(member=0), game), FB_HELP_GAME, 'nothing marked: the game')
        self.assertEqual(self.help_of(self.party_state(member=0), None), FB_HELP_OURS, 'no game help: ours')
        self.assertEqual(self.d.ILCT_DioPartyHelp(), b'Select two members to swap them. X sends an active member to the reserve.')
        self.assertEqual(self.help_of(self.party_state(member=0, marked=1), game), FB_HELP_OURS,
                         'a member marked: ours, as the game text describes Left/Right')
        self.assertEqual(self.help_of(self.party_state(member=0, marked=9), game), FB_HELP_GAME,
                         'a mark with no drawn card: the game')
        self.assertEqual(self.help_of(self.state(focus=FOCUS_PARTY, member=1), None), 0,
                         'the member pick keeps the game help only')
        p = party()
        self.assertEqual(self.prompt(p, 1), (43, b'Choose a reserve member to swap with Basch.'))
        self.assertEqual(self.prompt(p, 4)[1], b'Choose an active member to swap with Balthier.')
        self.assertEqual(self.prompt(p, 9), (0, b''))
        self.assertEqual(self.prompt(p, -1), (0, b''))
        p.active[0].m.name = b'A' * (NAME_CHARS - 1)
        n, text = self.prompt(p, 0)
        self.assertEqual((n, text[-2:]), (len(text), b'A.'), 'the longest name fits')

    def test_play_time_and_the_built_in_help(self):
        buf = ctypes.create_string_buffer(16)
        self.assertEqual(self.d.ILCT_DioPlayTime(16, 10, 46, buf, 16), 8)
        self.assertEqual(buf.value, b'16:10:46')
        self.d.ILCT_DioPlayTime(1500, 5, 7, buf, 16)
        self.assertEqual(buf.value, b'999:05:07', 'hours capped at 999')
        self.d.ILCT_DioPlayTime(0, 75, 99, buf, 16)
        self.assertEqual(buf.value, b'0:59:59')
        self.assertEqual(self.d.ILCT_DioPlayTime(16, 10, 46, buf, 4), 3)
        self.assertEqual(buf.value, b'16:')
        self.assertEqual(self.d.ILCT_DioCommandHelp(0x4B3), b'Choose who joins the active party.')
        for tid in (0x4B4, 0x4B5, 0x4B6, 0x4B9):
            self.assertTrue(self.d.ILCT_DioCommandHelp(tid).endswith(b'.'), hex(tid))
        self.assertIsNone(self.d.ILCT_DioCommandHelp(0x4BA))

    def test_a_ko_member_card_is_red_with_a_ko_tag(self):
        d = self.d
        p = party()
        qs0, _ = self.compose(self.state(), labels(), p)
        self.assertEqual(d.ILCT_DioCardKo(ctypes.byref(p.active[1].m)), 0)
        hp_a, hp_r = p.active[1].m.hp, p.reserve[0].hp
        p.active[1].m.hp = 0
        p.reserve[0].hp = 0
        self.assertEqual(d.ILCT_DioCardKo(ctypes.byref(p.active[1].m)), 1)
        qs1, o1 = self.compose(self.state(), labels(), p)
        self.assertTrue(o1.parts[1] & PART_NAME and o1.parts[1] & PART_HP)
        x0 = self.d.ILCT_DioClusterX(1)
        tag = [q for q in qs1 if q.y0 >= self.cluster_top - 4 and q.y1 <= self.cluster_top + 44 and
               x0 + 74 < q.x0 and q.x1 <= x0 + self.cluster_w + 0.01 and q not in qs0]
        self.assertTrue(tag, 'the KO tag sits after the name, inside the cluster')
        self.assertNotEqual({q.c[0] for q in qs1} - {q.c[0] for q in qs0}, set(), 'new colours: the red name and HP')
        p.active[1].m.hp, p.reserve[0].hp = hp_a, hp_r
        qs2, _ = self.compose(self.state(), labels(), p)
        self.assertEqual(len(qs2), len(qs0), 'revived: the card as before')
        z = Card()
        z.hp, z.hp_max = 0, 0
        self.assertEqual(d.ILCT_DioCardKo(ctypes.byref(z)), 0, 'no max read: not KO')

    def test_a_targeted_member_is_marked_with_the_lock(self):
        p = party()
        qs0, o0 = self.compose(self.state(), labels(), p)
        self.assertFalse(any(o0.parts[k] & PART_TARGETED for k in range(4)))
        p.active[1].m.flags |= MF_TARGETED
        p.reserve[0].flags |= MF_TARGETED
        qs1, o1 = self.compose(self.state(), labels(), p)
        self.assertEqual([bool(o1.parts[k] & PART_TARGETED) for k in range(4)], [False, True, False, False])
        self.assertEqual([bool(o1.card_parts[k] & PART_TARGETED) for k in range(2)], [True, False])
        self.assertTrue(o1.parts[1] & PART_NAME)
        self.assertGreaterEqual(len(qs1) - len(qs0), 2 * 9, 'two padlocks (outline, shackle, body, keyhole)')
        x0 = self.d.ILCT_DioClusterX(1)
        locks = [q for q in qs1 if q.y0 >= self.cluster_top and q.y1 <= self.cluster_top + 40 and
                 x0 + 74 < q.x0 and q.x1 <= x0 + self.cluster_w + 0.01 and q not in qs0]
        self.assertTrue(locks, 'the lock sits after the name, inside the cluster')

    def test_nothing_without_records_and_the_fade(self):
        out = (Quad * 8)()
        o = Output()
        self.assertEqual(self.d.ILCT_DioCompose(None, None, None, NOW, out, 8, ctypes.byref(o)), 0)
        self.assertEqual(self.d.ILCT_DioFade(NOW, NOW), 0.0)
        self.assertAlmostEqual(self.d.ILCT_DioFade(NOW, NOW + 75), 0.5)
        self.assertEqual(self.d.ILCT_DioFade(NOW, NOW + 150), 1.0)

    def test_upper_case(self):
        buf = ctypes.create_string_buffer(8)
        self.assertEqual(self.d.ILCT_DioUpper(b'Mod Config', buf, 8), 7)
        self.assertEqual(buf.value, b'MOD CON')


# ---- on the twin --------------------------------------------------------------------------------------------------------
@native_test
@unittest.skipUnless(GAME, 'requires IVALICE_LEGACY_GAME (the image twin)')
class TwinTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.hw = th.world()
        cls.d = declare(cls.hw.d)

    def setUp(self):
        d = self.d
        self.hw.twin.reset()
        d.ILCT_NdReset()
        d.ILCT_DioReset()
        d.ILCT_DioSetBase(TWIN_BASE)
        d.ILCT_DioForceGate(1)
        d.ILCT_DioForcePins(1)
        a = ctypes.addressof
        self.mgr = ctypes.create_string_buffer(0x11000)
        self.root = ctypes.create_string_buffer(0x100)
        self.list = ctypes.create_string_buffer(0x300)
        self.framed = ctypes.create_string_buffer(0x200)
        self.panel = ctypes.create_string_buffer(0x300)
        self.shade = ctypes.create_string_buffer(0x100)
        self.info = ctypes.create_string_buffer(0x100)
        self.rows = [ctypes.create_string_buffer(0x100) for _ in range(11)]
        self.prows = [ctypes.create_string_buffer(0x100) for _ in range(4)]
        self.records = ctypes.create_string_buffer(0x20 * 10)
        self.texts = [ctypes.create_string_buffer(st2e(n), 32) for n in NAMES]
        struct.pack_into('<Q', self.mgr, UI_HUD, HUD_HANDLER)
        struct.pack_into('<Q', self.mgr, UI_HUD + 0x10, a(self.root))
        self.link(self.root, [(self.list, LIST_HANDLER, 0x3F), (self.panel, PANEL_HANDLER, 0x2F),
                              (self.shade, SHADE_HANDLER, 0x1000002F), (self.info, INFO_HANDLER, 0x482F)])
        self.link(self.list, [(self.framed, FRAMED_HANDLER, 0x182F)])
        self.link(self.framed, [(w, ROW_HANDLER if k < 10 else ROW_EXTRA_HANDLER, 0x2F)
                                for k, w in enumerate(self.rows)])
        self.link(self.panel, list(zip(self.prows, (PORTRAIT_HANDLER, STATS_HANDLER) * 2,
                                       (0x2F, 0x2F, 0x402C, 0x402C))))
        struct.pack_into('<II', self.framed, 0xF0, 10, 0)
        struct.pack_into('<IIQ', self.list, 0xD0, 10, 0, a(self.records))
        for k in range(10):
            struct.pack_into('<IIQQQ', self.records, 0x20 * k, 0x4B3 + k, 0, 0, a(self.texts[k]), 0)
        struct.pack_into('<h', self.panel, 0x114, 0)
        self.state = ctypes.create_string_buffer(0x6000)
        self.member_rows()
        tw = self.hw.twin
        tw.poke(GAME_MODE, bytes([3]))
        tw.poke(FRONTEND_ID, struct.pack('<I', 2))
        tw.poke(FRONTEND_FLAG, struct.pack('<I', 1))
        tw.poke(LIST_PTR, struct.pack('<Q', a(self.list)))
        tw.poke(UI_MANAGER, struct.pack('<Q', a(self.mgr)))
        tw.poke(BATTLE_STATE, struct.pack('<Q', a(self.state)))
        self.initial = self.snapshot()

    @staticmethod
    def link(parent, children):
        a = ctypes.addressof
        struct.pack_into('<Q', parent, 0x18, a(children[0][0]) if children else 0)
        for k, (w, h, flags) in enumerate(children):
            nxt = a(children[k + 1][0]) if k + 1 < len(children) else 0
            struct.pack_into('<QQQQQ', w, 0, h, 0, a(parent), 0, nxt)
            struct.pack_into('<I', w, 0x40, flags)

    def member_rows(self):
        s = self.state
        layout0 = [0, 2, 1, 5, 3, 4] + [0xFFFF] * 3
        layout2 = [0, 2, 1, 5] + [0xFFFF] * 5
        struct.pack_into('<9H', s, 0x5A48, *layout0)
        struct.pack_into('<9H', s, 0x5A48 + 2 * 0x12, *layout2)
        struct.pack_into('<I', s, 0x5AA4, 2)
        for m in range(6):
            rec = 0x8 + m * 0x1C8
            struct.pack_into('<I', s, rec + 0x24, 2000 + m)
            struct.pack_into('<I', s, rec + 0x48, 1500 + m)
            struct.pack_into('<h', s, rec + 0x28, 300 + m)
            struct.pack_into('<h', s, rec + 0x4C, 200 + m)
            struct.pack_into('<I', s, rec + 0x190, 70 + m)
            struct.pack_into('<B', s, rec + 0x1C2, 30 + m)
            struct.pack_into('<2B', s, rec + 0x1C3, *{0: (8, 10), 1: (9, 0xFF), 2: (4, 0)}.get(m, (0xFF, 0xFF)))
        struct.pack_into('<I', s, 0x8 + 2 * 0x1C8 + 0x64, 1 << 15)   # member 2: a timed status
        struct.pack_into('<i', s, 0x8 + 2 * 0x1C8 + 0xBC + 15 * 4, 3000)

    def tearDown(self):
        self.d.ILCT_DioReset()
        self.d.ILCT_HideReset()
        self.d.ILCT_NdReset()
        self.hw.twin.reset()

    def flags(self, buf) -> int:
        return struct.unpack_from('<I', buf, 0x40)[0]

    def set_flags(self, buf, value):
        struct.pack_into('<I', buf, 0x40, value)

    def windows(self) -> dict:
        w = {'list': self.list, 'framed': self.framed, 'panel': self.panel, 'shade': self.shade, 'info': self.info}
        w.update({f'row{k}': r for k, r in enumerate(self.rows)})
        w.update({f'prow{k}': r for k, r in enumerate(self.prows)})
        return w

    def snapshot(self) -> dict:
        return {name: self.flags(buf) for name, buf in self.windows().items()}

    def assert_untouched(self):
        self.assertEqual(self.snapshot(), self.initial, 'no window flag is ever written')

    def mode(self, buf) -> int:
        e = NdEntry()
        return e.mode if self.d.ILCT_NdFind(ctypes.addressof(buf), ctypes.byref(e)) else ND_NONE

    def modes(self) -> dict:
        return {name: self.mode(buf) for name, buf in self.windows().items() if self.mode(buf) != ND_NONE}

    def assert_set(self, msg=None):
        self.assertEqual(self.modes(), {'list': ND_SUBTREE, 'panel': ND_SUBTREE, 'shade': ND_SUBTREE}, msg)

    def assert_empty(self, msg=None):
        self.assertEqual(self.modes(), {}, msg)
        self.assertEqual(self.d.ILCT_NdCount(ND_OWNER_DIORAMA), 0, msg)

    def restart(self):
        self.d.ILCT_DioReset()
        self.d.ILCT_DioSetBase(TWIN_BASE)
        self.d.ILCT_DioForceGate(1)
        self.d.ILCT_DioForcePins(1)
        for name, buf in self.windows().items():
            self.set_flags(buf, self.initial[name])

    def status(self) -> Status:
        s = Status()
        self.d.ILCT_DioStatus(ctypes.byref(s))
        return s

    def stats(self) -> Counters:
        c = Counters()
        self.d.ILCT_DioStats(ctypes.byref(c))
        return c

    def sample(self, now=NOW):
        lab, par = Labels(), Party()
        ok = self.d.ILCT_DioSample(now, ctypes.byref(lab), ctypes.byref(par))
        return ok, lab, par

    def publish(self, now=NOW):
        ok, lab, par = self.sample(now)
        self.assertEqual(ok, 1)
        self.d.ILCT_DioPublish(ctypes.byref(lab), ctypes.byref(par))
        return lab, par

    def begin(self, now, gpu=True):
        st, lab, par = State(), Labels(), Party()
        drew = self.d.ILCT_DioBegin(now, ctypes.byref(st), ctypes.byref(lab), ctypes.byref(par))
        if drew and gpu:
            self.d.ILCT_DioNoteDrawn(now)
        return drew, st

    def drawing(self, now):
        return self.d.ILCT_DioDrawingNow(now, 250)

    def open_menu(self, now=NOW):
        self.publish(now)
        drew, st = self.begin(now)
        self.assertEqual(drew, 1)
        self.assert_set('the first presentable frame: in the set at once')
        return st

    def test_the_labels_and_the_party_are_read_from_the_game(self):
        ok, lab, par = self.sample()
        self.assertEqual(ok, 1)
        self.assertEqual(lab.count, 10)
        self.assertEqual([lab.text[k].value for k in range(10)], list(NAMES))
        self.assertEqual(lab.text_id[0], 0x4B3)
        self.assertEqual(lab.list, ctypes.addressof(self.list))
        self.assertEqual((par.active_count, par.reserve_count), (4, 2))
        self.assertEqual([par.active[k].m.member for k in range(4)], [0, 2, 1, 5])
        self.assertEqual([par.active[k].m.slot for k in range(4)], [0, 1, 2, 3], 'party-panel rows (layout 0)')
        self.assertEqual([(par.reserve[k].member, par.reserve[k].slot) for k in range(2)], [(3, 4), (4, 5)])
        m = par.active[1].m
        self.assertEqual((m.hp, m.hp_max, m.mp, m.mp_max, m.lp, m.level), (1502, 2002, 202, 302, 72, 32))
        self.assertTrue(m.flags & MF_LEADER)
        self.assertTrue(m.flags & MF_LP and m.flags & MF_MP)
        self.assertEqual((m.pick_count, par.active[1].picks[0].id), (1, 15))
        self.assertEqual(par.active[0].m.pick_count, 0)
        self.assertEqual([par.active[k].m.jobs for k in range(3)], [9 | 11 << 4, 5 | 1 << 4, 10],
                         'job + 1 per nibble, 0 for none')
        self.assertEqual(par.reserve[0].jobs, 0)

    def test_in_a_town_the_cards_follow_the_3d_copies_order(self):
        s = self.state
        struct.pack_into('<9H', s, 0x5A48, *([0, 2, 5, 4, 1, 3] + [0xFFFF] * 3))
        struct.pack_into('<9H', s, 0x5A48 + 2 * 0x12, *([0] + [0xFFFF] * 8))
        struct.pack_into('<8B', s, 0x5A90, 0, 0, 2, 0, 4, 0, 5, 0)
        ok, lab, par = self.sample()
        self.assertEqual(ok, 1)
        self.assertEqual([par.active[k].m.member for k in range(par.active_count)], [0, 2, 4, 5],
                         'the copies stand in slot order (+0x5A90): the cards too')
        self.assertEqual([par.active[k].m.slot for k in range(par.active_count)], [0, 1, 3, 2], 'layout-0 rows')
        self.assertEqual([(par.reserve[k].member, par.reserve[k].slot) for k in range(par.reserve_count)],
                         [(1, 4), (3, 5)], 'the reserve in party-panel order')

    def test_a_scrolled_list_reads_its_cursor_as_scroll_plus_row(self):
        struct.pack_into('<Hhh', self.framed, 0xF0, 10, 3, 2)
        self.publish()
        drew, st = self.begin(NOW)
        self.assertEqual((drew, st.cursor), (1, 5), 'the count is u16 at +0xF0: +0xF2 is the scroll')

    def test_the_job_names_follow_the_hybrid_table(self):
        import subprocess
        import sys
        tool = Path(__file__).resolve().parents[1] / 'native' / 'coop' / 'tools' / 'gen_job_names.py'
        self.assertEqual(subprocess.run([sys.executable, '-I', str(tool), '--check']).returncode, 0)

    def test_an_unreadable_label_reads_nothing(self):
        struct.pack_into('<Q', self.records, 0x20 * 3 + 0x10, 0)
        ok, lab, par = self.sample()
        self.assertEqual(ok, 0)
        self.assertGreater(self.stats().label_misses, 0)

    def test_the_list_panel_and_layer_are_never_drawn_and_no_flag_is_written(self):
        self.open_menu()
        self.begin(NOW + 16)
        self.assert_set()
        d = self.d
        a = ctypes.addressof
        self.assertEqual(d.ILCT_NdLookup(a(self.list), LIST_HANDLER), ND_SUBTREE)
        self.assertEqual(d.ILCT_NdLookup(a(self.rows[0]), ROW_HANDLER), ND_NONE,
                         'the rows, the framed list and the hand are the list\'s descendants: not entries')
        self.assertEqual(d.ILCT_NdLookup(a(self.info), INFO_HANDLER), ND_NONE, 'the gil/time box stays native')
        e = NdEntry()
        self.assertEqual(d.ILCT_NdFind(a(self.panel), ctypes.byref(e)), 1)
        self.assertEqual(e.handler, PANEL_HANDLER)
        st = self.status()
        self.assertEqual((st.held, st.entries), (PIECES_ALL, 3))
        self.assertEqual(tuple(self.stats().hides), (1, 1, 1))
        self.assert_untouched()

    def test_opening_windows_are_in_the_set_at_once(self):
        for name in ('list', 'panel', 'shade'):
            self.set_flags(self.windows()[name], self.initial[name] | OPENING)
        self.initial = self.snapshot()
        self.open_menu()
        self.assert_untouched()

    def test_the_cursors_follow_the_native_menu(self):
        self.open_menu()
        struct.pack_into('<I', self.framed, 0xF4, 2)
        drew, st = self.begin(NOW + 32)
        self.assertEqual((drew, st.count, st.cursor, st.focus), (1, 10, 2, FOCUS_LIST))
        self.set_flags(self.list, self.flags(self.list) & ~FOCUS)
        self.set_flags(self.panel, self.flags(self.panel) | FOCUS)
        struct.pack_into('<h', self.panel, 0x114, 1)
        drew, st = self.begin(NOW + 48)
        self.assertEqual((drew, st.cursor, st.focus, st.member_cursor, st.marked), (1, 2, FOCUS_PARTY, -1, -1),
                         'the menu manager unreadable: no member, no mark')
        a = ctypes.addressof
        mgr = ctypes.create_string_buffer(0x1000)
        infos = [ctypes.create_string_buffer(0x80) for _ in range(9)]
        windows = [ctypes.create_string_buffer(0x100) for _ in range(9)]
        for k, info in enumerate(infos):
            struct.pack_into('<Q', mgr, MGR_INFO + 8 * k, a(info))
            struct.pack_into('<h', info, 0x60, k if k < 6 else -1)
            struct.pack_into('<Q', self.panel, 0xC0 + 8 * k, a(windows[k]))
            struct.pack_into('<i', windows[k], 0xC0, (0, 3, 2, 1, 4, 5, 6, 7, 8)[k])
        self.hw.twin.poke(MENU_MANAGER, struct.pack('<Q', a(mgr)))
        for row, slot in ((1, 4), (2, 1), (3, 2), (5, 3), (6, -1)):
            struct.pack_into('<h', self.panel, 0x114, row)
            drew, st = self.begin(NOW + 48)
            self.assertEqual((drew, st.member_cursor), (1, slot),
                             f'panel row {row}: the member at the info index its window carries, on its card (layout 0 0,2,1,5,3,4)')
        struct.pack_into('<Q', self.panel, 0xC0 + 8 * 2, 0)
        struct.pack_into('<h', self.panel, 0x114, 2)
        self.assertEqual(self.begin(NOW + 48)[1].member_cursor, -1, 'no row window: no member')
        self.assert_set('the Party screen: the panel keeps its input and stays out of sight')

    def test_no_diorama_frame_for_250_ms_draws_the_native_menu_again(self):
        self.open_menu()
        self.begin(NOW + 16)
        drew, _ = self.begin(NOW + 200, gpu=False)
        self.assertEqual(drew, 1)
        self.assert_set('the last frame 184 ms ago: kept')
        self.publish(NOW + 200)
        drew, _ = self.begin(NOW + 267, gpu=False)
        self.assertEqual(drew, 1, 'still tried every frame')
        self.assert_empty('no frame reached the GPU for 251 ms')
        self.assertEqual((self.drawing(NOW + 267), self.status().drawing, self.status().why), (0, 0, WHY_GPU),
                         'the native menu is back on screen: it has the pad too')
        self.begin(NOW + 300)
        self.assert_empty('a frame taken again: in the set only after it')
        self.assertEqual(self.drawing(NOW + 300), 0)
        self.begin(NOW + 316)
        self.assert_set()
        self.assertEqual((self.drawing(NOW + 316), self.status().why), (1, 0))

    def test_a_gpu_that_never_takes_a_frame_draws_the_native_menu_after_250_ms(self):
        self.publish()
        self.begin(NOW, gpu=False)
        self.assert_set()
        self.assertEqual(self.drawing(NOW), 1, 'nothing native on screen: no input for it either')
        self.publish(NOW + 200)
        self.begin(NOW + 250, gpu=False)
        self.assert_set()
        drew, _ = self.begin(NOW + 251, gpu=False)
        self.assertEqual(drew, 1)
        self.assert_empty()
        for t in range(251, 600, 16):
            self.publish(NOW + t)
            self.begin(NOW + t, gpu=False)
            self.assertEqual(self.drawing(NOW + t), 0)

    def test_the_pin_rows_and_dn01_hold_even_with_the_vanilla_hud_forced_off(self):
        d = self.d
        d.ILCT_DioForcePins(-1)
        d.ILCT_HideSetForced(1)
        d.ILCT_HideForcePins(0)
        d.ILCT_NdForceReady(1)
        self.publish()
        for k in range(3):
            drew, _ = self.begin(NOW + 16 * k)
            self.assertEqual(drew, 0, k)
        self.assert_empty('a pin row off: vanilla, whatever vanilla_hud says')
        self.assertTrue(self.status().why & 0x04)
        d.ILCT_HideForcePins(1)
        d.ILCT_NdForceReady(0)
        drew, _ = self.begin(NOW + 48)
        self.assertEqual(drew, 0, 'DN-01 not armed: vanilla')
        self.assert_empty()
        d.ILCT_NdForceReady(1)
        drew, _ = self.begin(NOW + 64)
        self.assertEqual(drew, 1)
        self.assert_set('HH-V1..V8 and DN-01: the diorama')
        d.ILCT_HideForcePins(0)
        drew, _ = self.begin(NOW + 80)
        self.assertEqual(drew, 0)
        self.assert_empty()
        d.ILCT_NdForceReady(-1)

    def test_closing_keeps_each_entry_until_its_window_leaves_the_tree(self):
        self.open_menu()
        self.begin(NOW + 16)
        self.hw.twin.poke(FRONTEND_FLAG, struct.pack('<I', 0))
        for k in range(4):
            self.set_flags(self.list, self.initial['list'] | DYING)
            drew, _ = self.begin(NOW + 300 + 1000 * k)
            self.assertEqual(drew, 0)
            self.assert_set('closed and dying, still in the tree: never drawn')
        self.hw.twin.poke(LIST_PTR, struct.pack('<Q', 0))
        struct.pack_into('<Q', self.list, 0x20, ctypes.addressof(self.shade))   # the panel unlinked from the root
        self.begin(NOW + 5000)
        self.assertEqual(self.modes(), {'shade': ND_SUBTREE}, 'the list and the panel left the tree: dropped')
        struct.pack_into('<Q', self.root, 0x18, 0)
        self.begin(NOW + 5016)
        self.assert_empty()
        self.assertEqual(tuple(self.stats().give_backs), (1, 1, 1))
        f = self.snapshot()
        f['list'] = self.initial['list']
        self.assertEqual(f, self.initial, 'dropped with no write')

    def test_a_dying_window_stays_in_the_set_until_it_leaves_the_tree(self):
        self.open_menu()
        self.set_flags(self.panel, self.flags(self.panel) | DYING)
        self.assertEqual(self.d.ILCT_NdLookup(ctypes.addressof(self.panel), PANEL_HANDLER),
                         ND_SUBTREE, 'kept; the draw gate skips a dying window itself')
        self.begin(NOW + 16)
        self.assert_set()
        struct.pack_into('<Q', self.list, 0x20, ctypes.addressof(self.shade))   # the panel unlinked from the root
        self.begin(NOW + 32)
        self.assertEqual(self.modes(), {'list': ND_SUBTREE, 'shade': ND_SUBTREE})
        self.assertEqual(self.flags(self.panel), self.initial['panel'] | DYING, 'no write')

    def test_a_replaced_list_moves_the_entry(self):
        self.open_menu()
        other = ctypes.create_string_buffer(0x300)
        ctypes.memmove(other, self.list, 0x300)   # the same list rebuilt at another address
        self.hw.twin.poke(LIST_PTR, struct.pack('<Q', ctypes.addressof(other)))
        self.publish(NOW + 16)
        self.begin(NOW + 16)
        self.assertEqual(self.mode(self.list), ND_NONE, "the old list is not the menu's any more")
        self.assertEqual(self.mode(other), ND_SUBTREE)

    def footer_windows(self, fresh_footer=True):
        a = ctypes.addressof
        self.menu_mgr = ctypes.create_string_buffer(0x1000)
        self.time_box = ctypes.create_string_buffer(0x100)
        self.gil_box = ctypes.create_string_buffer(0x100)
        struct.pack_into('<Q', self.time_box, 0, TIME_HANDLER)
        struct.pack_into('<Q', self.gil_box, 0, GIL_HANDLER)
        struct.pack_into('<Q', self.menu_mgr, MGR_TIME_BOX, a(self.time_box))
        for slot in (HUD_HELP0, HUD_HELP1):
            struct.pack_into('<Q', self.mgr, UI_HUD + slot, HELP_HANDLER)
        tw = self.hw.twin
        tw.poke(MENU_MANAGER, struct.pack('<Q', a(self.menu_mgr)))
        tw.poke(GIL_BOX_PTR, struct.pack('<Q', a(self.gil_box)))
        if fresh_footer:
            f = Footer()
            f.built_ms, f.flags = NOW, FT_GIL | FT_STEPS | FT_TIME
            self.d.ILCT_DioPublishFooter(ctypes.byref(f))
        return {'time': a(self.time_box), 'gil': a(self.gil_box), 'help0': a(self.mgr) + UI_HUD + HUD_HELP0,
                'help1': a(self.mgr) + UI_HUD + HUD_HELP1}

    def nd_mode(self, address) -> int:
        e = NdEntry()
        return e.mode if self.d.ILCT_NdFind(address, ctypes.byref(e)) else ND_NONE

    def test_the_footer_boxes_and_help_slots_join_the_set(self):
        w = self.footer_windows()
        self.open_menu()
        self.assert_set()
        self.assertEqual({k: self.nd_mode(v) for k, v in w.items()},
                         {'time': ND_SUBTREE, 'gil': ND_SUBTREE, 'help0': ND_SUBTREE, 'help1': ND_SUBTREE})
        st = self.status()
        self.assertEqual((st.held, st.entries), (0x7F, 7))
        self.assertEqual(tuple(self.stats().footer_hides), (1, 1, 1, 1))
        self.assertEqual(self.d.ILCT_NdLookup(ctypes.addressof(self.info), INFO_HANDLER), ND_NONE,
                         'a time box handler elsewhere in the tree is not the menu manager\'s box')
        self.assert_untouched()

    def test_without_a_fresh_footer_record_the_gil_and_time_boxes_stay_native(self):
        w = self.footer_windows(fresh_footer=False)
        self.open_menu()
        self.assertEqual({k: self.nd_mode(v) for k, v in w.items()},
                         {'time': ND_NONE, 'gil': ND_NONE, 'help0': ND_SUBTREE, 'help1': ND_SUBTREE})

    def test_a_footer_window_with_another_handler_is_left_alone(self):
        w = self.footer_windows()
        struct.pack_into('<Q', self.gil_box, 0, 0x2C0870)
        struct.pack_into('<Q', self.mgr, UI_HUD + HUD_HELP0, 0)   # slot 0 not built yet
        self.open_menu()
        self.assertEqual({k: self.nd_mode(v) for k, v in w.items()},
                         {'time': ND_SUBTREE, 'gil': ND_NONE, 'help0': ND_NONE, 'help1': ND_SUBTREE})

    def test_the_footer_leaves_the_set_when_the_main_menu_frontend_closes(self):
        w = self.footer_windows()
        self.open_menu()
        self.hw.twin.poke(FRONTEND_FLAG, struct.pack('<I', 0))
        drew, _ = self.begin(NOW + 300)
        self.assertEqual(drew, 0)
        self.assert_set('the list, the panel and the layer are kept while they stay in the tree')
        self.assertEqual({k: self.nd_mode(v) for k, v in w.items()},
                         {'time': ND_NONE, 'gil': ND_NONE, 'help0': ND_NONE, 'help1': ND_NONE},
                         'the gil box is the shops\' too: dropped with the frontend')
        self.assertEqual(tuple(self.stats().footer_give_backs), (1, 1, 1, 1))

    def test_the_footer_stays_through_a_sub_screen_of_the_main_menu(self):
        w = self.footer_windows()
        self.open_menu()
        self.hw.twin.poke(LIST_PTR, struct.pack('<Q', 0))   # a page opened: the list closed, frontend 2 still open
        self.begin(NOW + 300)
        self.assertEqual(self.nd_mode(w['time']), ND_SUBTREE)
        self.assertEqual(self.nd_mode(w['help0']), ND_SUBTREE)

    def test_the_footer_record_reads_gil_steps_time_and_the_help_text(self):
        a = ctypes.addressof
        tw = self.hw.twin
        tw.poke(GIL_VA, struct.pack('<I', 9767))
        tw.poke(STEPS_VA, struct.pack('<I', 171082))
        tw.poke(HOURS_VA, struct.pack('<HBB', 16, 10, 46))
        pending = ctypes.create_string_buffer(st2e(b'Assign members to the party'), 64)
        shown_text = ctypes.create_string_buffer(st2e(b'View a member'), 64)
        slot = UI_HUD + HUD_HELP1
        struct.pack_into('<Q', self.mgr, slot, HELP_HANDLER)
        struct.pack_into('<Q', self.mgr, slot + HELP_TEXT, a(shown_text))
        struct.pack_into('<Q', self.mgr, UI_HUD + HELP_SHOWN, a(self.mgr) + slot)
        struct.pack_into('<Q', self.mgr, UI_HUD + HELP_PENDING, a(pending))
        f = Footer()
        self.assertEqual(self.d.ILCT_DioSampleFooter(NOW, ctypes.byref(f)), 1)
        self.assertEqual((f.gil, f.steps, f.hours, f.minutes, f.seconds), (9767, 171082, 16, 10, 46))
        self.assertEqual(f.flags, FT_GIL | FT_STEPS | FT_TIME | FT_HELP)
        self.assertEqual((f.help, f.help_at), (b'Assign members to the party', a(pending)), 'the queued text first')
        struct.pack_into('<Q', self.mgr, UI_HUD + HELP_PENDING, 0)
        self.d.ILCT_DioSampleFooter(NOW, ctypes.byref(f))
        self.assertEqual((f.help, f.help_at), (b'View a member', a(shown_text)), 'then the shown slot\'s text')
        struct.pack_into('<I', self.mgr, slot + 0x40, DYING)
        self.d.ILCT_DioSampleFooter(NOW, ctypes.byref(f))
        self.assertEqual((f.help, f.flags & FT_HELP), (b'', 0), 'a dying slot: no help')
        struct.pack_into('<I', self.mgr, slot + 0x40, 0)
        struct.pack_into('<Q', self.mgr, slot, 0x2C0870)
        self.d.ILCT_DioSampleFooter(NOW, ctypes.byref(f))
        self.assertEqual(f.flags & FT_HELP, 0, 'the shown pointer is not a help slot: no help')
        tw.poke(HOURS_VA, struct.pack('<HBB', 1500, 61, 70))
        self.d.ILCT_DioSampleFooter(NOW, ctypes.byref(f))
        self.assertEqual((f.hours, f.minutes, f.seconds), (999, 59, 59))

    def test_a_published_footer_is_read_only_while_fresh(self):
        f = Footer()
        f.built_ms, f.flags, f.gil = NOW, FT_GIL, 12
        self.d.ILCT_DioPublishFooter(ctypes.byref(f))
        out = Footer()
        self.assertEqual(self.d.ILCT_DioReadFooter(NOW + 200, ctypes.byref(out)), 1)
        self.assertEqual(out.gil, 12)
        self.assertEqual(self.d.ILCT_DioReadFooter(NOW + 300, ctypes.byref(out)), 0)
        self.d.ILCT_DioPublishFooter(None)
        self.assertEqual(self.d.ILCT_DioReadFooter(NOW, ctypes.byref(out)), 0)

    def test_a_targeted_member_is_read_from_the_menu_info_rows(self):
        a = ctypes.addressof
        mgr = ctypes.create_string_buffer(0x1000)
        infos = [ctypes.create_string_buffer(0x80) for _ in range(9)]
        members = [0, 2, 1, 5, 3, 4, -1, -1, -1]
        for k, info in enumerate(infos):
            struct.pack_into('<Q', mgr, MGR_INFO + 8 * k, a(info))
            struct.pack_into('<h', info, 0x60, members[k])
        struct.pack_into('<I', infos[1], 0, INFO_TARGETED | 0x400)   # member 2
        struct.pack_into('<I', infos[4], 0, INFO_TARGETED)           # member 3 (reserve)
        struct.pack_into('<I', infos[6], 0, INFO_TARGETED)           # an empty row
        self.hw.twin.poke(MENU_MANAGER, struct.pack('<Q', a(mgr)))
        ok, lab, par = self.sample()
        self.assertEqual(ok, 1)
        self.assertEqual([bool(par.active[k].m.flags & MF_TARGETED) for k in range(4)], [False, True, False, False])
        self.assertEqual([(par.reserve[k].member, bool(par.reserve[k].flags & MF_TARGETED)) for k in range(2)],
                         [(3, True), (4, False)])

    def test_the_footer_and_targeted_rules(self):
        d = self.d
        self.assertEqual(d.ILCT_DioFooterPieces(0), 0xF)
        self.assertEqual(d.ILCT_DioFooterPieces(1 << HIDE_HELP0), 0x3, 'the HUD owner holds a help slot')
        self.assertEqual(d.ILCT_DioFooterPieces(1 << HIDE_HELP1), 0x3)
        self.assertEqual(d.ILCT_DioFooterPieces(1 << 0 | 1 << 3), 0xF, 'other HUD pieces do not matter')
        self.assertEqual(d.ILCT_DioHelpTextOf(0x111, 0, 0, 0, 0), 0x111, 'pending first')
        self.assertEqual(d.ILCT_DioHelpTextOf(0, HELP_HANDLER, HELP_HANDLER, 0, 0x222), 0x222)
        self.assertEqual(d.ILCT_DioHelpTextOf(0, 0x2C0870, HELP_HANDLER, 0, 0x222), 0)
        self.assertEqual(d.ILCT_DioHelpTextOf(0, HELP_HANDLER, HELP_HANDLER, DYING, 0x222), 0)
        m = (i16 * 9)(0, 2, 1, 5, 3, 4, -1, 63, 70)
        f = (u32 * 9)(0, INFO_TARGETED, 0, 0, INFO_TARGETED, 2, INFO_TARGETED, INFO_TARGETED, INFO_TARGETED)
        self.assertEqual(d.ILCT_DioTargetedMask(m, f), 1 << 2 | 1 << 3 | 1 << 63)

    def test_a_handler_change_at_an_address_leaves_the_set(self):
        self.open_menu()
        struct.pack_into('<Q', self.shade, 0, 0x2C0870)
        self.assertEqual(self.d.ILCT_NdLookup(ctypes.addressof(self.shade), 0x2C0870), ND_NONE,
                         'the switch already draws it stock')
        self.begin(NOW + 16)
        self.assertEqual(self.mode(self.shade), ND_NONE)

    def test_vanilla_co_op_off_or_a_pin_off_clears_at_once(self):
        for switch in ('option', 'coop', 'pins'):
            with self.subTest(switch):
                self.restart()
                self.open_menu()
                {'option': lambda: self.d.ILCT_DioSetEnabled(0), 'coop': lambda: self.d.ILCT_DioForceGate(0),
                 'pins': lambda: self.d.ILCT_DioForcePins(0)}[switch]()
                drew, _ = self.begin(NOW + 32)
                self.assertEqual(drew, 0)
                self.assert_empty()

    def test_nothing_without_records_or_with_another_screen_focused(self):
        drew, _ = self.begin(NOW)
        self.assertEqual(drew, 0)
        self.begin(NOW + 16)
        self.assert_empty('no labels or party published: vanilla')
        self.assertTrue(self.status().why & WHY_LABELS)
        self.open_menu(NOW + 1000)
        self.set_flags(self.list, self.flags(self.list) & ~FOCUS)   # neither focused
        drew, _ = self.begin(NOW + 1100)
        self.assertEqual(drew, 1, 'a moment without focus keeps ours')
        self.assert_set()
        self.publish(NOW + 1250)
        drew, _ = self.begin(NOW + 1300)
        self.assertEqual(drew, 0)
        self.assert_set()
        self.publish(NOW + 1500)
        self.begin(NOW + 1600)
        self.assert_set('the menu is still up: its native windows stay out of sight')

    def test_the_menu_up_without_records_draws_the_native_menu(self):
        self.open_menu()
        self.begin(NOW + 16)
        drew, _ = self.begin(NOW + 300)
        self.assertEqual(drew, 0, 'the labels and the party are 300 ms old')
        self.assert_empty('the diorama cannot draw it: the native menu instead')

    def test_a_sub_screen_taking_the_focus_keeps_the_set(self):
        self.open_menu()
        self.set_flags(self.list, self.flags(self.list) & ~FOCUS)
        self.set_flags(self.info, self.flags(self.info) | FOCUS)   # another root window has the input
        drew, _ = self.begin(NOW + 32)
        self.assertEqual(drew, 0, 'never drawn over the opening sub-screen')
        self.assert_set('the native list and hand stay out of sight behind the sub-screen')
        self.assertTrue(self.status().why & WHY_FOCUS)
        self.publish(NOW + 200)
        drew, _ = self.begin(NOW + 400)
        self.assertEqual(drew, 0)
        self.assert_set()
        self.set_flags(self.info, self.initial['info'])
        self.set_flags(self.list, self.initial['list'])
        drew, _ = self.begin(NOW + 416)
        self.assertEqual(drew, 1, 'back on the list: ours again')
        self.assert_set()
        self.assert_untouched()

    def test_the_watch_clears_once_the_frame_hook_is_silent(self):
        self.open_menu()
        self.d.ILCT_DioWatch(NOW + 300)
        self.assert_set('within 300 ms: the frame hook may still run')
        self.d.ILCT_DioWatch(NOW + 301)
        self.assert_empty()
        self.assertEqual(self.stats().silent_restores, 1)

    def test_the_exit_clears(self):
        self.open_menu()
        self.d.ILCT_DioExit()
        self.assert_empty()
        drew, _ = self.begin(NOW + 32)
        self.assertEqual(drew, 0, 'nothing after the exit')
        self.assert_untouched()

    def test_the_hud_owner_is_never_touched(self):
        hud = (NdEntry * 1)(NdEntry(0x5000, 0x29BE50, ND_SUBTREE, 0))
        self.d.ILCT_NdSet(ND_OWNER_HUD, hud, 1)
        self.open_menu()
        self.d.ILCT_DioExit()
        self.assertEqual(self.d.ILCT_NdLookup(0x5000, 0x29BE50), ND_SUBTREE)


@unittest.skipIf(LuaRuntime is None, 'requires lupa')
class LuaRowTest(unittest.TestCase):
    def test_the_menu_looks_have_no_rows_and_are_sent_fixed(self):
        env = PageEnv()
        st = env.store
        for row in ('mainMenu', 'menuBackdrop', 'menuFocus', 'menuAa', 'vanillaHud'):
            self.assertIsNone(env.P.rows[row], row)
        decode = env.lua.eval("""function(C, T)
            local r = C.decode('ilc_settings', T.encode(T.state, 1))
            return r.main_menu, r.menu_backdrop, r.menu_backdrop_focus, r.menu_aa, r.vanilla_hud end""")
        self.assertEqual(tuple(decode(env.C, st)), (0, 2, 1, 1, 0), 'Diorama, Area scene, Soft, Game, Always off')
        self.assertEqual({k: st.state.battleHud[k] for k in ('mainMenu', 'menuBackdrop', 'menuFocus', 'menuAa', 'vanillaHud')},
                         {'mainMenu': 'DIORAMA', 'menuBackdrop': 'SCENE', 'menuFocus': 'SOFT', 'menuAa': 'GAME',
                          'vanillaHud': 'FORCED_OFF'})


# ---- the party stage (overlay/diorama_stage) ----------------------------------------------------------------------
GateIn = S('GateIn', [('mode', u8), ('frontend_open', u8), ('option_on', u8), ('coop_on', u8), ('frontend_id', u32),
                      ('page_up', u8), ('rows_armed', u8), ('gallery', u8), ('latch', u8), ('reserved', u8 * 4)])
StgCounters = S('StgCounters', [('chr_passes', u64), ('cleared', u64), ('drawn', u64), ('created', u64),
                                ('create_failed', u64), ('released', u64), ('stale', u64), ('moved', u64),
                                ('gallery', u64), ('band_publishes', u64), ('orphaned', u64), ('orphan_freed', u64),
                                ('orphan_dropped', u64), ('generations', u64), ('taken', u64),
                                ('parent_mismatch', u64), ('leaked_refs', u64), ('motion_waits', u64),
                                ('motion_gave_up', u64), ('weapon_late', u64), ('party_unread', u64),
                                ('ko_holds', u64), ('ko_frame_fallbacks', u64), ('ko_waits', u64),
                                ('ko_wait_gave_up', u64), ('cam_clamps', u64), ('cam_restores', u64),
                                ('cam_outlived', u64), ('cam_hooks_closed', u64), ('ko_reseeks', u64),
                                ('ko_unsettled', u64), ('ko_tails', u64), ('ko_instant', u64),
                                ('ko_yaw_sets', u64), ('ko_gate_ticks', u64)])
StgStatus = S('StgStatus', [('armed', u8), ('live', u8), ('bands', u8), ('copies', u8), ('why', u32)])
StgSlot = S('StgSlot', [('state', u8), ('guest', u8), ('member', u16), ('id', u32), ('computed', u32), ('field', u32),
                        ('idx', i16), ('weapon_idx', i16 * 2), ('resident', u8), ('pose', u8),
                        ('weapon_id', u32 * 2), ('pos', f32 * 3), ('yaw', f32)])
HANDLER = [P(u64), P(u64)]
STG_SIG = {
    'ILCT_StgSizes': ([P(u32), u32], u32), 'ILCT_StgGate': ([P(GateIn)], u32),
    'ILCT_StgWindow': ([u32, u32], None), 'ILCT_StgFeetTarget': ([u32, u32, u32, P(f32)], None),
    'ILCT_StgPlace': ([P(f32), P(f32), f32, f32, f32, f32, f32, P(f32)], i32), 'ILCT_StgYaw': ([P(f32), P(f32)], f32),
    'ILCT_StgFeetOval': ([P(f32), P(f32), P(f32)], i32), 'ILCT_BdOvalRead': ([P(f32), u32, P(u32)], u32),
    'ILCT_BdOvals': ([P(f32), u32], None),
    'ILCT_StgFramesLeft': ([u64], f32), 'ILCT_StgSeekModel': ([u64, u32, u32], None),
    'ILCT_StgSeekPlay': ([i32, f32, i32], None), 'ILCT_StgSeekStep': ([f32], None),
    'ILCT_StgSeekTurn': ([u64, f32], None), 'ILCT_StgUpdates': ([], u32), 'ILCT_DioCardKo': ([ctypes.c_void_p], i32), 'ILCT_StgRefuseMotion': ([i32], None),
    'ILCT_StgReset': ([], None), 'ILCT_StgSetBase': ([u64], None), 'ILCT_StgUseStubs': ([i32], None),
    'ILCT_StgWorld': ([u64, u64, u32, u32, i16], None), 'ILCT_StgRes': ([u32, u32, u64], None),
    'ILCT_StgWeapons': ([u32, u32, i32, u64], None), 'ILCT_StgForceArmed': ([i32], None),
    'ILCT_StgForcePage': ([i32], None), 'ILCT_StgForceCoop': ([i32], None), 'ILCT_StgGateNow': ([], u32),
    'ILCT_StgOrphans': ([], u32), 'ILCT_StgAttachFail': ([i32], None), 'ILCT_StgAgeRetries': ([], None),
    'ILCT_StgQuery': (HANDLER, i32), 'ILCT_StgDraw': (HANDLER, i32), 'ILCT_StgDrawAfter': ([], None), 'ILCT_StgAa': ([u32, i32, i32], None),
    'ILCT_StgTick': (HANDLER, i32), 'ILCT_StgClose': ([u32], None),
    'ILCT_StgCalls': ([P(u32), P(u64), P(u64), u32], u32), 'ILCT_StgStats': ([P(StgCounters)], None),
    'ILCT_StgStatus': ([P(StgStatus)], None), 'ILCT_StgSlot': ([u32, P(StgSlot)], None),
    'ILCT_StgStep': ([u64], None), 'ILCT_StgStop': ([], None), 'ILCT_StgExit': ([], None),
    'ILCT_StgForceKoPins': ([i32], None), 'ILCT_StgPassStarts': ([i32], None), 'ILCT_StgPinBase': ([u64], None),
    'ILCT_StgKoPins': ([], u32), 'ILCT_StgUnbound': ([i32], None), 'ILCT_StgPassSkips': ([i32], None), 'ILCT_StgDrawn': ([], u64), 'ILCT_StgLastSnap': ([], u32),
    'ILCT_StgCamera': ([i32, i32, u32, P(f32), P(f32)], None), 'ILCT_StgResolved': ([P(f32)], u32),
    'ILCT_StgFlatFocus': ([P(f32), P(f32), f32, P(f32)], i32), 'ILCT_StgPickSlot': ([], u64),
    'ILCT_StgForceCamPins': ([i32], None), 'ILCT_StgCamPins': ([], u32), 'ILCT_StgCamClamped': ([], u32),
    'ILCT_StgCloseQuery': ([], i32),
    'ILCT_StgLastRange': ([P(f32)], None), 'ILCT_LogCapture': ([i32], None),
    'ILCT_LogCaptured': ([ctypes.c_char_p, u32, P(u32)], u32), 'ILCT_LogDrain': ([], u32), 'ILCT_LogReset': ([], None),
}
WHY_ROWS, WHY_OPTION, WHY_COOP, WHY_MENU, WHY_PAGE, WHY_GALLERY, WHY_LATCH = 1, 2, 4, 8, 0x10, 0x20, 0x40
RUN_ORIGINAL, RESUME, CALL_AROUND = 0, 1, 2
SLOT_NONE, SLOT_LIVE, SLOT_RELEASING = 0, 1, 2
# The facts (overlay/diorama_stage.h).
GALLERY_OFF_EXIT, GALLERY_LATCH, VIEWER_PTR, VIEWER_ACTIVE = 0x22BAB7, 0x2064AE8, 0x1F82E18, 0x118
SLOT_ROOTS, STATE_PTR, SLOT_MEMBERS, CHR_POOL_PTR, CREATE_ID = 0x209A1F0, 0x2EBF190, 0x5A90, 0x22C6F28, 0x1F7F508
VIEW_PROJ, CAMERA_EYE, CANVAS_W, CANVAS_H = 0x2AEDDB0, 0x2AED5F0, 0x1E0C1D8, 0x1E0C1DC
FOV_OFFSET = 0x2AEDF9C
CHR_STRIDE, CHR_LIST_HEAD = 0x740, 0x48800
STAGE_OWNER_PTR, BAND_TOP_HANDLER, BAND_BOTTOM_HANDLER, ND_OWNER_STAGE = 0x209AC30, 0x2C9120, 0x2C9570, 2
STAGE_HANDLER = 0x2CE7E0
# Recorded game calls (testsupport/diorama_stage_tests.cpp).
C_PASS, C_SUBMIT, C_RESOLVE, C_CLEAR, C_BEGIN, C_GPASS, C_DRAW, C_END = 1, 2, 3, 4, 6, 7, 8, 9
C_AA = 40   # the menu anti-aliasing's enqueue 0x17FD70 (menu_aa), recorded by the stage harness
C_CREATE, C_ATTACH, C_REFRESH, C_BANK_W, C_BANK_B, C_STANCE, C_LOOP, C_FLAG, C_POS, C_ROT = (16, 17, 18, 21, 22, 23,
                                                                                         24, 25, 26, 27)
C_DETACH, C_FREE, C_RELEASE = 28, 29, 30
C_PLAY_MOTION = 31
C_RANGE, C_ONCE, C_UPDATE = 32, 33, 34
MOTION_CONTEXTS = 0x1F83530
POSE_IDLE, POSE_KO, POSE_KO_STANDING = 0, 1, 2
KO_WAIT_TRIES_MAX, KO_WAIT_TICKS_MAX, KO_WAIT_SPACING = 4, 60, 12
MOTION_KO, KO_SEEKS_MAX = 0x2008, 1
KO_BLIND_FRAME, KO_TAIL_BLIND, KO_STEPS_MAX, KO_END_STEPS, KO_GATE_TICKS_MAX = 72.0, 24, 480, 6, 8
CHR_YAW, CHR_STANCE, CHR_BANK_USED, CHR_BANK_WEAPON, CHR_BANK_BASE = 0x124, 0x40B, 0x390, 0x42C, 0x430
# A host buffer stands in for the game's data from the canvas size to past the battle state pointer.
LOW, HIGH = 0x1E0C000, 0x2EC0000
COOP_SRC = Path(__file__).resolve().parents[1] / 'native' / 'coop' / 'src'
BODY_ID, WEAPON_ID, CTX = 0x630000, 0x700005, 0xC0DE0
F, EYE = 1000.0, (0.0, 1.6, 10.0)


def f32bits(b: int) -> float:
    return struct.unpack('<f', struct.pack('<I', b & 0xFFFFFFFF))[0]


def f32bits_of(f: float) -> int:
    return struct.unpack('<I', struct.pack('<f', f))[0]


def view_proj(f=F, eye=EYE):
    ex, ey, ez = eye
    m = [f, 0.0, 0.0, 0.0,
         0.0, -f, 0.0, 0.0,
         -2048.0, -2048.0, 1.0, -1.0,
         2048.0 * ez - f * ex, 2048.0 * ez + f * ey, 0.0, ez]
    return (f32 * 16)(*m)


def project(m, p, w=1920.0, h=1080.0):
    t = [p[0] * m[j] + p[1] * m[4 + j] + p[2] * m[8 + j] + m[12 + j] for j in range(4)]
    return t[0] / t[3] - 2048.0 + w / 2, t[1] / t[3] - 2048.0 + h / 2


def pitched_camera(pitch_deg, eye=(85.247, 0.378, 184.740), yaw_deg=184.1, vfov_deg=53.0, aspect=1366.0 / 768.0):
    yaw, pitch = math.radians(yaw_deg), math.radians(pitch_deg)
    f = (math.cos(pitch) * math.sin(yaw), -math.sin(pitch), math.cos(pitch) * math.cos(yaw))
    r = (f[1] * 0.0 - f[2] * 1.0, f[2] * 0.0 - f[0] * 0.0, f[0] * 1.0 - f[1] * 0.0)   # f x up
    n = math.sqrt(sum(v * v for v in r))
    r = tuple(v / n for v in r)
    u = (r[1] * f[2] - r[2] * f[1], r[2] * f[0] - r[0] * f[2], r[0] * f[1] - r[1] * f[0])
    ys = 1.0 / math.tan(math.radians(vfov_deg) / 2)
    xs = ys / aspect
    m = [0.0] * 16
    for i in range(3):
        m[i * 4 + 0] = 2048 * f[i] + 256 * xs * r[i]
        m[i * 4 + 1] = 2048 * f[i] - 224 * ys * u[i]
        m[i * 4 + 2] = f[i]
        m[i * 4 + 3] = f[i]
    for j in range(4):
        m[12 + j] = -sum(eye[i] * m[i * 4 + j] for i in range(3))
    m[14] -= 0.1
    return (f32 * 16)(*m), eye


def old_linear_height(m, eye, sx, sy, height_gs=480.0 * 448 / 1080):
    def unproject_ray():
        # the ray through the pixel: two depths of the inverse, as place_on_ray does
        import numpy as np
        M = np.array(list(m), dtype=float).reshape(4, 4)
        inv = np.linalg.inv(M)
        pts = []
        for gz in (0.25, 0.75):
            t = np.array([sx - 256 + 2048, sy - 224 + 2048, gz, 1.0]) @ inv
            pts.append(t[:3] / t[3])
        d = pts[1] - pts[0]
        d /= np.linalg.norm(d)
        e = np.array(eye)
        if project(m, e + d, 512.0, 448.0) is None:
            d = -d
        return e, d
    e, d = unproject_ray()
    p0 = e + d * 10.0
    a = project(m, p0, 512.0, 448.0)
    b = project(m, p0 + [0.0, 1.8, 0.0], 512.0, 448.0)
    s = 10.0 * math.hypot(b[0] - a[0], b[1] - a[1]) / height_gs
    p = e + d * s
    fa = project(m, p, 512.0, 448.0)
    fb = project(m, p + [0.0, 1.8, 0.0], 512.0, 448.0)
    return math.hypot(fa[0] - fb[0], fa[1] - fb[1])


def gate_in(**changes) -> 'GateIn':
    g = GateIn(mode=3, frontend_open=1, option_on=1, coop_on=1, frontend_id=2, page_up=1, rows_armed=1, gallery=0,
               latch=0)
    for k, v in changes.items():
        setattr(g, k, v)
    return g


class StageCase(DioramaCase):
    @classmethod
    def setUpClass(cls):
        super().setUpClass()
        for name, (args, res) in STG_SIG.items():
            fn = getattr(cls.d, name)
            fn.argtypes, fn.restype = args, res

    def setUp(self):
        d = self.d
        d.ILCT_StgReset()
        d.ILCT_DioReset()
        self.mem = ctypes.create_string_buffer(HIGH - LOW)
        self.base = ctypes.addressof(self.mem) - LOW + 0x120000
        d.ILCT_StgSetBase(self.base)
        d.ILCT_StgForceArmed(1)
        d.ILCT_StgForcePage(1)
        d.ILCT_StgForceCoop(1)
        d.ILCT_DioSetEnabled(1)
        d.ILCT_StgUseStubs(1)
        self.poke(GAME_MODE, bytes([3]))
        self.poke(FRONTEND_ID, struct.pack('<I', 2))
        self.poke(FRONTEND_FLAG, struct.pack('<I', 1))
        self.viewer = ctypes.create_string_buffer(0x2E0)
        a = ctypes.addressof
        # The chr pool (an empty active list), the party: slot 0 = member 0 on root, the others empty.
        self.pool = ctypes.create_string_buffer(CHR_LIST_HEAD + 0x10)
        struct.pack_into('<i', self.pool, CHR_LIST_HEAD, -1)
        self.poke(CHR_POOL_PTR, struct.pack('<Q', a(self.pool)))
        self.root, self.model = ctypes.create_string_buffer(0x100), ctypes.create_string_buffer(0x200)
        self.state = ctypes.create_string_buffer(0x6000)
        self.poke(SLOT_ROOTS, struct.pack('<4Q', a(self.root), 0, 0, 0))
        self.poke(STATE_PTR, struct.pack('<Q', a(self.state)))
        struct.pack_into('<4H', self.state, SLOT_MEMBERS, 0, 0xFFFF, 0xFFFF, 0xFFFF)
        struct.pack_into('<Q', self.root, 0xC0, a(self.model))
        struct.pack_into('<i', self.model, 0, 3)
        struct.pack_into('<bb', self.model, 0x14C, 1, 0)
        self.chr_put(3, 0x284, 1)
        self.chr_put(3, 0x6B0, BODY_ID)          # the field body chr
        # Resources: the body (handle 0x77, ready, one reference) and a weapon.
        self.body_res, self.weapon_res = ctypes.create_string_buffer(0x40), ctypes.create_string_buffer(0x40)
        for res, handle in ((self.body_res, 0x77), (self.weapon_res, 0x88)):
            struct.pack_into('<I', res, 0x10, handle)
            struct.pack_into('<B', res, 0x18, 2)
            struct.pack_into('<h', res, 0x1C, 1)
        d.ILCT_StgRes(0, BODY_ID, a(self.body_res))
        d.ILCT_StgRes(1, WEAPON_ID, a(self.weapon_res))
        self.info = ctypes.create_string_buffer(0x100)
        struct.pack_into('<I', self.info, 0x24, 1 | 1 << 3)
        struct.pack_into('<I', self.info, 0x60, 0xB0)
        struct.pack_into('<I', self.info, 0x60 + 3 * 4, 0xB3)
        d.ILCT_StgWeapons(0x1001, 0xFFFF, WEAPON_ID, a(self.info))
        d.ILCT_StgWorld(a(self.pool), CTX, 0, BODY_ID, 10)
        # The frozen camera and the canvas.
        self.m = view_proj()
        self.poke(VIEW_PROJ, bytes(self.m))
        self.poke(CAMERA_EYE, struct.pack('<3f', *EYE))
        self.poke(CANVAS_W, struct.pack('<II', 1920, 1080))

    def tearDown(self):
        self.d.ILCT_StgReset()
        self.d.ILCT_DioReset()

    def poke(self, va: int, data: bytes):
        ctypes.memmove(ctypes.addressof(self.mem) + va - LOW, data, len(data))

    def peek32(self, va: int) -> int:
        return struct.unpack_from('<I', self.mem, va - LOW)[0]

    def chr_put(self, idx, offset, value):
        struct.pack_into('<I', self.pool, idx * CHR_STRIDE + offset, value)

    def chr_get(self, idx, offset):
        return struct.unpack_from('<I', self.pool, idx * CHR_STRIDE + offset)[0]

    def game(self, va: int) -> int:
        return self.base + va - 0x120000

    def calls(self) -> list:
        ids, a, b = (u32 * 128)(), (u64 * 128)(), (u64 * 128)()
        n = self.d.ILCT_StgCalls(ids, a, b, 128)
        return [(ids[k], a[k], b[k]) for k in range(n)]

    def ids(self) -> list:
        return [c[0] for c in self.calls()]

    def stats(self):
        c = StgCounters()
        self.d.ILCT_StgStats(ctypes.byref(c))
        return c

    def status(self):
        s = StgStatus()
        self.d.ILCT_StgStatus(ctypes.byref(s))
        return s

    def slot(self, k=0):
        s = StgSlot()
        self.d.ILCT_StgSlot(k, ctypes.byref(s))
        return s

    def handler(self, name: str):
        resume, rax = u64(), u64()
        r = getattr(self.d, name)(ctypes.byref(resume), ctypes.byref(rax))
        return r, resume.value, rax.value

    def open_stage(self):
        self.assertEqual(self.handler('ILCT_StgQuery')[0], RESUME)
        self.calls()


class StageRuleTest(StageCase):
    def test_layouts(self):
        sizes = (u32 * 4)()
        n = self.d.ILCT_StgSizes(sizes, 4)
        expect = (ctypes.sizeof(GateIn), ctypes.sizeof(StgCounters), ctypes.sizeof(StgStatus), ctypes.sizeof(StgSlot))
        self.assertEqual(tuple(sizes[:n]), expect)

    def test_the_decision_in_order(self):
        g = self.d.ILCT_StgGate
        self.assertEqual(g(gate_in()), 0)
        self.assertEqual(g(gate_in(frontend_id=0x8002)), 0, 'the id is masked 0x7FFF')
        for change, why in (({'rows_armed': 0}, WHY_ROWS), ({'option_on': 0}, WHY_OPTION), ({'coop_on': 0}, WHY_COOP),
                            ({'mode': 2}, WHY_MENU), ({'frontend_open': 0}, WHY_MENU), ({'frontend_id': 6}, WHY_MENU),
                            ({'page_up': 0}, WHY_PAGE), ({'gallery': 1}, WHY_GALLERY), ({'gallery': 2}, WHY_GALLERY),
                            ({'latch': 1}, WHY_LATCH)):
            self.assertEqual(g(gate_in(**change)), why, change)
        self.assertEqual(g(gate_in(rows_armed=0, option_on=0, gallery=1)), WHY_ROWS, 'the first failing condition')

    def test_feet_on_the_pixel_and_the_figure_height(self):
        d = self.d
        m, eye = self.m, (f32 * 3)(*EYE)
        for sx in (600.0, 920.0, 1240.0, 1560.0):
            out = (f32 * 3)()
            self.assertEqual(d.ILCT_StgPlace(m, eye, sx, 810.0, 1920.0, 1080.0, 480.0, out), 1)
            px, py = project(m, out)
            self.assertAlmostEqual(px, sx, delta=0.5)
            self.assertAlmostEqual(py, 810.0, delta=0.5)
            top = project(m, (out[0], out[1] + 1.8, out[2]))
            self.assertAlmostEqual(py - top[1], 480.0, delta=2.0, msg='1.8 units stand 480 px tall')
            self.assertLess(out[2], EYE[2], 'in front of the eye')
            self.assertAlmostEqual(d.ILCT_StgYaw(eye, out), math.atan2(EYE[0] - out[0], EYE[2] - out[2]), places=4)
        self.assertEqual(d.ILCT_StgPlace((f32 * 16)(), eye, 960.0, 540.0, 1920.0, 1080.0, 480.0, (f32 * 3)()), 0,
                         'no camera: no placement')
        bad = (f32 * 16)(*m)
        bad[5] = float('nan')
        self.assertEqual(d.ILCT_StgPlace(bad, eye, 960.0, 540.0, 1920.0, 1080.0, 480.0, (f32 * 3)()), 0, 'NaN in M')
        self.assertEqual(d.ILCT_StgPlace(m, (f32 * 3)(0.0, float('inf'), 10.0), 960.0, 540.0, 1920.0, 1080.0, 480.0,
                                         (f32 * 3)()), 0, 'an infinite eye')

    def test_the_feet_stand_on_the_same_canvas_point_in_every_window(self):
        out = (f32 * 3)()
        for w, h in WINDOWS_16_9 + WINDOWS_OTHER:
            scale = min(w / 1920, h / 1080)
            for pitch in (0.0, 12.0):
                m, eye = pitched_camera(pitch, aspect=w / h)
                for k, sx in enumerate((600.0, 920.0, 1240.0, 1560.0)):
                    with self.subTest(window=f'{w}x{h}', pitch=pitch, slot=k):
                        self.d.ILCT_StgFeetTarget(k, w, h, out)
                        pos = (f32 * 3)()
                        self.assertEqual(self.d.ILCT_StgPlace(m, (f32 * 3)(*eye), out[0], out[1], 512.0, 448.0, out[2],
                                                              pos), 1)
                        fx, fy = (v * full / gs for v, full, gs in zip(project(m, pos, 512.0, 448.0), (w, h), (512, 448)))
                        top = project(m, (pos[0], pos[1] + 1.8, pos[2]), 512.0, 448.0)[1] * h / 448
                        cx, cy = window_px(w, h, sx, 810.0)
                        self.assertAlmostEqual(fx, cx, delta=1.0, msg='window pixels, across')
                        self.assertAlmostEqual(fy, cy, delta=1.0, msg='window pixels, down')
                        self.assertAlmostEqual(fy - top, 480.0 * scale, delta=2.0, msg='as tall as the canvas is scaled')

    def test_the_feet_are_the_same_numbers_at_16_9(self):
        f = lambda v: struct.unpack('<f', struct.pack('<f', v))[0]
        out = (f32 * 3)()
        for w, h in ((0, 0),) + WINDOWS_16_9:
            for k, sx in enumerate((600.0, 920.0, 1240.0, 1560.0)):
                self.d.ILCT_StgFeetTarget(k, w, h, out)
                self.assertEqual(tuple(out), (f(sx * 512.0 / 1920.0), f(810.0 * 448.0 / 1080.0),
                                              f(480.0 * 448.0 / 1080.0)), f'{w}x{h}')

    def test_the_figure_height_is_exact_under_any_pitch(self):
        try:
            import numpy  # noqa: F401
        except ImportError:
            self.skipTest('numpy is needed for the control')
        d = self.d
        want = 480.0 * 448 / 1080
        for pitch in (0.0, 2.3, 14.2, 24.3, 33.2, 45.0):
            m, eye = pitched_camera(pitch)
            e = (f32 * 3)(*eye)
            for sx in (600.0, 920.0, 1240.0, 1560.0):
                with self.subTest(pitch=pitch, slot=sx):
                    pos = (f32 * 3)()
                    gx, gy = sx * 512 / 1920, 810.0 * 448 / 1080
                    self.assertEqual(d.ILCT_StgPlace(m, e, gx, gy, 512.0, 448.0, want, pos), 1)
                    fy = project(m, pos, 512.0, 448.0)[1]
                    ty = project(m, (pos[0], pos[1] + 1.8, pos[2]), 512.0, 448.0)[1]
                    self.assertAlmostEqual(fy - ty, want, delta=0.05)
                    old = old_linear_height(m, eye, gx, gy) / want
                    if pitch == 33.2:
                        self.assertTrue(1.24 <= old <= 1.32, f'control: the old rule gives {old:.3f}x here')
                    if pitch <= 2.3:
                        self.assertLess(abs(old - 1.0), 0.02, 'a level camera: the old rule was already about right')

    def test_frames_left_counts_only_clips_that_hold_and_still_play(self):
        def m(tracks, flags96=()):
            b = ctypes.create_string_buffer(0x3A0)
            struct.pack_into('<h', b, 0x28, 4)
            for i in range(4):
                t = 0x30 + i * 0xA0
                clip, state, frame, count, loop = tracks[i] if i < len(tracks) else (-1, 0, 0.0, 0, 0)
                struct.pack_into('<iH', b, t, clip, state)
                struct.pack_into('<hf', b, t + 0x0A, 1, frame)
                struct.pack_into('<HH', b, t + 0x16, count, loop)
                struct.pack_into('<H', b, t + 0x96, flags96[i] if i < len(flags96) else 0)
            return b
        left = lambda b: self.d.ILCT_StgFramesLeft(ctypes.addressof(b))
        self.assertEqual(left(m([(1, 2, 19.0, 20, 20), (2, 1, 41.0, 60, 60)])), 18.0, 'two clips, the second at 41 of 60')
        self.assertEqual(left(m([(1, 2, 19.0, 20, 20), (2, 2, 59.0, 60, 60)])), 0.0, 'both held: the end pose')
        self.assertEqual(left(m([(1, 1, 59.0, 60, 60)])), 0.0, 'at its last frame, state not yet written')
        self.assertEqual(left(m([(1, 1, 5.0, 60, 0)])), 0.0, 'a loop has no end')
        self.assertEqual(left(m([(1, 1, 5.0, 60, 60)], flags96=(0x40,))), 0.0, 'bit 6 loops it too')
        self.assertEqual(left(m([(1, 0, 0.0, 60, 60)])), 0.0, 'not playing')
        self.assertEqual(left(m([])), 0.0, 'no clip')
        self.assertEqual(left(m([(1, 1, float('nan'), 60, 60)])), -1.0)
        self.assertEqual(self.d.ILCT_StgFramesLeft(0), -1.0)

    def test_the_oval_sits_on_the_feet_pixel_with_the_figure_height(self):
        d = self.d
        m, eye = self.m, (f32 * 3)(*EYE)
        for sx in (600.0, 920.0, 1240.0, 1560.0):
            pos, out = (f32 * 3)(), (f32 * 3)()
            self.assertEqual(d.ILCT_StgPlace(m, eye, sx * 512 / 1920, 810.0 * 448 / 1080, 512.0, 448.0,
                                             480.0 * 448 / 1080, pos), 1)
            self.assertEqual(d.ILCT_StgFeetOval(m, pos, out), 1)
            self.assertAlmostEqual(out[0], sx / 1920, delta=0.5 / 1920, msg='x as a fraction of the canvas')
            self.assertAlmostEqual(out[1], 810 / 1080, delta=0.5 / 1080, msg='the foot line')
            self.assertAlmostEqual(out[2], 480 / 1080, delta=2.0 / 1080, msg='the figure height')
        self.assertEqual(d.ILCT_StgFeetOval((f32 * 16)(), (f32 * 3)(0.0, 0.0, 0.0), (f32 * 3)()), 0, 'no camera')
        bad = (f32 * 16)(*m)
        bad[0] = float('nan')
        self.assertEqual(d.ILCT_StgFeetOval(bad, (f32 * 3)(0.0, 0.0, 0.0), (f32 * 3)()), 0, 'NaN in M')
        self.assertEqual(d.ILCT_StgFeetOval(m, (f32 * 3)(0.0, 0.0, 20.0), (f32 * 3)()), 0, 'behind the eye')


class StageCopyTest(StageCase):
    def test_a_copy_of_the_active_member_is_made_once(self):
        r, resume, rax = self.handler('ILCT_StgQuery')
        self.assertEqual((r, resume, rax), (RESUME, self.game(GALLERY_OFF_EXIT), 0))
        log = self.calls()
        self.assertEqual([c[0] for c in log], [C_SUBMIT, C_RESOLVE, C_CREATE, C_ATTACH, C_REFRESH, C_BANK_B, C_BANK_W,
                                               C_STANCE, C_LOOP, C_FLAG, C_POS, C_ROT, C_PASS],
                         'the camera first: placement reads the camera the copies are drawn with')
        camera, log = log[:2], log[2:]
        self.assertEqual(log[0][1:], (0x77, 1), 'res handle, variation 1, CLUT 0')
        self.assertEqual((log[1][1], log[1][2] >> 48), (10, 0x10A), 'the weapon on the body at bone 0x10A')
        self.assertEqual((log[3][2], log[4][2]), (0xB0, 0xB3), 'base bank, then the weapon-type bank 3')
        obj = ctypes.addressof(self.pool) + 10 * CHR_STRIDE
        self.assertEqual((log[5][1], log[5][2], log[7][2]), (obj, 0, 1), 'stance 0 (sheathed), motion flag 1')
        self.assertEqual((camera[0][1], self.peek32(CREATE_ID)), (0, 0), 'submit(0); [0x1F7F508] back to 0')
        self.assertEqual((self.chr_get(10, 0x6E0), self.chr_get(11, 0x6E0)), (1, 1), 'body and weapon: +0x6E0 = 1')
        self.assertEqual(struct.unpack_from('<h', self.body_res, 0x1C)[0], 2, 'our reference on the body resource')
        s = self.slot(0)
        self.assertEqual((s.state, s.member, s.id, s.computed, s.field, s.idx, s.weapon_idx[0], s.weapon_idx[1],
                          s.weapon_id[0], s.resident), (SLOT_LIVE, 0, BODY_ID, BODY_ID, BODY_ID, 10, 11, -1,
                                                        WEAPON_ID, 1))
        self.assertAlmostEqual(project(self.m, s.pos, 512.0, 448.0)[0], 600.0 * 512 / 1920, delta=0.5,
                               msg='slot 0 stands at x 600 of 1920, in the 512 x 448 GS frame')
        self.assertEqual(self.handler('ILCT_StgQuery')[0], RESUME)
        self.assertEqual(self.ids(), [C_SUBMIT, C_RESOLVE, C_PASS], 'made once; then only animated')
        self.assertEqual((self.status().copies, self.stats().created), (1, 1))

    def test_copies_stand_480_px_tall_under_a_steep_camera(self):
        m, eye = pitched_camera(33.2)
        self.poke(VIEW_PROJ, bytes(m))
        self.poke(CAMERA_EYE, struct.pack('<3f', *eye))
        self.poke(FOV_OFFSET, struct.pack('<f', 0.35))
        self.open_stage()
        s = self.slot(0)
        fx, fy = project(m, s.pos, 512.0, 448.0)
        tx, ty = project(m, (s.pos[0], s.pos[1] + 1.8, s.pos[2]), 512.0, 448.0)
        self.assertAlmostEqual(fx, 600.0 * 512 / 1920, delta=0.5)
        self.assertAlmostEqual(fy, 810.0 * 448 / 1080, delta=0.5)
        self.assertAlmostEqual(fy - ty, 480.0 * 448 / 1080, delta=0.05, msg='199.11 GS units, the target height')

    def test_a_copy_stands_over_its_card_in_every_window(self):
        for w, h in WINDOWS_16_9 + WINDOWS_OTHER:
            with self.subTest(window=f'{w}x{h}'):
                self.tearDown()
                self.setUp()
                m, eye = pitched_camera(5.0, aspect=w / h)
                self.poke(VIEW_PROJ, bytes(m))
                self.poke(CAMERA_EYE, struct.pack('<3f', *eye))
                self.poke(FOV_OFFSET, struct.pack('<f', 0.35))
                self.d.ILCT_StgWindow(w, h)
                self.addCleanup(self.d.ILCT_StgWindow, 0, 0)
                self.open_stage()
                gx, gy = project(m, self.slot(0).pos, 512.0, 448.0)
                x, y = gx * w / 512, gy * h / 448
                cx, cy = window_px(w, h, 600.0, 810.0)
                self.assertAlmostEqual(x, cx, delta=1.0)
                self.assertAlmostEqual(y, cy, delta=1.0)

    def test_the_handle_is_taken_after_the_ovals_are_published(self):
        src = (COOP_SRC / 'overlay' / 'diorama_stage.cpp').read_text(encoding='utf-8')
        body = src[src.index('int32_t lm12('):src.index('int32_t ri01(')]
        self.assertLess(body.rindex('publish_ovals();'), body.index('backdrop::stage_live();'),
                        'the first compose of an open carries the ovals')
        self.assertEqual(body.count('backdrop::stage_live();'), 1)

    MEMBER_RECORDS, RECORD_HP_MAX, RECORD_HP, CHR_MOTION = 0x08, 0x24, 0x48, 0xCC

    def set_hp(self, hp, hp_max=2200, member=0):
        rec = self.MEMBER_RECORDS + member * 0x1C8
        struct.pack_into('<I', self.state, rec + self.RECORD_HP_MAX, hp_max)
        struct.pack_into('<I', self.state, rec + self.RECORD_HP, hp)

    def test_a_ko_member_copy_plays_the_ko_motion_whatever_its_field_body_plays(self):
        for field in (0x2007, 0x2008, 0x2001, 0x1001, 0xFFFF):
            with self.subTest(field=hex(field)):
                self.tearDown()
                self.setUp()
                self.set_hp(0)
                self.chr_put(3, self.CHR_MOTION, field)
                self.handler('ILCT_StgQuery')
                obj = ctypes.addressof(self.pool) + 10 * CHR_STRIDE
                self.assertIn((C_PLAY_MOTION, obj, MOTION_KO), self.calls())
                self.assertEqual(self.slot(0).pose, POSE_KO)
        self.tearDown()
        self.setUp()
        self.set_hp(0)
        self.chr_put(3, self.CHR_MOTION, 0x2007)
        self.handler('ILCT_StgQuery')
        log = self.calls()
        obj = ctypes.addressof(self.pool) + 10 * CHR_STRIDE
        self.assertIn((C_PLAY_MOTION, obj, MOTION_KO), log, 'the KO motion on the copy (chr 10)')
        self.assertLess([c[0] for c in log].index(C_FLAG), [c[0] for c in log].index(C_PLAY_MOTION),
                        'made idle first, then the KO motion')
        self.assertEqual(self.slot(0).pose, POSE_KO)

    def test_a_revived_member_copy_stands_again(self):
        self.set_hp(0)
        self.chr_put(3, self.CHR_MOTION, 0x2007)
        self.handler('ILCT_StgQuery')
        self.calls()
        self.set_hp(1500)
        self.d.ILCT_StgAgeRetries()
        for _ in range(3):
            self.handler('ILCT_StgQuery')
        ids = self.ids()
        self.assertEqual([i for i in ids if i in (C_STANCE, C_LOOP, C_FLAG, C_CREATE, C_PLAY_MOTION)],
                         [C_STANCE, C_LOOP, C_FLAG], 'the idle again on the same copy, not a new one')
        self.assertEqual(self.slot(0).pose, POSE_IDLE)

    def test_a_dead_member_put_back_in_the_party_is_shown_down(self):
        d = self.d
        d.ILCT_LogReset()
        d.ILCT_LogCapture(1)
        try:
            self.set_hp(0)
            self.chr_put(3, self.CHR_MOTION, 0x2001)
            self.handler('ILCT_StgQuery')
            self.assertIn(MOTION_KO, [c[2] for c in self.calls() if c[0] == C_PLAY_MOTION])
            self.assertEqual(self.slot(0).pose, POSE_KO)
            d.ILCT_StgStep(10_000)
            d.ILCT_LogDrain()
            lines = self.captured_lines()
            self.assertEqual(len([x for x in lines if 'KO, motion 0x2008 (the field body plays 0x2001)' in x]), 1, lines)
            self.assertEqual([x for x in lines if 'did not start' in x or 'standing' in x], [], lines)
        finally:
            d.ILCT_LogReset()

    def test_a_ko_copy_moving_to_another_slot_logs_no_pose_change(self):
        d = self.d
        d.ILCT_LogReset()
        d.ILCT_LogCapture(1)
        try:
            self.set_hp(0)
            self.chr_put(3, self.CHR_MOTION, 0x2001)
            self.handler('ILCT_StgQuery')
            d.ILCT_StgStep(10_000)
            d.ILCT_LogDrain()
            seen = len(self.captured_lines())
            a = ctypes.addressof
            self.poke(SLOT_ROOTS, struct.pack('<4Q', 0, a(self.root), 0, 0))
            struct.pack_into('<4H', self.state, SLOT_MEMBERS, 0xFFFF, 0, 0xFFFF, 0xFFFF)
            for _ in range(3):
                self.handler('ILCT_StgQuery')
            self.assertEqual((self.slot(1).state, self.slot(1).pose), (SLOT_LIVE, POSE_KO))
            d.ILCT_StgStep(10_000)
            d.ILCT_LogDrain()
            lines = self.captured_lines()[seen:]
            self.assertEqual([x for x in lines if 'revived' in x or 'KO, motion' in x], [], lines)
        finally:
            d.ILCT_LogReset()

    def test_a_living_member_in_a_battle_motion_is_never_posed(self):
        self.set_hp(900)
        self.chr_put(3, self.CHR_MOTION, 0x2007)        # mid-attack or hurt: a kinded motion on a living body
        for _ in range(3):
            self.handler('ILCT_StgQuery')
        self.assertNotIn(C_PLAY_MOTION, self.ids())
        self.assertEqual(self.slot(0).pose, POSE_IDLE)

    def test_the_field_motion_changing_while_ko_plays_nothing_new(self):
        self.set_hp(0)
        self.chr_put(3, self.CHR_MOTION, 0x2001)
        self.handler('ILCT_StgQuery')
        self.calls()
        self.chr_put(3, self.CHR_MOTION, 0x2007)
        self.handler('ILCT_StgQuery')
        self.handler('ILCT_StgQuery')
        self.assertEqual([c for c in self.calls() if c[0] == C_PLAY_MOTION], [], 'the copy keeps its KO motion')
        self.assertEqual(self.slot(0).pose, POSE_KO)

    def test_a_motion_the_copy_does_not_start_leaves_the_pose_and_is_tried_twice(self):
        self.set_hp(900)
        self.handler('ILCT_StgQuery')
        self.calls()
        self.d.ILCT_StgRefuseMotion(1)
        self.set_hp(0)
        self.chr_put(3, self.CHR_MOTION, 0x2007)
        for _ in range(6):
            self.handler('ILCT_StgQuery')
        plays = [c for c in self.calls() if c[0] == C_PLAY_MOTION]
        self.assertEqual(len(plays), 2, 'one call and one retry, never every pass')
        self.assertEqual(self.slot(0).pose, POSE_IDLE, 'not reported as played')

    def test_a_copy_slot_the_game_reused_gets_no_motion(self):
        self.handler('ILCT_StgQuery')
        self.calls()
        self.chr_put(10, 0x6B0, 0x7777)                 # the slot now holds another chr
        self.set_hp(0)
        self.chr_put(3, self.CHR_MOTION, 0x2007)
        self.handler('ILCT_StgQuery')
        self.assertNotIn(C_PLAY_MOTION, self.ids())

    def test_hp_without_a_max_is_not_ko(self):
        self.set_hp(0, hp_max=0)
        self.chr_put(3, self.CHR_MOTION, 0x2007)
        self.handler('ILCT_StgQuery')
        self.assertNotIn(C_PLAY_MOTION, self.ids())
        self.assertEqual(self.slot(0).pose, POSE_IDLE)

    # ---- KO hold: the KO motion starts at frame 0 in the drawn stance and plays to its end in one LM-12 -------------
    def motion_object(self, tracks, flags=0, play=1, done=0):
        m = ctypes.create_string_buffer(0x3A0)
        struct.pack_into('<I', m, 0x0C, flags)
        struct.pack_into('<H', m, 0x24, play)
        struct.pack_into('<h', m, 0x28, 4)
        struct.pack_into('<Q', m, 0x2C8, done)
        for i in range(4):
            t = 0x30 + i * 0xA0
            clip, typ, state, frame, count, loop = tracks[i] if i < len(tracks) else (-1, 0, 0, 0.0, 0, 0)
            struct.pack_into('<iH', m, t, clip, state)
            struct.pack_into('<hf', m, t + 0x0A, typ, frame)
            struct.pack_into('<HH', m, t + 0x16, count, loop)
        return m

    def motion_list(self, entries, mode=1, capacity=0x40):
        lst = ctypes.create_string_buffer(0x20)
        struct.pack_into('<IQI', lst, 4, mode, entries, capacity)
        return lst

    def ko_world(self, field_tracks, field_handle=0x10007, mode=1):
        a = ctypes.addressof
        self.contexts = ctypes.create_string_buffer(0x1000)
        self.poke(MOTION_CONTEXTS, struct.pack('<Q', a(self.contexts)))
        self.field_m = self.motion_object(field_tracks)
        self.copy_m = self.motion_object([(9, 1, 2, 139.0, 140, 140)], flags=0x100002, play=0, done=1 << 12)
        self.field_entries, self.copy_entries = ctypes.create_string_buffer(0x30 * 8), ctypes.create_string_buffer(0x30)
        struct.pack_into('<Q', self.field_entries, (field_handle & 0xFFFF) * 0x30 + 0x18, a(self.field_m))
        struct.pack_into('<I', self.field_entries, (field_handle & 0xFFFF) * 0x30 + 4, field_handle & 0xFFFFFFFF)
        struct.pack_into('<I', self.field_m, 0, field_handle & 0xFFFFFFFF)
        struct.pack_into('<Q', self.copy_entries, 0x18, a(self.copy_m))
        self.field_list = self.motion_list(a(self.field_entries), mode)
        self.copy_list = self.motion_list(a(self.copy_entries))
        struct.pack_into('<Q', self.contexts, 0x100 + 0xDA8, a(self.field_list))
        struct.pack_into('<Q', self.contexts, 0xDA8, a(self.copy_list))
        self.chr_put(3, 0x10, 0x100)
        self.chr_put(3, 0xC4, field_handle & 0xFFFFFFFF)
        self.d.ILCT_StgForceKoPins(1)
        self.set_hp(0)
        self.chr_put(3, self.CHR_MOTION, 0x2008)

    def last_range(self):
        r = (f32 * 3)()
        self.d.ILCT_StgLastRange(r)
        return tuple(r)

    def test_a_ko_copy_starts_from_frame_0_in_the_drawn_stance(self):
        self.ko_world([(5, 1, 2, 139.0, 140, 140), (-1, 0, 0, 999.0, 0, 0), (6, 0, 1, 40.0, 60, 0)])
        before = (self.field_m.raw, self.field_entries.raw, self.field_list.raw)
        self.handler('ILCT_StgQuery')
        log = self.calls()
        obj = ctypes.addressof(self.pool) + 10 * CHR_STRIDE
        ids = [c[0] for c in log]
        play = ids.index(C_PLAY_MOTION)
        self.assertEqual(log[play - 1:play + 4], [(C_STANCE, obj, 1), (C_PLAY_MOTION, obj, 0x2008),
                                                  (C_RANGE, obj, f32bits_of(-1.0)), (C_ONCE, obj, 0), (C_FLAG, obj, 0)],
                         'drawn stance, play, range none, once, repeat 0')
        self.assertLess(play + 3, ids.index(C_PASS), 'all before the chr pass that consumes them')
        self.assertEqual(self.last_range(), (-1.0, -1.0, -1.0), 'no start frame, no loop-back, no end')
        self.assertEqual(self.chr_get(10, CHR_BANK_USED), 0xB3, 'the weapon-type bank 3 (base bank 0xB0)')
        self.assertEqual((self.field_m.raw, self.field_entries.raw, self.field_list.raw), before,
                         "the field body's motion list, entry and object are only read")
        self.assertEqual(self.chr_get(10, 0x3FA) & 0xFFFF, 0x2008, 'the stub pass started it')

    def test_the_copys_motion_object_is_read_only_through_a_well_formed_list(self):
        cases = {
            'readable': (lambda: None, True),
            'list mode 0, entries aligned': (lambda: struct.pack_into('<I', self.copy_list, 4, 0), True),
            'index just inside the capacity': (lambda: struct.pack_into('<I', self.copy_list, 0x10, 1), True),
            'index past the capacity': (lambda: struct.pack_into('<I', self.copy_list, 0x10, 0), False),
            'entry still to resolve (bit 1)': (lambda: struct.pack_into('<B', self.copy_entries, 0, 2), False),
            'unreadable entry': (lambda: struct.pack_into('<Q', self.copy_list, 8, 0x10), False),
            'list mode 2': (lambda: struct.pack_into('<I', self.copy_list, 4, 2), False),
            'list mode 0, entries not aligned': (lambda: (struct.pack_into('<I', self.copy_list, 4, 0), struct.pack_into(
                '<Q', self.copy_list, 8, ctypes.addressof(self.copy_entries) + 1)), False),
            'no entry block': (lambda: struct.pack_into('<Q', self.copy_list, 8, 0), False),
            'entry without an object': (lambda: struct.pack_into('<Q', self.copy_entries, 0x18, 0), False),
            'entry not live for this handle': (lambda: struct.pack_into('<I', self.copy_entries, 4, 0xFFFFFFFF), False),
            'object of another handle': (lambda: struct.pack_into('<I', self.copy_m, 0, 7), False),
            'no motion list': (lambda: struct.pack_into('<Q', self.contexts, 0xDA8, 0), False),
            'base 0, nothing at the context': (lambda: self.poke(MOTION_CONTEXTS, bytes(8)), False),
            'no motion instance': (lambda: self.chr_put(10, 0xC4, 0xFFFFFFFF), False),
            'a NaN frame': (lambda: struct.pack_into('<f', self.copy_m, 0x30 + 0x0C, float('nan')), False),
        }
        for name, (spoil, read) in cases.items():
            with self.subTest(name):
                self.tearDown()
                self.setUp()
                self.ko_world([(5, 1, 2, 139.0, 140, 140)])
                spoil()
                entries = self.copy_entries.raw
                self.handler('ILCT_StgQuery')
                self.assertEqual(self.drawn() & {10}, set())
                for _ in range(0 if read else KO_TAIL_BLIND):
                    self.handler('ILCT_StgQuery')
                    self.assertEqual(self.drawn() & {10}, set())
                self.handler('ILCT_StgQuery')
                self.assertEqual(self.drawn() & {10, 11}, {10, 11}, 'shown after one more pass, or its blind passes')
                st = self.stats()
                self.assertEqual((st.ko_instant, st.ko_frame_fallbacks, st.ko_reseeks), (1, 0, 0) if read else (0, 1, 1))
                self.assertEqual(self.copy_entries.raw, entries, 'no cache write into the entry')

    def test_a_context_base_of_0_is_added_not_refused(self):
        k32 = ctypes.WinDLL('kernel32', use_last_error=True)
        k32.VirtualAlloc.restype = ctypes.c_void_p
        k32.VirtualAlloc.argtypes = [ctypes.c_void_p, ctypes.c_size_t, ctypes.c_uint32, ctypes.c_uint32]
        k32.VirtualFree.argtypes = [ctypes.c_void_p, ctypes.c_size_t, ctypes.c_uint32]
        low = None
        for hint in range(0x10000000, 0xF0000000, 0x01000000):
            low = k32.VirtualAlloc(hint, 0x2000, 0x3000, 0x04)
            if low and low < 0x100000000:
                break
            if low:
                k32.VirtualFree(low, 0, 0x8000)
            low = None
        if low is None:
            self.skipTest('no block below 4 GB')
        try:
            self.ko_world([(5, 1, 2, 139.0, 140, 140)])
            self.poke(MOTION_CONTEXTS, bytes(8))
            ctypes.memmove(low + 0xDA8, struct.pack('<Q', ctypes.addressof(self.copy_list)), 8)
            self.chr_put(10, 0x10, low)
            self.handler('ILCT_StgQuery')
            self.handler('ILCT_StgQuery')
            self.assertEqual(self.drawn() & {10}, {10}, "the copy's clips read: no blind wait")
            self.assertEqual((self.stats().ko_frame_fallbacks, self.stats().ko_instant), (0, 1))
        finally:
            k32.VirtualFree(low, 0, 0x8000)

    def test_the_rotation_passes_snap_1(self):
        self.open_stage()
        self.assertEqual(self.d.ILCT_StgLastSnap(), 1)
        a = ctypes.addressof
        self.poke(SLOT_ROOTS, struct.pack('<4Q', 0, a(self.root), 0, 0))
        struct.pack_into('<4H', self.state, SLOT_MEMBERS, 0xFFFF, 0, 0xFFFF, 0xFFFF)
        for _ in range(3):
            self.handler('ILCT_StgQuery')
        self.assertIn(C_ROT, self.ids(), 'moved to slot 1')
        self.assertEqual(self.d.ILCT_StgLastSnap(), 1)

    def test_a_ko_motion_the_copy_refuses_gets_no_hold(self):
        self.ko_world([(5, 1, 2, 139.0, 140, 140)])
        self.d.ILCT_StgRefuseMotion(1)
        for _ in range(KO_WAIT_TICKS_MAX):
            self.handler('ILCT_StgQuery')
        calls = self.calls()
        self.assertEqual(len([c for c in calls if c[0] == C_PLAY_MOTION]), KO_WAIT_TRIES_MAX)
        self.assertEqual([c for c in calls if c[0] in (C_RANGE, C_ONCE)], [])
        self.assertNotIn(0, [c[2] for c in calls if c[0] == C_FLAG], 'no repeat 0')
        self.assertEqual((self.stats().ko_holds, self.stats().ko_frame_fallbacks), (0, 0), 'F not read either')
        self.assertEqual((self.slot(0).pose, self.stats().ko_wait_gave_up), (POSE_KO_STANDING, 1))

    def test_a_start_the_chr_pass_did_not_take_goes_back_to_the_idle(self):
        d = self.d
        d.ILCT_LogReset()
        d.ILCT_LogCapture(1)
        try:
            self.ko_world([(5, 1, 2, 139.0, 140, 140)])
            self.set_hp(900)                            # a shown copy whose member goes KO
            self.handler('ILCT_StgQuery')
            self.calls()
            self.set_hp(0)
            d.ILCT_StgPassStarts(0)
            self.handler('ILCT_StgQuery')
            calls = self.calls()
            ids = [c[0] for c in calls]
            obj = ctypes.addressof(self.pool) + 10 * CHR_STRIDE
            after = calls[ids.index(C_PASS) + 1:]
            self.assertEqual([c for c in after if c[0] in (C_STANCE, C_LOOP, C_FLAG)],
                             [(C_STANCE, obj, 0), (C_LOOP, obj, 0), (C_FLAG, obj, 1)], 'the idle again')
            self.assertEqual(self.slot(0).pose, POSE_KO_STANDING)
            d.ILCT_StgStep(10_000)
            d.ILCT_LogDrain()
            lines = self.captured_lines()
            self.assertEqual(len([x for x in lines if 'KO hold: start not taken; F 0 (fixed), seeks 0' in x]), 1, lines)
            self.assertEqual(len([x for x in lines if 'did not start motion 0x2008 on the copy' in x]), 1, lines)
            for _ in range(5):
                self.handler('ILCT_StgQuery')
            self.assertEqual(self.ids().count(C_RANGE), 1, 'one more try, then it stays standing')
            self.assertEqual(self.slot(0).pose, POSE_KO_STANDING)
            self.set_hp(1500)
            self.handler('ILCT_StgQuery')
            self.assertEqual([i for i in self.ids() if i in (C_STANCE, C_LOOP, C_FLAG, C_PLAY_MOTION)], [],
                             'revived: already idling, no call')
            self.assertEqual(self.slot(0).pose, POSE_IDLE)
        finally:
            d.ILCT_LogReset()

    def test_the_revive_after_a_hold_is_the_plain_idle(self):
        self.ko_world([(5, 1, 2, 139.0, 140, 140)])
        self.handler('ILCT_StgQuery')
        self.calls()
        self.set_hp(1500)
        self.d.ILCT_StgAgeRetries()
        for _ in range(3):
            self.handler('ILCT_StgQuery')
        obj = ctypes.addressof(self.pool) + 10 * CHR_STRIDE
        calls = [c for c in self.calls() if c[0] in (C_STANCE, C_LOOP, C_FLAG, C_CREATE, C_PLAY_MOTION, C_RANGE,
                                                     C_ONCE)]
        self.assertEqual(calls, [(C_STANCE, obj, 0), (C_LOOP, obj, 0), (C_FLAG, obj, 1)])
        self.assertEqual(self.slot(0).pose, POSE_IDLE)

    # ---- a KO member's new copy stays out of the draw until its KO motion started ---------------------------------
    def drawn(self):
        self.assertEqual(self.handler('ILCT_StgDraw')[0], CALL_AROUND)
        self.d.ILCT_StgDrawAfter()
        mask = self.d.ILCT_StgDrawn()
        return {k for k in range(64) if mask >> k & 1}

    def real_ko(self, count0=20, count1=60, start1=-1.0, finish=0, step=0.5):
        self.d.ILCT_StgSeekModel(ctypes.addressof(self.copy_m), count0, count1)
        self.d.ILCT_StgSeekPlay(1, start1, finish)
        self.d.ILCT_StgSeekStep(step)

    def update_calls(self, calls):
        return [(c[1], c[2]) for c in calls if c[0] == C_UPDATE]

    def test_a_ko_copy_plays_its_whole_motion_inside_one_lm12_and_is_drawn_after_one_more_pass(self):
        d = self.d
        d.ILCT_LogReset()
        d.ILCT_LogCapture(1)
        try:
            self.ko_world([(5, 1, 2, 139.0, 140, 140)])
            self.real_ko()
            d.ILCT_StgUnbound(1)
            self.handler('ILCT_StgQuery')
            self.assertNotIn(C_PLAY_MOTION, self.ids(), 'no motion instance yet: no KO request')
            self.assertEqual(self.drawn() & {10, 11}, set(), 'body and weapon out of the draw')
            self.assertEqual((self.chr_get(10, 0x6E0), self.chr_get(11, 0x6E0)), (1, 1), '+0x6E0 back for the pass')
            self.assertEqual(self.published_ovals()[0], [], 'no oval either')
            self.handler('ILCT_StgQuery')
            self.assertNotIn(C_PLAY_MOTION, self.ids())
            self.assertEqual(self.chr_get(10, self.CHR_MOTION) & 0xFFFF, 0x1001, "the create's idle bound now")
            self.assertEqual(self.drawn() & {10, 11}, set())
            self.calls()
            self.handler('ILCT_StgQuery')
            calls = self.calls()
            obj = ctypes.addressof(self.pool) + 10 * CHR_STRIDE
            ids = [c[0] for c in calls]
            play = ids.index(C_PLAY_MOTION)
            self.assertEqual(calls[play - 1:play + 4], [(C_STANCE, obj, 1), (C_PLAY_MOTION, obj, 0x2008),
                                                        (C_RANGE, obj, f32bits_of(-1.0)), (C_ONCE, obj, 0),
                                                        (C_FLAG, obj, 0)])
            self.assertLess(play + 3, ids.index(C_PASS))
            updates = self.update_calls(calls)
            self.assertEqual(updates, [(ctypes.addressof(self.copy_m), 162)],
                             '157 updates from 0.5 to 79, then KO_END_STEPS - 1 more at the end')
            self.assertGreater(ids.index(C_UPDATE), ids.index(C_PASS), 'right after the chr pass that started it')
            self.assertEqual(d.ILCT_StgFramesLeft(ctypes.addressof(self.copy_m)), 0.0)
            ded = 0x30 + 0xA0
            self.assertEqual((struct.unpack_from('<i', self.copy_m, ded)[0], struct.unpack_from('<f', self.copy_m, ded + 0x0C)[0]),
                             (22, 59.0), 'ded22 at its last frame')
            self.assertEqual(self.drawn() & {10, 11}, set(), 'the end reached in this LM-12: one more chr pass first')
            self.assertEqual(self.published_ovals()[0], [])
            self.assertEqual(self.slot(0).pose, POSE_IDLE)
            self.handler('ILCT_StgQuery')
            self.assertEqual(self.update_calls(self.calls()), [], 'no update outside that LM-12')
            self.assertEqual(self.slot(0).pose, POSE_KO)
            self.assertEqual(self.drawn() & {10, 11}, {10, 11}, 'drawn after one more pass, already down')
            self.assertEqual(len(self.published_ovals()[0]), 1)
            for _ in range(3):
                self.handler('ILCT_StgQuery')
            calls = self.calls()
            self.assertEqual([c for c in calls if c[0] in (C_STANCE, C_LOOP, C_RANGE, C_ONCE, C_PLAY_MOTION,
                                                           C_UPDATE)], [], 'no seek, no update, never back to the idle')
            st = self.stats()
            self.assertEqual((st.ko_waits, st.ko_wait_gave_up, st.ko_holds, st.ko_reseeks, st.ko_tails, st.ko_instant,
                              st.ko_unsettled, st.ko_frame_fallbacks, st.ko_yaw_sets), (1, 0, 1, 0, 1, 1, 0, 0, 0))
            d.ILCT_StgStep(10_000)
            d.ILCT_LogDrain()
            lines = self.captured_lines()
            hold = [x for x in lines if 'KO hold:' in x]
            self.assertEqual(len(hold), 1, lines)
            self.assertIn('stage slot 0 KO hold: instant, 162 updates from 19 frames left in ', hold[0])
            self.assertIn(' us, end pose, real 1, bank weapon-type stance 1, yaw ', hold[0])
            self.assertNotIn('turned back', hold[0])
            copy = [x for x in lines if 'KO copy:' in x]
            self.assertEqual(len(copy), 1, lines)
            self.assertIn('stage slot 0 KO copy: pass ', copy[0])
            self.assertIn('trk 1:2:19/20/20 dmg19 1:2:59/60/60 ded22', copy[0])
            self.assertEqual(len([x for x in lines if "KO, the field body's KO motion 0x2008" in x]), 1, lines)
            self.assertEqual([x for x in lines if 'not taken' in x or 'did not start' in x or 'standing' in x], [])
        finally:
            d.ILCT_LogReset()

    def test_the_finished_bit_ends_the_play_at_once(self):
        self.ko_world([(5, 1, 2, 139.0, 140, 140)])
        self.real_ko(finish=1)
        self.handler('ILCT_StgQuery')
        self.assertEqual(self.update_calls(self.calls()), [(ctypes.addressof(self.copy_m), 157)])
        self.assertEqual(self.drawn() & {10}, set())
        self.handler('ILCT_StgQuery')
        self.assertEqual(self.drawn() & {10, 11}, {10, 11})
        self.assertEqual((self.stats().ko_tails, self.stats().ko_instant), (1, 1))

    def test_a_relaxed_clip_set_from_the_base_bank_ends_the_same_way(self):
        d = self.d
        d.ILCT_LogReset()
        d.ILCT_LogCapture(1)
        try:
            self.ko_world([(5, 1, 2, 139.0, 140, 140)])
            struct.pack_into('<I', self.info, 0x24, 1)          # bank 3 not in the motion info: +0x42C stays 0
            self.real_ko(count0=40, count1=0)
            self.handler('ILCT_StgQuery')
            self.assertEqual(self.chr_get(10, CHR_BANK_USED), 0xB0)
            self.assertEqual(self.update_calls(self.calls()), [(ctypes.addressof(self.copy_m), 82)],
                             '77 updates from 0.5 to 39, then 5 more checks')
            self.handler('ILCT_StgQuery')
            self.assertEqual(self.drawn() & {10, 11}, {10, 11})
            d.ILCT_StgStep(10_000)
            d.ILCT_LogDrain()
            hold = [x for x in self.captured_lines() if 'KO hold:' in x]
            self.assertEqual(len(hold), 1, hold)
            self.assertIn('instant, 82 updates from 39 frames left in ', hold[0])
            self.assertIn('bank base stance 1', hold[0])
        finally:
            d.ILCT_LogReset()

    def test_a_ko_copy_turned_by_its_clips_faces_its_slot_again(self):
        d = self.d
        d.ILCT_LogReset()
        d.ILCT_LogCapture(1)
        try:
            self.ko_world([(5, 1, 2, 139.0, 140, 140)])
            self.real_ko(finish=1)
            obj = ctypes.addressof(self.pool) + 10 * CHR_STRIDE
            d.ILCT_StgSeekTurn(obj, 2.5)
            self.handler('ILCT_StgQuery')
            calls = self.calls()
            ids = [c[0] for c in calls]
            slot_yaw = self.slot(0).yaw
            rot = [c for c in calls if c[0] == C_ROT]
            self.assertEqual(len(rot), 2, 'the create, then the turn back')
            self.assertEqual((rot[1][1] & 0xFFFF, f32bits(rot[1][1] >> 32)), (10, slot_yaw))
            self.assertGreater(ids.index(C_ROT, ids.index(C_UPDATE)), ids.index(C_UPDATE), 'after the updates')
            self.assertEqual(d.ILCT_StgLastSnap(), 1)
            self.assertAlmostEqual(struct.unpack_from('<f', self.pool, 10 * CHR_STRIDE + CHR_YAW)[0], slot_yaw)
            self.assertEqual(self.drawn() & {10}, set())
            self.handler('ILCT_StgQuery')
            self.assertEqual(self.drawn() & {10, 11}, {10, 11})
            self.assertEqual(self.stats().ko_yaw_sets, 1)
            d.ILCT_StgStep(10_000)
            d.ILCT_LogDrain()
            hold = [x for x in self.captured_lines() if 'KO hold:' in x]
            self.assertEqual(len(hold), 1, hold)
            mrad = round(slot_yaw * 1000)
            self.assertIn(f'yaw {mrad} slot {mrad} mrad (turned back from 2500)', hold[0])
        finally:
            d.ILCT_LogReset()

    def test_a_motion_that_does_not_move_is_capped_and_a_finished_bit_set_at_the_start_is_not_the_end(self):
        d = self.d
        d.ILCT_LogReset()
        d.ILCT_LogCapture(1)
        try:
            self.ko_world([(5, 1, 2, 139.0, 140, 140)])
            struct.pack_into('<iH', self.copy_m, 0x30, 9, 1)
            struct.pack_into('<hf', self.copy_m, 0x30 + 0x0A, 1, 52.0)
            struct.pack_into('<HH', self.copy_m, 0x30 + 0x16, 60, 60)
            self.assertEqual(struct.unpack_from('<Q', self.copy_m, 0x2C8)[0], 1 << 12)
            self.handler('ILCT_StgQuery')
            self.assertEqual(self.update_calls(self.calls()), [(ctypes.addressof(self.copy_m), KO_STEPS_MAX)])
            ticks = 1
            while not self.drawn() & {10} and ticks < KO_WAIT_TICKS_MAX + 2:
                self.handler('ILCT_StgQuery')
                ticks += 1
            self.assertEqual(ticks, KO_WAIT_TICKS_MAX + 1)
            self.assertEqual(self.update_calls(self.calls()), [], 'later passes only watch')
            st = self.stats()
            self.assertEqual((st.ko_tails, st.ko_instant, st.ko_unsettled, st.ko_reseeks), (0, 0, 1, 0))
            d.ILCT_StgStep(10_000)
            d.ILCT_LogDrain()
            hold = [x for x in self.captured_lines() if 'KO hold:' in x]
            self.assertEqual(len(hold), 1, hold)
            self.assertRegex(hold[0], r'KO hold: F 0 \(own\), seeks 0, 480 updates in \d+ us, 7 frames short, real \d+, ')
        finally:
            d.ILCT_LogReset()

    def test_a_paused_motion_gets_no_update(self):
        self.ko_world([(5, 1, 2, 139.0, 140, 140)])
        self.real_ko()
        struct.pack_into('<I', self.copy_m, 0x0C, 0x100002 | 0x800000)
        self.handler('ILCT_StgQuery')
        self.assertEqual(self.update_calls(self.calls()), [])
        self.assertEqual(self.drawn() & {10}, set())

    def test_a_ko_copy_whose_motion_object_cannot_be_read_is_shown_after_its_blind_passes(self):
        d = self.d
        d.ILCT_LogReset()
        d.ILCT_LogCapture(1)
        try:
            self.ko_world([(5, 1, 2, 139.0, 140, 140)])
            struct.pack_into('<Q', self.copy_entries, 0x18, 0)
            self.handler('ILCT_StgQuery')
            self.assertEqual(self.drawn() & {10, 11}, set())
            self.calls()
            self.handler('ILCT_StgQuery')
            obj = ctypes.addressof(self.pool) + 10 * CHR_STRIDE
            calls = self.calls()
            self.assertNotIn(C_PLAY_MOTION, [c[0] for c in calls])
            self.assertEqual([c for c in calls if c[0] in (C_RANGE, C_ONCE)],
                             [(C_RANGE, obj, f32bits_of(KO_BLIND_FRAME)), (C_ONCE, obj, 0)])
            for _ in range(KO_TAIL_BLIND - 1):
                self.assertEqual(self.drawn() & {10, 11}, set())
                self.handler('ILCT_StgQuery')
            self.assertEqual(self.drawn() & {10, 11}, set())
            self.handler('ILCT_StgQuery')
            self.assertEqual(self.drawn() & {10, 11}, {10, 11})
            st = self.stats()
            self.assertEqual((st.ko_reseeks, st.ko_unsettled, st.ko_frame_fallbacks, st.ko_tails, st.ko_instant),
                             (1, 0, 1, 0, 0))
            self.assertEqual(self.ids().count(C_UPDATE), 0)
            d.ILCT_StgStep(10_000)
            d.ILCT_LogDrain()
            captured = self.captured_lines()
            lines = [x for x in captured if 'KO hold:' in x]
            self.assertEqual(len(lines), 1, lines)
            self.assertIn('KO hold: F 72 (fixed), seeks 1, end unread, real 24, bank ', lines[0])
            self.assertEqual(len([x for x in captured if 'KO copy:' in x and 'no motion object' in x]), 1, captured)
        finally:
            d.ILCT_LogReset()

    def test_a_revive_after_the_play_or_during_the_blind_passes_stands_it(self):
        for blind, passes in ((False, 1), (True, 3)):
            with self.subTest(blind=blind):
                self.tearDown()
                self.setUp()
                self.ko_world([(5, 1, 2, 19.0, 20, 20)])
                self.real_ko()
                if blind:
                    struct.pack_into('<Q', self.copy_entries, 0x18, 0)
                for _ in range(passes):
                    self.handler('ILCT_StgQuery')
                self.calls()
                self.set_hp(1500)
                self.d.ILCT_StgAgeRetries()
                self.handler('ILCT_StgQuery')
                obj = ctypes.addressof(self.pool) + 10 * CHR_STRIDE
                calls = [c for c in self.calls() if c[0] in (C_STANCE, C_LOOP, C_FLAG, C_PLAY_MOTION, C_RANGE, C_ONCE,
                                                             C_UPDATE)]
                self.assertEqual(calls, [(C_STANCE, obj, 0), (C_LOOP, obj, 0), (C_FLAG, obj, 1)])
                self.assertEqual(self.slot(0).pose, POSE_IDLE)
                self.assertEqual(self.drawn() & {10, 11}, {10, 11})
                for _ in range(10):
                    self.handler('ILCT_StgQuery')
                self.assertEqual(self.slot(0).pose, POSE_IDLE)
                self.assertEqual(self.stats().ko_tails, 0)

    def test_with_the_hold_pins_off_a_started_ko_copy_is_shown_at_once(self):
        self.ko_world([(5, 1, 2, 19.0, 20, 20)])
        self.d.ILCT_StgForceKoPins(0)
        struct.pack_into('<H', self.copy_m, 0x30 + 4, 1)
        struct.pack_into('<f', self.copy_m, 0x30 + 0x0C, 1.0)
        self.handler('ILCT_StgQuery')
        calls = self.calls()
        self.assertEqual([c for c in calls if c[0] in (C_RANGE, C_ONCE, C_UPDATE)], [])
        self.assertNotIn(1, [c[2] for c in calls if c[0] == C_STANCE])
        self.assertEqual(self.slot(0).pose, POSE_KO)
        self.assertEqual(self.drawn() & {10, 11}, {10, 11})
        self.assertEqual(self.stats().ko_reseeks, 0)

    def test_a_create_tick_start_not_taken_neither_counts_nor_shows(self):
        d = self.d
        self.ko_world([(5, 1, 2, 139.0, 140, 140)])
        d.ILCT_StgPassStarts(0)
        self.handler('ILCT_StgQuery')
        calls = self.calls()
        after = calls[[c[0] for c in calls].index(C_PASS) + 1:]
        self.assertEqual([c for c in after if c[0] in (C_STANCE, C_LOOP, C_FLAG)], [], 'no revive sequence')
        self.assertEqual((self.slot(0).pose, self.drawn() & {10}), (POSE_IDLE, set()))
        d.ILCT_StgPassStarts(1)
        self.handler('ILCT_StgQuery')
        ids = self.ids()
        self.assertEqual((ids.count(C_PLAY_MOTION), ids.count(C_RANGE), ids.count(C_UPDATE)), (0, 0, 1),
                         'the kept request, started by the next pass and played there')
        self.assertEqual(self.chr_get(10, 0x3FA) & 0xFFFF, 0x2008)
        self.assertEqual(self.drawn() & {10}, set())
        self.handler('ILCT_StgQuery')
        self.assertEqual(self.slot(0).pose, POSE_KO)
        self.assertEqual(self.drawn() & {10, 11}, {10, 11})
        self.assertEqual(self.stats().ko_wait_gave_up, 0)

    def test_a_ko_copy_never_started_is_shown_standing_after_its_tries(self):
        d = self.d
        d.ILCT_LogReset()
        d.ILCT_LogCapture(1)
        try:
            self.ko_world([(5, 1, 2, 139.0, 140, 140)])
            d.ILCT_StgPassStarts(0)
            plays = []
            give_up = KO_WAIT_TRIES_MAX * KO_WAIT_SPACING + 1
            for tick in range(1, give_up):
                self.handler('ILCT_StgQuery')
                plays += [tick] * self.ids().count(C_PLAY_MOTION)
                self.assertEqual(self.drawn() & {10}, set())
            self.assertEqual(plays, [1 + k * KO_WAIT_SPACING for k in range(KO_WAIT_TRIES_MAX)], 'spread, not back to back')
            self.handler('ILCT_StgQuery')
            calls = self.calls()
            obj = ctypes.addressof(self.pool) + 10 * CHR_STRIDE
            self.assertEqual([c for c in calls if c[0] in (C_STANCE, C_LOOP, C_FLAG, C_PLAY_MOTION)],
                             [(C_STANCE, obj, 0), (C_LOOP, obj, 0), (C_FLAG, obj, 1)])
            self.assertEqual(self.slot(0).pose, POSE_KO_STANDING)
            self.assertEqual(self.drawn() & {10, 11}, {10, 11})
            self.assertEqual((self.stats().ko_wait_gave_up, self.stats().ko_holds), (1, 0), 'no hold counted unseen')
            d.ILCT_StgAgeRetries()
            for _ in range(5):
                self.handler('ILCT_StgQuery')
            self.assertEqual([i for i in self.ids() if i in (C_PLAY_MOTION, C_RANGE)], [], 'no request after giving up')
            d.ILCT_StgStep(10_000)
            d.ILCT_LogDrain()
            lines = [x for x in self.captured_lines() if 'stage slot 0' in x]
            self.assertEqual(len([x for x in lines if 'did not start motion 0x2008 in 4 tries out of the draw' in x]),
                             1, lines)
            self.assertEqual([x for x in lines if 'KO hold' in x or 'its pose is unchanged' in x], [], lines)
        finally:
            d.ILCT_LogReset()

    def test_a_start_not_taken_for_several_passes_still_ends_posed(self):
        for dropped in (False, True):
            with self.subTest(dropped=dropped):
                self.tearDown()
                self.setUp()
                d = self.d
                self.ko_world([(5, 1, 2, 139.0, 140, 140)])
                d.ILCT_StgPassSkips(6)
                ticks = 0
                while self.slot(0).pose != POSE_KO and ticks < KO_WAIT_TICKS_MAX:
                    self.handler('ILCT_StgQuery')
                    ticks += 1
                    if dropped:
                        struct.pack_into('<H', self.pool, 10 * CHR_STRIDE + 0x3B4, 0)
                plays = self.ids().count(C_PLAY_MOTION)
                self.assertEqual(self.slot(0).pose, POSE_KO)
                self.assertEqual((ticks, plays), (2 + KO_WAIT_SPACING, 2) if dropped else (8, 1))
                self.assertEqual(self.drawn() & {10, 11}, {10, 11})
                self.assertEqual((self.stats().ko_wait_gave_up, self.stats().ko_holds), (0, 1))

    def test_a_ko_copy_without_a_motion_instance_is_shown_standing_after_its_ticks(self):
        d = self.d
        d.ILCT_LogReset()
        d.ILCT_LogCapture(1)
        try:
            self.ko_world([(5, 1, 2, 139.0, 140, 140)])
            d.ILCT_StgUnbound(1)
            d.ILCT_StgPassStarts(0)
            for _ in range(KO_WAIT_TICKS_MAX):
                self.handler('ILCT_StgQuery')
            self.assertEqual(self.drawn() & {10}, set(), 'still out after the last tick it may wait')
            self.calls()
            self.handler('ILCT_StgQuery')
            self.assertEqual([i for i in self.ids() if i in (C_PLAY_MOTION, C_STANCE, C_LOOP, C_FLAG)], [])
            self.assertEqual((self.slot(0).pose, self.stats().ko_wait_gave_up), (POSE_KO_STANDING, 1))
            self.assertEqual(self.drawn() & {10, 11}, {10, 11})
            d.ILCT_StgStep(10_000)
            d.ILCT_LogDrain()
            lines = self.captured_lines()
            self.assertEqual(len([x for x in lines if 'no motion instance after 60 ticks out of the draw' in x]), 1,
                             lines)
        finally:
            d.ILCT_LogReset()

    def test_a_ko_copy_revived_before_its_start_is_drawn_idling(self):
        for requested in (False, True):
            with self.subTest(requested=requested):
                self.tearDown()
                self.setUp()
                d = self.d
                self.ko_world([(5, 1, 2, 139.0, 140, 140)])
                if requested:
                    d.ILCT_StgPassStarts(0)
                else:
                    d.ILCT_StgUnbound(1)
                self.handler('ILCT_StgQuery')
                self.assertEqual(self.drawn() & {10}, set())
                self.calls()
                self.set_hp(1500)
                d.ILCT_StgAgeRetries()
                self.handler('ILCT_StgQuery')
                obj = ctypes.addressof(self.pool) + 10 * CHR_STRIDE
                calls = [c for c in self.calls() if c[0] in (C_STANCE, C_LOOP, C_FLAG, C_PLAY_MOTION, C_RANGE)]
                self.assertEqual(calls, [(C_STANCE, obj, 0), (C_LOOP, obj, 0), (C_FLAG, obj, 1)] if requested else [])
                self.assertEqual(self.slot(0).pose, POSE_IDLE)
                self.assertEqual(self.drawn() & {10, 11}, {10, 11})
                self.assertEqual(self.stats().ko_wait_gave_up, 0)

    def test_living_copies_and_a_ko_after_the_open_are_drawn_at_once(self):
        self.ko_world([(5, 1, 2, 139.0, 140, 140)])
        self.real_ko(finish=1)
        self.set_hp(900)
        self.handler('ILCT_StgQuery')
        self.assertEqual(self.drawn() & {10, 11}, {10, 11})
        self.calls()
        self.set_hp(0)
        self.handler('ILCT_StgQuery')
        calls = self.calls()
        ids = [c[0] for c in calls]
        obj = ctypes.addressof(self.pool) + 10 * CHR_STRIDE
        self.assertEqual((ids.count(C_PLAY_MOTION), ids.count(C_RANGE)), (1, 1))
        self.assertIn((C_STANCE, obj, 1), calls)
        self.assertEqual(self.update_calls(calls), [(ctypes.addressof(self.copy_m), 157)])
        self.assertEqual(self.slot(0).pose, POSE_KO)
        self.assertEqual(self.drawn() & {10, 11}, {10, 11})
        self.assertEqual((self.stats().ko_waits, self.stats().ko_gate_ticks), (0, 0))

    def test_the_hold_is_off_while_a_pin_is_not_stock(self):
        for pins in (0, -1):
            with self.subTest(pins=pins):
                self.tearDown()
                self.setUp()
                self.ko_world([(5, 1, 2, 139.0, 140, 140)])
                self.d.ILCT_StgForceKoPins(pins)
                self.handler('ILCT_StgQuery')
                calls = self.calls()
                obj = ctypes.addressof(self.pool) + 10 * CHR_STRIDE
                self.assertIn((C_PLAY_MOTION, obj, 0x2008), calls)
                self.assertEqual([c for c in calls if c[0] in (C_RANGE, C_ONCE)], [])
                self.assertEqual(self.slot(0).pose, POSE_KO)
                self.assertEqual(self.stats().ko_holds, 0)

    def test_the_pins_are_compared_against_their_rows(self):
        d = self.d
        legacy = json.loads((COOP_SRC.parent / 'tools' / 'sites_legacy.json').read_text(encoding='utf-8'))['sites']
        rows = [s for s in legacy if s['id'].startswith('KH-')]
        lo = min(int(s['rva'], 16) for s in rows)
        hi = max(int(s['rva'], 16) + s['length'] for s in rows)
        text = ctypes.create_string_buffer(hi - lo)
        for s in rows:
            ctypes.memmove(ctypes.addressof(text) + int(s['rva'], 16) - lo, bytes.fromhex(s['expected']), s['length'])
        d.ILCT_StgPinBase(ctypes.addressof(text) - lo)
        d.ILCT_StgForceKoPins(-1)
        d.ILCT_LogReset()
        d.ILCT_LogCapture(1)
        try:
            self.assertEqual(d.ILCT_StgKoPins(), 0, 'not compared yet')
            d.ILCT_StgStep(1_000)
            self.assertEqual(d.ILCT_StgKoPins(), 1)
            self.ko_world([(5, 1, 2, 139.0, 140, 140)])
            d.ILCT_StgForceKoPins(-1)
            self.handler('ILCT_StgQuery')
            self.assertIn(C_RANGE, self.ids(), 'stock pins: the hold runs')
            six = next(s for s in rows if s['id'] == 'KH-06')
            at = ctypes.addressof(text) + int(six['rva'], 16) - lo + 20
            ctypes.memmove(at, b'\xCC', 1)
            d.ILCT_StgStep(3_000)
            self.assertEqual(d.ILCT_StgKoPins(), 1, 'rechecked every 5 s only')
            d.ILCT_StgStep(6_500)
            self.assertEqual(d.ILCT_StgKoPins(), 2)
            ctypes.memmove(at, bytes.fromhex(six['expected'])[20:21], 1)
            d.ILCT_StgStep(12_000)
            self.assertEqual(d.ILCT_StgKoPins(), 1)
            d.ILCT_LogDrain()
            pins = [x for x in self.captured_lines() if 'KO hold o' in x]
            self.assertEqual(len(pins), 3, pins)
            self.assertIn('KO hold on (KH rows stock)', pins[0])
            self.assertIn('KO hold off, KH-06 is not stock', pins[1])
        finally:
            d.ILCT_LogReset()

    def test_a_copy_slot_the_game_reused_gets_no_hold(self):
        self.ko_world([(5, 1, 2, 139.0, 140, 140)])
        self.set_hp(900)
        self.handler('ILCT_StgQuery')
        self.calls()
        self.chr_put(10, 0x6B0, 0x7777)
        self.set_hp(0)
        self.d.ILCT_StgAgeRetries()
        self.handler('ILCT_StgQuery')
        self.assertEqual([i for i in self.ids() if i in (C_PLAY_MOTION, C_RANGE, C_ONCE)], [])

    def captured_lines(self):
        buf, lines = ctypes.create_string_buffer(65536), u32()
        n = self.d.ILCT_LogCaptured(buf, len(buf), ctypes.byref(lines))
        return [part[1:].decode('ascii') for part in buf.raw[:n].split(bytes(1)) if part]

    def test_one_line_reads_the_copy_back_after_the_chr_pass(self):
        d = self.d
        d.ILCT_LogReset()
        d.ILCT_LogCapture(1)
        try:
            self.ko_world([(5, 1, 2, 139.0, 140, 140)])
            self.real_ko(finish=1)
            self.chr_put(10, 0xCC, 0x2008)
            struct.pack_into('<4f', self.pool, 10 * CHR_STRIDE + 0x200, 0.0, 0.25, 0.0, 1.0)
            for _ in range(3):
                self.handler('ILCT_StgQuery')
                d.ILCT_StgStep(10_000)
            d.ILCT_LogDrain()
            lines = self.captured_lines()
            hold = [line for line in lines if 'KO hold:' in line]
            self.assertEqual(len(hold), 1, hold)
            mrad = round(self.slot(0).yaw * 1000)
            self.assertIn('stage slot 0 KO hold: instant, 157 updates from 19 frames left in ', hold[0])
            self.assertTrue(hold[0].rstrip().endswith(f' us, end pose, real 1, bank weapon-type stance 1, yaw {mrad} slot {mrad} mrad'),
                            hold[0])
            copy = [line for line in lines if 'KO copy:' in line]
            self.assertEqual(len(copy), 1, copy)
            self.assertRegex(copy[0], r'stage slot 0 KO copy: pass (\d+ us|n/a); chr cc 0x2008 3fa 0x2008 108 0x0; '
                                      r'M play 0 rep 0 fin 1; trk 1:2:19/20/20 dmg19 1:2:59/60/60 ded22; q 0 250 0 1000$')
            self.assertEqual(self.slot(0).pose, POSE_KO)
            for _ in range(3):
                self.handler('ILCT_StgQuery')
                d.ILCT_StgStep(10_500)
            d.ILCT_LogDrain()
            later = self.captured_lines()
            self.assertEqual((len([x for x in later if 'KO hold:' in x]), len([x for x in later if 'KO copy:' in x])),
                             (1, 1), 'not per frame')
        finally:
            d.ILCT_LogReset()

    # ---- the party appears in one frame -----------------------------------------------------------------------------
    def two_members(self, ko0=True):
        a = ctypes.addressof
        self.root1 = ctypes.create_string_buffer(0x100)
        struct.pack_into('<Q', self.root1, 0xC0, a(self.model))
        self.poke(SLOT_ROOTS, struct.pack('<4Q', a(self.root), a(self.root1), 0, 0))
        struct.pack_into('<4H', self.state, SLOT_MEMBERS, 0, 1, 0xFFFF, 0xFFFF)
        self.set_hp(0 if ko0 else 1500, member=0)
        self.set_hp(1500, member=1)

    def test_a_living_copy_waits_for_the_ko_copy_and_both_appear_in_one_frame(self):
        self.ko_world([(5, 1, 2, 139.0, 140, 140)])
        self.two_members()
        self.real_ko(finish=1)
        self.handler('ILCT_StgQuery')
        ko, alive = self.slot(0), self.slot(1)
        self.assertEqual((ko.state, alive.state), (SLOT_LIVE, SLOT_LIVE))
        living = {alive.idx, alive.weapon_idx[0]}
        dead = {ko.idx, ko.weapon_idx[0]}
        self.assertEqual(self.drawn() & (living | dead), set(), 'the living copy waits too')
        self.assertEqual(self.published_ovals()[0], [])
        self.handler('ILCT_StgQuery')
        self.assertEqual(self.drawn() & (living | dead), living | dead, 'the whole party on one frame')
        self.assertEqual(len(self.published_ovals()[0]), 2)
        self.assertEqual(self.stats().ko_gate_ticks, 1)

    def test_the_gate_lets_living_copies_go_after_its_ticks(self):
        self.ko_world([(5, 1, 2, 139.0, 140, 140)])
        self.two_members()
        self.d.ILCT_StgPassStarts(0)
        self.handler('ILCT_StgQuery')
        alive = self.slot(1)
        living = {alive.idx, alive.weapon_idx[0]}
        for tick in range(1, KO_GATE_TICKS_MAX + 2):
            if tick > 1:
                self.handler('ILCT_StgQuery')
            drawn = self.drawn()
            self.assertEqual(drawn & living, set() if tick <= KO_GATE_TICKS_MAX else living, tick)
            self.assertEqual(drawn & {self.slot(0).idx}, set())
        self.assertEqual(self.stats().ko_gate_ticks, KO_GATE_TICKS_MAX)

    def test_a_copy_already_drawn_never_waits_for_a_later_ko_copy(self):
        self.ko_world([(5, 1, 2, 139.0, 140, 140)])
        self.two_members(ko0=False)
        self.real_ko(finish=1)
        self.handler('ILCT_StgQuery')
        a0, a1 = self.slot(0), self.slot(1)
        self.assertEqual(self.drawn() & {a0.idx, a1.idx}, {a0.idx, a1.idx})
        self.set_hp(0, member=0)
        struct.pack_into('<4H', self.state, SLOT_MEMBERS, 0xFFFF, 1, 0xFFFF, 0xFFFF)
        self.d.ILCT_StgAgeRetries()
        for _ in range(3):
            self.handler('ILCT_StgQuery')
        struct.pack_into('<4H', self.state, SLOT_MEMBERS, 0, 1, 0xFFFF, 0xFFFF)
        self.d.ILCT_StgAgeRetries()
        seen = []
        for _ in range(4):
            self.handler('ILCT_StgQuery')
            seen.append(self.drawn() & {self.slot(1).idx})
        self.assertEqual(seen, [{self.slot(1).idx}] * 4, 'never taken out of the draw')

    def published_ovals(self):
        out, gen = (f32 * 12)(), u32()
        n = self.d.ILCT_BdOvalRead(out, 4, ctypes.byref(gen))
        return [tuple(out[k * 3:k * 3 + 3]) for k in range(n)], gen.value

    def test_the_live_copies_publish_their_feet_for_the_backdrop_ovals(self):
        self.assertEqual(self.published_ovals(), ([], 0), 'the stage reset clears the backdrop\'s record')
        self.open_stage()
        ovals, gen = self.published_ovals()
        self.assertEqual((len(ovals), gen), (1, 1), 'one live copy: one oval, one new generation')
        x, y, h = ovals[0]
        self.assertAlmostEqual(x, 600 / 1920, delta=0.5 / 1920)
        self.assertAlmostEqual(y, 810 / 1080, delta=0.5 / 1080)
        self.assertAlmostEqual(h, 480 / 1080, delta=2.0 / 1080)
        self.assertEqual(self.handler('ILCT_StgQuery')[0], RESUME)
        self.assertEqual(self.published_ovals()[1], gen, 'nothing moved: the same generation')
        self.d.ILCT_StgForcePage(0)
        self.handler('ILCT_StgQuery')
        self.assertEqual(self.published_ovals(), ([], gen + 1), 'a sub-page releases the copy: no oval')

    def test_a_member_moving_to_another_slot_moves_its_oval(self):
        self.open_stage()
        (x0, _, _), = self.published_ovals()[0]
        self.assertAlmostEqual(x0, 600 / 1920, delta=0.5 / 1920)
        a = ctypes.addressof
        self.poke(SLOT_ROOTS, struct.pack('<4Q', 0, a(self.root), 0, 0))
        struct.pack_into('<4H', self.state, SLOT_MEMBERS, 0xFFFF, 0, 0xFFFF, 0xFFFF)
        for _ in range(3):
            self.handler('ILCT_StgQuery')
        self.assertEqual((self.slot(1).state, self.slot(0).state, self.stats().created), (SLOT_LIVE, SLOT_NONE, 1),
                         'the same copy, moved to slot 1')
        ovals, gen = self.published_ovals()
        self.assertEqual((len(ovals), gen), (1, 2), 'one move: one new generation')
        self.assertAlmostEqual(ovals[0][0], 920 / 1920, delta=0.5 / 1920, msg='under slot 1')

    def test_the_draw_clears_black_then_runs_the_gallery_bracket(self):
        d = self.d
        self.assertEqual(self.handler('ILCT_StgDraw')[0], RUN_ORIGINAL, 'no decision yet: stock')
        self.open_stage()
        self.assertEqual(self.handler('ILCT_StgDraw')[0], CALL_AROUND)
        clear = self.calls()
        self.assertEqual([c[0] for c in clear], [C_CLEAR, C_CLEAR])
        self.assertEqual(clear[0][1], CTX)
        self.assertEqual((f32bits(clear[0][2]), f32bits(clear[0][2] >> 32), f32bits(clear[1][1]),
                          f32bits(clear[1][1] >> 32), clear[1][2]), (0.0, 0.0, 0.0, 1.0, 0x0101),
                         'black, alpha 1, depth and colour')
        d.ILCT_StgDrawAfter()
        self.assertEqual(self.calls(), [(C_BEGIN, 0, 0), (C_GPASS, CTX, 0), (C_DRAW, 0, 0), (C_END, 0, 0)])
        self.poke(VIEWER_PTR, struct.pack('<Q', ctypes.addressof(self.viewer)))
        self.viewer[VIEWER_ACTIVE] = 1
        self.assertEqual(self.handler('ILCT_StgDraw')[0], RUN_ORIGINAL, "the gallery's own callback: stock")
        self.assertEqual(self.calls(), [])

    def test_the_game_aa_pass_follows_the_copies_and_never_runs_in_the_gallery(self):
        d = self.d
        self.open_stage()
        bracket = [(C_BEGIN, 0, 0), (C_GPASS, CTX, 0), (C_DRAW, 0, 0), (C_END, 0, 0)]
        for (choice, pins, gates), tail in (((1, 1, 1), [(C_AA, 0, 0)]), ((0, 1, 1), []), ((1, 0, 1), []),
                                            ((1, 1, 0), [])):
            with self.subTest(choice=choice, pins=pins, gates=gates):
                d.ILCT_StgAa(choice, pins, gates)
                self.assertEqual(self.handler('ILCT_StgDraw')[0], CALL_AROUND)
                self.calls()
                d.ILCT_StgDrawAfter()
                self.assertEqual(self.calls(), bracket + tail, 'after the batch end, nothing after it')
        d.ILCT_StgAa(1, 1, 1)
        self.poke(VIEWER_PTR, struct.pack('<Q', ctypes.addressof(self.viewer)))
        self.viewer[VIEWER_ACTIVE] = 1
        self.assertEqual(self.handler('ILCT_StgDraw')[0], RUN_ORIGINAL)
        d.ILCT_StgDrawAfter()
        self.assertEqual(self.calls(), [], 'the gallery keeps its own frame: no pass from us')

    def test_black_without_copies(self):
        struct.pack_into('<B', self.body_res, 0x18, 0)   # the body resource is not ready
        self.open_stage()
        self.assertEqual(self.slot(0).resident, 0)
        self.assertEqual(self.handler('ILCT_StgDraw')[0], CALL_AROUND)
        self.calls()
        self.d.ILCT_StgDrawAfter()
        self.assertEqual(self.calls(), [], 'a black base, no bracket')
        self.assertEqual(self.handler('ILCT_StgQuery')[0], RESUME)
        self.assertEqual(self.ids(), [C_SUBMIT, C_RESOLVE, C_PASS], 'a failed member is not retried every frame')
        self.assertEqual(self.stats().create_failed, 1)
        self.d.ILCT_StgClose(0)
        self.assertEqual(self.handler('ILCT_StgDraw')[0], RUN_ORIGINAL, 'a close is caught without copies too')

    def test_a_slot_member_is_a_byte_up_to_0x27(self):
        struct.pack_into('<B', self.state, SLOT_MEMBERS, 0x28)
        self.handler('ILCT_StgQuery')
        self.assertNotIn(C_CREATE, self.ids())
        struct.pack_into('<H', self.state, SLOT_MEMBERS, 0xAB00)   # the byte after it is not part of the member
        self.handler('ILCT_StgQuery')
        self.assertIn(C_CREATE, self.ids())
        self.assertEqual(self.slot(0).member, 0)

    def test_a_failed_weapon_gives_its_reference_back(self):
        self.d.ILCT_StgAttachFail(1)
        self.handler('ILCT_StgQuery')
        self.assertEqual(struct.unpack_from('<h', self.weapon_res, 0x1C)[0], 1, "0x2EE290's reference undone")
        self.assertEqual((self.slot(0).state, self.slot(0).weapon_idx[0]), (SLOT_LIVE, -1), 'the body alone')

    def test_a_page_exit_stops_the_draw_and_frees_two_frames_later(self):
        d = self.d
        self.open_stage()
        d.ILCT_StgForcePage(0)
        self.assertEqual(self.handler('ILCT_StgQuery')[0], RUN_ORIGINAL)
        log = self.calls()
        self.assertEqual([c[0] for c in log], [C_POS, C_CLEAR, C_CLEAR], 'moved away, one black clear for the sub-page')
        self.assertLess(f32bits(log[0][2]), -1000.0)
        self.assertEqual(self.slot(0).state, SLOT_RELEASING)
        self.assertEqual((self.chr_get(10, 0x6E0), self.chr_get(11, 0x6E0)), (0, 0), 'out of the mode-3 passes')
        self.assertEqual(self.handler('ILCT_StgDraw')[0], RUN_ORIGINAL, 'not drawn any more')
        self.assertEqual(self.handler('ILCT_StgTick')[0], RUN_ORIGINAL)
        self.handler('ILCT_StgTick')
        self.assertEqual(self.calls(), [], 'frame N and N + 1: still alive')
        self.handler('ILCT_StgTick')
        self.assertEqual(self.calls(), [(C_DETACH, 10, 0), (C_FREE, 10, 0), (C_DETACH, 11, 0), (C_FREE, 11, 0)],
                         'the body, then its weapon')
        self.assertEqual(struct.unpack_from('<h', self.body_res, 0x1C)[0], 1, 'our reference given back')
        self.assertEqual(struct.unpack_from('<h', self.weapon_res, 0x1C)[0], 1, "and the weapon's")
        self.assertEqual((self.slot(0).state, self.stats().released), (SLOT_NONE, 1))

    def test_a_chr_no_longer_ours_is_left_alone(self):
        self.open_stage()
        self.chr_put(10, 0x6B0, 0x123)            # the slot was reused
        self.d.ILCT_StgForcePage(0)
        self.handler('ILCT_StgQuery')
        for _ in range(3):
            self.handler('ILCT_StgTick')
        self.assertEqual([c[0] for c in self.calls()][-2:], [C_DETACH, C_FREE], 'only the weapon is freed')
        self.assertEqual(self.stats().stale, 1)

    def test_a_chr_whose_flag_changed_is_left_alone_and_kept_as_an_orphan(self):
        self.open_stage()
        self.d.ILCT_StgForcePage(0)
        self.handler('ILCT_StgQuery')
        self.chr_put(11, 0x6E0, 1)                # someone else's +0x6E0 on our weapon slot
        for _ in range(3):
            self.handler('ILCT_StgTick')
        self.assertEqual([c[0] for c in self.calls()][-2:], [C_DETACH, C_FREE], 'only the body is freed')
        s = self.stats()
        self.assertEqual((s.stale, s.released, s.orphaned, self.d.ILCT_StgOrphans()), (1, 1, 1, 1),
                         'alive with our id: kept for a retry, never freed while the flag is not ours')
        self.handler('ILCT_StgTick')
        self.assertEqual((self.ids(), self.d.ILCT_StgOrphans()), ([], 1))
        self.chr_put(11, 0x6B0, 0x123)            # the slot changed hands: forgotten, never freed
        self.handler('ILCT_StgTick')
        self.assertEqual((self.ids(), self.d.ILCT_StgOrphans(), self.stats().orphan_dropped), ([], 0, 1))

    def test_a_chr_a_party_slot_took_is_never_moved_or_freed(self):
        self.open_stage()
        struct.pack_into('<i', self.model, 0, 10)   # slot 0's field body now sits at our copy's pool index
        self.d.ILCT_StgForcePage(0)
        self.handler('ILCT_StgQuery')
        log = self.calls()
        self.assertFalse([c for c in log if c[0] in (C_POS, C_ROT) and c[1] & 0xFFFF in (10, 11)],
                         'no move or turn on a taken index')
        self.assertEqual(self.slot(0).state, SLOT_NONE, 'the copy is dropped at once')
        self.assertEqual((self.chr_get(10, 0x6E0), self.chr_get(11, 0x6E0)), (0, 0),
                         "the stage's +0x6E0 = 1 goes back to the field's 0")
        self.chr_put(10, 0x6E0, 0x55)               # the game's own value from now on
        self.poke(GAME_MODE, bytes([2]))
        for _ in range(4):
            self.handler('ILCT_StgTick')
        self.assertFalse([c for c in self.calls() if c[0] in (C_FREE, C_POS, C_ROT)], "never freed or moved later")
        self.assertEqual(self.chr_get(10, 0x6E0), 0x55, 'never written again')
        s = self.stats()
        self.assertEqual((s.taken, s.leaked_refs, s.released, s.orphaned, self.d.ILCT_StgOrphans()), (2, 2, 0, 0, 0),
                         'forgotten, not kept for a retry; the two references stay with them')
        self.assertEqual(struct.unpack_from('<h', self.body_res, 0x1C)[0], 2, 'our body reference left behind')

    def test_a_taken_body_with_the_game_s_own_flag_is_untouched(self):
        self.open_stage()
        struct.pack_into('<i', self.model, 0, 10)
        self.chr_put(10, 0x6E0, 0x55)               # the game set its own value: not ours to change
        self.poke(GAME_MODE, bytes([2]))            # off the menu: the tick finds it
        self.handler('ILCT_StgTick')
        self.assertFalse([c for c in self.calls() if c[0] in (C_POS, C_ROT, C_FREE)])
        self.assertEqual((self.chr_get(10, 0x6E0), self.chr_get(11, 0x6E0)), (0x55, 0),
                         'the body keeps the game\'s value; the weapon still held ours and goes to 0')
        self.assertEqual((self.slot(0).state, self.stats().taken), (SLOT_NONE, 2))

    def test_a_live_copy_taken_between_reads_is_dropped_before_any_move(self):
        self.open_stage()
        struct.pack_into('<i', self.model, 0, 10)
        self.handler('ILCT_StgQuery')               # the stage still live: the FRESH_MS party read finds it
        self.assertFalse([c for c in self.calls() if c[0] in (C_POS, C_ROT) and c[1] & 0xFFFF in (10, 11)])
        self.assertEqual(self.stats().taken, 2)

    def test_a_weapon_no_longer_on_our_body_is_forgotten(self):
        self.open_stage()
        struct.pack_into('<h', self.pool, 11 * CHR_STRIDE + 0x3CE, 20)
        self.d.ILCT_StgForcePage(0)
        self.handler('ILCT_StgQuery')
        for _ in range(3):
            self.handler('ILCT_StgTick')
        self.assertEqual(self.ids()[-2:], [C_DETACH, C_FREE])
        self.assertEqual(self.calls(), [])
        s = self.stats()
        self.assertEqual((s.released, s.parent_mismatch, s.leaked_refs, self.d.ILCT_StgOrphans()), (1, 1, 1, 0),
                         'the body is freed, the weapon left alone')

    def test_a_new_location_outside_the_menu_frees_nothing(self):
        self.poke(0x21654C4, struct.pack('<I', 304))
        self.poke(GAME_MODE, bytes([2]))
        self.handler('ILCT_StgTick')
        self.poke(GAME_MODE, bytes([3]))
        self.open_stage()
        self.d.ILCT_StgForcePage(0)
        self.handler('ILCT_StgQuery')
        self.poke(0x21654C4, struct.pack('<I', 305))
        self.poke(GAME_MODE, bytes([2]))
        for _ in range(3):
            self.handler('ILCT_StgTick')
        self.assertNotIn(C_FREE, self.ids(), 'a load in between: the indexes are not ours any more')
        self.assertEqual(self.stats().released, 0)

    def test_a_new_chr_pool_frees_nothing(self):
        self.open_stage()
        self.d.ILCT_StgForcePage(0)
        self.handler('ILCT_StgQuery')
        other = ctypes.create_string_buffer(len(self.pool))
        ctypes.memmove(other, self.pool, len(self.pool))
        self.poke(CHR_POOL_PTR, struct.pack('<Q', ctypes.addressof(other)))
        for _ in range(3):
            self.handler('ILCT_StgTick')
        self.assertNotIn(C_FREE, self.ids(), 'another pool: the indexes are not ours any more')
        s = self.stats()
        self.assertEqual((s.stale, s.released, self.d.ILCT_StgOrphans()), (2, 0, 0))
        self.assertGreaterEqual(s.generations, 2)
        self.poke(CHR_POOL_PTR, struct.pack('<Q', ctypes.addressof(self.pool)))

    def test_a_releasing_copy_gets_its_flag_back_outside_mode_3(self):
        self.open_stage()
        self.d.ILCT_StgForcePage(0)
        self.handler('ILCT_StgQuery')
        self.assertEqual(self.chr_get(10, 0x6E0), 0)
        self.poke(GAME_MODE, bytes([2]))
        self.handler('ILCT_StgTick')
        self.assertEqual((self.chr_get(10, 0x6E0), self.chr_get(11, 0x6E0)), (1, 1), 'kept out of the field passes')
        self.handler('ILCT_StgTick')
        self.handler('ILCT_StgTick')
        self.assertEqual(self.ids()[-4:], [C_DETACH, C_FREE, C_DETACH, C_FREE], 'and freed with the flag it has')

    def test_a_chr_no_longer_ours_keeps_its_flag_outside_mode_3(self):
        for change in ((0x284, 0), (0x284, 1 | 0x40000000), (0x290, 2), (0x6B0, 0x123), (0x6E0, 1)):
            with self.subTest(hex(change[0])):
                self.setUp()
                self.open_stage()
                self.d.ILCT_StgForcePage(0)
                self.handler('ILCT_StgQuery')
                self.chr_put(10, *change)         # the body slot changed hands
                self.poke(GAME_MODE, bytes([2]))
                self.handler('ILCT_StgTick')
                self.assertEqual(self.chr_get(10, 0x6E0), 1 if change[0] == 0x6E0 else 0, 'not written')
                self.assertEqual(self.chr_get(11, 0x6E0), 1, 'the weapon still ours: written')
                self.handler('ILCT_StgTick')
                self.handler('ILCT_StgTick')
                self.assertEqual(self.ids()[-2:], [C_DETACH, C_FREE], 'only the weapon is freed')
                self.assertEqual(self.stats().stale, 1)

    def test_a_close_moves_the_copies_and_the_tick_frees_them(self):
        self.open_stage()
        self.d.ILCT_StgClose(1)
        self.assertEqual(self.calls(), [], 'the menu stays open')
        self.d.ILCT_StgClose(0)
        self.assertEqual(self.ids(), [C_POS])
        self.d.ILCT_StgForcePage(0)
        self.handler('ILCT_StgQuery')
        self.d.ILCT_StgForcePage(1)
        for _ in range(4):
            self.handler('ILCT_StgQuery')         # the fade out: the main menu still runs
        self.assertEqual(self.handler('ILCT_StgDraw')[0], RUN_ORIGINAL, 'the stock fade, no black')
        for _ in range(3):
            self.handler('ILCT_StgTick')
        self.assertEqual([i for i in self.ids() if i not in (C_PASS, C_SUBMIT, C_RESOLVE)],
                         [C_DETACH, C_FREE, C_DETACH, C_FREE], 'freed once, not made again while closing')
        self.poke(GAME_MODE, bytes([2]))          # the field: the tick runs in mode 2 too
        self.handler('ILCT_StgTick')
        self.poke(GAME_MODE, bytes([3]))
        self.handler('ILCT_StgQuery')
        self.assertIn(C_CREATE, self.ids(), 'made again when the menu opens again')

    def test_copies_off_the_main_menu_are_moved_away_by_the_tick(self):
        self.open_stage()
        self.poke(FRONTEND_ID, struct.pack('<I', 6))
        self.handler('ILCT_StgTick')
        self.assertEqual(self.ids(), [C_POS], 'moved away in the first tick')
        self.assertEqual(self.slot(0).state, SLOT_RELEASING)
        self.handler('ILCT_StgTick')
        self.assertEqual(self.ids(), [], 'not in frame N + 1')
        self.handler('ILCT_StgTick')
        self.assertEqual(self.ids(), [C_DETACH, C_FREE, C_DETACH, C_FREE])

    def test_a_party_change_remakes_the_slot(self):
        self.open_stage()
        self.chr_put(3, 0x6B0, 0x770002)          # another member's body in slot 0
        self.d.ILCT_StgRes(2, 0x770002, ctypes.addressof(self.body_res))
        self.handler('ILCT_StgQuery')
        self.assertEqual(self.ids(), [C_SUBMIT, C_RESOLVE, C_POS, C_PASS], 'the old copy moved away')
        for _ in range(3):
            self.handler('ILCT_StgTick')
        self.calls()
        self.handler('ILCT_StgQuery')
        self.assertIn(C_CREATE, self.ids(), 'made again for the new member')
        self.assertEqual(self.slot(0).id, 0x770002)

    def test_the_gallery_gate_skips_our_own_chrs(self):
        d = self.d
        self.open_stage()
        struct.pack_into('<i', self.pool, CHR_LIST_HEAD, 10)
        struct.pack_into('<h', self.pool, 10 * CHR_STRIDE + 4, 11)
        struct.pack_into('<h', self.pool, 11 * CHR_STRIDE + 4, -1)
        self.assertEqual(d.ILCT_StgGateNow(), 0, 'our body and weapon carry +0x6E0 = 1')
        self.chr_put(20, 0x284, 1)
        self.chr_put(20, 0x6E0, 1)
        struct.pack_into('<h', self.pool, 11 * CHR_STRIDE + 4, 20)
        struct.pack_into('<h', self.pool, 20 * CHR_STRIDE + 4, -1)
        self.assertEqual(d.ILCT_StgGateNow(), WHY_GALLERY, 'a menu chr that is not ours')
        self.chr_put(20, 0x284, 1 | 0x40000000)
        self.assertEqual(d.ILCT_StgGateNow(), 0, 'one that is dying is not counted')
        self.chr_put(20, 0x284, 1)
        self.chr_put(20, 0x290, 2)
        self.assertEqual(d.ILCT_StgGateNow(), 0, 'nor one going away')
        self.chr_put(20, 0x290, 0)
        self.poke(VIEWER_PTR, struct.pack('<Q', ctypes.addressof(self.viewer)))
        self.viewer[VIEWER_ACTIVE] = 1
        self.assertEqual(d.ILCT_StgGateNow(), WHY_GALLERY)

    def test_the_draw_reuses_the_frames_chr_scan(self):
        self.open_stage()
        self.chr_put(20, 0x284, 1)
        self.chr_put(20, 0x6E0, 1)
        struct.pack_into('<i', self.pool, CHR_LIST_HEAD, 20)
        struct.pack_into('<h', self.pool, 20 * CHR_STRIDE + 4, -1)
        self.assertEqual(self.handler('ILCT_StgDraw')[0], CALL_AROUND, "LM-12's scan of this frame")
        self.handler('ILCT_StgTick')
        self.assertEqual(self.handler('ILCT_StgDraw')[0], RUN_ORIGINAL, 'a new frame scans again')
        self.handler('ILCT_StgTick')
        struct.pack_into('<i', self.pool, CHR_LIST_HEAD, -1)
        self.assertEqual(self.handler('ILCT_StgQuery')[0], RESUME)
        self.poke(VIEWER_PTR, struct.pack('<Q', ctypes.addressof(self.viewer)))
        self.viewer[VIEWER_ACTIVE] = 1
        self.assertEqual(self.handler('ILCT_StgDraw')[0], RUN_ORIGINAL, 'the viewer is read every time')

    def test_never_made_while_the_gallery_or_its_latch_is_up(self):
        self.poke(GALLERY_LATCH, struct.pack('<I', 1))
        self.assertEqual(self.handler('ILCT_StgQuery')[0], RUN_ORIGINAL)
        self.poke(GALLERY_LATCH, struct.pack('<I', 0))
        self.poke(VIEWER_PTR, struct.pack('<Q', ctypes.addressof(self.viewer)))
        self.viewer[VIEWER_ACTIVE] = 1
        self.assertEqual(self.handler('ILCT_StgQuery')[0], RUN_ORIGINAL)
        self.assertEqual(self.calls(), [])
        self.assertEqual(self.stats().created, 0)

    def test_bands_are_never_drawn_with_the_main_menu(self):
        d = self.d
        a = ctypes.addressof
        owner, root = ctypes.create_string_buffer(0x300), ctypes.create_string_buffer(0x100)
        stage, top, bottom, other = (ctypes.create_string_buffer(0x100) for _ in range(4))
        windows = [(stage, STAGE_HANDLER, 0x482F), (top, BAND_TOP_HANDLER, 0x482F), (other, 0x5000, 0x2F),
                   (bottom, BAND_BOTTOM_HANDLER, 0x482F)]
        struct.pack_into('<Q', root, 0x18, a(stage))
        for k, (w, h, flags) in enumerate(windows):
            nxt = a(windows[k + 1][0]) if k + 1 < len(windows) else 0
            struct.pack_into('<QQQQQ', w, 0, self.game(h), 0, a(root), 0, nxt)
            struct.pack_into('<I', w, 0x40, flags)
        struct.pack_into('<Q', owner, 0x280, a(stage))
        self.poke(STAGE_OWNER_PTR, struct.pack('<Q', a(owner)))
        d.ILCT_NdReset()
        d.ILCT_NdForceReady(1)

        def held():
            e = NdEntry()
            return {name: e.mode for name, w in (('top', top), ('bottom', bottom), ('stage', stage), ('other', other))
                    if d.ILCT_NdFind(a(w), ctypes.byref(e))}

        d.ILCT_StgStep(NOW)
        self.assertEqual(held(), {'top': ND_OWN, 'bottom': ND_OWN},
                         'the two bands, own draw only; the stage window stays')
        self.assertEqual((self.status().bands, d.ILCT_NdCount(ND_OWNER_STAGE)), (2, 2))
        d.ILCT_StgForcePage(0)
        d.ILCT_StgStep(NOW)
        self.assertEqual(held(), {}, 'a sub-screen or a stock menu keeps its bands')
        d.ILCT_StgForcePage(1)
        self.poke(FRONTEND_ID, struct.pack('<I', 6))
        d.ILCT_StgStep(NOW)
        self.assertEqual(held(), {}, 'another screen keeps its bands')
        self.poke(FRONTEND_ID, struct.pack('<I', 2))
        d.ILCT_StgStep(NOW)
        d.ILCT_StgStop()
        self.assertEqual(held(), {}, 'the co-op thread stopping gives them back')
        d.ILCT_StgStep(NOW)
        d.ILCT_StgExit()
        self.assertEqual((held(), d.ILCT_NdCount(ND_OWNER_STAGE)), ({}, 0), 'and so does the exit')
        d.ILCT_NdReset()

    def test_no_black_quad_and_no_field_steering(self):
        src = (COOP_SRC / 'overlay' / 'overlay.cpp').read_text(encoding='utf-8')
        self.assertNotIn('backdrop_black', src, 'the black quad would cover the in-game copies')
        stage = (COOP_SRC / 'overlay' / 'diorama_stage.cpp').read_text(encoding='utf-8')
        for gone in ('RC-1', 'RC-2', 'RC-3', '0x2064AE4', 'member_free', 'WHY_COMBAT', '0x2EF100'):
            self.assertNotIn(gone, stage, gone)

    def test_the_stage_window_is_never_suppressed(self):
        src = (COOP_SRC / 'overlay' / 'diorama.cpp').read_text(encoding='utf-8')
        handlers = re.findall(r'HANDLER_OF\[PIECE_COUNT\] = \{([^}]*)\}', src)
        self.assertEqual(len(handlers), 1)
        self.assertNotIn('STAGE', handlers[0])
        owners = [p for p in sorted((COOP_SRC / 'overlay').glob('*.*')) if p.suffix in ('.h', '.cpp')
                  and p.stem not in ('diorama_stage', 'never_draw')]
        named = [p.name for p in owners if '0X2CE7E0' in p.read_text(encoding='utf-8').upper()]
        self.assertEqual(named, [], 'no never-draw owner names the stage window')


class StageCameraTest(StageCase):
    PITCH_MAX = 0.20943951
    SLOTS, STRIDE = 0x2AED630, 0xE0
    EYE = (10.0, 20.0, 30.0)
    FF_BAD, FF_LEVEL, FF_CLAMPED = -1, 0, 1

    def setUp(self):
        super().setUp()
        self.d.ILCT_StgForceCamPins(1)

    def focus_at(self, pitch, yaw=0.7, dist=12.0):
        e, h = self.EYE, dist * math.cos(pitch)
        return (e[0] + h * math.sin(yaw), e[1] - dist * math.sin(pitch), e[2] + h * math.cos(yaw))

    @staticmethod
    def angles(eye, focus):
        d = [focus[i] - eye[i] for i in range(3)]
        h = math.hypot(d[0], d[2])
        return math.atan2(d[0], d[2]), math.atan2(-d[1], h), math.sqrt(h * h + d[1] * d[1])

    def camera(self, focus, slot=2, prio=0x14, mode=2):
        self.focus = focus
        self.d.ILCT_StgCamera(slot, prio, mode, (f32 * 3)(*self.EYE), (f32 * 3)(*focus))

    def resolved(self):
        f = (f32 * 3)()
        n = self.d.ILCT_StgResolved(f)
        return n, tuple(f)

    def slot_raw(self, k):
        at = self.SLOTS + k * self.STRIDE - LOW
        return self.mem.raw[at:at + self.STRIDE]

    def set_slot(self, k, used, prio):
        self.poke(self.SLOTS + k * self.STRIDE + 0xD0, struct.pack('<Ii', used, prio))

    def assert_close3(self, a, b, delta=1e-4):
        for x, y in zip(a, b):
            self.assertAlmostEqual(x, y, delta=delta)

    def test_the_pick_matches_the_resolves_scan(self):
        base = self.game(self.SLOTS)
        cases = [
            ('none used', [], 0),
            ('a tie goes to the earliest', [(3, 1, 5), (1, 1, 5)], base + 1 * self.STRIDE),
            ('priority -1 is never picked', [(0, 1, -1)], 0),
            ('an unused slot is ignored', [(4, 0, 7), (2, 1, 3)], base + 2 * self.STRIDE),
            ('the highest wins', [(1, 1, 3), (6, 1, 9), (7, 1, 9)], base + 6 * self.STRIDE),
            ('used must be exactly 1', [(5, 2, 9), (0, 1, 0)], base),
        ]
        for name, slots, want in cases:
            with self.subTest(name):
                for k in range(8):
                    self.set_slot(k, 0, 0)
                for k, used, prio in slots:
                    self.set_slot(k, used, prio)
                self.assertEqual(self.d.ILCT_StgPickSlot(), want)

    def test_the_flat_focus_keeps_eye_yaw_and_distance(self):
        eye, out = (f32 * 3)(*self.EYE), (f32 * 3)()
        focus = self.focus_at(0.8)
        self.assertEqual(self.d.ILCT_StgFlatFocus(eye, (f32 * 3)(*focus), self.PITCH_MAX, out), self.FF_CLAMPED)
        yaw, pitch, dist = self.angles(self.EYE, tuple(out))
        self.assertAlmostEqual(yaw, 0.7, delta=1e-5)
        self.assertAlmostEqual(pitch, self.PITCH_MAX, delta=1e-5)
        self.assertAlmostEqual(dist, 12.0, delta=1e-4)
        for name, f, want in (('level', self.focus_at(0.15), self.FF_LEVEL), ('at the ceiling',
                              self.focus_at(self.PITCH_MAX - 1e-4), self.FF_LEVEL),
                              ('looking up', self.focus_at(-0.5), self.FF_LEVEL),
                              ('straight down', (10.0, 5.0, 30.0), self.FF_BAD),
                              ('the eye itself', self.EYE, self.FF_BAD),
                              ('not finite', (float('nan'), 0.0, 0.0), self.FF_BAD)):
            with self.subTest(name):
                self.assertEqual(self.d.ILCT_StgFlatFocus(eye, (f32 * 3)(*f), self.PITCH_MAX, out), want)
                if want == self.FF_LEVEL:
                    self.assert_close3(tuple(out), f, 1e-6)

    def test_a_steep_camera_is_resolved_flat_and_the_slot_restored(self):
        for mode in (2, 1):
            with self.subTest(mode=mode):
                self.tearDown()
                self.setUp()
                self.camera(self.focus_at(0.8), mode=mode)
                self.handler('ILCT_StgQuery')
                self.assertEqual(self.ids()[:3], [C_SUBMIT, C_RESOLVE, C_CREATE], 'resolved before placement')
                n, seen = self.resolved()
                self.assertEqual(n, 1)
                yaw, pitch, dist = self.angles(self.EYE, seen)
                self.assertAlmostEqual(pitch, self.PITCH_MAX, delta=1e-5)
                self.assertAlmostEqual(yaw, 0.7, delta=1e-5)
                self.assertAlmostEqual(dist, 12.0, delta=1e-4)
                raw = self.slot_raw(2)
                self.assert_close3(struct.unpack_from('<3f', raw, 0xA0), self.focus, 1e-6)
                self.assert_close3(struct.unpack_from('<3f', raw, 0x90), self.EYE, 1e-6)
                self.assertEqual(struct.unpack_from('<IIi', raw, 0xC0)[0], mode)
                self.assertEqual(struct.unpack_from('<Ii', raw, 0xD0), (0, 0x14), 'only +0xD0 changed (the resolve)')
                self.assertEqual((self.d.ILCT_StgCamClamped(), self.stats().cam_clamps), (1, 1))

    def test_nothing_is_written_level_in_mode_0_or_with_the_pins_off(self):
        for name, pitch, mode, pins in (('level', 0.15, 2, 1), ('mode 0', 0.8, 0, 1), ('pins off', 0.8, 2, 0),
                                        ('pins not compared', 0.8, 2, -1)):
            with self.subTest(name):
                self.tearDown()
                self.setUp()
                self.d.ILCT_StgForceCamPins(pins)
                self.camera(self.focus_at(pitch), mode=mode)
                self.handler('ILCT_StgQuery')
                self.assert_close3(self.resolved()[1], self.focus, 1e-6)
                self.assertEqual((self.d.ILCT_StgCamClamped(), self.stats().cam_clamps), (0, 0))

    def test_leaving_the_stage_page_resolves_plain_once(self):
        self.camera(self.focus_at(0.8))
        self.handler('ILCT_StgQuery')
        self.calls()
        self.d.ILCT_StgForcePage(0)
        self.handler('ILCT_StgQuery')
        ids = self.ids()
        self.assertEqual((ids.count(C_SUBMIT), ids.count(C_RESOLVE)), (1, 1))
        self.assert_close3(self.resolved()[1], self.focus, 1e-6)
        self.assertEqual((self.d.ILCT_StgCamClamped(), self.stats().cam_restores), (0, 1))
        self.handler('ILCT_StgQuery')
        self.assertNotIn(C_SUBMIT, self.ids(), 'once')
        self.tearDown()
        self.setUp()
        self.camera(self.focus_at(0.15))
        self.handler('ILCT_StgQuery')
        self.calls()
        self.d.ILCT_StgForcePage(0)
        self.handler('ILCT_StgQuery')
        self.assertNotIn(C_SUBMIT, self.ids(), 'never without a clamp')
        self.assertEqual(self.stats().cam_restores, 0)

    def test_the_gallery_resolves_its_own_camera_and_the_close_restores(self):
        self.camera(self.focus_at(0.8))
        self.handler('ILCT_StgQuery')
        self.calls()
        self.poke(VIEWER_PTR, struct.pack('<Q', ctypes.addressof(self.viewer)))
        self.viewer[VIEWER_ACTIVE] = 1
        self.handler('ILCT_StgQuery')
        self.assertNotIn(C_SUBMIT, self.ids())
        self.assertEqual(self.d.ILCT_StgCamClamped(), 1, 'kept for the close')
        self.d.ILCT_StgClose(1)
        self.assertEqual(self.ids(), [], 'the menu stays: nothing')
        self.d.ILCT_StgClose(0)
        ids = self.ids()
        self.assertEqual((ids.count(C_SUBMIT), ids.count(C_RESOLVE)), (1, 1))
        self.assertEqual((self.d.ILCT_StgCamClamped(), self.stats().cam_restores), (0, 1))

    def test_the_close_restores_and_ri03_stays_around_while_clamped(self):
        self.poke(SLOT_ROOTS, bytes(32))
        self.camera(self.focus_at(0.8))
        self.handler('ILCT_StgQuery')
        self.assertEqual((self.status().copies, self.d.ILCT_StgCamClamped()), (0, 1))
        self.calls()
        time.sleep(0.3)
        self.assertEqual(self.d.ILCT_StgCloseQuery(), CALL_AROUND)
        self.d.ILCT_StgClose(0)
        self.assertEqual(self.ids(), [C_SUBMIT, C_RESOLVE])
        self.assert_close3(self.resolved()[1], self.focus, 1e-6)
        self.assertEqual(self.d.ILCT_StgCamClamped(), 0)
        time.sleep(0.3)
        self.assertEqual(self.d.ILCT_StgCloseQuery(), RUN_ORIGINAL)
        self.handler('ILCT_StgQuery')
        self.assert_close3(self.resolved()[1], self.focus, 1e-6)
        self.assertEqual((self.d.ILCT_StgCamClamped(), self.stats().cam_clamps), (0, 1), 'closing: plain')

    def test_a_clamp_outside_the_full_menu_is_logged_and_dropped(self):
        d = self.d
        d.ILCT_LogReset()
        d.ILCT_LogCapture(1)
        try:
            self.camera(self.focus_at(0.8))
            self.handler('ILCT_StgQuery')
            self.calls()
            self.poke(GAME_MODE, bytes([2]))
            self.handler('ILCT_StgTick')
            self.assertEqual([i for i in self.ids() if i in (C_SUBMIT, C_RESOLVE)], [], 'no game call here')
            self.assertEqual((d.ILCT_StgCamClamped(), self.stats().cam_outlived), (0, 1))
            d.ILCT_StgStep(10_000)
            d.ILCT_LogDrain()
            lines = [x for x in StageCopyTest.captured_lines(self) if 'outlived' in x]
            self.assertEqual(len(lines), 1, lines)
        finally:
            d.ILCT_LogReset()

    def test_the_coop_thread_logs_a_clamp_the_hooks_could_not_undo(self):
        d = self.d
        d.ILCT_LogReset()
        d.ILCT_LogCapture(1)
        try:
            self.camera(self.focus_at(0.8))
            self.handler('ILCT_StgQuery')
            self.calls()
            d.ILCT_StgForceArmed(0)
            d.ILCT_StgStep(10_000)
            d.ILCT_StgStep(10_100)
            self.assertEqual(self.calls(), [], 'no game call')
            d.ILCT_LogDrain()
            lines = [x for x in StageCopyTest.captured_lines(self) if 'hooks closed' in x]
            self.assertEqual((len(lines), self.stats().cam_hooks_closed), (1, 1), lines)
            self.tearDown()
            self.setUp()
            d.ILCT_LogReset()
            d.ILCT_LogCapture(1)
            self.camera(self.focus_at(0.8))
            self.handler('ILCT_StgQuery')
            self.poke(GAME_MODE, bytes([2]))
            d.ILCT_StgStep(10_000)
            self.assertEqual(self.stats().cam_hooks_closed, 0, 'one beat: RI-02 may not have run yet')
            d.ILCT_StgStep(10_100)
            self.assertEqual(self.stats().cam_hooks_closed, 1)
            self.tearDown()
            self.setUp()
            self.camera(self.focus_at(0.8))
            self.handler('ILCT_StgQuery')
            d.ILCT_StgForcePage(0)
            self.handler('ILCT_StgQuery')
            self.poke(GAME_MODE, bytes([2]))
            for t in range(3):
                d.ILCT_StgStep(10_000 + t * 100)
            self.assertEqual(self.stats().cam_hooks_closed, 0, 'restored: nothing to report')
        finally:
            d.ILCT_LogReset()

    def test_one_line_per_open_and_one_per_restore(self):
        d = self.d
        d.ILCT_LogReset()
        d.ILCT_LogCapture(1)
        try:
            self.camera(self.focus_at(0.8))
            for _ in range(3):
                self.handler('ILCT_StgQuery')
            d.ILCT_StgForcePage(0)
            self.handler('ILCT_StgQuery')
            d.ILCT_StgForcePage(1)
            self.handler('ILCT_StgQuery')
            d.ILCT_StgStep(10_000)
            d.ILCT_LogDrain()
            lines = [x for x in StageCopyTest.captured_lines(self) if 'stage camera: ' in x and 'eye' not in x]
            self.assertEqual(len([x for x in lines if 'field pitch 800 mrad, clamped to 209 mrad' in x]), 1, lines)
            self.assertEqual(len([x for x in lines if 'clamp undone, plain resolve (left the party stage)' in x]), 1,
                             lines)
            d.ILCT_LogReset()
            d.ILCT_LogCapture(1)
            self.tearDown()
            self.setUp()
            d.ILCT_LogCapture(1)
            self.camera(self.focus_at(0.15))
            self.handler('ILCT_StgQuery')
            d.ILCT_StgStep(10_000)
            d.ILCT_LogDrain()
            lines = [x for x in StageCopyTest.captured_lines(self) if 'stage camera: field' in x]
            self.assertEqual(len([x for x in lines if 'field pitch 150 mrad, at most 209 mrad: no clamp' in x]), 1,
                             lines)
        finally:
            d.ILCT_LogReset()

    def test_the_camera_pins_are_compared_against_their_rows(self):
        d = self.d
        legacy = json.loads((COOP_SRC.parent / 'tools' / 'sites_legacy.json').read_text(encoding='utf-8'))['sites']
        rows = [s for s in legacy if s['id'].startswith('KH-') or s['id'].startswith('SC-')]
        lo = min(int(s['rva'], 16) for s in rows)
        hi = max(int(s['rva'], 16) + s['length'] for s in rows)
        text = ctypes.create_string_buffer(hi - lo)
        for s in rows:
            ctypes.memmove(ctypes.addressof(text) + int(s['rva'], 16) - lo, bytes.fromhex(s['expected']), s['length'])
        d.ILCT_StgPinBase(ctypes.addressof(text) - lo)
        d.ILCT_StgForceCamPins(-1)
        d.ILCT_LogReset()
        d.ILCT_LogCapture(1)
        try:
            self.assertEqual(d.ILCT_StgCamPins(), 0, 'not compared yet')
            d.ILCT_StgStep(1_000)
            self.assertEqual(d.ILCT_StgCamPins(), 1)
            self.camera(self.focus_at(0.8))
            self.handler('ILCT_StgQuery')
            self.assertEqual(d.ILCT_StgCamClamped(), 1, 'stock pins: the clamp runs')
            four = next(s for s in rows if s['id'] == 'SC-04')
            at = ctypes.addressof(text) + int(four['rva'], 16) - lo + 30
            ctypes.memmove(at, b'\xCC', 1)
            d.ILCT_StgStep(3_000)
            self.assertEqual(d.ILCT_StgCamPins(), 1, 'rechecked every 5 s only')
            d.ILCT_StgStep(6_500)
            self.assertEqual(d.ILCT_StgCamPins(), 2)
            self.handler('ILCT_StgQuery')
            self.assertEqual(d.ILCT_StgCamClamped(), 0, 'off: the field camera as is')
            self.assert_close3(self.resolved()[1], self.focus, 1e-6)
            d.ILCT_LogDrain()
            pins = [x for x in StageCopyTest.captured_lines(self) if 'camera clamp o' in x]
            self.assertEqual(len(pins), 2, pins)
            self.assertIn('camera clamp on (SC rows stock)', pins[0])
            self.assertIn('camera clamp off, SC-04 is not stock', pins[1])
        finally:
            d.ILCT_LogReset()


class StageReadyTest(StageCase):
    MOTION_TRIES_MAX, WEAPON_TRIES_MAX = 20, 8

    def retry(self):
        self.d.ILCT_StgAgeRetries()
        return self.handler('ILCT_StgQuery')

    def test_a_copy_waits_for_its_base_motion_bank(self):
        for label, setup in (('no base bank bit', lambda: struct.pack_into('<I', self.info, 0x24, 1 << 3)),
                             ('base bank handle 0', lambda: struct.pack_into('<I', self.info, 0x60, 0)),
                             ('no motion info', lambda: self.d.ILCT_StgWeapons(0x1001, 0xFFFF, WEAPON_ID, 0))):
            with self.subTest(label):
                self.setUp()
                setup()
                self.handler('ILCT_StgQuery')
                self.assertNotIn(C_CREATE, self.ids(), 'not made with no idle to play')
                s = self.stats()
                self.assertEqual((s.motion_waits, s.create_failed, s.created), (1, 0, 0),
                                 'a motion wait is not a failed create')
                self.assertEqual((self.slot(0).state, self.slot(0).resident), (SLOT_NONE, 1))
                self.assertEqual(struct.unpack_from('<h', self.body_res, 0x1C)[0], 1, 'no reference taken')
                self.handler('ILCT_StgQuery')
                self.assertNotIn(C_CREATE, self.ids(), 'not before RETRY_MS')
                self.retry()
                self.assertEqual((self.stats().motion_waits, self.stats().created), (2, 0))
                struct.pack_into('<I', self.info, 0x24, 1 | 1 << 3)
                struct.pack_into('<I', self.info, 0x60, 0xB0)
                self.d.ILCT_StgWeapons(0x1001, 0xFFFF, WEAPON_ID, ctypes.addressof(self.info))
                self.calls()
                self.retry()
                log = self.calls()
                self.assertIn(C_CREATE, [c[0] for c in log])
                self.assertIn((C_BANK_B, 10, 0xB0), log, 'made once the bank is there, with its idle bank')
                self.assertEqual((self.slot(0).state, self.stats().created), (SLOT_LIVE, 1))
                self.tearDown()

    def test_at_the_cap_the_copy_is_made_without_its_base_bank_and_a_reopen_waits_again(self):
        struct.pack_into('<I', self.info, 0x24, 1 << 3)
        self.handler('ILCT_StgQuery')
        for _ in range(self.MOTION_TRIES_MAX - 2):
            self.retry()
        self.assertNotIn(C_CREATE, self.ids())
        self.retry()
        log = self.calls()
        ids = [c[0] for c in log]
        self.assertIn(C_CREATE, ids, 'the last try makes it')
        self.assertNotIn(C_BANK_B, ids, 'no base bank to set')
        self.assertIn(C_STANCE, ids)
        s = self.stats()
        self.assertEqual((s.motion_waits, s.motion_gave_up, s.created, s.create_failed),
                         (self.MOTION_TRIES_MAX - 1, 1, 1, 0))
        self.d.ILCT_StgStep(1)
        self.retry()
        self.assertNotIn(C_CREATE, self.ids(), 'made once')
        self.d.ILCT_StgForcePage(0)
        self.handler('ILCT_StgQuery')
        for _ in range(3):
            self.handler('ILCT_StgTick')
        self.d.ILCT_StgForcePage(1)
        self.handler('ILCT_StgQuery')
        self.assertEqual(self.stats().motion_waits, self.MOTION_TRIES_MAX, 'a new open waits again')

    def test_the_body_wait_keeps_its_own_cap(self):
        struct.pack_into('<B', self.body_res, 0x18, 0)
        self.handler('ILCT_StgQuery')
        for _ in range(12):
            self.retry()
        s = self.stats()
        self.assertEqual((s.create_failed, s.motion_waits), (8, 0))

    def test_a_weapon_not_resident_at_create_is_attached_later(self):
        struct.pack_into('<B', self.weapon_res, 0x18, 0)
        self.handler('ILCT_StgQuery')
        log = self.calls()
        self.assertIn(C_CREATE, [c[0] for c in log])
        self.assertNotIn(C_ATTACH, [c[0] for c in log], 'the weapon is not resident yet')
        self.assertEqual((self.slot(0).state, self.slot(0).weapon_idx[0]), (SLOT_LIVE, -1))
        self.handler('ILCT_StgQuery')
        self.assertNotIn(C_ATTACH, self.ids())
        struct.pack_into('<B', self.weapon_res, 0x18, 2)
        self.handler('ILCT_StgQuery')
        self.assertNotIn(C_ATTACH, self.ids(), 'RETRY_MS apart')
        self.retry()
        log = self.calls()
        self.assertEqual([c[0] for c in log if c[0] in (C_ATTACH, C_REFRESH, C_CREATE, C_STANCE)], [C_ATTACH, C_REFRESH],
                         'on the same body, no new copy, the idle left playing')
        attach = next(c for c in log if c[0] == C_ATTACH)
        self.assertEqual((attach[1], attach[2] >> 48), (10, 0x10A))
        self.assertEqual((self.slot(0).weapon_idx[0], self.chr_get(11, 0x6E0), self.stats().weapon_late), (11, 1, 1))
        self.retry()
        self.assertNotIn(C_ATTACH, self.ids(), 'attached once')
        self.d.ILCT_StgForcePage(0)
        self.handler('ILCT_StgQuery')
        for _ in range(3):
            self.handler('ILCT_StgTick')
        self.assertEqual([c for c in self.calls() if c[0] == C_FREE], [(C_FREE, 10, 0), (C_FREE, 11, 0)],
                         'the late weapon is freed with its body')

    def test_a_weapon_that_never_comes_stops_after_its_cap(self):
        struct.pack_into('<B', self.weapon_res, 0x18, 0)
        self.handler('ILCT_StgQuery')
        for _ in range(self.WEAPON_TRIES_MAX + 4):
            self.retry()
        self.calls()
        struct.pack_into('<B', self.weapon_res, 0x18, 2)
        self.retry()
        self.assertNotIn(C_ATTACH, self.ids(), 'past WEAPON_TRIES_MAX: left without it until the next open')
        self.assertEqual(self.stats().weapon_late, 0)

    def test_a_late_weapon_never_goes_on_a_body_a_party_slot_took(self):
        struct.pack_into('<B', self.weapon_res, 0x18, 0)
        self.handler('ILCT_StgQuery')
        struct.pack_into('<B', self.weapon_res, 0x18, 2)
        struct.pack_into('<i', self.model, 0, 10)   # slot 0's field body is now our copy's index
        self.retry()
        self.assertFalse([c for c in self.calls() if c[0] == C_ATTACH and c[1] == 10], 'nothing hung on the taken body')
        self.assertEqual(self.stats().weapon_late, 0, 'the copy was dropped as taken, not given a late weapon')
        self.assertGreater(self.stats().taken, 0)

    def test_a_late_weapon_never_goes_on_a_freed_or_reused_body(self):
        for label, poke in (('freed', (0x284, 0)), ('reused', (0x6B0, 0x123))):
            with self.subTest(label):
                self.setUp()
                struct.pack_into('<B', self.weapon_res, 0x18, 0)
                self.handler('ILCT_StgQuery')
                struct.pack_into('<B', self.weapon_res, 0x18, 2)
                self.chr_put(10, *poke)
                self.retry()
                self.assertNotIn(C_ATTACH, self.ids())
                self.assertEqual(self.stats().weapon_late, 0)
                self.tearDown()

    def test_a_weapon_is_never_added_to_a_body_a_party_slot_took(self):
        struct.pack_into('<B', self.weapon_res, 0x18, 0)
        self.handler('ILCT_StgQuery')
        struct.pack_into('<B', self.weapon_res, 0x18, 2)
        self.poke(SLOT_ROOTS + 8, struct.pack('<Q', 0x10))   # slot 1 unreadable: unknown, not ours to change
        self.retry()
        self.assertNotIn(C_ATTACH, self.ids())

    def test_an_unreadable_party_slot_holds_the_copy_back_and_retries(self):
        self.open_stage()
        self.poke(SLOT_ROOTS + 8, struct.pack('<Q', 0x10))   # slot 1's root cannot be read
        self.handler('ILCT_StgQuery')
        self.assertEqual(self.slot(0).state, SLOT_LIVE, 'kept: an unreadable slot proves no take')
        self.d.ILCT_StgForcePage(0)
        self.handler('ILCT_StgQuery')
        for _ in range(3):
            self.handler('ILCT_StgTick')
        log = self.calls()
        self.assertFalse([c for c in log if c[0] in (C_POS, C_ROT, C_FREE, C_DETACH)], 'neither moved nor freed')
        self.assertEqual((self.slot(0).state, self.chr_get(10, 0x6E0), self.chr_get(11, 0x6E0)), (SLOT_LIVE, 1, 1),
                         'nothing written either')
        s = self.stats()
        self.assertEqual((s.taken, s.leaked_refs, s.released), (0, 0, 0), 'not counted as taken')
        self.assertGreater(s.party_unread, 0)
        self.d.ILCT_StgStep(1)
        self.poke(SLOT_ROOTS + 8, struct.pack('<Q', 0))
        self.handler('ILCT_StgQuery')
        for _ in range(3):
            self.handler('ILCT_StgTick')
        ids = self.ids()
        self.assertIn(C_POS, ids)
        self.assertEqual(ids.count(C_FREE), 2, 'the slots read again: released as usual')
        self.assertEqual((self.slot(0).state, self.stats().released, self.stats().taken), (SLOT_NONE, 1, 0))

    def test_an_old_copy_is_never_held_by_an_unreadable_slot(self):
        self.open_stage()
        self.d.ILCT_StgForcePage(0)
        self.handler('ILCT_StgQuery')
        self.calls()
        other = ctypes.create_string_buffer(CHR_LIST_HEAD + 0x10)
        struct.pack_into('<i', other, CHR_LIST_HEAD, -1)
        self.keep = other
        self.poke(CHR_POOL_PTR, struct.pack('<Q', ctypes.addressof(other)))   # a new pool: a new stage generation
        self.poke(SLOT_ROOTS + 8, struct.pack('<Q', 0x10))
        for _ in range(4):
            self.handler('ILCT_StgTick')
        self.assertNotIn(C_FREE, self.ids(), 'not ours to free in another pool')
        self.assertEqual(self.slot(0).state, SLOT_NONE, 'forgotten at once, not held by the unreadable slot')
        self.assertEqual(self.stats().taken, 0)

    def test_an_unreadable_slot_during_a_release_waits_for_the_next_tick(self):
        self.open_stage()
        self.d.ILCT_StgForcePage(0)
        self.handler('ILCT_StgQuery')
        self.assertEqual(self.slot(0).state, SLOT_RELEASING)
        self.calls()
        self.poke(SLOT_ROOTS + 8, struct.pack('<Q', 0x10))
        for _ in range(4):
            self.handler('ILCT_StgTick')
        self.assertNotIn(C_FREE, self.ids())
        self.assertEqual((self.slot(0).state, self.stats().taken, self.stats().stale), (SLOT_RELEASING, 0, 0))
        self.poke(SLOT_ROOTS + 8, struct.pack('<Q', 0))
        self.handler('ILCT_StgTick')
        self.assertEqual([c[1] for c in self.calls() if c[0] == C_FREE], [10, 11])
        self.assertEqual(self.stats().released, 1)


class NeverDrawStageTest(DioramaCase):
    def setUp(self):
        self.d.ILCT_NdReset()
        self.d.ILCT_NdSetBase(0x120000)

    def tearDown(self):
        self.d.ILCT_NdReset()

    def test_the_stage_window_is_refused_at_run_time(self):
        d = self.d
        ok = (NdEntry * 1)(NdEntry(0x1000, LIST_HANDLER, ND_SUBTREE, 0))
        self.assertEqual(d.ILCT_NdSet(ND_OWNER_DIORAMA, ok, 1), 1)
        for mode in (ND_OWN, ND_SUBTREE):
            for who in (ND_OWNER_DIORAMA, ND_OWNER_HUD):
                bad = (NdEntry * 2)(NdEntry(0x1000, LIST_HANDLER, ND_SUBTREE, 0),
                                    NdEntry(0x2000, STAGE_HANDLER, mode, 0))
                self.assertEqual(d.ILCT_NdSet(who, bad, 2), 0, 'the stage window carries the 3D callback')
                self.assertEqual(d.ILCT_NdCount(who), 0, 'refused: the whole set cleared')
                self.assertEqual(d.ILCT_NdLookup(0x2000, STAGE_HANDLER), ND_NONE)
        d.ILCT_NdSetBase(0x140000000)
        shifted = (NdEntry * 1)(NdEntry(0x2000, 0x140000000 + STAGE_HANDLER - 0x120000, ND_OWN, 0))
        self.assertEqual(d.ILCT_NdSet(ND_OWNER_HUD, shifted, 1), 0, 'compared at the running base')
        self.assertEqual(d.ILCT_NdSet(ND_OWNER_HUD, (NdEntry * 1)(NdEntry(0x2000, STAGE_HANDLER, ND_OWN, 0)), 1), 1,
                         'the same number is another function at another base')

    def test_a_subtree_over_the_live_stage_window_is_refused(self):
        d = self.d
        a = ctypes.addressof
        slot, owner = ctypes.create_string_buffer(8), ctypes.create_string_buffer(0x300)
        stage, layer, root = (ctypes.create_string_buffer(0x100) for _ in range(3))
        base = a(slot) - 0x209AC30 + 0x120000
        handler = base + STAGE_HANDLER - 0x120000
        d.ILCT_NdSetBase(base)
        struct.pack_into('<Q', slot, 0, a(owner))
        struct.pack_into('<Q', owner, 0x280, a(stage))
        struct.pack_into('<QQQ', stage, 0, handler, 0, a(layer))
        struct.pack_into('<QQQ', layer, 0, 0x5000, 0, a(root))

        def put(window, mode):
            return d.ILCT_NdSet(ND_OWNER_DIORAMA, (NdEntry * 1)(NdEntry(window, 0x6000, mode, 0)), 1)

        self.assertEqual(put(a(root), ND_SUBTREE), 0, 'the root holds the stage window')
        self.assertEqual(put(a(layer), ND_SUBTREE), 0, 'its parent')
        self.assertEqual(put(a(layer), ND_OWN), 1, 'own mode leaves the children drawn')
        self.assertEqual(put(0x7000, ND_SUBTREE), 1, 'elsewhere in the tree')
        struct.pack_into('<Q', stage, 0, 0x5000)
        self.assertEqual(put(a(root), ND_SUBTREE), 1, 'the slot holds another window: no stage window to protect')


# ---- the main menu's input (overlay/diorama_input) -----------------------------------------------------------------------
DinIngIn = S('DinIngIn', [('rows_armed', u8), ('option_on', u8), ('coop_on', u8), ('menu', u8), ('focus', u8),
                          ('drawing', u8), ('pad_live', u8), ('reserved', u8)])
DinHandIn = S('DinHandIn', [('rows_armed', u8), ('option_on', u8), ('coop_on', u8), ('owner', u8)])
DIN_ROWS, DIN_BOXES = 9, ACTIVE_MAX + RESERVE_MAX
DinView = S('DinView', [('list', u64), ('panel', u64), ('row_window', u64 * DIN_ROWS), ('list_state', u32),
                        ('list_flags', u32), ('framed_state', u32), ('framed_cursor', u32), ('count', u32), ('locks', u32),
                        ('info_flags', u32 * DIN_ROWS), ('row_flags', u32 * DIN_ROWS), ('row_index', i32 * DIN_ROWS),
                        ('member', i16 * DIN_ROWS), ('text_id', u16 * LABELS_MAX), ('panel_mode', u16),
                        ('panel_pick', u16), ('panel_party', u16), ('panel_cursor', i16), ('refused_sound', i16),
                        ('chosen_text', u16), ('panel_pending', u8), ('panel_ok', u8), ('rows_ok', u8), ('focus', u8),
                        ('deliver', u8), ('eligible_any', u8), ('close_stock', u8), ('toggle_guests', u8),
                        ('reserved', u8 * 6)])
DinBoxes = S('DinBoxes', [('member', u16 * DIN_BOXES), ('slot', u8 * DIN_BOXES), ('drawn', u8),
                          ('reserved', u8 * 2)])
DinDriver = S('DinDriver', [('list', u64), ('close_refused_ms', u64), ('swap_ms', u64), ('held_ms', u64),
                            ('box_member', u16), ('pick_text', u16), ('first_text', u16), ('mark', u16),
                            ('swap_first', u16), ('swap_second', u16), ('last_active', u16), ('last_reserve', u16),
                            ('held', u16), ('reserved16', u16), ('count', u8),
                            ('top', u8), ('box', u8), ('page', u8), ('sub', u8), ('swapping', u8),
                            ('first_was_in', u8), ('shown_page', u8)])
DinSwap = S('DinSwap', [('first', u16), ('second', u16), ('why', u8), ('reserved', u8 * 3)])
DinPadIn = S('DinPadIn', [('act_pressed', u32), ('act_repeated', u32), ('act_held', u32), ('pad_held', u32),
                          ('keys_held', u32), ('pad_pressed', u32)])
DinHold = S('DinHold', [('held', u32), ('reserved', u32), ('next_ms', u64)])
DinCall = S('DinCall', [('id', u8), ('flags', u8), ('reserved', u8 * 6), ('a', u64), ('b', u64), ('c', u64)])
DinPlan = S('DinPlan', [('n', u8), ('result', u8), ('why', u8), ('reserved', u8 * 5), ('calls', DinCall * 4)])
DinCounters = S('DinCounters', [('owned', u64), ('commands', u64), ('sent', u64), ('refused', u64), ('dropped', u64),
                                ('give_backs', u64), ('hand_skipped', u64), ('gate_dropped', u64), ('expected', u64),
                                ('reopens', u64), ('top_restored', u64), ('passed', u64), ('pick_open_ms', u64)])
DinStatus = S('DinStatus', [('armed', u8), ('owning', u8), ('page', u8), ('reserved', u8), ('why', u32)])
DinCursor = S('DinCursor', [('top', u8), ('focus', u8), ('page', u8), ('reserved', u8), ('member', u16),
                            ('mark', u16)])
DIN_SIG = {
    'ILCT_DinSizes': ([P(u32), u32], u32), 'ILCT_DinIngGate': ([P(DinIngIn)], u32),
    'ILCT_DinHandGate': ([P(DinHandIn)], u32), 'ILCT_DinCommands': ([P(DinPadIn), u64, P(u8)], u32),
    'ILCT_DinHoldReset': ([], None), 'ILCT_DinToggleOk': ([P(DinView), u32], i32),
    'ILCT_DinSeatLive': ([u32, u32], i32),
    'ILCT_DinQReset': ([], None), 'ILCT_DinQPush': ([u32, u64], i32), 'ILCT_DinQExpire': ([u64], u32),
    'ILCT_DinQFront': ([], u32), 'ILCT_DinQPop': ([], None), 'ILCT_DinQCount': ([], u32),
    'ILCT_DinSync': ([P(DinDriver), P(DinView), P(DinBoxes)], None),
    'ILCT_DinPlan': ([P(DinDriver), P(DinView), P(DinBoxes), u32, u64, P(DinPlan)], None),
    'ILCT_DinPage': ([P(DinView)], u32), 'ILCT_DinCloseOk': ([P(DinView)], i32),
    'ILCT_DinEligible': ([P(DinView), u32, u32], i32), 'ILCT_DinBoxesOf': ([VP, P(DinBoxes)], None),
    'ILCT_DinToggleRefused': ([P(DinView), u32], i32), 'ILCT_DinJoinFits': ([P(DinView), u32], i32),
    'ILCT_DinRowOf': ([P(DinView), u32], i32), 'ILCT_DinToggleRow': ([P(DinView), u32], i32),
    'ILCT_DinSwapOrder': ([P(DinView), u32, u32, P(DinSwap)], u32),
    'ILCT_DinPending': ([P(DinDriver), P(DinView), P(DinBoxes), u64, P(DinPlan)], None),
    'ILCT_DinPaused': ([P(DinDriver)], None),
    'ILCT_DinReset': ([], None), 'ILCT_DinSetBase': ([u64], None), 'ILCT_DinUseStubs': ([i32, i32], None),
    'ILCT_DinForceArmed': ([i32], None), 'ILCT_DinForceCoop': ([i32], None), 'ILCT_DinForceDrawing': ([i32], None),
    'ILCT_DinForcePad': ([i32], None), 'ILCT_DinPushInput': ([P(DinPadIn)], None),
    'ILCT_DinIng': ([P(u64)], i32), 'ILCT_DinIngUnpaused': ([P(u64)], i32), 'ILCT_DinHand': ([u64, P(u64)], i32), 'ILCT_DinView': ([P(DinView)], i32),
    'ILCT_DinOursOf': ([u64, i32], u32), 'ILCT_DinDriver': ([P(DinDriver)], None),
    'ILCT_DinCalls': ([P(u32), P(u64), P(u64), P(u64), u32], u32), 'ILCT_DinStats': ([P(DinCounters)], None),
    'ILCT_DinStatus': ([P(DinStatus)], None), 'ILCT_DinCursor': ([u64, P(DinCursor)], i32),
    'ILCT_DinStep': ([u64], None), 'ILCT_DinNow': ([], u64),
}
# The facts (overlay/diorama_input.h).
DISPATCH_RESUME_B = 0x25066B
DISPATCH_RESUME, FOCUS_PTR, HAND_RESUME, HAND_OWNER_PTR, MANAGER_PTR = 0x2505A8, 0x208EBC0, 0x245585, 0x22CBE68, 0x209AC30
CLOSE_CHECK, ELIGIBLE_CHECK = 0x2823E6, 0x28266F
STOCK_CLOSE, STOCK_ELIGIBLE = bytes.fromhex('33ed4088a97c020000'), bytes.fromhex('83f801')
TOGGLE_GUEST_CHECK, STOCK_GUEST_TOGGLE = 0x284CC4, bytes.fromhex('f60602')
CMD_NONE, CMD_UP, CMD_DOWN, CMD_LEFT, CMD_RIGHT, CMD_CONFIRM, CMD_BACK, CMD_CLOSE, CMD_REMOVE = range(9)
CMD_REPEAT = 0x80
CF_STOP_IF_REFUSED, CF_IF_REFUSED = 1, 2
CALL_NOTIFY, CALL_PANEL_ROW, CALL_PANEL_MODE, CALL_TOGGLE, CALL_MEMORY, CALL_SOUND = range(1, 7)
RES_DONE, RES_WAIT, RES_DROP = 0, 1, 2
DROP_EMPTY, DROP_INELIGIBLE, DROP_PARTY, DROP_ROW, DROP_NO_ROWS, DROP_REFUSED, DROP_SWAP = 1, 2, 3, 4, 5, 6, 7
SW_OK, SW_EMPTY, SW_ROW, SW_REFUSED, SW_LIMIT, SW_SAME_SIDE = range(6)
SWAP_WAIT_MS, CARDS_WAIT_MS = 2000, 1000
SWAP_NONE, SWAP_SECOND, SWAP_UNDO = 0, 1, 2
PAGE_BUSY, PAGE_TOP, PAGE_PICK, PAGE_PARTY = 0, 1, 2, 3
SUB_NONE, SUB_LICENSES = 0, 1
OURS_NONE, OURS_LIST, OURS_PANEL, OURS_HUD_PARTY = 0, 1, 2, 3
DWHY_ROWS, DWHY_OPTION, DWHY_COOP, DWHY_MENU, DWHY_FOCUS, DWHY_DRAWING, DWHY_PAD = 1, 2, 4, 8, 0x10, 0x20, 0x40
EV_MOVE, EV_CONFIRM, EV_BACK = 0x8000, 0x8001, 0x8002
A_MOVE_UP, A_MOVE_DOWN, A_MOVE_LEFT, A_MOVE_RIGHT = 1, 2, 3, 4
A_UP, A_DOWN, A_LEFT, A_RIGHT, A_CONFIRM, A_CANCEL, A_PARTY = 8, 9, 10, 11, 15, 16, 17
A_BATTLE_MENU, PAD_X = 7, 1 << 2
LS_UP, LS_DOWN, LS_LEFT, LS_RIGHT = (1 << 16), (1 << 17), (1 << 18), (1 << 19)
DIR_UP, DIR_DOWN, DIR_LEFT, DIR_RIGHT = 1, 2, 4, 8
TEXT_PARTY, TEXT_STATUS, TEXT_LICENSES, TEXT_EQUIP = 0x4B3, 0x4B4, 0x4B5, 0x4B6
NO_MEMBER = 0xFFFF
LIST_W, PANEL_W = 0x7000000, 0x7100000
ROW_W = [0x7200000 + 0x1000 * k for k in range(DIN_ROWS)]
TEXTS = (TEXT_PARTY, TEXT_STATUS, TEXT_EQUIP, TEXT_LICENSES, 0x4B9, 0x4B7, 0x4B8, 0x4BC, 0x4BE)


def bit(*actions) -> int:
    return sum(1 << a for a in actions)


def din_view(page=PAGE_TOP, **kw):
    v = DinView()
    v.list, v.panel, v.count, v.framed_cursor = LIST_W, PANEL_W, len(TEXTS), 0
    for k, t in enumerate(TEXTS):
        v.text_id[k] = t
    for k in range(DIN_ROWS):
        v.row_window[k], v.row_index[k] = ROW_W[k], k
        v.member[k] = k if k < 6 else -1
        v.row_flags[k] = 0x08 if k < 4 else 0
    v.panel_ok = v.rows_ok = v.deliver = v.close_stock = v.toggle_guests = 1
    v.panel_cursor, v.refused_sound = -1, 5
    if page == PAGE_TOP:
        v.focus, v.list_state, v.framed_state = OURS_LIST, 0, 0x200000
    elif page == PAGE_PICK:
        v.focus, v.list_state, v.list_flags, v.panel_mode, v.panel_pick = OURS_PANEL, 4, 0x80000, 2, 0x20
    elif page == PAGE_PARTY:
        v.focus, v.list_state, v.panel_mode, v.panel_pick, v.panel_party = OURS_PANEL, 0, 2, 0, 0xA0
    for k, val in kw.items():
        setattr(v, k, val)
    return v


def din_boxes(members=(0, 1, 2, 3, 4, 5)):
    b = DinBoxes()
    for k in range(DIN_BOXES):
        m = members[k] if k < len(members) else NO_MEMBER
        b.member[k] = m
        b.slot[k] = m if m != NO_MEMBER else 0xFF
    return b


class InputCase(DioramaCase):
    @classmethod
    def setUpClass(cls):
        super().setUpClass()
        for name, (args, res) in DIN_SIG.items():
            fn = getattr(cls.d, name)
            fn.argtypes, fn.restype = args, res

    def plan(self, drv, view, boxes, cmd, now=NOW):
        p = DinPlan()
        self.d.ILCT_DinPlan(ctypes.byref(drv), ctypes.byref(view), ctypes.byref(boxes), cmd, now, ctypes.byref(p))
        return p.result, p.why, [(p.calls[k].id, p.calls[k].a, p.calls[k].b, p.calls[k].c, p.calls[k].flags)
                                 for k in range(p.n)]

    def driver(self, view, boxes):
        drv = DinDriver()
        self.d.ILCT_DinSync(ctypes.byref(drv), ctypes.byref(view), ctypes.byref(boxes))
        return drv


class InputRuleTest(InputCase):
    def test_layouts(self):
        sizes = (u32 * 12)()
        n = self.d.ILCT_DinSizes(sizes, 12)
        self.assertEqual(tuple(sizes[:n]), tuple(ctypes.sizeof(t) for t in (
            DinIngIn, DinHandIn, DinView, DinBoxes, DinDriver, DinPlan, DinCounters, DinStatus, DinCursor, DinPadIn,
            DinHold, DinSwap)))

    def test_the_dispatcher_decision_in_order(self):
        g = self.d.ILCT_DinIngGate

        def ing(**kw):
            i = DinIngIn(rows_armed=1, option_on=1, coop_on=1, menu=1, focus=OURS_LIST, drawing=1, pad_live=1)
            for k, v in kw.items():
                setattr(i, k, v)
            return g(ctypes.byref(i))

        self.assertEqual(ing(), 0)
        self.assertEqual(ing(focus=OURS_PANEL), 0)
        for change, why in (({'rows_armed': 0}, DWHY_ROWS), ({'option_on': 0}, DWHY_OPTION), ({'coop_on': 0}, DWHY_COOP),
                            ({'menu': 0}, DWHY_MENU), ({'focus': OURS_NONE}, DWHY_FOCUS),
                            ({'drawing': 0}, DWHY_DRAWING), ({'pad_live': 0}, DWHY_PAD)):
            self.assertEqual(ing(**change), why, change)
        self.assertEqual(ing(option_on=0, drawing=0, pad_live=0), DWHY_OPTION, 'the first failing condition')

    def test_the_hand_decision(self):
        g = self.d.ILCT_DinHandGate

        def hand(**kw):
            i = DinHandIn(rows_armed=1, option_on=1, coop_on=1, owner=OURS_LIST)
            for k, v in kw.items():
                setattr(i, k, v)
            return g(ctypes.byref(i))

        self.assertEqual((hand(), hand(owner=OURS_PANEL)), (0, 0))
        self.assertEqual(hand(owner=OURS_NONE), DWHY_FOCUS, 'a page owns the cursor: its hand stays')
        self.assertEqual(hand(option_on=0), DWHY_OPTION)
        self.assertEqual(hand(coop_on=0), DWHY_COOP)
        self.assertEqual(hand(rows_armed=0), DWHY_ROWS)
        self.assertEqual(hand(owner=OURS_HUD_PARTY, option_on=0), 0, 'the hidden picker panel: not the menu option')
        self.assertEqual(hand(owner=OURS_HUD_PARTY, coop_on=0), DWHY_COOP)
        self.assertEqual(hand(owner=OURS_HUD_PARTY, rows_armed=0), DWHY_ROWS)

    def cmds(self, pressed=0, repeated=0, held=0, pad=0, keys=0, now=NOW, pad_pressed=0):
        out = (u8 * 3)()
        n = self.d.ILCT_DinCommands(ctypes.byref(DinPadIn(pressed, repeated, held, pad, keys, pad_pressed)), now, out)
        return list(out[:n])

    def test_edges_to_commands(self):
        cmds = self.cmds
        self.d.ILCT_DinHoldReset()
        self.assertEqual(cmds(bit(A_DOWN)), [CMD_DOWN])
        self.assertEqual(cmds(0, bit(A_UP)), [CMD_UP | CMD_REPEAT], 'a repeat pulse steps too, marked as a repeat')
        self.assertEqual(cmds(bit(A_UP), 0, bit(A_DOWN)), [], 'the opposite direction held cancels it')
        self.assertEqual(cmds(bit(A_LEFT, A_RIGHT)), [], 'both sideways: nothing')
        self.assertEqual(cmds(bit(A_DOWN, A_RIGHT, A_CONFIRM)), [CMD_DOWN, CMD_RIGHT, CMD_CONFIRM])
        self.assertEqual(cmds(bit(A_CONFIRM, A_CANCEL)), [CMD_CONFIRM], 'confirm wins over back in one beat')
        self.assertEqual(cmds(bit(A_CANCEL)), [CMD_BACK])
        self.assertEqual(cmds(bit(A_PARTY)), [CMD_CLOSE], "Y: the list's close shortcut")
        self.assertEqual(cmds(bit(A_CANCEL, A_PARTY)), [CMD_BACK])
        self.assertEqual(cmds(0, bit(A_CONFIRM)), [], 'confirm and back never repeat')
        self.assertEqual(cmds(bit(A_BATTLE_MENU)), [CMD_REMOVE], 'a seat with X bound to the battle menu')
        self.assertEqual(cmds(pad_pressed=PAD_X), [CMD_REMOVE], "P1's X, unbound so it reaches the game")
        self.assertEqual(cmds(pad_pressed=PAD_X, pressed=bit(A_CONFIRM)), [CMD_CONFIRM])

    def test_the_stick_the_move_actions_and_the_arrows_step_and_repeat(self):
        cmds = self.cmds
        self.d.ILCT_DinHoldReset()
        self.assertEqual(cmds(pad=LS_DOWN, now=NOW), [CMD_DOWN], 'the stick pressed')
        self.assertEqual(cmds(pad=LS_DOWN, now=NOW + 100), [], 'held, before the first repeat')
        self.assertEqual(cmds(pad=LS_DOWN, now=NOW + 250), [CMD_DOWN | CMD_REPEAT], 'the first repeat')
        self.assertEqual(cmds(pad=LS_DOWN, now=NOW + 300), [])
        self.assertEqual(cmds(pad=LS_DOWN, now=NOW + 350), [CMD_DOWN | CMD_REPEAT], 'then every 100 ms')
        self.assertEqual(cmds(now=NOW + 360), [], 'released')
        self.assertEqual(cmds(keys=DIR_LEFT, now=NOW + 370), [CMD_LEFT], 'an arrow key')
        self.assertEqual(cmds(now=NOW + 380), [])
        self.assertEqual(cmds(held=bit(A_MOVE_UP), now=NOW + 390), [CMD_UP], 'MOVE_* like the stick')
        self.assertEqual(cmds(now=NOW + 400), [])
        self.assertEqual(cmds(bit(A_DOWN), pad=LS_DOWN, now=NOW + 410), [CMD_DOWN], 'two sources: one step')
        self.assertEqual(cmds(pad=LS_DOWN | LS_UP, now=NOW + 420), [], 'both ways at once')

    def test_a_diagonal_stick_keeps_the_axis_it_held_first(self):
        cmds = self.cmds
        self.d.ILCT_DinHoldReset()
        self.assertEqual(cmds(pad=LS_DOWN, now=NOW), [CMD_DOWN])
        self.assertEqual(cmds(pad=LS_DOWN | LS_RIGHT, now=NOW + 100), [], 'the drift sideways is ignored')
        self.assertEqual(cmds(pad=LS_DOWN | LS_RIGHT, now=NOW + 250), [CMD_DOWN | CMD_REPEAT],
                         'and does not restart the repeat')
        self.assertEqual(cmds(now=NOW + 300), [])
        self.assertEqual(cmds(pad=LS_LEFT, now=NOW + 310), [CMD_LEFT])
        self.assertEqual(cmds(pad=LS_LEFT | LS_UP, now=NOW + 320), [], 'held sideways first: stays sideways')
        self.assertEqual(cmds(now=NOW + 330), [])
        self.assertEqual(cmds(pad=LS_UP | LS_RIGHT, now=NOW + 340), [CMD_UP], 'a fresh diagonal: vertical')

    def test_a_repeat_stops_at_the_ends_a_press_wraps(self):
        v, b = din_view(), din_boxes()
        drv = self.driver(v, b)
        drv.top = len(TEXTS) - 1
        self.assertEqual(self.plan(drv, v, b, CMD_DOWN | CMD_REPEAT), (RES_DONE, 0, []), 'held at the last row')
        self.assertEqual(drv.top, len(TEXTS) - 1)
        self.assertEqual(self.plan(drv, v, b, CMD_DOWN)[2][0], (CALL_NOTIFY, LIST_W, EV_MOVE, 0, 0), 'a press wraps')
        self.assertEqual(self.plan(drv, v, b, CMD_UP | CMD_REPEAT), (RES_DONE, 0, []), 'held at the first row')
        self.assertEqual(self.plan(drv, v, b, CMD_DOWN | CMD_REPEAT)[2][0], (CALL_NOTIFY, LIST_W, EV_MOVE, 1, 0))
        p, pb = din_view(PAGE_PARTY, close_stock=0), din_boxes()
        pd = self.driver(p, pb)
        pd.box, pd.box_member = 5, 5
        self.assertEqual(self.plan(pd, p, pb, CMD_RIGHT | CMD_REPEAT), (RES_DONE, 0, []), 'the last card holds')
        self.assertEqual(self.plan(pd, p, pb, CMD_RIGHT), (RES_DONE, 0, [(CALL_SOUND, 1, 0, 0, 0)]), 'a press wraps')
        self.assertEqual(pd.box, 0)
        self.assertEqual(self.plan(pd, p, pb, CMD_LEFT | CMD_REPEAT), (RES_DONE, 0, []), 'the first card holds')

    def test_the_queue_keeps_eight_and_ages_out(self):
        d = self.d
        d.ILCT_DinQReset()
        for k in range(8):
            self.assertEqual(d.ILCT_DinQPush(CMD_DOWN if k % 2 else CMD_UP, NOW + k), 1)
        self.assertEqual(d.ILCT_DinQPush(CMD_UP, NOW + 9), 0, 'full: the ninth is refused')
        self.assertEqual(d.ILCT_DinQPush(CMD_NONE, NOW), 0)
        self.assertEqual(d.ILCT_DinQFront(), CMD_UP)
        d.ILCT_DinQPop()
        self.assertEqual((d.ILCT_DinQFront(), d.ILCT_DinQCount()), (CMD_DOWN, 7))
        self.assertEqual(d.ILCT_DinQExpire(NOW + 300), 0, 'QUEUE_AGE_MS is still fresh')
        self.assertEqual(d.ILCT_DinQExpire(NOW + 304), 3, 'the three oldest are gone')
        self.assertEqual(d.ILCT_DinQCount(), 4)
        self.assertEqual(d.ILCT_DinQExpire(NOW + 5000), 4)
        self.assertEqual(d.ILCT_DinQFront(), CMD_NONE)

    def test_the_pages(self):
        page = lambda v: self.d.ILCT_DinPage(ctypes.byref(v))
        self.assertEqual(page(din_view(PAGE_TOP)), PAGE_TOP)
        self.assertEqual(page(din_view(PAGE_PICK)), PAGE_PICK)
        self.assertEqual(page(din_view(PAGE_PARTY)), PAGE_PARTY)
        self.assertEqual(page(din_view(PAGE_TOP, framed_state=0)), PAGE_BUSY, 'the framed child not idle')
        self.assertEqual(page(din_view(PAGE_TOP, list_state=1)), PAGE_BUSY, 'the list between states')
        self.assertEqual(page(din_view(PAGE_PICK, panel_mode=1)), PAGE_BUSY, 'the panel still opening')
        self.assertEqual(page(din_view(PAGE_PICK, list_flags=0)), PAGE_BUSY)
        self.assertEqual(page(din_view(PAGE_PARTY, panel_party=0)), PAGE_BUSY)
        self.assertEqual(page(din_view(PAGE_PARTY, panel_ok=0)), PAGE_BUSY)
        self.assertEqual(page(din_view(PAGE_TOP, focus=OURS_PANEL)), PAGE_BUSY)

    def boxes(self, record):
        b = DinBoxes()
        self.d.ILCT_DinBoxesOf(ctypes.byref(record) if record is not None else None, ctypes.byref(b))
        return b

    def test_every_drawn_card_is_a_box_in_the_order_drawn(self):
        r = party(active=3, reserve=2)
        r.active[0].m.member, r.active[0].m.slot = 3, 5
        r.active[2].m.member, r.active[2].m.slot = 0, 0
        r.reserve_count = 3
        r.reserve[2].member, r.reserve[2].slot = 6, 6
        b = self.boxes(r)
        self.assertEqual((list(b.member), b.drawn), ([3, 1, 0, NO_MEMBER, 4, 5, 6, NO_MEMBER, NO_MEMBER], 1),
                         'the clusters left to right, then the reserve cards top to bottom')
        self.assertEqual(list(b.slot), [5, 1, 0, 0xFF, 4, 5, 6, 0xFF, 0xFF], 'each box carries its own card slot')
        b = self.boxes(None)
        self.assertEqual((list(b.member), b.drawn), ([NO_MEMBER] * DIN_BOXES, 0), 'no record: nothing to select')

    def test_the_close_check(self):
        ok = lambda **kw: self.d.ILCT_DinCloseOk(ctypes.byref(din_view(**kw)))
        self.assertEqual(ok(close_stock=0), 1, 'four actives under the looser rule')
        v = din_view()
        v.row_flags[3] = 0
        self.assertEqual(self.d.ILCT_DinCloseOk(ctypes.byref(v)), 1, 'three actives')
        v.info_flags[0] = v.info_flags[1] = v.info_flags[2] = 0x02
        self.assertEqual(self.d.ILCT_DinCloseOk(ctypes.byref(v)), 0, 'stock: no non-guest active')
        v.close_stock = 0
        self.assertEqual(self.d.ILCT_DinCloseOk(ctypes.byref(v)), 1, 'the other rule counts guests')
        v = din_view(close_stock=0)
        for k in range(4):
            v.row_flags[k] |= 0x04
        self.assertEqual(self.d.ILCT_DinCloseOk(ctypes.byref(v)), 0, 'every active carries row bit 2')
        v = din_view(close_stock=0)
        v.row_flags[4] = 0x08
        self.assertEqual(self.d.ILCT_DinCloseOk(ctypes.byref(v)), 0, 'five actives')
        v = din_view(rows_ok=0)
        for k in range(DIN_ROWS):
            v.row_flags[k] = 0
        self.assertEqual(self.d.ILCT_DinCloseOk(ctypes.byref(v)), 1, 'unreadable rows: the game decides')

    def test_the_stock_close_refuses_four(self):
        self.assertEqual(self.d.ILCT_DinCloseOk(ctypes.byref(din_view(close_stock=1))), 0)
        self.assertEqual(self.d.ILCT_DinCloseOk(ctypes.byref(din_view(close_stock=0))), 1)

    def test_eligibility_follows_the_live_rule(self):
        v = din_view()
        v.member[6], v.info_flags[6] = 8, 0x02
        el = lambda row, text: self.d.ILCT_DinEligible(ctypes.byref(v), row, text)
        self.assertEqual((el(0, TEXT_EQUIP), el(5, TEXT_LICENSES)), (1, 1))
        self.assertEqual((el(6, TEXT_EQUIP), el(6, TEXT_LICENSES)), (0, 0), 'stock: a guest or a member past 5')
        self.assertEqual(el(6, TEXT_STATUS), 1, 'Status takes anyone')
        self.assertEqual(el(7, TEXT_STATUS), 0, 'an empty row')
        v.eligible_any = 1
        self.assertEqual(el(6, TEXT_EQUIP), 1, 'the re-check rewritten: anyone')

    def test_the_toggle_rule(self):
        ok = lambda v, row=1: self.d.ILCT_DinToggleOk(ctypes.byref(v), row)
        v = din_view(PAGE_PARTY)
        self.assertEqual(ok(v), 1)
        self.assertEqual(ok(v, 7), 0, 'an empty row')
        v.info_flags[1] = 0x02
        self.assertEqual(ok(v), 0, 'a guest while the guest test is stock')
        v.toggle_guests = 0
        self.assertEqual(ok(v), 1, 'the guest test rewritten')
        v = din_view(PAGE_PARTY, locks=0x04)
        self.assertEqual(ok(v), 0, 'party change locked')
        v = din_view(PAGE_PARTY, locks=0x08)
        self.assertEqual(ok(v), 1)
        v.row_flags[1] |= 0x20
        self.assertEqual(ok(v), 0, 'a fixed member')
        v = din_view(PAGE_PARTY)
        v.info_flags[1] = 0x20000
        self.assertEqual(ok(v), 0, 'a locked member')
        refused = lambda v, row: self.d.ILCT_DinToggleRefused(ctypes.byref(v), row)
        self.assertEqual((refused(v, 1), refused(v, 0), refused(v, 7)), (1, 0, 1), 'the lock is that row\'s own info')

    def test_a_member_resolves_to_the_row_that_holds_it(self):
        v = din_view(PAGE_PARTY)
        v.member[0], v.member[3] = 3, 0
        self.assertEqual((self.d.ILCT_DinRowOf(ctypes.byref(v), 3), self.d.ILCT_DinRowOf(ctypes.byref(v), 0)), (0, 3))
        self.assertEqual(self.d.ILCT_DinRowOf(ctypes.byref(v), 7), -1)
        trow = lambda v, m: self.d.ILCT_DinToggleRow(ctypes.byref(v), m)
        self.assertEqual(trow(v, 3), 0)
        v.row_index[0] = 4
        self.assertEqual(trow(v, 3), -1, "0x284C90 would read another row's info")
        v = din_view(PAGE_PARTY, rows_ok=0)
        self.assertEqual(trow(v, 1), -1, 'unreadable rows')

    def test_a_join_past_the_live_party_limit_is_refused(self):
        ok = lambda v, row: self.d.ILCT_DinToggleOk(ctypes.byref(v), row)
        v = din_view(PAGE_PARTY)
        v.row_flags[3] = 0
        self.assertEqual(ok(v, 4), 0, 'stock: three non-guests in the party already')
        self.assertEqual(ok(v, 0), 1, 'leaving is never counted')
        v.info_flags[0] = 0x02
        self.assertEqual(ok(v, 4), 1, 'stock counts no guest')
        v = din_view(PAGE_PARTY, close_stock=0)
        v.row_flags[3] = 0
        self.assertEqual(ok(v, 4), 1, 'the other rule takes a fourth')
        v.row_flags[3] = 0x08
        self.assertEqual(ok(v, 4), 0, 'but no fifth')
        v.row_flags[3], v.info_flags[0] = 0, 0x02
        v.row_flags[5] = 0x08
        self.assertEqual(ok(v, 4), 0, 'the other rule counts guests')

    def order(self, v, a, b):
        o = DinSwap()
        why = self.d.ILCT_DinSwapOrder(ctypes.byref(v), a, b, ctypes.byref(o))
        self.assertEqual(why, o.why)
        return why, o.first, o.second

    @staticmethod
    def actives(*rows, **kw):
        v = din_view(PAGE_PARTY, **kw)
        for k in range(DIN_ROWS):
            v.row_flags[k] = 0x08 if k in rows else 0
        return v

    def test_a_swap_joins_first_while_it_fits_else_leaves_first(self):
        for close_stock, rows, want in (
                (1, (0, 1), 'join'), (1, (0, 1, 2), 'leave'),
                (0, (0, 1, 2), 'join'), (0, (0, 1, 2, 3), 'leave')):
            v = self.actives(*rows, close_stock=close_stock)
            for a, b in ((0, 5), (5, 0)):
                first, second = (5, 0) if want == 'join' else (0, 5)
                self.assertEqual(self.order(v, a, b), (SW_OK, first, second), (close_stock, rows, a, b))
        v = self.actives(0, 1, 2, close_stock=1)
        v.info_flags[0], v.toggle_guests = 0x02, 0
        self.assertEqual(self.order(v, 1, 5), (SW_OK, 5, 1), 'stock does not count the guest: the join fits')

    def test_a_swap_never_leaves_the_party_empty_or_over_the_limit(self):
        self.assertEqual(self.order(self.actives(0, close_stock=1), 0, 4), (SW_OK, 4, 0), 'one active: the join first')
        v = self.actives(0, 1, 2, 3, 4, close_stock=0)
        self.assertEqual(self.order(v, 0, 5)[0], SW_LIMIT, 'five actives: a fifth stays even after one leaves')
        v = self.actives(0, 1, 2, 3, close_stock=1)
        self.assertEqual(self.order(v, 0, 5)[0], SW_LIMIT, 'stock: four already, three after one leaves, no join')

    def test_a_swap_inside_one_group_is_refused(self):
        v = self.actives(0, 1, 2)
        self.assertEqual(self.order(v, 0, 1)[0], SW_SAME_SIDE, 'two actives: no reorder exists')
        self.assertEqual(self.order(v, 4, 5)[0], SW_SAME_SIDE, 'two reserve members')

    def test_a_swap_is_refused_when_either_member_cannot_move(self):
        for change in ({'info': (0, 0x20000)}, {'info': (5, 0x20000)}, {'info': (5, 0x02)},
                       {'locks': 0x04}, {'locks': 0x08, 'fixed': 5}, {'locks': 0x08, 'fixed': 0}):
            v = self.actives(0, 1, 2, close_stock=0)
            if 'info' in change:
                row, flag = change['info']
                v.info_flags[row] = flag
            v.locks = change.get('locks', 0)
            if 'fixed' in change:
                v.row_flags[change['fixed']] |= 0x20
            self.assertEqual(self.order(v, 0, 5), (SW_REFUSED, NO_MEMBER, NO_MEMBER), change)
            self.assertEqual(self.order(v, 5, 0)[0], SW_REFUSED, change)
        v = self.actives(0, 1, 2, close_stock=0)
        v.info_flags[5], v.toggle_guests = 0x02, 0
        self.assertEqual(self.order(v, 0, 5), (SW_OK, 5, 0), 'the guest test rewritten: a guest may join')

    def test_a_swap_needs_both_members_on_their_own_rows(self):
        v = self.actives(0, 1, 2)
        self.assertEqual(self.order(v, 0, 0)[0], SW_EMPTY)
        self.assertEqual(self.order(v, 0, 7)[0], SW_EMPTY, 'no row holds member 7')
        self.assertEqual(self.order(v, NO_MEMBER, 4)[0], SW_EMPTY)
        v.row_index[4] = 7
        self.assertEqual(self.order(v, 0, 4)[0], SW_ROW)
        v = self.actives(0, 1, 2)
        v.row_window[0] = 0
        self.assertEqual(self.order(v, 0, 4)[0], SW_ROW)

    def test_only_a_connected_device_keeps_the_input(self):
        live = self.d.ILCT_DinSeatLive
        CONNECTED, ASSIGNED, ACT_PAD, ACT_KBM = 0x01, 0x02, 0x01, 0x02
        self.assertEqual(live(ASSIGNED, 0), 0, 'a configured pad that is unplugged: stock input')
        self.assertEqual(live(0, 0), 0)
        self.assertEqual(live(CONNECTED | ASSIGNED, 0), 1)
        self.assertEqual(live(0, ACT_PAD), 1)
        self.assertEqual(live(ASSIGNED, ACT_KBM), 1, 'the keyboard')


class InputDriverTest(InputCase):
    def test_sync_seeds_from_the_game(self):
        v = din_view(PAGE_TOP, framed_cursor=3)
        drv = self.driver(v, din_boxes())
        self.assertEqual((drv.list, drv.top, drv.page, drv.box, drv.box_member), (LIST_W, 3, PAGE_TOP, 0, 0))
        pick = din_view(PAGE_PICK, panel_cursor=2)
        self.d.ILCT_DinSync(ctypes.byref(drv), ctypes.byref(pick), ctypes.byref(din_boxes()))
        self.assertEqual((drv.page, drv.box, drv.box_member), (PAGE_PICK, 2, 2), 'the panel cursor names the member')
        other = self.driver(din_view(PAGE_TOP), din_boxes())
        party_page = din_view(PAGE_PARTY, panel_cursor=2)
        party_page.row_index[2] = 4
        self.d.ILCT_DinSync(ctypes.byref(other), ctypes.byref(party_page), ctypes.byref(din_boxes()))
        self.assertEqual(other.box_member, 4, "row 2's window carries info index 4: member 4, as 0x284C90 reads it")
        moved = din_boxes((0, 1, 4, 3, 2, 5))
        self.d.ILCT_DinSync(ctypes.byref(drv), ctypes.byref(pick), ctypes.byref(moved))
        self.assertEqual((drv.box, drv.box_member), (4, 2), 'the formation moved the member: the cursor follows')
        other = din_view(PAGE_TOP, list=LIST_W + 0x100, framed_cursor=1)
        self.d.ILCT_DinSync(ctypes.byref(drv), ctypes.byref(other), ctypes.byref(moved))
        self.assertEqual((drv.list, drv.top), (LIST_W + 0x100, 1), 'a new list seeds again')
        drv.top = 5
        same = din_view(PAGE_TOP, list=LIST_W + 0x100, framed_cursor=0)
        self.d.ILCT_DinSync(ctypes.byref(drv), ctypes.byref(same), ctypes.byref(moved))
        self.assertEqual(drv.top, 5, 'the same records: our cursor stays')
        swapped = din_view(PAGE_TOP, list=LIST_W + 0x100, framed_cursor=0, count=8)
        swapped.text_id[0] = 0x700
        self.d.ILCT_DinSync(ctypes.byref(drv), ctypes.byref(swapped), ctypes.byref(moved))
        self.assertEqual(drv.top, 0, 'other records: seeded again')

    def test_top_page_moves_and_highlights(self):
        v, b = din_view(), din_boxes()
        drv = self.driver(v, b)
        self.assertEqual(self.plan(drv, v, b, CMD_DOWN), (RES_DONE, 0, [(CALL_NOTIFY, LIST_W, EV_MOVE, 1, 0),
                                                                       (CALL_SOUND, 1, 0, 0, 0)]))
        self.plan(drv, v, b, CMD_UP)
        res = self.plan(drv, v, b, CMD_UP)
        self.assertEqual(res[2][0], (CALL_NOTIFY, LIST_W, EV_MOVE, len(TEXTS) - 1, 0), 'wraps to the last command')
        self.assertEqual(self.plan(drv, v, b, CMD_LEFT), (RES_DONE, 0, []))

    def test_top_page_confirm_and_close(self):
        v, b = din_view(), din_boxes()
        drv = self.driver(v, b)
        drv.top = 2
        self.assertEqual(self.plan(drv, v, b, CMD_CONFIRM),
                         (RES_DONE, 0, [(CALL_NOTIFY, LIST_W, EV_CONFIRM, 2, CF_STOP_IF_REFUSED),
                                        (CALL_SOUND, 2, 0, 0, 0), (CALL_SOUND, 5, 0, 0, CF_IF_REFUSED)]))
        self.assertEqual(drv.pick_text, TEXT_EQUIP)
        muted = din_view(refused_sound=-1)
        self.assertEqual(len(self.plan(drv, muted, b, CMD_CONFIRM)[2]), 2, 'framed +0xE0 0x400000: no refusal sound')
        ok = din_view()
        ok.row_flags[3] = 0
        self.assertEqual(self.plan(drv, ok, b, CMD_BACK), (RES_DONE, 0, [(CALL_NOTIFY, LIST_W, EV_BACK, 0, 0)]),
                         'no sound of ours: the close plays its own')
        self.assertEqual(self.plan(drv, ok, b, CMD_CLOSE), (RES_DONE, 0, [(CALL_NOTIFY, LIST_W, EV_BACK, 0, 0)]),
                         'the close shortcut')

    def test_a_refused_close_goes_through_on_a_second_back(self):
        v, b = din_view(), din_boxes()
        drv = self.driver(v, b)
        buzz = (RES_DONE, DROP_PARTY, [(CALL_SOUND, 5, 0, 0, 0)])
        self.assertEqual(self.plan(drv, v, b, CMD_BACK, NOW), buzz, 'stock refuses four actives: the buzzer')
        self.assertEqual(self.plan(drv, v, b, CMD_BACK, NOW + 1500)[2], [(CALL_NOTIFY, LIST_W, EV_BACK, 0, 0)],
                         'the game decides on a second Back (its popup)')
        self.assertEqual(self.plan(drv, v, b, CMD_BACK, NOW + 1600), buzz, 'a fresh refusal again')
        self.assertEqual(self.plan(drv, v, b, CMD_BACK, NOW + 1600 + 2001), buzz, 'too late for the second')

    def test_licenses_takes_our_member_pick_then_the_remembered_row(self):
        v, b = din_view(), din_boxes()
        drv = self.driver(v, b)
        drv.top = 3
        self.assertEqual(self.plan(drv, v, b, CMD_CONFIRM), (RES_DONE, 0, [(CALL_SOUND, 2, 0, 0, 0)]))
        self.assertEqual(drv.sub, SUB_LICENSES, 'no game call: the game stays on its top page')
        self.plan(drv, v, b, CMD_RIGHT)
        self.plan(drv, v, b, CMD_RIGHT)
        self.assertEqual((drv.box, drv.box_member), (2, 2))
        res = self.plan(drv, v, b, CMD_CONFIRM)
        self.assertEqual(res, (RES_DONE, 0, [(CALL_MEMORY, 6, 4, 2, 0), (CALL_NOTIFY, LIST_W, EV_CONFIRM, 3, 1),
                                             (CALL_SOUND, 2, 0, 0, 0), (CALL_SOUND, 5, 0, 0, CF_IF_REFUSED)]))
        self.assertEqual(drv.sub, SUB_NONE)
        drv.sub = SUB_LICENSES
        self.assertEqual(self.plan(drv, v, b, CMD_BACK), (RES_DONE, 0, [(CALL_SOUND, 3, 0, 0, 0)]))
        self.assertEqual(drv.sub, SUB_NONE, 'Back leaves our pick only')

    def test_licenses_refuses_an_ineligible_member(self):
        v = din_view()
        v.member[2], v.info_flags[2] = 9, 0x02
        b = din_boxes((0, 1, 9, 3, 4, 5))
        drv = self.driver(v, b)
        drv.top, drv.sub, drv.box, drv.box_member = 3, SUB_LICENSES, 2, 9
        self.assertEqual(self.plan(drv, v, b, CMD_CONFIRM), (RES_DONE, DROP_INELIGIBLE, [(CALL_SOUND, 5, 0, 0, 0)]),
                         'the game would silently take another member: the buzzer')
        v.eligible_any = 1
        self.assertEqual(self.plan(drv, v, b, CMD_CONFIRM)[0], RES_DONE)

    def test_member_pick(self):
        v, b = din_view(PAGE_PICK, panel_cursor=1), din_boxes()
        drv = self.driver(v, b)
        drv.pick_text = TEXT_STATUS
        self.assertEqual(self.plan(drv, v, b, CMD_RIGHT), (RES_DONE, 0, [(CALL_SOUND, 1, 0, 0, 0)]))
        self.assertEqual(self.plan(drv, v, b, CMD_CONFIRM),
                         (RES_DONE, 0, [(CALL_PANEL_ROW, 2, 0, 0, 0), (CALL_SOUND, 2, 0, 0, 0),
                                        (CALL_PANEL_MODE, 3, (1 << 64) - 1, 0, 0)]))
        busy = din_view(PAGE_PICK, panel_pending=1)
        self.assertEqual(self.plan(drv, busy, b, CMD_CONFIRM), (RES_WAIT, 0, []), 'a toggle slide still runs')
        unread = din_view(PAGE_PICK, rows_ok=0)
        self.assertEqual(self.plan(drv, unread, b, CMD_CONFIRM), (RES_DROP, DROP_NO_ROWS, []),
                         '0x285A10 writes all nine rows')
        self.assertEqual(self.plan(drv, v, b, CMD_CLOSE), (RES_DONE, 0, []), 'no close shortcut off the top page')
        self.assertEqual(self.plan(drv, v, b, CMD_BACK),
                         (RES_DONE, 0, [(CALL_SOUND, 3, 0, 0, 0), (CALL_PANEL_MODE, 4, (1 << 64) - 1, 0, 0)]))

    def test_member_pick_for_equip_applies_the_live_rule(self):
        v = din_view(PAGE_PICK)
        v.member[1], v.info_flags[1] = 7, 0x02
        b = din_boxes((0, 7, 2, 3, 4, 5))
        drv = self.driver(v, b)
        drv.pick_text, drv.box, drv.box_member = TEXT_EQUIP, 1, 7
        self.assertEqual(self.plan(drv, v, b, CMD_CONFIRM), (RES_DONE, DROP_INELIGIBLE, [(CALL_SOUND, 5, 0, 0, 0)]))
        drv.pick_text = TEXT_STATUS
        self.assertEqual(self.plan(drv, v, b, CMD_CONFIRM)[0], RES_DONE, 'Status takes the guest')
        v.chosen_text = TEXT_EQUIP
        self.assertEqual(self.plan(drv, v, b, CMD_CONFIRM)[:2], (RES_DONE, DROP_INELIGIBLE),
                         "the game's own record [list +0x268] wins over ours")

    def walk(self, drv, v, b, *cmds):
        out = []
        for c in cmds:
            self.plan(drv, v, b, c)
            out.append(drv.box)
        return out

    def test_party_page_moves_over_the_drawn_cards(self):
        v, b = din_view(PAGE_PARTY), din_boxes((0, 1, 2, 3, 4, 5, 6))
        v.member[6] = 6
        drv = self.driver(v, b)
        self.assertEqual(drv.box, 0)
        self.assertEqual(self.walk(drv, v, b, *[CMD_RIGHT] * 7), [1, 2, 3, 4, 5, 6, 0],
                         'Right: the clusters left to right, then the reserve column top to bottom, wrapping')
        self.assertEqual(self.walk(drv, v, b, CMD_LEFT), [6])
        self.assertEqual(self.walk(drv, v, b, CMD_LEFT, CMD_LEFT, CMD_LEFT, CMD_LEFT), [5, 4, 3, 2])
        self.assertEqual(self.walk(drv, v, b, CMD_DOWN), [2], 'Down in the cluster row: nothing below')
        self.assertEqual(self.plan(drv, v, b, CMD_DOWN), (RES_DONE, 0, []), 'no move, no sound')
        self.assertEqual(self.walk(drv, v, b, CMD_UP), [4], 'Up enters the column at the card last visited')
        self.assertEqual(self.walk(drv, v, b, CMD_UP, CMD_DOWN, CMD_DOWN), [4, 5, 6], 'the top card: nothing above')
        self.assertEqual(self.walk(drv, v, b, CMD_DOWN), [2], "Down off the column's bottom: the cluster last visited")
        self.assertEqual(self.walk(drv, v, b, CMD_UP), [6])
        self.assertEqual(self.plan(drv, v, b, CMD_RIGHT), (RES_DONE, 0, [(CALL_SOUND, 1, 0, 0, 0)]),
                         'Left and Right only move: nothing is toggled')
        fresh_drv = self.driver(v, b)
        self.assertEqual(self.walk(fresh_drv, v, b, CMD_UP, CMD_DOWN), [6, 0],
                         'no reserve card visited yet: the bottom one; Down returns to the cluster it came from')
        self.walk(fresh_drv, v, b, CMD_UP)
        fresh_drv.last_active = NO_MEMBER
        self.assertEqual(self.walk(fresh_drv, v, b, CMD_DOWN), [3], 'no cluster visited: the rightmost')
        few = din_boxes((0, 1, 2, NO_MEMBER, 4, 5))
        drv = self.driver(v, few)
        self.assertEqual(self.walk(drv, v, few, CMD_RIGHT, CMD_RIGHT, CMD_RIGHT, CMD_RIGHT, CMD_RIGHT),
                         [1, 2, 4, 5, 0], 'an empty cluster slot is skipped')
        self.assertEqual(self.walk(drv, v, few, CMD_UP), [5])
        none = din_boxes((0, 1, 2, 3))
        drv = self.driver(v, none)
        self.assertEqual(self.walk(drv, v, none, CMD_UP, CMD_RIGHT), [0, 1], 'no reserve: Up stays')

    def test_party_page_marks_then_swaps_through_the_toggle(self):
        v, b = din_view(PAGE_PARTY, close_stock=0), din_boxes()
        drv = self.driver(v, b)
        self.assertEqual(self.plan(drv, v, b, CMD_CONFIRM), (RES_DONE, 0, [(CALL_SOUND, 2, 0, 0, 0)]))
        self.assertEqual(drv.mark, 0, 'A marks the member under the cursor')
        self.assertEqual(self.plan(drv, v, b, CMD_CONFIRM), (RES_DONE, 0, [(CALL_SOUND, 3, 0, 0, 0)]))
        self.assertEqual(drv.mark, NO_MEMBER, 'A on the marked member again unmarks it')
        self.plan(drv, v, b, CMD_CONFIRM)
        self.walk(drv, v, b, CMD_UP)
        self.assertEqual((drv.box, drv.box_member), (5, 5))
        self.assertEqual(self.plan(drv, v, b, CMD_CONFIRM, NOW), (RES_DONE, 0, [(CALL_TOGGLE, PANEL_W, ROW_W[0], 0, 0)]),
                         'four actives under the limit of four: the leave goes first')
        self.assertEqual((drv.swapping, drv.swap_first, drv.swap_second, drv.first_was_in, drv.mark),
                         (1, 0, 5, 1, NO_MEMBER))
        self.assertEqual(self.plan(drv, v, b, CMD_CONFIRM), (RES_WAIT, 0, []), 'A waits for the swap')
        self.assertEqual(self.plan(drv, v, b, CMD_LEFT), (RES_DONE, 0, [(CALL_SOUND, 1, 0, 0, 0)]),
                         'the cursor still moves')
        self.assertEqual(self.step(drv, din_view(PAGE_PARTY, close_stock=0, panel_pending=1)), (RES_WAIT, 0, []))
        after = din_view(PAGE_PARTY, close_stock=0)
        after.row_flags[0] = 0
        self.assertEqual(self.step(drv, after), (RES_DONE, 0, [(CALL_TOGGLE, PANEL_W, ROW_W[5], 0, 0)]),
                         'the first toggle settled (+0x116 == 0, its row flipped): the second')
        self.assertEqual((drv.swapping, drv.swap_first), (0, NO_MEMBER))
        self.assertEqual(self.step(drv, after), (RES_WAIT, 0, []), 'nothing under way')

    def step(self, drv, v, now=NOW + 50, boxes=None):
        p = DinPlan()
        b = boxes if boxes is not None else din_boxes()
        self.d.ILCT_DinPending(ctypes.byref(drv), ctypes.byref(v), ctypes.byref(b), now, ctypes.byref(p))
        return p.result, p.why, [(p.calls[k].id, p.calls[k].a, p.calls[k].b, p.calls[k].c, p.calls[k].flags)
                                 for k in range(p.n)]

    def swapping(self, close_stock=0):
        v, b = din_view(PAGE_PARTY, close_stock=close_stock), din_boxes()
        drv = self.driver(v, b)
        self.plan(drv, v, b, CMD_CONFIRM)
        self.walk(drv, v, b, CMD_LEFT, CMD_LEFT)
        self.assertEqual(drv.box_member, 4)
        res = self.plan(drv, v, b, CMD_CONFIRM, NOW)
        self.assertEqual(res[2][0][0], CALL_TOGGLE)
        return drv

    def test_a_swap_with_the_join_first(self):
        v, b = din_view(PAGE_PARTY, close_stock=0), din_boxes()
        v.row_flags[3] = 0
        b = din_boxes((0, 1, 2, NO_MEMBER, 3, 4, 5))
        drv = self.driver(v, b)
        self.plan(drv, v, b, CMD_CONFIRM)
        self.walk(drv, v, b, CMD_UP)
        self.assertEqual(drv.box_member, 5)
        self.assertEqual(self.plan(drv, v, b, CMD_CONFIRM)[2], [(CALL_TOGGLE, PANEL_W, ROW_W[5], 0, 0)],
                         'three of four: the reserve member joins first')
        after = din_view(PAGE_PARTY, close_stock=0)
        after.row_flags[3], after.row_flags[5] = 0, 0x08
        self.assertEqual(self.step(drv, after)[2], [(CALL_TOGGLE, PANEL_W, ROW_W[0], 0, 0)])

    def test_a_swap_the_game_refused_sends_no_second_toggle(self):
        drv = self.swapping()
        self.assertEqual(self.step(drv, din_view(PAGE_PARTY, close_stock=0)), (RES_DROP, DROP_SWAP, []),
                         'nothing pending and the row unchanged: the game refused the first, nothing to undo')
        self.assertEqual(drv.swapping, SWAP_NONE)

    @staticmethod
    def flipped(**kw):
        v = din_view(PAGE_PARTY, close_stock=0, **kw)
        v.row_flags[0] = 0
        return v

    def test_a_slow_formation_reload_still_completes_the_swap(self):
        drv = self.swapping()
        reload = self.flipped(list_state=7)
        sliding = self.flipped(panel_pending=1)
        for t in range(0, 6000, 500):
            self.assertEqual(self.step(drv, reload if t % 1000 else sliding, NOW + t), (RES_WAIT, 0, []), t)
        self.assertEqual(drv.swap_ms, 0, 'the clock runs only while the Party page is ready')
        self.assertEqual(self.step(drv, self.flipped(), NOW + 6000), (RES_DONE, 0, [(CALL_TOGGLE, PANEL_W, ROW_W[4], 0, 0)]),
                         'six seconds of reload, then the second toggle')
        self.assertEqual(drv.swapping, SWAP_NONE)

    def test_a_second_member_without_its_row_undoes_the_first(self):
        drv = self.swapping()
        v = self.flipped()
        v.row_index[4] = 7
        self.assertEqual(self.step(drv, v), (RES_DONE, DROP_REFUSED, [(CALL_TOGGLE, PANEL_W, ROW_W[0], 0, 0),
                                                                      (CALL_SOUND, 5, 0, 0, 0)]))
        self.assertEqual(drv.swapping, SWAP_NONE)

    def test_a_first_member_without_its_row_waits_then_gives_up(self):
        drv = self.swapping()
        v = self.flipped()
        v.row_index[0] = 7
        self.assertEqual(self.step(drv, v, NOW + 100)[0], RES_WAIT)
        self.assertEqual(self.step(drv, v, NOW + 100 + SWAP_WAIT_MS)[0], RES_WAIT)
        self.assertEqual(self.step(drv, self.flipped(), NOW + 100 + SWAP_WAIT_MS)[2],
                         [(CALL_TOGGLE, PANEL_W, ROW_W[4], 0, 0)], 'the row reads again in time: the swap completes')
        drv = self.swapping()
        self.step(drv, v, NOW + 100)
        self.assertEqual(self.step(drv, v, NOW + 101 + SWAP_WAIT_MS), (RES_DONE, DROP_ROW, [(CALL_SOUND, 5, 0, 0, 0)]))
        self.assertEqual(drv.swapping, SWAP_NONE)

    def test_a_give_back_turns_the_swap_into_its_undo(self):
        drv = self.swapping()
        v = self.flipped()
        v.row_index[0] = 7
        self.step(drv, v, NOW + 100)
        self.d.ILCT_DinPaused(ctypes.byref(drv))
        self.assertEqual((drv.swapping, drv.swap_ms), (SWAP_UNDO, 0),
                         'stock input may have moved either member: no second toggle, the clock stopped')
        self.assertEqual(self.step(drv, v, NOW + 3000)[0], RES_WAIT, 'resumed: the clock starts again')
        self.assertEqual(self.step(drv, v, NOW + 3000 + SWAP_WAIT_MS)[0], RES_WAIT)
        self.assertEqual(self.step(drv, v, NOW + 3001 + SWAP_WAIT_MS), (RES_DONE, DROP_SWAP, [(CALL_SOUND, 5, 0, 0, 0)]))
        drv = self.swapping()
        self.d.ILCT_DinPaused(ctypes.byref(drv))
        self.assertEqual(self.step(drv, self.flipped()), (RES_DONE, DROP_REFUSED, [(CALL_TOGGLE, PANEL_W, ROW_W[0], 0, 0),
                                                                                   (CALL_SOUND, 5, 0, 0, 0)]),
                         'the first row still flipped: it toggles back')
        drv = self.swapping()
        self.d.ILCT_DinPaused(ctypes.byref(drv))
        self.assertEqual(self.step(drv, din_view(PAGE_PARTY, close_stock=0)), (RES_DROP, DROP_SWAP, []),
                         'the player already put member 0 back: ends quietly, no toggle')
        self.assertEqual(drv.swapping, SWAP_NONE)
        drv = self.swapping()
        self.d.ILCT_DinPaused(ctypes.byref(drv))
        moved = self.flipped()
        moved.row_flags[4] = 0x08
        self.assertEqual(self.step(drv, moved, NOW + 100), (RES_WAIT, 0, []),
                         'the player moved member 4 in: four actives, member 0 cannot rejoin, member 4 is left alone')
        self.assertEqual(self.step(drv, moved, NOW + 101 + SWAP_WAIT_MS), (RES_DONE, DROP_SWAP, [(CALL_SOUND, 5, 0, 0, 0)]))

    def test_leaving_the_party_page_mid_swap_undoes_it_on_return(self):
        drv = self.swapping()
        top = din_view(PAGE_TOP, close_stock=0)
        top.row_flags[0] = 0
        self.d.ILCT_DinSync(ctypes.byref(drv), ctypes.byref(top), ctypes.byref(din_boxes()))
        self.assertEqual(drv.swapping, SWAP_UNDO, 'the second is never sent from another page')
        self.assertEqual(self.step(drv, top, NOW + 9000)[0], RES_WAIT, 'no toggle off the Party page')
        back = self.flipped()
        self.d.ILCT_DinSync(ctypes.byref(drv), ctypes.byref(back), ctypes.byref(din_boxes()))
        self.assertEqual(self.step(drv, back, NOW + 9100), (RES_DONE, DROP_REFUSED,
                                                            [(CALL_TOGGLE, PANEL_W, ROW_W[0], 0, 0),
                                                             (CALL_SOUND, 5, 0, 0, 0)]),
                         'the Party page again: member 0 toggles back')
        drv = self.swapping()
        self.d.ILCT_DinSync(ctypes.byref(drv), ctypes.byref(top), ctypes.byref(din_boxes()))
        restored = din_view(PAGE_PARTY, close_stock=0)
        self.d.ILCT_DinSync(ctypes.byref(drv), ctypes.byref(restored), ctypes.byref(din_boxes()))
        self.assertEqual(self.step(drv, restored), (RES_DROP, DROP_SWAP, []), 'already as it was: nothing to undo')

    def test_an_undo_the_game_would_refuse_waits_then_buzzes(self):
        drv = self.swapping()
        v = self.flipped()
        v.info_flags[4] = v.info_flags[0] = 0x20000
        self.assertEqual(self.step(drv, v, NOW + 100), (RES_WAIT, 0, []), 'member 0 is locked now: wait')
        self.assertEqual(drv.swapping, SWAP_UNDO)
        free = self.flipped()
        free.info_flags[4] = 0x20000
        self.assertEqual(self.step(drv, free, NOW + 200)[2], [(CALL_TOGGLE, PANEL_W, ROW_W[0], 0, 0),
                                                             (CALL_SOUND, 5, 0, 0, 0)])
        drv = self.swapping()
        self.step(drv, v, NOW + 100)
        self.assertEqual(self.step(drv, v, NOW + 101 + SWAP_WAIT_MS), (RES_DONE, DROP_SWAP, [(CALL_SOUND, 5, 0, 0, 0)]))
        self.assertEqual(drv.swapping, SWAP_NONE)

    def test_a_second_member_that_can_no_longer_move_undoes_the_first(self):
        drv = self.swapping()
        after = din_view(PAGE_PARTY, close_stock=0)
        after.row_flags[0] = 0
        after.info_flags[4] = 0x20000
        self.assertEqual(self.step(drv, after), (RES_DONE, DROP_REFUSED, [(CALL_TOGGLE, PANEL_W, ROW_W[0], 0, 0),
                                                                          (CALL_SOUND, 5, 0, 0, 0)]),
                         'member 0 goes back, the buzzer')
        self.assertEqual(drv.swapping, 0)

    def test_party_page_refusals_buzz_before_any_toggle(self):
        v, b = din_view(PAGE_PARTY, close_stock=0), din_boxes()
        v.info_flags[0] = 0x20000
        drv = self.driver(v, b)
        buzz = (RES_DONE, DROP_REFUSED, [(CALL_SOUND, 5, 0, 0, 0)])
        self.assertEqual(self.plan(drv, v, b, CMD_CONFIRM), buzz, 'a locked member cannot be marked')
        self.assertEqual(drv.mark, NO_MEMBER)
        self.walk(drv, v, b, CMD_RIGHT)
        self.plan(drv, v, b, CMD_CONFIRM)
        self.assertEqual(drv.mark, 1)
        self.walk(drv, v, b, CMD_LEFT)
        self.assertEqual(self.plan(drv, v, b, CMD_CONFIRM), buzz, 'two actives: no reorder')
        self.assertEqual(drv.mark, 1, 'the mark stays for another try')
        self.walk(drv, v, b, CMD_UP)
        stock = din_view(PAGE_PARTY, close_stock=1)
        self.assertEqual(self.plan(drv, stock, b, CMD_CONFIRM), buzz, 'stock: four actives, a fourth stays after one leaves')
        locked = din_view(PAGE_PARTY, close_stock=0, locks=0x04)
        self.assertEqual(self.plan(drv, locked, b, CMD_CONFIRM), buzz, 'party change locked')
        self.assertEqual(drv.swapping, 0)

    def test_party_page_x_removes_and_a_fills_a_free_slot(self):
        v, b = din_view(PAGE_PARTY, close_stock=0), din_boxes()
        drv = self.driver(v, b)
        self.assertEqual(self.plan(drv, v, b, CMD_REMOVE), (RES_DONE, 0, [(CALL_TOGGLE, PANEL_W, ROW_W[0], 0, 0)]),
                         'X: the active member under the cursor goes to the reserve')
        self.walk(drv, v, b, CMD_UP)
        self.assertEqual(self.plan(drv, v, b, CMD_REMOVE)[2], [(CALL_SOUND, 5, 0, 0, 0)], 'X on a reserve card buzzes')
        three = din_view(PAGE_PARTY, close_stock=0)
        three.row_flags[0] = 0
        b3 = din_boxes((1, 2, 3, NO_MEMBER, 0, 4, 5))
        drv = self.driver(three, b3)
        self.walk(drv, three, b3, CMD_UP)
        self.assertEqual(self.plan(drv, three, b3, CMD_CONFIRM),
                         (RES_DONE, 0, [(CALL_TOGGLE, PANEL_W, ROW_W[drv.box_member], 0, 0)]),
                         'a free slot: A on a reserve member adds it at once, nothing marked')
        self.assertEqual(drv.mark, NO_MEMBER)
        one = din_view(PAGE_PARTY, close_stock=0)
        for k in (1, 2, 3):
            one.row_flags[k] = 0
        b1 = din_boxes((0, NO_MEMBER, NO_MEMBER, NO_MEMBER, 1, 2, 3, 4, 5))
        drv = self.driver(one, b1)
        self.assertEqual(self.plan(drv, one, b1, CMD_REMOVE)[2], [(CALL_SOUND, 5, 0, 0, 0)],
                         'the last active member stays')

    def test_party_page_b_cancels_the_mark_then_leaves(self):
        v, b = din_view(PAGE_PARTY), din_boxes()
        drv = self.driver(v, b)
        self.plan(drv, v, b, CMD_CONFIRM)
        self.assertEqual(self.plan(drv, v, b, CMD_BACK), (RES_DONE, 0, [(CALL_SOUND, 3, 0, 0, 0)]), 'B cancels')
        self.assertEqual(drv.mark, NO_MEMBER)
        self.assertEqual(self.plan(drv, v, b, CMD_BACK),
                         (RES_DONE, 0, [(CALL_SOUND, 3, 0, 0, 0), (CALL_PANEL_MODE, 4, (1 << 64) - 1, 0, 0)]),
                         'nothing marked: B leaves the Party page')
        self.plan(drv, v, b, CMD_CONFIRM)
        self.d.ILCT_DinSync(ctypes.byref(drv), ctypes.byref(din_view(PAGE_TOP)), ctypes.byref(b))
        self.assertEqual(drv.mark, NO_MEMBER, 'leaving the page drops the mark')

    def test_party_page_waits_for_the_slide_and_the_cards(self):
        v, b = din_view(PAGE_PARTY, close_stock=0), din_boxes()
        drv = self.driver(v, b)
        busy = din_view(PAGE_PARTY, close_stock=0, panel_pending=1)
        self.assertEqual(self.plan(drv, busy, b, CMD_CONFIRM), (RES_WAIT, 0, []), 'waits for +0x116 == 0')
        self.plan(drv, v, b, CMD_CONFIRM)
        self.walk(drv, v, b, CMD_UP)
        gone = din_view(PAGE_PARTY, close_stock=0)
        gone.member[5] = -1
        self.assertEqual(self.plan(drv, gone, b, CMD_CONFIRM), (RES_DROP, DROP_EMPTY, []))
        bad = din_view(PAGE_PARTY, close_stock=0)
        bad.row_index[5] = 7
        self.assertEqual(self.plan(drv, bad, b, CMD_CONFIRM), (RES_DROP, DROP_ROW, []))

    @staticmethod
    def lagging():
        v = din_view(PAGE_PARTY, close_stock=0)
        v.row_flags[5] = 0x08
        v.row_flags[3] = 0
        return v

    def held(self):
        v, b = din_view(PAGE_PARTY, close_stock=0), din_boxes()
        drv = self.driver(v, b)
        self.plan(drv, v, b, CMD_CONFIRM)
        self.walk(drv, v, b, CMD_UP)
        self.assertEqual(self.plan(drv, self.lagging(), b, CMD_CONFIRM, NOW), (RES_DONE, 0, []),
                         'the rows moved member 5 in, its card is still drawn in the reserve: the A is held')
        self.assertEqual(drv.held, 5)
        return drv

    def test_an_a_held_for_the_cards_runs_once_they_catch_up(self):
        drv = self.held()
        self.assertEqual(self.plan(drv, self.lagging(), din_boxes(), CMD_CONFIRM), (RES_WAIT, 0, []),
                         'other commands wait behind it')
        self.assertEqual(self.plan(drv, self.lagging(), din_boxes(), CMD_RIGHT)[0], RES_DONE, 'the cursor still moves')
        self.assertEqual(self.step(drv, self.lagging(), NOW + 500), (RES_WAIT, 0, []), 'still lagging')
        caught = din_boxes((0, 1, 2, 5, 3, 4))
        self.assertEqual(self.step(drv, self.lagging(), NOW + 600, caught), (RES_DONE, DROP_REFUSED,
                                                                             [(CALL_SOUND, 5, 0, 0, 0)]),
                         'drawn now: both members active, no reorder')
        self.assertEqual(drv.held, NO_MEMBER)
        drv = self.held()
        v = din_view(PAGE_PARTY, close_stock=0)
        self.assertEqual(self.step(drv, v, NOW + 600), (RES_DONE, 0, [(CALL_TOGGLE, PANEL_W, ROW_W[0], 0, 0)]),
                         'the rows went back to what is drawn: the swap starts')

    def test_an_a_held_too_long_buzzes(self):
        drv = self.held()
        self.assertEqual(self.step(drv, self.lagging(), NOW + CARDS_WAIT_MS)[0], RES_WAIT)
        self.assertEqual(self.step(drv, self.lagging(), NOW + CARDS_WAIT_MS + 1), (RES_DONE, DROP_REFUSED,
                                                                                   [(CALL_SOUND, 5, 0, 0, 0)]))
        self.assertEqual((drv.held, drv.mark), (NO_MEMBER, 0), 'the mark stays for another try')
        drv = self.held()
        self.d.ILCT_DinPaused(ctypes.byref(drv))
        self.assertEqual(drv.held, NO_MEMBER, 'a give-back drops the held A')

    def test_a_lock_drawn_on_x_refuses_x_and_never_moves_y(self):
        VAAN, ASHE, FRAN, BALTHIER, BASCH, PENELO = range(6)
        v = din_view(PAGE_PARTY, close_stock=0)
        for k in range(DIN_ROWS):
            v.row_flags[k] = 0x08 if k in (VAAN, BALTHIER, BASCH, PENELO) else 0
        v.info_flags[PENELO] = 0x20000
        b = din_boxes((PENELO, VAAN, BALTHIER, BASCH, FRAN, ASHE))
        self.assertNotEqual(b.member[0], v.member[0], 'card 0 is Penelo, row 0 is Vaan')
        drv = self.driver(v, b)
        self.assertEqual((drv.box, drv.box_member), (0, PENELO), "the cursor on Penelo's card")
        buzz = (RES_DONE, DROP_REFUSED, [(CALL_SOUND, 5, 0, 0, 0)])
        self.assertEqual(self.plan(drv, v, b, CMD_CONFIRM), buzz, 'her own lock refuses her')
        self.walk(drv, v, b, CMD_UP)
        self.assertEqual(self.plan(drv, v, b, CMD_CONFIRM), (RES_DONE, 0, [(CALL_SOUND, 2, 0, 0, 0)]))
        self.assertEqual(drv.mark, ASHE)
        self.walk(drv, v, b, CMD_DOWN)
        self.assertEqual(drv.box_member, PENELO, 'back to her card')
        self.assertEqual(self.plan(drv, v, b, CMD_CONFIRM), buzz, 'a swap with her is refused before any toggle')
        self.walk(drv, v, b, CMD_RIGHT, CMD_RIGHT)
        self.assertEqual(drv.box_member, BALTHIER)
        self.assertEqual(self.plan(drv, v, b, CMD_CONFIRM)[2], [(CALL_TOGGLE, PANEL_W, ROW_W[BALTHIER], 0, 0)],
                         "Balthier moves only from his own card, through his own row")

    def test_a_box_with_no_drawn_card_is_skipped(self):
        v, b = din_view(PAGE_PICK), din_boxes()
        b.slot[2] = 0xFF
        drv = self.driver(v, b)
        drv.box, drv.box_member = 1, 1
        self.plan(drv, v, b, CMD_RIGHT)
        self.assertEqual(drv.box, 3, 'the cursor never rests on an undrawn member')
        drv.box, drv.box_member = 2, 2
        self.d.ILCT_DinSync(ctypes.byref(drv), ctypes.byref(v), ctypes.byref(b))
        self.assertNotEqual(drv.box, 2)

    def test_nothing_runs_when_vanilla_would_not_deliver(self):
        b = din_boxes()
        for v in (din_view(deliver=0), din_view(framed_state=0), din_view(PAGE_PICK, panel_mode=1)):
            drv = self.driver(din_view(), b)
            self.assertEqual(self.plan(drv, v, b, CMD_DOWN), (RES_WAIT, 0, []))
            self.assertEqual(drv.top, 0, 'our cursor waits with the command')


class InputHookTest(InputCase):
    LOW, HIGH = 0x282000, 0x22CC000

    def setUp(self):
        d = self.d
        d.ILCT_DinReset()
        d.ILCT_DioReset()
        d.ILCT_NdReset()
        self.mem = ctypes.create_string_buffer(self.HIGH - self.LOW)
        self.base = ctypes.addressof(self.mem) - self.LOW + 0x120000
        d.ILCT_DinSetBase(self.base)
        d.ILCT_NdSetBase(self.base)
        d.ILCT_DinUseStubs(1, 0)
        d.ILCT_DinForceArmed(1)
        d.ILCT_DinForceCoop(1)
        d.ILCT_DinForceDrawing(1)
        d.ILCT_DinForcePad(1)
        d.ILCT_DioSetEnabled(1)
        self.poke(GAME_MODE, bytes([3]))
        self.poke(FRONTEND_ID, struct.pack('<I', 2))
        self.poke(FRONTEND_FLAG, struct.pack('<I', 1))
        self.poke(CLOSE_CHECK, STOCK_CLOSE)
        self.poke(ELIGIBLE_CHECK, STOCK_ELIGIBLE)
        self.poke(TOGGLE_GUEST_CHECK, STOCK_GUEST_TOGGLE)
        self.bufs = []
        self.root = self.window(0, 0x009)
        self.list = self.window(LIST_HANDLER, 0x009 | 0x10, parent=self.root, size=0x300)
        self.framed = self.window(FRAMED_HANDLER, 0x009, parent=self.list)
        self.panel = self.window(PANEL_HANDLER, 0x009, parent=self.root, size=0x200)
        self.popup = self.window(0x2CE370, 0x009, parent=self.list)
        self.page = self.window(0x2C2280, 0x009, parent=self.root)
        self.mgr = self.buf(0xE00)
        self.records = self.buf(12 * 0x20)
        self.infos = [self.buf(0x80) for _ in range(DIN_ROWS)]
        self.rows = [self.window(STATS_HANDLER, 0x009, parent=self.panel) for _ in range(DIN_ROWS)]
        self.put(self.list, 0xC0, '<I', 0)
        self.put(self.list, 0x260, '<Q', self.framed)
        self.put(self.list, 0xD0, '<I', len(TEXTS))
        self.put(self.list, 0xD8, '<Q', self.records)
        for k, t in enumerate(TEXTS):
            self.put(self.records, 0x20 * k, '<I', t)
        self.put(self.framed, 0xE0, '<I', 0x200000)
        self.put(self.framed, 0xF4, '<I', 1)
        self.put(self.panel, 0x110, '<H', 0)
        self.put(self.panel, 0x114, '<h', -1)
        for k in range(DIN_ROWS):
            self.put(self.panel, 0xC0 + 8 * k, '<Q', self.rows[k])
            self.put(self.rows[k], 0xC0, '<i', k)
            self.put(self.rows[k], 0xFC, '<I', 0x08 if k < 3 else 0)
            self.put(self.mgr, 0xAC8 + 8 * k, '<Q', self.infos[k])
            self.put(self.infos[k], 0x60, '<h', k if k < 6 else -1)
        self.put(self.mgr, 0xD8, '<Q', self.list)
        self.put(self.mgr, 0xF8, '<Q', self.panel)
        self.poke(MANAGER_PTR, struct.pack('<Q', self.mgr))
        self.focus(self.list)
        self.publish_set()
        d.ILCT_DioPublish(None, ctypes.byref(party(active=3, reserve=2)))

    def tearDown(self):
        d = self.d
        d.ILCT_DinReset()
        d.ILCT_DioReset()
        d.ILCT_NdReset()

    def buf(self, size=0x200):
        b = ctypes.create_string_buffer(size)
        self.bufs.append(b)
        return ctypes.addressof(b)

    def window(self, handler, flags, parent=0, size=0x200):
        w = self.buf(size)
        self.put(w, 0, '<Q', self.game(handler) if handler else 0)
        self.put(w, 0x10, '<Q', parent)
        self.put(w, 0x40, '<I', flags)
        return w

    def put(self, address, offset, fmt, value):
        data = struct.pack(fmt, value)
        ctypes.memmove(address + offset, data, len(data))

    def poke(self, va, data):
        ctypes.memmove(ctypes.addressof(self.mem) + va - self.LOW, data, len(data))

    def game(self, va):
        return self.base + va - 0x120000

    def focus(self, w):
        self.poke(FOCUS_PTR, struct.pack('<Q', w))

    def publish_set(self, *windows):
        windows = windows or ((self.list, LIST_HANDLER), (self.panel, PANEL_HANDLER))
        arr = (NdEntry * len(windows))(*[NdEntry(w, self.game(h), ND_SUBTREE, 0) for w, h in windows])
        self.assertEqual(self.d.ILCT_NdSet(ND_OWNER_DIORAMA, arr, len(windows)), 1)

    def ing(self, *edges):
        if edges:
            self.d.ILCT_DinPushInput(ctypes.byref(DinPadIn(*edges)))
        resume = u64()
        r = self.d.ILCT_DinIng(ctypes.byref(resume))
        return r, resume.value

    def calls(self):
        ids, a, b, c = (u32 * 32)(), (u64 * 32)(), (u64 * 32)(), (u64 * 32)()
        n = self.d.ILCT_DinCalls(ids, a, b, c, 32)
        return [(ids[k], a[k], b[k], c[k]) for k in range(n)]

    def stats(self):
        s = DinCounters()
        self.d.ILCT_DinStats(ctypes.byref(s))
        return s

    def test_the_focused_list_loses_the_pad_and_the_driver_moves_the_highlight(self):
        self.assertEqual(self.ing(), (1, self.game(DISPATCH_RESUME)), 'the dispatcher skipped')
        self.assertEqual(self.calls(), [])
        resume = u64()
        self.assertEqual(self.d.ILCT_DinIngUnpaused(ctypes.byref(resume)), 1)
        self.assertEqual(resume.value, self.game(DISPATCH_RESUME_B), 'the unpaused call skipped too, past its own call')
        self.assertEqual(self.calls(), [])
        self.assertEqual(self.ing(bit(A_DOWN), 0, 0)[0], 1)
        self.assertEqual(self.calls(), [(CALL_NOTIFY, self.list, EV_MOVE, 2), (CALL_SOUND, 1, 0, 0)],
                         'seeded on the framed cursor 1, then one step down')
        cur = DinCursor()
        self.assertEqual(self.d.ILCT_DinCursor(self.d.ILCT_DinNow(), ctypes.byref(cur)), 1)
        self.assertEqual((cur.top, cur.focus, cur.page, cur.member, cur.mark),
                         (2, FOCUS_LIST, PAGE_TOP, NO_MEMBER, NO_MEMBER))
        s = self.stats()
        self.assertEqual((s.owned, s.commands, s.sent), (3, 1, 1))

    def test_the_panel_and_known_children_are_ours_a_popup_is_not(self):
        d = self.d
        self.assertEqual(d.ILCT_DinOursOf(self.list, 1), OURS_LIST)
        self.assertEqual(d.ILCT_DinOursOf(self.panel, 1), OURS_PANEL)
        self.assertEqual(d.ILCT_DinOursOf(self.framed, 1), OURS_LIST, 'the framed child is a known child')
        self.assertEqual(d.ILCT_DinOursOf(self.rows[0], 1), OURS_PANEL)
        self.assertEqual(d.ILCT_DinOursOf(self.popup, 1), OURS_NONE, 'an unknown child keeps vanilla input')
        self.assertEqual(d.ILCT_DinOursOf(self.popup, 0), OURS_LIST, 'the hand rule takes any descendant')
        self.assertEqual(d.ILCT_DinOursOf(self.page, 1), OURS_NONE)
        self.focus(self.popup)
        self.assertEqual(self.ing(), (0, 0), 'the popup gets its input')
        self.focus(self.page)
        self.assertEqual(self.ing(), (0, 0), 'a page gets its input')

    def test_stock_whenever_the_set_or_the_gate_is_missing(self):
        d = self.d
        d.ILCT_NdClear(ND_OWNER_DIORAMA)
        self.assertEqual(self.ing(), (0, 0), 'the list is drawn: vanilla input')
        self.publish_set()
        self.put(self.list, 0, '<Q', self.game(PANEL_HANDLER))
        self.assertEqual(self.ing(), (0, 0), 'another window in that slot now')
        self.put(self.list, 0, '<Q', self.game(LIST_HANDLER))
        self.put(self.list, 0x40, '<I', 0x409)
        self.assertEqual(self.ing(), (0, 0), 'being destroyed')
        self.put(self.list, 0x40, '<I', 0x019)
        for setup, undo in ((lambda: d.ILCT_DioSetEnabled(0), lambda: d.ILCT_DioSetEnabled(1)),
                            (lambda: d.ILCT_DinForceCoop(0), lambda: d.ILCT_DinForceCoop(1)),
                            (lambda: d.ILCT_DinForceArmed(0), lambda: d.ILCT_DinForceArmed(1)),
                            (lambda: self.poke(GAME_MODE, bytes([2])), lambda: self.poke(GAME_MODE, bytes([3]))),
                            (lambda: self.poke(MANAGER_PTR, struct.pack('<Q', 0)),
                             lambda: self.poke(MANAGER_PTR, struct.pack('<Q', self.mgr)))):
            setup()
            self.assertEqual(self.ing(bit(A_DOWN), 0, 0), (0, 0))
            undo()
        self.assertEqual(self.calls(), [], 'no command reached the game while stock')
        self.assertEqual(self.ing(), (1, self.game(DISPATCH_RESUME)))

    def test_a_silent_diorama_or_input_gives_the_menu_back(self):
        d = self.d
        self.assertEqual(self.ing()[0], 1)
        d.ILCT_DinForceDrawing(0)
        self.assertEqual(self.ing(), (0, 0), 'the diorama stopped drawing')
        d.ILCT_DinForceDrawing(1)
        self.assertEqual(self.ing()[0], 1)
        d.ILCT_DinForcePad(0)
        self.assertEqual(self.ing(), (0, 0), "player 1's input stopped")
        self.assertEqual(self.stats().give_backs, 2)
        d.ILCT_DinStep(d.ILCT_DinNow())
        st = DinStatus()
        d.ILCT_DinStatus(ctypes.byref(st))
        self.assertEqual((st.owning, st.why), (0, DWHY_PAD))

    def test_a_menu_on_no_page_gets_the_dispatcher_back(self):
        self.put(self.framed, 0xE0, '<I', 0)
        self.assertEqual(self.ing(bit(A_DOWN), 0, 0)[0], 1, 'a short transition stays ours')
        time.sleep(0.25)
        self.assertEqual(self.ing(), (0, 0), 'still on no page: the dispatcher runs, it may be what the page waits for')
        self.assertEqual(self.calls(), [])
        st = DinStatus()
        self.d.ILCT_DinStatus(ctypes.byref(st))
        self.assertEqual((st.owning, st.why), (0, 0x80))
        self.put(self.framed, 0xE0, '<I', 0x200000)
        self.assertEqual(self.ing(), (1, self.game(DISPATCH_RESUME)), 'a page again: ours')

    def back_from(self, row, ours=True):
        self.put(self.framed, 0xF4, '<I', row)
        if ours:
            self.ing(bit(A_CONFIRM), 0, 0)
            self.calls()
        self.put(self.framed, 0xE0, '<I', 0x2001FFFF)
        self.put(self.list, 0x268, '<Q', self.records + 0x20 * row)
        self.put(self.panel, 0x11C, '<H', 0x4000)

    def pick_opening(self):
        self.put(self.list, 0xC0, '<I', 4)
        self.put(self.list, 0x40, '<I', 0x009 | 0x10 | 0x80000)
        self.put(self.panel, 0x110, '<H', 1)
        self.focus(self.panel)

    def test_back_from_status_the_command_is_confirmed_again(self):
        self.back_from(1)
        self.assertEqual(self.ing()[0], 1)
        self.assertEqual(self.calls(), [], 'the diorama draws: the greyed list settles REOPEN_MS first')
        time.sleep(0.08)
        self.assertEqual(self.ing()[0], 1)
        self.assertEqual(self.calls(), [(CALL_NOTIFY, self.list, EV_CONFIRM, 1)], 'Status confirmed again')
        self.assertEqual(self.stats().reopens, 1)
        time.sleep(0.25)
        self.assertEqual(self.ing()[0], 1, 'past STALL_MS: the pick may take PICK_OPEN_MS to open')
        self.assertEqual(self.calls(), [], 'never twice in one wait')
        time.sleep(0.8)
        self.assertEqual(self.ing(), (0, 0), 'nothing reopened: the dispatcher runs')

    def test_back_from_gambits_the_command_is_confirmed_again(self):
        self.back_from(4)
        self.ing()
        time.sleep(0.08)
        self.ing()
        self.assertEqual(self.calls(), [(CALL_NOTIFY, self.list, EV_CONFIRM, 4)], 'Gambits (0x4B9) has a member pick')

    def test_a_command_vanilla_chose_is_never_confirmed_again(self):
        self.back_from(1, ours=False)
        self.ing()
        time.sleep(0.08)
        self.ing()
        self.assertEqual(self.calls(), [], 'Status chosen by the game itself: its own return runs')
        self.d.ILCT_DinForceDrawing(0)
        self.assertEqual(self.ing(), (0, 0), 'and no latch before the diorama draws')
        self.assertEqual(self.stats().expected, 0)

    def test_a_greyed_list_after_items_or_licenses_is_not_confirmed_again(self):
        for row in (5, 3):
            with self.subTest(row=row):
                self.setUp()
                self.back_from(row)
                self.ing()
                time.sleep(0.08)
                self.ing()
                self.assertEqual(self.calls(), [])

    def test_back_on_a_pick_command_stays_ours_before_the_diorama_draws(self):
        self.back_from(1)
        self.d.ILCT_DinForceDrawing(0)
        self.assertEqual(self.ing(bit(A_DOWN), 0, 0)[0], 1, 'the greyed list with our Status chosen: ours at once')
        self.assertEqual(self.calls(), [(CALL_NOTIFY, self.list, EV_CONFIRM, 1)], 'confirmed again on the first frame')
        self.pick_opening()
        self.assertEqual(self.ing(), (0, 0), 'the reopening panel takes no pad: the dispatcher runs')
        s = self.stats()
        self.assertEqual((s.expected >= 2, s.passed, s.gate_dropped), (True, 1, 0), 'still ours, the Down kept')
        time.sleep(0.55)
        self.ing(bit(A_DOWN), 0, 0)
        self.assertEqual(self.stats().gate_dropped, 1, 'past EXPECT_MS without the diorama: stock, the press counted')

    def test_a_quick_direction_after_a_return_reaches_the_member_pick(self):
        self.back_from(1)
        self.ing()
        time.sleep(0.08)
        self.ing()
        self.calls()
        self.pick_opening()
        self.assertEqual(self.ing(bit(A_RIGHT), 0, 0)[0], 0, 'the dispatcher runs while the panel opens')
        self.assertEqual(self.calls(), [], 'the Right is held for the pick')
        time.sleep(0.35)
        self.ing()
        self.assertEqual(self.calls(), [], 'past QUEUE_AGE_MS: still held')
        self.put(self.panel, 0x110, '<H', 2)
        self.put(self.panel, 0x11C, '<H', 0x20)
        self.assertEqual(self.ing()[0], 1, 'the pick takes input: ours again')
        self.assertEqual(self.calls(), [(CALL_SOUND, 1, 0, 0)], 'the Right moved the member pick, not the list')
        self.assertGreaterEqual(self.stats().pick_open_ms, 300, 'the time from the re-confirm to the pick is kept')

    def test_a_closed_menu_never_pushes_its_old_cursor(self):
        self.ing(bit(A_DOWN), 0, 0)
        self.calls()
        self.poke(GAME_MODE, bytes([2]))
        self.assertEqual(self.ing(), (0, 0), 'the menu closed')
        self.poke(GAME_MODE, bytes([3]))
        self.put(self.framed, 0xF4, '<h', 5)
        self.ing()
        self.assertEqual(self.calls(), [], 'a new open keeps the game\'s cursor')
        self.assertEqual(self.stats().top_restored, 0)

    def test_after_a_give_back_our_top_cursor_goes_back_to_the_list(self):
        self.ing(bit(A_DOWN), 0, 0)
        self.assertEqual(self.calls(), [(CALL_NOTIFY, self.list, EV_MOVE, 2), (CALL_SOUND, 1, 0, 0)])
        self.d.ILCT_DinForcePad(0)
        self.assertEqual(self.ing(), (0, 0))
        self.put(self.framed, 0xF4, '<h', 5)        # the dispatcher moved the vanilla cursor meanwhile
        self.d.ILCT_DinForcePad(1)
        self.assertEqual(self.ing()[0], 1)
        self.assertEqual(self.calls(), [(CALL_NOTIFY, self.list, EV_MOVE, 2)], 'ours stands: pushed back, no sound')
        self.assertEqual(self.stats().top_restored, 1)
        self.ing(bit(A_DOWN), 0, 0)
        self.assertEqual(self.calls(), [(CALL_NOTIFY, self.list, EV_MOVE, 3), (CALL_SOUND, 1, 0, 0)])

    def test_another_screen_restarts_the_stall_clock(self):
        self.put(self.framed, 0xE0, '<I', 0)
        self.assertEqual(self.ing()[0], 1)
        self.focus(self.page)
        time.sleep(0.25)
        self.assertEqual(self.ing(), (0, 0), 'another screen has the input')
        self.focus(self.list)
        self.assertEqual(self.ing()[0], 1, 'back on no page: the clock starts again')

    def test_a_command_waits_while_the_chain_is_opening(self):
        self.put(self.root, 0x40, '<I', 0x209)
        self.assertEqual(self.ing(bit(A_DOWN), 0, 0)[0], 1, 'still ours: msg 0xB is ignored by the list')
        self.assertEqual(self.calls(), [], 'vanilla would not deliver message 0xA yet')
        self.put(self.root, 0x40, '<I', 0x009)
        self.ing()
        self.assertEqual(self.calls(), [(CALL_NOTIFY, self.list, EV_MOVE, 2), (CALL_SOUND, 1, 0, 0)])

    def test_confirm_refused_by_the_list_stops_the_plan(self):
        d = self.d
        d.ILCT_DinUseStubs(1, 1)
        self.ing(bit(A_CONFIRM), 0, 0)
        self.assertEqual(self.calls(), [(CALL_NOTIFY, self.list, EV_CONFIRM, 1), (CALL_SOUND, 5, 0, 0)],
                         "the framed child's refusal sound (+0xFD 0: 5), no confirm sound")
        self.assertEqual(self.stats().refused, 1)

    def test_the_view_reads_the_list_the_panel_and_the_rows(self):
        self.put(self.panel, 0x110, '<H', 2)
        self.put(self.panel, 0x116, '<B', 1)
        self.put(self.panel, 0x120, '<H', 0xA0)
        self.poke(ELIGIBLE_CHECK, bytes.fromhex('85e490'))
        self.poke(TOGGLE_GUEST_CHECK, STOCK_GUEST_TOGGLE)
        self.put(self.framed, 0xF2, '<h', 2)
        self.put(self.framed, 0xF4, '<h', 1)
        self.put(self.framed, 0xFD, '<b', 10)
        self.put(self.list, 0xD0, '<I', 0x50000 | len(TEXTS))
        self.put(self.list, 0x268, '<Q', self.records + 0x40)
        self.put(self.mgr, 0xD3C, '<I', 0x08)
        v = DinView()
        self.assertEqual(self.d.ILCT_DinView(ctypes.byref(v)), 1)
        self.assertEqual((v.list, v.panel, v.count, list(v.text_id[:v.count])), (self.list, self.panel, len(TEXTS),
                                                                                  list(TEXTS)), 'the count is u16')
        self.assertEqual((v.framed_state, v.framed_cursor, v.panel_mode, v.panel_pending, v.panel_party),
                         (0x200000, 3, 2, 1, 0xA0), 'the cursor is the scroll plus the row on screen')
        self.assertEqual((v.refused_sound, v.chosen_text, v.locks, v.toggle_guests), (10, TEXT_EQUIP, 0x08, 1))
        self.assertEqual(list(v.member), [0, 1, 2, 3, 4, 5, -1, -1, -1])
        self.assertEqual(list(v.row_window), self.rows)
        self.assertEqual((v.rows_ok, v.focus, v.deliver, v.close_stock, v.eligible_any), (1, OURS_LIST, 1, 1, 1))

    def cursor_now(self):
        cur = DinCursor()
        self.assertEqual(self.d.ILCT_DinCursor(self.d.ILCT_DinNow(), ctypes.byref(cur)), 1)
        return cur.focus, cur.page, cur.member, cur.mark

    def party_page(self, cursor_row):
        self.focus(self.panel)
        self.put(self.panel, 0x110, '<H', 2)
        self.put(self.panel, 0x120, '<H', 0xA0)
        self.put(self.panel, 0x114, '<h', cursor_row)

    def test_party_page_swap_reaches_both_rows_one_toggle_at_a_time(self):
        r = party(active=3, reserve=2)
        for k, (m, slot) in enumerate(((2, 0), (0, 1), (1, 2))):
            r.active[k].m.member, r.active[k].m.slot = m, slot
        for k, (m, slot) in enumerate(((5, 3), (4, 4))):
            r.reserve[k].member, r.reserve[k].slot = m, slot
        self.d.ILCT_DioPublish(None, ctypes.byref(r))
        self.put(self.infos[2], 0, '<I', 0x20000)
        self.party_page(0)
        self.ing()
        self.assertEqual(self.cursor_now(), (FOCUS_PARTY, PAGE_PARTY, 0, NO_MEMBER),
                         "the panel cursor's row 0 holds member 0: the cursor starts on member 0's card")
        self.ing(bit(A_LEFT), 0, 0)
        self.assertEqual(self.cursor_now()[2], 2, 'Left: the card drawn left of it, member 2')
        self.calls()
        self.ing(bit(A_CONFIRM), 0, 0)
        self.assertEqual(self.calls(), [(CALL_SOUND, 5, 0, 0)], "member 2's own info is targeted: refused")
        self.ing(bit(A_RIGHT), 0, 0)
        self.ing(bit(A_CONFIRM), 0, 0)
        self.assertEqual(self.calls(), [(CALL_SOUND, 1, 0, 0), (CALL_SOUND, 2, 0, 0)])
        self.assertEqual(self.cursor_now()[2:], (0, 0), 'member 0 marked')
        self.ing(bit(A_UP), 0, 0)
        self.assertEqual(self.cursor_now()[2], 4, 'Up: the bottom reserve card')
        self.calls()
        self.ing(bit(A_CONFIRM), 0, 0)
        self.assertEqual(self.calls(), [(CALL_TOGGLE, self.panel, self.rows[0], 0)],
                         'stock, three actives: member 0 leaves first, through row 0')
        self.put(self.panel, 0x116, '<B', 1)
        self.put(self.rows[0], 0xFC, '<I', 0)
        self.ing(bit(A_CONFIRM), 0, 0)
        self.assertEqual(self.calls(), [], 'one toggle at a time; an A waits for the swap')
        self.put(self.panel, 0x116, '<B', 0)
        self.ing()
        self.assertEqual(self.calls(), [(CALL_TOGGLE, self.panel, self.rows[4], 0)], 'then member 4 joins, row 4')
        self.assertEqual(self.cursor_now()[3], NO_MEMBER, 'the mark is gone')

    def test_a_give_back_mid_swap_undoes_the_first_toggle(self):
        self.party_page(0)
        self.ing()
        self.ing(bit(A_CONFIRM), 0, 0)
        self.ing(bit(A_UP), 0, 0)
        self.calls()
        self.ing(bit(A_CONFIRM), 0, 0)
        self.assertEqual(self.calls(), [(CALL_TOGGLE, self.panel, self.rows[0], 0)], 'member 0 leaves first')
        self.put(self.rows[0], 0xFC, '<I', 0)
        self.d.ILCT_DinForcePad(0)
        self.assertEqual(self.ing()[0], 0, 'the menu given back mid-swap')
        self.d.ILCT_DinForcePad(1)
        self.ing()
        self.assertEqual(self.calls(), [(CALL_TOGGLE, self.panel, self.rows[0], 0), (CALL_SOUND, 5, 0, 0)],
                         'resumed: member 0 comes back, member 5 is never toggled')

    def test_the_close_shortcut_and_the_cursor_on_the_drawn_card(self):
        self.assertEqual(self.ing(bit(A_PARTY), 0, 0)[0], 1)
        self.assertEqual(self.calls(), [(CALL_NOTIFY, self.list, EV_BACK, 0)], 'three actives: the list closes')
        self.party_page(4)
        self.ing()
        self.assertEqual(self.cursor_now(), (FOCUS_PARTY, PAGE_PARTY, 4, NO_MEMBER),
                         'member 4 is a reserve card: the cursor names the member, the scene finds its card')
        self.put(self.infos[4], 0, '<I', 0x20000)
        self.ing(bit(A_LEFT), 0, 0)
        self.assertEqual(self.calls(), [(CALL_SOUND, 1, 0, 0)], 'Left only moves')
        self.ing(bit(A_RIGHT), 0, 0)
        self.ing(bit(A_CONFIRM), 0, 0)
        self.assertEqual(self.calls(), [(CALL_SOUND, 1, 0, 0), (CALL_SOUND, 5, 0, 0)],
                         'a locked member: the buzzer, no toggle')
        self.assertEqual(self.stats().refused, 1)

    def test_the_hand_on_our_windows_is_never_drawn(self):
        d = self.d

        def hand():
            resume = u64()
            r = d.ILCT_DinHand(0xC7C7, ctypes.byref(resume))
            return r, resume.value

        for owner in (self.framed, self.list, self.panel, self.rows[4]):
            self.poke(HAND_OWNER_PTR, struct.pack('<Q', owner))
            self.assertEqual(hand(), (1, self.game(HAND_RESUME)))
        self.poke(HAND_OWNER_PTR, struct.pack('<Q', self.page))
        self.assertEqual(hand(), (0, 0), 'a page keeps its hand')
        self.poke(HAND_OWNER_PTR, struct.pack('<Q', 0x10))
        self.assertEqual(hand(), (0, 0), 'an unreadable owner: stock')
        self.poke(HAND_OWNER_PTR, struct.pack('<Q', self.framed))
        d.ILCT_DioSetEnabled(0)
        self.assertEqual(hand(), (0, 0), 'the Vanilla option')
        d.ILCT_DioSetEnabled(1)
        d.ILCT_NdClear(ND_OWNER_DIORAMA)
        self.assertEqual(hand(), (0, 0), 'the list drawn again')
        self.assertEqual(self.stats().hand_skipped, 4)

    def test_the_pickers_hand_goes_and_comes_back_with_its_panel(self):
        d = self.d

        def hand():
            resume = u64()
            return d.ILCT_DinHand(0xC7C7, ctypes.byref(resume)), resume.value

        hud_panel = self.window(0x29BE50, 0x83F, parent=self.root, size=0xB68)
        row = self.window(STATS_HANDLER, 0x009, parent=hud_panel)
        d.ILCT_DioSetEnabled(0)                         # the main menu option plays no part
        self.poke(FRONTEND_ID, struct.pack('<I', 3))
        for owner in (hud_panel, row):
            self.poke(HAND_OWNER_PTR, struct.pack('<Q', owner))
            self.assertEqual(hand(), (0, 0), 'the panel drawn (given back): its hand is drawn')
        arr = (NdEntry * 1)(NdEntry(hud_panel, self.game(0x29BE50), ND_SUBTREE, 0))
        self.assertEqual(d.ILCT_NdSet(ND_OWNER_HUD, arr, 1), 1)
        for owner in (hud_panel, row):
            self.poke(HAND_OWNER_PTR, struct.pack('<Q', owner))
            self.assertEqual(hand(), (1, self.game(HAND_RESUME)), 'the panel hidden: no stray hand')
        d.ILCT_NdClear(ND_OWNER_HUD)
        self.assertEqual(hand(), (0, 0), 'given back: the hand comes back with it')

    def test_the_diorama_draws_our_cursor(self):
        src = (COOP_SRC / 'overlay' / 'diorama.cpp').read_text(encoding='utf-8')
        self.assertIn('diorama_input::cursor(now_ms, &own)', src)
        boot = (COOP_SRC / 'boot' / 'boot.cpp').read_text(encoding='utf-8')
        self.assertIn('overlay::diorama_input::attach(g_host.image_base);', boot)
        self.assertIn('overlay::diorama_input::step(now);', boot)


if __name__ == '__main__':
    unittest.main()
