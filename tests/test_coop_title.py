"""The title screen: its list opens in place of the game's, and the game's own comes back when it cannot be shown."""
import ctypes
import struct
import unittest
import zlib
from pathlib import Path

import test_coop_battle_hud as tbh
import test_coop_diorama as tdi
import test_coop_overlay as to
from coop_native_support import native_test, scratch_dir
from test_coop_overlay import GAME, NOW, R8G8B8A8_UNORM, th

BASE = 0x120000
OPEN, NEW_PROCESS, FADE, FADE_DROP, SOUND = 0x394530, 0x244F50, 0x2EFA70, 0x2EF840, 0x249C60
MENU, LOGO, RESULT, SAVES = 0x2AEE4C8, 0x2AEE4C0, 0x1EFAC12, 0x1EFAC10
PAINTING, FADE_SLOT, LOCATION = 0x22D94B4, 0x22BDD60, 0x21654C4
STOCK_MENU = 0x1234
MENU_DOWN, CONFIRM, CANCEL = (tbh.ACT[n] for n in ('MENU_DOWN', 'CONFIRM', 'CANCEL'))


def art_file(pixels=b'\x10\x20\x30\xff' * 1024, w=32, h=32, version=1, crc=None):
    crc = zlib.crc32(pixels) if crc is None else crc
    return struct.pack('<4sIIIfffI', b'ILTA', version, w, h, 480.0, 90.0, 1500.0, crc) + pixels


@native_test
class TitlePictureTest(unittest.TestCase):
    def test_only_a_whole_file_is_accepted(self):
        d = to.declare(to.fresh_test_dll())
        good = art_file()
        accepted = lambda data: d.ILCT_TitleRead(data, len(data))
        self.assertEqual(accepted(good), 1)
        for name, bad in {'empty': b'', 'head only': good[:32], 'short': good[:-1], 'long': good + b'\0', 'damaged': good[:-1] + b'\0',
                          'version': art_file(version=2), 'huge': art_file(w=0x10000, h=0x10000), 'thin': art_file(w=1)}.items():
            with self.subTest(name):
                self.assertEqual(accepted(bad), 0)


@native_test
@unittest.skipUnless(GAME, 'requires IVALICE_LEGACY_GAME (the image twin)')
class TitleScreenTest(to.HookTest):
    start = NOW

    def setUp(self):
        super().setUp()
        d, twin = self.d, self.hw.twin
        d.ILCT_TitleStep.argtypes, d.ILCT_TitleBase.argtypes = [ctypes.c_uint64], [ctypes.c_uint64]
        d.ILCT_TitleLoad.argtypes = [ctypes.c_wchar_p] * 2
        self.title = scratch_dir('ilc-title-') / 'title.ilta'
        self.title.write_bytes(art_file())
        self.assertEqual(d.ILCT_TitleLoad(str(self.title), str(Path(GAME) / 'FFXII_TZA.vbf')), 1)
        self.put(LOGO, '<Q', 0)
        self.put(MENU, '<Q', 0)
        d.ILCT_TitleBase(th.TWIN_BASE)
        TitleScreenTest.start += 60000   # the module keeps the last case's stamps
        self.now = TitleScreenTest.start
        self.step()
        for function in (FADE, FADE_DROP, SOUND):
            twin.poke(self.at(function), b'\xc3')
        # The game makes its menu's process: only the pointer to it is kept.
        twin.poke(self.at(NEW_PROCESS), b'\x48\xc7\x05' + struct.pack('<iI', MENU - (NEW_PROCESS + 11), STOCK_MENU) + b'\xc3')
        self.put(SAVES, '<B', 1)
        self.put(LOCATION, '<I', 12)
        self.put(FADE_SLOT, '<Q', 0)
        d.ILCT_DinForcePad(1)

    def tearDown(self):
        self.put(LOGO, '<Q', 0)
        self.put(MENU, '<Q', 0)
        self.step()
        self.d.ILCT_DinForcePad(-1)
        super().tearDown()

    @staticmethod
    def at(va):
        return th.TWIN_BASE + va - BASE

    def put(self, va, fmt, value):
        self.hw.twin.poke(self.at(va), struct.pack(fmt, value))

    def get(self, va, fmt):
        return struct.unpack(fmt, ctypes.string_at(self.at(va), struct.calcsize(fmt)))[0]

    def step(self, ms=16, draw=True, **pad):
        self.now += ms
        self.d.ILCT_SetFixedClock(self.now)
        self.d.ILCT_PatchHeartbeat(to.EPOCH)
        if pad:
            self.d.ILCT_DinPushInput(ctypes.byref(tdi.DinPadIn(**pad)))
        self.d.ILCT_TitleStep(self.now)
        if draw:
            self.call()

    def script_opens(self, row=0):
        ctypes.CFUNCTYPE(None, ctypes.c_uint8)(self.at(OPEN))(row)

    def title_up(self):
        self.put(LOGO, '<Q', 1)
        for _ in range(3):
            self.step()
        self.put(PAINTING, '<H', 3)
        self.step()

    def test_a_choice_reaches_the_script(self):
        self.title_up()
        self.script_opens()
        self.assertEqual(self.d.ILCT_TitleOpen(), 1)
        self.assertEqual(self.get(RESULT, '<B'), 2)
        self.step()
        self.step(act_pressed=1 << MENU_DOWN)
        self.step(act_pressed=1 << CONFIRM)
        self.assertEqual((self.get(RESULT, '<B'), self.get(MENU, '<Q')), (1, 0), 'Load Game')

    def test_hosting_is_forgotten_when_the_load_list_closes(self):
        self.title_up()
        self.script_opens(1)
        self.step()
        self.step(act_pressed=1 << MENU_DOWN)
        self.step(act_pressed=1 << CONFIRM)
        self.assertEqual((self.get(RESULT, '<B'), self.d.ILCT_TitleWish()), (1, 1), 'the load list opens, with hosting to follow')
        self.script_opens(1)
        self.step()
        self.assertEqual(self.d.ILCT_TitleWish(), 0)

    def test_our_list_comes_back_from_every_page(self):
        pages = (('New Game', 0, 0, 0, 0), ('Load Game', 1, 0, 1, 1), ('Host Game', 1, 1, 1, 1), ('Trial Mode', 2, 0, 5, 2))
        for location in (12, 0):
            for name, opens_on, down, result, again in pages:
                for still in (0, 20000):
                    with self.subTest(name, location=location, still=still):
                        self.put(LOGO, '<Q', 0)
                        self.put(MENU, '<Q', 0)
                        self.step()
                        self.put(LOCATION, '<I', location)
                        self.title_up()
                        self.script_opens(opens_on)
                        self.step()
                        for _ in range(down):
                            self.step(act_pressed=1 << MENU_DOWN)
                        self.step(act_pressed=1 << CONFIRM)
                        self.assertEqual((self.get(RESULT, '<B'), self.get(MENU, '<Q')), (result, 0))
                        for _ in range(2):
                            for _ in range(200):
                                self.step(draw=False)
                            self.step(ms=16 + still, draw=False)
                            self.script_opens(again)
                            for _ in range(100):
                                self.step()
                            self.assertEqual((self.d.ILCT_TitleOpen(), self.get(RESULT, '<B')), (1, 2))
                            self.step(act_pressed=1 << CONFIRM)
                            self.assertEqual(self.get(RESULT, '<B'), result, 'the same row is chosen again')
                        self.script_opens(again)
                        self.step()

    def test_joining_keeps_our_list_open_until_it_is_stopped(self):
        self.title_up()
        self.script_opens(1)
        self.step()
        for _ in range(2):
            self.step(act_pressed=1 << MENU_DOWN)
        self.step(act_pressed=1 << CONFIRM)
        joins = lambda: (self.d.ILCT_TitleWaits(), self.d.ILCT_TitleOpen(), self.get(RESULT, '<B'))
        self.assertEqual(joins(), (1, 1, 2), 'the script waits')
        self.step(act_pressed=1 << MENU_DOWN)
        self.step(act_pressed=1 << CONFIRM)
        self.assertEqual(joins(), (1, 1, 2), 'nothing else can be chosen')
        self.step(act_pressed=1 << CANCEL)
        self.assertEqual(joins(), (0, 1, 2))

    def test_a_friend_who_leaves_from_our_list_finds_it_again(self):
        self.title_up()
        self.script_opens(1)
        self.step()
        self.put(LOCATION, '<I', 385)       # the host's save is in place, the logo closes some frames later
        for _ in range(3):
            self.step()
            self.assertEqual((self.d.ILCT_TitleOpen(), self.get(MENU, '<Q')), (0, 0), "the game's menu does not open on the way out")
        self.put(LOGO, '<Q', 0)
        self.step()
        self.put(LOCATION, '<I', 12)
        self.title_up()
        self.script_opens(1)
        self.assertEqual(self.d.ILCT_TitleOpen(), 1)

    def test_our_list_opens_on_the_way_back_from_a_game(self):
        self.put(LOCATION, '<I', 0)         # the game wipes its save image on the way
        self.title_up()
        self.script_opens(1)
        self.assertEqual(self.d.ILCT_TitleOpen(), 1)
        self.step()
        self.put(LOCATION, '<I', 385)
        self.step()
        self.assertEqual(self.d.ILCT_TitleOpen(), 0)

    def test_without_saves_load_game_is_passed_over(self):
        self.put(SAVES, '<B', 0)
        self.title_up()
        self.script_opens(1)
        self.step()
        self.step(act_pressed=1 << MENU_DOWN)
        self.step(act_pressed=1 << MENU_DOWN)
        self.step(act_pressed=1 << CONFIRM)
        self.assertEqual(self.get(RESULT, '<B'), 5, 'Trial Mode')

    def test_the_games_menu_opens_when_ours_cannot_be_drawn_any_more(self):
        self.title_up()
        self.script_opens(1)
        self.step()
        self.assertEqual(self.d.ILCT_TitleOpen(), 1)
        for _ in range(100):
            self.step(draw=False)
        self.assertEqual((self.d.ILCT_TitleOpen(), self.get(MENU, '<Q')), (0, STOCK_MENU))
        self.assertEqual(self.get(RESULT, '<B'), 2)
        self.step()
        self.assertEqual(self.get(MENU, '<Q'), STOCK_MENU, 'it is left alone')
        self.put(MENU, '<Q', 0)
        before = self.stats().drawn
        for _ in range(3):
            self.step()
        self.assertEqual(self.stats().drawn, before, 'the page chosen there is not covered')

    def test_a_pause_of_the_whole_game_keeps_our_menu(self):
        self.title_up()
        self.script_opens(1)
        self.step()
        self.step(ms=20000)
        self.step()
        self.assertEqual(self.d.ILCT_TitleOpen(), 1)

    def test_the_games_menu_opens_when_ours_was_never_drawn(self):
        self.put(LOGO, '<Q', 1)
        self.put(PAINTING, '<H', 3)
        for _ in range(3):
            self.step(draw=False)
        self.script_opens()
        self.assertEqual((self.d.ILCT_TitleOpen(), self.get(MENU, '<Q')), (0, STOCK_MENU))


for _name in [n for n in dir(to.HookTest) if n.startswith('test_')]:
    setattr(TitleScreenTest, _name, None)

if __name__ == '__main__':
    unittest.main()
