"""The start of an area on a friend's computer (the MT rows): the game's own code around both calls, instruction by instruction."""
from __future__ import annotations

import ctypes
import struct
import unittest

import test_coop_patch_engine as pe
from test_coop_save_lock import SaveLockTest as Played, unicorn

WEATHER_CALL, ROLL, IMAGE = 0x262109, 0x25ACA0, 0x2164280


@unittest.skipUnless(pe.NATIVE and pe.GAME and unicorn is not None and pe.capstone is not None,
                     'requires the pinned MSYS2 g++, IVALICE_LEGACY_GAME, unicorn and capstone')
class AreaStartTest(unittest.TestCase):
    play = Played.play
    emulator = Played.emulator

    def setUp(self):
        self.twin = pe.Twin.get()
        self.twin.reset()
        self.addCleanup(self.twin.reset)
        self.d = self.twin.dll
        self.assertEqual(self.twin.call('ILCT_PatchInstall').result, pe.OK)
        self.d.ILCT_OnlineAreaAttach(ctypes.c_uint64(pe.TWIN_BASE))

    def test_the_weather(self):
        for slot, weather in ((2, (2, 1)), (0, (0, 1)), (-1, (1, 0)), (3, (1, 0))):
            with self.subTest(slot):
                self.d.ILCT_OnlineAreaWeather(slot)
                self.emulator()
                self.emu.uc.mem_write(IMAGE + 0x1260, struct.pack('<bB', 1, 0))
                self.assertEqual(self.play(WEATHER_CALL, (WEATHER_CALL, WEATHER_CALL + 5), stop=WEATHER_CALL + 5)[0], [ROLL])
                self.assertEqual(struct.unpack('<bB', self.emu.uc.mem_read(IMAGE + 0x1260, 2)), weather)


if __name__ == '__main__':
    unittest.main()
