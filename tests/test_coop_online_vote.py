"""Online, more speed needs more than half of the players. L3 no longer opens the map over the field."""
from __future__ import annotations

import ctypes
import struct
import unittest

import test_coop_patch_engine as pe
from coop_native_support import native_test, quiet_faulthandler
from coop_online_support import coop_dll

try:
    import unicorn
    from unicorn import x86_const as X
except ImportError:
    unicorn = None

U32, U64 = ctypes.c_uint32, ctypes.c_uint64
TOGGLE, NOTHING = 3, 0xFF
HOST, ANN, BOB, CID = 1, 2, 3, 4


class State(ctypes.Structure):
    _fields_ = [('pace', ctypes.c_uint8), ('agreed', ctypes.c_uint8), ('set', ctypes.c_uint8), ('yes', U32 * 4), ('until', U64), ('agreed_at', U64)]


@native_test
class VoteTest(unittest.TestCase):
    def setUp(self):
        self.dll, self.v, self.now = ctypes.WinDLL(str(coop_dll())), State(), 1000

    def press(self, who, press=TOGGLE, players=2, setting=2):
        self.dll.ILCT_VotePress(ctypes.byref(self.v), who, press, setting, players, U64(self.now))
        return self.v.agreed

    def told(self, players=2):
        word = self.dll.ILCT_VoteTold(ctypes.byref(self.v), players)
        return word & 0xFF, word >> 8 & 0xFF, word >> 16

    def step(self, *who, ms=0):
        self.now += ms
        self.dll.ILCT_VoteStep(ctypes.byref(self.v), (U32 * 4)(*who), len(who), U64(self.now))
        return self.v.pace

    def test_more_than_half_say_yes(self):
        for players, needed in ((2, 2), (3, 2), (4, 3)):
            with self.subTest(players=players):
                self.v = State()
                for n, who in enumerate((HOST, ANN, BOB, CID)[:needed], 1):
                    self.assertEqual(self.v.agreed, 0)
                    self.press(who, players=players)
                    self.press(who, players=players)
                    self.assertEqual(self.told(players), (2, n, needed) if n < needed else (0, 0, 0), 'one voice each')
                self.assertEqual(self.v.agreed, 2)
                self.now += 1999
                self.assertEqual(self.press(CID, players=players), 2, 'a late yes')
                self.now += 1
                self.assertEqual(self.press(CID, players=players), 0)

    def test_back_to_normal_needs_no_vote(self):
        self.v.agreed, self.now = 2, 5000
        self.assertEqual(self.press(ANN), 0)
        self.assertEqual(self.told(), (0, 0, 0))

    def test_the_game_gets_what_was_agreed(self):
        pace = lambda here: self.dll.ILCT_VotePace(ctypes.byref(self.v), here)
        self.press(HOST)
        self.assertEqual(pace(0), 0)
        self.press(ANN)
        self.assertEqual([pace(0), pace(2)], [2, 2], "a friend's yes decides between two steps")
        self.assertEqual((pace(0), self.v.agreed), (0, 0), 'a scene ended it')
        self.v, self.now = State(agreed=2, set=2), 5000
        self.press(ANN)
        self.assertEqual(pace(2), 0)

    def test_nobody_answers(self):
        self.press(HOST)
        self.assertEqual(self.step(HOST, ANN, ms=14999), 2)
        self.assertEqual(self.step(HOST, ANN, ms=1), 0)
        self.assertEqual(self.press(ANN), 0, 'a late yes starts a vote of its own')
        self.assertEqual(self.told(), (2, 1, 2))

    def test_somebody_leaves(self):
        self.press(ANN, players=3)
        self.assertEqual(self.step(HOST, BOB), 0, 'the one who asked')
        for who in (HOST, ANN):
            self.press(who, players=4)
        self.assertEqual(self.step(HOST, ANN, BOB), 0)
        self.assertEqual(self.v.agreed, 2, 'two of three are enough')

    def test_the_keys_name_a_speed(self):
        self.press(HOST, 1)
        self.assertEqual(self.told()[0], 1)
        self.assertEqual(self.press(ANN, 2), 1, 'a yes to the vote that runs')
        for press in (0, NOTHING):
            self.v = State()
            self.press(HOST, press)
            self.assertEqual(self.told(), (0, 0, 0))


@unittest.skipUnless(pe.NATIVE and pe.GAME and unicorn is not None and pe.capstone is not None,
                     'requires the pinned MSYS2 g++, IVALICE_LEGACY_GAME, unicorn and capstone')
class ButtonsTest(unittest.TestCase):
    """The game's own code around the three rows."""

    PRESSED, RELEASED = 0x2F97362, 0x2AD9E10
    TOGGLES = 0x233700
    STACK_AT, BACK = pe.STACK + 0x80000, pe.SCRATCH + 0x10

    def setUp(self):
        pe.Twin.get().dll.ILCT_VotePressAt.restype = U64
        self.twin = pe.Twin.get()
        self.twin.reset()
        self.addCleanup(self.twin.reset)
        self.d = self.twin.dll
        self.addCleanup(self.d.ILCT_VoteListen, 0)
        self.assertEqual(self.twin.call('ILCT_PatchInstall').result, pe.OK)
        self.d.ILCT_VoteAttach(U64(pe.TWIN_BASE))
        self.d.ILCT_VoteListen(0)
        self.d.ILCT_FieldMapOff()

    def run_at(self, start, end, rcx=0, leaves=None, **words):
        with quiet_faulthandler():
            emu = pe.Emulator(self.twin)
        for name, value in words.items():
            emu.uc.mem_write(getattr(self, name), struct.pack('<I', value))
        emu.uc.mem_write(self.STACK_AT, struct.pack('<Q', self.BACK))
        gpr = {n: 0x1100 + 0x11 * k for k, n in enumerate(pe.GPRS)}
        gpr.update(RSP=self.STACK_AT, RCX=rcx)
        seen = []

        def callee(uc, target):
            seen.append(target)
            uc.reg_write(X.UC_X86_REG_RAX, 1 << 10 if target == 0x36FFE0 else 0)

        ours = [emu.dll, *((p, p + pe.PAGE) for p in emu.buffers), (start, end), (0x23B200, 0x23B257)]
        out = emu.run(start, lambda x: any(a <= x < b for a, b in ours), {'gpr': gpr, 'xmm': [0] * 16, 'rflags': 0x202}, on_callee=callee)
        back = (self.BACK, self.STACK_AT + 8) if leaves is None else (leaves, self.STACK_AT)
        self.assertEqual((out['exit'], out['gpr']['RSP'], out['gpr']['RBX']), (*back, gpr['RBX']))
        self.pressed = out['final'].get(self.d.ILCT_VotePressAt(), NOTHING)
        return out['gpr']['RAX'], seen

    def test_l3_does_not_ask_for_the_map(self):
        self.assertEqual(self.run_at(0x2501A0, 0x2501DB, PRESSED=2), (0, []))

    def test_the_button_asks_only_online(self):
        self.run_at(0x23B200, 0x23B257, leaves=self.TOGGLES, RELEASED=1 << 10)
        self.assertEqual(self.pressed, NOTHING)
        self.d.ILCT_VoteListen(1)
        self.assertEqual(self.run_at(0x23B200, 0x23B257, RELEASED=1 << 10)[1], [])
        self.assertEqual(self.pressed, TOGGLE)
        self.run_at(0x23B200, 0x23B257, RELEASED=0)
        self.assertEqual(self.pressed, NOTHING, 'it is still held')
        for times, press in ((1, 0), (2, 1), (4, 2)):
            self.assertEqual(self.run_at(0x239790, 0x23981D, rcx=times)[1], [])
            self.assertEqual(self.pressed, press)


if __name__ == '__main__':
    unittest.main()
