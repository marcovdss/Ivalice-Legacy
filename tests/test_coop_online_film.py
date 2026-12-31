"""A friend sees the host's films. Whatever happens, the friend's screen, sound and HUD come back."""
from __future__ import annotations

import ctypes
import struct
import unittest

from coop_native_support import native_test
from coop_online_support import coop_dll
from coop_session_support import Image

INT, UINT, FLOAT, TIME = ctypes.c_int32, ctypes.c_uint32, ctypes.c_float, ctypes.c_uint64
NONE, LOADS, READY, RUNS, ENDS, FADES = 0, 1, 2, 3, 5, 6


class Calls(ctypes.Structure):
    _fields_ = [(name, ctypes.CFUNCTYPE(result, *args)) for name, result, args in (
        ('state', INT, ()), ('load', None, (UINT,)), ('loaded', None, ()), ('start', None, ()), ('stop', None, (INT,)),
        ('hud', None, (INT, UINT)), ('music_setting', INT, ()), ('volume', None, (FLOAT, INT)), ('fade', None, (INT, INT, INT, INT)))]


class Player:
    """The game's own film player: it loads, runs to its end and goes back to nothing."""

    def __init__(self, seconds: float = 5, loads: float = 0.3, exists: bool = True):
        self.length, self.loads, self.exists = seconds * 1000, loads * 1000, exists
        self.now = self.at = 0
        self.value, self.hidden, self.music, self.black, self.shown = NONE, False, 0.8, False, []
        self.calls = Calls(*(form(getattr(self, name)) for name, form in Calls._fields_))

    def tick(self, ms: int):
        self.now += ms
        passed = self.now - self.at
        if self.value == LOADS and passed >= self.loads and not self.exists:
            self.value = NONE
        elif self.value == RUNS and passed >= self.length:
            self.value, self.black = ENDS, True
        elif self.value == ENDS or (self.value == FADES and passed >= 500):
            self.value = NONE

    def state(self):
        return self.value

    def load(self, number):
        self.shown.append(number)
        self.value, self.at = LOADS, self.now

    def loaded(self):
        if self.exists and self.now - self.at >= self.loads:
            self.value = READY

    def start(self):
        assert self.value == READY
        self.value, self.at = RUNS, self.now

    def stop(self, fade):
        self.value, self.at = FADES, self.now

    def hud(self, show, group):
        assert group == 4
        self.hidden = not show

    def music_setting(self):
        return 80

    def volume(self, part, kind):
        assert kind == 1
        self.music = round(part, 2)

    def fade(self, slot, frames, comes, white):
        assert (slot, comes) == (0, 1)
        self.black = False


@native_test
class FilmTest(unittest.TestCase):
    def setUp(self):
        self.dll = ctypes.WinDLL(str(coop_dll()))
        self.dll.ILCT_MirrorClear()
        self.host = Image()
        self.addCleanup(self.host.close)
        self.player = self.host.alloc(16)
        self.host.put_global(0x1F81218, struct.pack('<Q', self.player))
        self.host_plays(NONE)
        self.step(Player(), 0.1, shown=False)

    def host_plays(self, state: int, number: int = 0xFFFFFFFF, title: bool = False) -> int:
        self.host.put(self.player, struct.pack('<II', number, state))
        return self.dll.ILCT_FilmHear(ctypes.c_uint64(self.host.base), int(title))

    def step(self, friend: Player, seconds: float, shown: bool = True, loads: bool = False) -> int:
        busy = 0
        for _ in range(round(seconds * 50)):
            friend.tick(20)
            busy = self.dll.ILCT_FilmStep(int(shown), int(loads), ctypes.byref(friend.calls), TIME(friend.now))
        return busy

    def assert_back(self, friend: Player, busy: int):
        self.assertEqual((busy, friend.value, friend.hidden, friend.music, friend.black), (0, NONE, False, 0.8, False))

    def test_the_friend_sees_the_hosts_film_to_its_end(self):
        friend = Player()
        self.assertEqual(self.host_plays(LOADS, 32), 0, 'the friend loads it when it runs')
        self.assertEqual((self.host_plays(RUNS, 32), self.host_plays(RUNS, 32), self.host_plays(4, 32)), (1, 0, 0))
        self.step(friend, 1)
        self.assertEqual((friend.shown, friend.value, friend.hidden, friend.music), ([32], RUNS, True, 0.0))
        self.step(friend, 4)
        self.assertEqual(self.host_plays(NONE), 1)
        self.assertEqual((self.step(friend, 0.2), friend.value), (1, RUNS), 'the last moments are not cut off')
        self.assert_back(friend, self.step(friend, 1))
        self.step(friend, 3)
        self.assertEqual(friend.shown, [32], 'once')
        self.host_plays(RUNS, 32)
        self.step(friend, 1)
        self.assertEqual(friend.shown, [32, 32], 'the same one again')
        self.host_plays(FADES, 32)
        self.assert_back(friend, self.step(friend, 1))

    def test_the_screen_always_comes_back(self):
        def skips(friend):
            self.assertEqual(self.host_plays(FADES, 7), 1)
            return self.step(friend, 0.7)

        def to_title(friend):
            self.assertEqual(self.host_plays(RUNS, 7, title=True), 1)
            return self.step(friend, 0.7)

        def over(friend):
            self.host_plays(NONE)
            return self.step(friend, 4)

        ends = {'the host skips': skips, 'the host leaves for the title': to_title, 'the host is long done': over,
                'the friend is no longer there': lambda friend: self.step(friend, 0.7, shown=False), 'it ends first here': lambda friend: self.step(friend, 61)}
        for when in (0.02, 0.1, 0.5, 2):
            for name, ended in ends.items():
                with self.subTest(name, when=when):
                    friend = Player(60)
                    self.assertEqual(self.host_plays(RUNS, 7), 1)
                    self.step(friend, when)
                    ended(friend)
                    self.assert_back(friend, self.step(friend, 1, shown=name != 'the friend is no longer there'))
                    self.assertEqual(friend.shown, [7])
                    self.host_plays(NONE)

    def test_two_films_in_a_row_are_both_seen(self):
        for name, between in {'the first ran out': NONE, 'the host skipped it': FADES}.items():
            for gap in (0.02, 0.3):
                with self.subTest(name, gap=gap):
                    friend = Player(60)
                    self.host_plays(RUNS, 22)
                    self.step(friend, 1)
                    self.host_plays(between, 22)
                    self.step(friend, gap)
                    self.host_plays(RUNS, 24)
                    self.step(friend, 3)
                    self.assertEqual((friend.shown, friend.value, friend.hidden), ([22, 24], RUNS, True))
                    self.host_plays(FADES, 24)
                    self.assert_back(friend, self.step(friend, 1))
                    self.host_plays(NONE)

    def test_a_film_that_began_while_the_friend_loaded(self):
        for waits, seen in ((3, [40]), (11, [])):
            with self.subTest(waits=waits):
                friend = Player(12)
                self.host_plays(RUNS, 40)
                self.step(friend, waits, shown=False, loads=True)
                self.assertEqual(friend.shown, [])
                self.step(friend, 8)
                self.assertEqual(friend.shown, seen)
                self.host_plays(NONE)
                self.step(friend, 3.5)
                self.assertEqual(friend.value, RUNS if seen else NONE, 'its end is not cut off')
                self.assert_back(friend, self.step(friend, 4))
        friend = Player()
        self.host_plays(RUNS, 41)
        self.step(friend, 1, shown=False)
        self.host_plays(FADES, 41)
        self.assertEqual((self.step(friend, 2), friend.shown), (0, []), 'it was over before')

    def test_a_film_that_is_not_there_or_never_loads(self):
        for friend in (Player(exists=False), Player(loads=1e9)):
            self.host_plays(RUNS, 9)
            self.step(friend, 1)
            self.assertFalse(friend.hidden)
            self.assert_back(friend, self.step(friend, 11))
            self.host_plays(NONE)

    def test_a_film_of_the_friends_own_game_is_left_alone(self):
        friend = Player(3)
        friend.load(1)
        self.host_plays(RUNS, 9)
        self.assertEqual((self.step(friend, 1), friend.shown, friend.hidden), (0, [1], False))

    def test_no_fade_into_an_area_that_loads(self):
        friend = Player(2)
        self.host_plays(RUNS, 9)
        self.step(friend, 1)
        friend.black = True
        self.assertEqual(self.step(friend, 1, shown=False, loads=True), 0)
        self.assertEqual((friend.black, friend.hidden, friend.music), (True, False, 0.8), 'the area fades in by itself')


if __name__ == '__main__':
    unittest.main()
