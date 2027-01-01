"""The start of an area on a friend's computer (the MT rows): the game's own code around both calls, instruction by instruction."""
from __future__ import annotations

import ctypes
import struct
import unittest

import test_coop_patch_engine as pe
from coop_native_support import quiet_faulthandler

try:
    import unicorn
    from unicorn import x86_const as X
except ImportError:
    unicorn = None

WEATHER_CALL, ROLL, IMAGE = 0x262109, 0x25ACA0, 0x2164280
PARTS_CALL, PARTS, GOES_ON, NOT_YET = 0x25DAFB, 0x32F6C0, 0x25DB08, 0x25DEDB
CODE_END = 0x8C2000
FREE, LOADS, WAITS = range(3)


@unittest.skipUnless(pe.NATIVE and pe.GAME and unicorn is not None and pe.capstone is not None,
                     'requires the pinned MSYS2 g++, IVALICE_LEGACY_GAME, unicorn and capstone')
class AreaStartTest(unittest.TestCase):
    def setUp(self):
        self.twin = pe.Twin.get()
        self.reset()

    def reset(self, *owned: str):
        self.twin.reset()
        self.addCleanup(self.twin.reset)
        self.d = self.twin.dll
        for row in owned:
            self.twin.poke(pe.TWIN_BASE + self.twin.rows[self.twin.index[row]]['rva'], b'\xE9\x01\x02\x03\x00')
        self.assertEqual(self.twin.call('ILCT_PatchInstall').result, pe.OK)
        self.d.ILCT_OnlineAreaAttach(ctypes.c_uint64(pe.TWIN_BASE))
        self.addCleanup(self.d.ILCT_OnlineAreaAttach, ctypes.c_uint64(pe.TWIN_BASE))

    def play(self, start: int, end: int, answer: int = 1, memory: dict | None = None):
        """Out: the calls, and where the game's code went on."""
        with quiet_faulthandler():
            emu = self.emu = pe.Emulator(self.twin)
        for at, value in (memory or {}).items():
            emu.uc.mem_write(at, value)
        inside = [emu.dll, *((p, p + pe.PAGE) for p in emu.buffers), (start, end)]
        gpr = {n: 0x1100 + 0x11 * k for k, n in enumerate(pe.GPRS)}
        gpr.update(RSP=pe.STACK + 0x80000)
        out = emu.run(start, lambda x: any(a <= x < b for a, b in inside), {'gpr': gpr, 'xmm': [0] * 16, 'rflags': 0x202},
                      on_callee=lambda uc, at: uc.reg_write(X.UC_X86_REG_RAX, answer))
        self.after = out['final']
        return [c for c in out['calls'] if pe.TWIN_BASE <= c < CODE_END], out['exit']   # without the clock of the dispatcher

    def test_the_weather(self):
        for slot, weather in ((2, [2, 1]), (0, [0, 1]), (-1, [1, 0]), (3, [1, 0])):
            with self.subTest(slot):
                self.d.ILCT_OnlineAreaWeather(slot)
                self.assertEqual(self.play(WEATHER_CALL, WEATHER_CALL + 5, memory={IMAGE + 0x1260: b'\1\0'}), ([ROLL], WEATHER_CALL + 5))
                self.assertEqual([self.after.get(IMAGE + 0x1260 + i, (1, 0)[i]) for i in range(2)], weather)

    def test_the_area_waits(self):
        d = self.d
        self.assertEqual(self.play(PARTS_CALL, GOES_ON, 0), ([PARTS], GOES_ON), 'as ever')
        self.assertEqual((d.ILCT_OnlineStartHold(), d.ILCT_OnlineStartHeld()), (1, LOADS))
        for left in (1, 7):
            self.assertEqual(self.play(PARTS_CALL, GOES_ON, left), ([PARTS], NOT_YET), 'the game still loads')
        self.assertEqual(self.play(PARTS_CALL, GOES_ON, 0), ([PARTS], NOT_YET))
        self.assertEqual((d.ILCT_OnlineFilesLeft(3), d.ILCT_OnlineStartHeld()), (3, LOADS))
        self.assertEqual((d.ILCT_OnlineFilesLeft(0), d.ILCT_OnlineStartHeld()), (1, WAITS))
        d.ILCT_OnlineStartGo()
        self.assertEqual((d.ILCT_OnlineFilesLeft(0), d.ILCT_OnlineStartHeld()), (0, FREE))
        self.assertEqual(self.play(PARTS_CALL, GOES_ON, 0), ([PARTS], GOES_ON))

    def test_nobody_keeps_it(self):
        d = self.d
        self.assertEqual(d.ILCT_OnlineStartHold(), 1)
        for _ in range(5):
            self.assertEqual({d.ILCT_OnlineFilesLeft(0) for _ in range(1900)}, {1})
            self.assertEqual(d.ILCT_OnlineStartKeep(), 1)
        self.assertEqual([d.ILCT_OnlineFilesLeft(0) for _ in range(2001)][-2:], [1, 0], 'the area goes on by itself')
        self.assertEqual((d.ILCT_OnlineStartKeep(), d.ILCT_OnlineStartHeld()), (0, FREE))

    def test_another_mod_owns_the_point(self):
        self.reset('MT-01', 'MT-02')
        self.assertEqual((self.d.ILCT_OnlineStartHold(), self.d.ILCT_OnlineStartHeld()), (0, FREE))
        self.d.ILCT_OnlineAreaWeather(1)

    def test_a_button_leads_out(self):
        leaves = lambda waits, down, now: self.d.ILCT_OnlineLeaveWait(waits, down, ctypes.c_uint64(now))
        self.assertEqual([leaves(*a) for a in ((0, 1, 100), (1, 1, 200), (1, 1, 5100), (1, 1, 5300), (1, 1, 8200), (1, 1, 8300))], [0, 0, 0, 0, 0, 1])
        self.assertEqual([leaves(*a) for a in ((1, 0, 8400), (1, 1, 8500), (1, 0, 9000), (1, 1, 11000), (0, 1, 12000), (1, 1, 14001))], [0] * 6)


if __name__ == '__main__':
    unittest.main()
