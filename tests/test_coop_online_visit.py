"""A friend's way into the host's world and home again: step by step with a small copy of the game's start, then between games."""
from __future__ import annotations

import ctypes
import random
import struct
import time
import unittest

import coop_online_support as support
import test_coop_online as online
import test_coop_patch_engine as pe
from coop_native_support import native_test
from coop_online_world import EXPLORED, FILE_TASK, FLAGS, IMAGE_BYTES, JUMP_LOCK, NEXT_AREA, SETTINGS, WORKING, World, save_state

NOTHING, CANNOT, BEGAN, OVER, LEFT = range(5)
HOME, ON_THE_WAY, THERE, GOING_HOME = range(4)
NOT_WAITING, FIELD, OWN = range(3)
START = [('scripts',), ('settle',), ('start', 1, 1, 1), ('end', 0), ('end', 1), ('end', 2), ('end', 3)]
FROM_TITLE = [('party',), ('menus',), ('scripts',), ('close',), ('settle',), ('ready',), ('area', 1, 1, 1), ('settings',)]
TITLE_KIND, PARTY_LOAD = 0x2AEE4D8, 0x2089344
OURS, THEIRS, NEXT = 346, 940, 512


def theirs(seed: int = 9, location: int = THEIRS) -> bytes:
    return save_state(seed, location)[WORKING]


@unittest.skipUnless(pe.NATIVE and pe.GAME, 'requires the pinned MSYS2 g++ and IVALICE_LEGACY_GAME')
class VisitTest(unittest.TestCase):
    def setUp(self):
        self.twin = pe.Twin.get()
        self.d = self.twin.dll
        self.reset()

    def reset(self, *owned: str):
        """`owned`: rows another mod has already changed."""
        self.d.ILCT_VisitClear()
        self.twin.reset()
        self.addCleanup(self.twin.reset)
        for row in owned:
            self.twin.poke(pe.TWIN_BASE + self.twin.rows[self.twin.index[row]]['rva'], b'\xE9\x01\x02\x03\x00')
        self.assertEqual(self.twin.call('ILCT_PatchInstall').result, pe.OK)
        self.addCleanup(self.d.ILCT_VisitCalls, *[None] * 6)
        self.addCleanup(self.d.ILCT_VisitClear)
        self.new_world()

    def new_world(self):
        self.d.ILCT_VisitClear()
        self.d.ILCT_VisitTitle(0)
        self.d.ILCT_VisitEarly(0)
        self.world = World(self.d)
        self.world.save(3, OURS)
        self.world.visits()
        self.d.ILCT_OnlineStartWatch(1)
        self.now = 10_000
        self.wish = dict(world=theirs(), location=THEIRS, number=1, stay=1, field=1, down=0)

    def step(self, **wish) -> int:
        self.wish.update(wish)
        self.now += 16
        w = self.wish
        return self.d.ILCT_VisitStep(ctypes.c_uint64(self.world.image.base), w['world'], w['location'], w['number'], w['stay'], w['field'], w['down'],
                                     ctypes.c_uint64(self.now))

    def state(self) -> tuple:
        """Where, the files locked, the world held."""
        return self.d.ILCT_VisitWhere(), self.d.ILCT_OnlineSaveLocked(), self.d.ILCT_OnlineWorldHeld()

    def put(self, at: int, value: int):
        self.world.image.put_global(at, struct.pack('<i', value))

    def test_in_and_home(self):
        w, own = self.world, self.world.own()
        at, n = SETTINGS
        mine = ctypes.string_at(w.image.va(WORKING + at), n)
        self.assertEqual((self.step(), w.calls), (BEGAN, START), 'the files are locked and the world is held before it starts')
        self.assertEqual(w.started_with(), self.wish['world'][:at] + mine + self.wish['world'][at + n:], "the host's world with this player's settings")
        self.assertEqual((self.step(), self.state(), self.d.ILCT_VisitStands(1)), (NOTHING, (ON_THE_WAY, 1, 1), 0))
        w.arrives()
        self.assertEqual((self.step(), self.state(), self.d.ILCT_VisitStands(1), self.d.ILCT_VisitStands(2)), (NOTHING, (THERE, 1, 1), 1, 0))
        changed = bytes(range(n))
        w.image.put_global(WORKING + at, changed)
        spots = [w.units[i]['at'] for i in (1, 2, 3)]
        w.calls.clear()
        self.assertEqual((self.step(stay=0), self.state(), w.calls), (NOTHING, (GOING_HOME, 1, 1), START))
        self.assertEqual((w.went()[1], w.begun[1][at:at + n]), ([OURS, own], changed), 'the settings of now, everything else as it was')
        self.assertEqual((self.step(), self.state()), (NOTHING, (GOING_HOME, 1, 1)))
        w.arrives()
        self.assertEqual((self.step(), self.state()), (OVER, (HOME, 1, 0)))
        self.assertEqual(self.d.ILCT_VisitWord(5), 1, 'home in the own world')
        self.assertEqual(w.put_there, [(w.names[i].actor, spot, 0, 1) for i, spot in zip((1, 2, 3), spots)], 'the party where it stood')
        self.assertEqual((self.step(), self.state(), self.d.ILCT_VisitBusy()), (NOTHING, (HOME, 0, 0), 0))

    def test_scripts_can_tell_whose_world_this_is(self):
        w, d = self.world, self.d
        shown = lambda: (d.ILCT_VisitWord(0), d.ILCT_VisitWord(1) - first)
        first = d.ILCT_VisitWord(1)
        self.step(field=0)
        self.assertEqual(shown(), (0, 0), 'still at home')
        self.step(field=1)
        self.assertEqual((w.told, shown()), ([(1, first + 1)], (1, 1)), "said before the host's world starts")
        w.arrives()
        self.step()
        self.step(number=2)
        self.assertEqual(shown(), (1, 2), 'another world of the host')
        w.arrives()
        self.step()
        self.step(stay=0)
        self.assertEqual(shown(), (1, 3), 'on the way home')
        w.arrives()
        self.step()
        self.assertEqual(shown(), (0, 3))
        self.step()
        self.step(stay=1, number=3)
        self.assertEqual(shown(), (1, 4))
        d.ILCT_OnlineStartWorld()
        self.assertEqual((self.step(), shown()), (LEFT, (0, 4)), 'the player loaded another save')

    def test_the_way_in_waits(self):
        cases = {'no world yet': (dict(world=None), None, NOT_WAITING), 'a menu': (dict(field=0), None, FIELD), 'everybody is down': (dict(down=1), None, FIELD),
                 'an area change': ({}, (NEXT_AREA, 5), FIELD), 'the area loads': ({}, (JUMP_LOCK, 1), FIELD), 'the game saves': ({}, (FILE_TASK, 2), FIELD),
                 'the scripts are between two sets': ({}, 'party', OWN), 'the Trial Mode': ({}, 'trial', OWN)}
        for name, (wish, memory, waits) in cases.items():
            with self.subTest(name):
                self.reset()
                w = self.world
                flags = w.game.battle + 4
                if memory == 'party':
                    w.second_set(True)
                elif memory == 'trial':
                    w.image.put_global(WORKING + 0x57, b'\1')
                elif memory:
                    w.image.put_global(memory[0], struct.pack('<i', memory[1]))
                before = w.working()
                for _ in range(3):
                    self.assertEqual((self.step(**wish), self.d.ILCT_VisitWaits(), self.state()), (NOTHING, waits, (HOME, 0, 0)))
                self.assertEqual((w.calls, w.working() == before), ([], True))
                if memory == 'party':
                    w.image.p32(flags, 0)
                elif memory == 'trial':
                    w.image.put_global(WORKING + 0x57, b'\0')
                elif memory:
                    w.image.put_global(memory[0], struct.pack('<i', -1 if memory[0] == NEXT_AREA else 0))
                self.now += 500
                self.assertEqual(self.step(world=theirs(), field=1, down=0), BEGAN)

    def test_a_part_another_mod_owns(self):
        for row in ('WS-01', 'SV-01', 'SV-02', 'WH-01', 'WH-06', 'WH-12'):
            with self.subTest(row):
                self.reset(row)
                before = self.world.working()
                self.assertEqual((self.step(), self.world.calls, self.world.working() == before), (CANNOT, [], True))
                self.step(stay=0)
                self.assertEqual((self.state(), self.d.ILCT_VisitBusy()), ((HOME, 0, 0), 0))

    def go_in(self):
        self.assertEqual(self.step(), BEGAN)
        self.world.arrives()
        self.step()
        self.assertEqual(self.state(), (THERE, 1, 1))

    def title(self, waits: int, up: int):
        self.d.ILCT_VisitTitle(waits | up << 1)

    def test_from_the_title_and_back_to_it(self):
        w = self.world
        self.put(PARTY_LOAD, 3)
        w.image.put_global(TITLE_KIND, b'\3')
        self.title(waits=1, up=1)
        self.put(FILE_TASK, 1)
        self.assertEqual((self.step(field=0), w.calls), (NOTHING, []), 'the title still reads its save files')
        self.put(FILE_TASK, 0)
        self.assertEqual((self.step(), w.calls), (BEGAN, FROM_TITLE), 'the files are locked and the world is held before it starts')
        self.assertEqual((w.word(PARTY_LOAD), ctypes.string_at(w.image.va(TITLE_KIND), 1)), (2, b'\2'), 'not as the Trial Mode')
        self.assertEqual((self.step(), self.state()), (NOTHING, (ON_THE_WAY, 1, 1)), 'the title is still up')
        self.title(waits=0, up=0)
        self.step()
        self.assertEqual((self.step(field=1), self.state(), self.d.ILCT_VisitStands(1)), (NOTHING, (THERE, 1, 1), 1))
        self.step(world=theirs(10, NEXT), location=NEXT, number=2)
        self.assertEqual(w.calls[len(FROM_TITLE):], START, 'from area to area as always')
        w.arrives()
        self.step()
        w.calls.clear()
        self.assertEqual((self.step(stay=0), w.calls, self.state()), (NOTHING, [('title',)], (GOING_HOME, 1, 1)))
        for _ in range(3):
            self.assertEqual((self.step(), self.state()), (NOTHING, (GOING_HOME, 1, 1)), "locked while the host's world stands")
        self.title(waits=0, up=1)
        self.assertEqual((self.step(field=0), self.state(), w.put_there), (OVER, (HOME, 1, 0), []))
        self.assertEqual((self.step(), self.state(), self.d.ILCT_VisitBusy()), (NOTHING, (HOME, 0, 0), 0))
        self.assertEqual(len(w.begun), 2)

    def test_the_player_goes_to_the_title(self):
        self.go_in()
        self.title(waits=0, up=1)
        self.assertEqual((self.step(field=0), self.state()), (LEFT, (HOME, 1, 0)))
        self.assertEqual(self.d.ILCT_VisitWord(5), 0)
        self.step(stay=0)
        self.assertEqual((self.state(), len(self.world.begun)), ((HOME, 0, 0), 1), 'the files are open again for the next save')

    def test_from_area_to_area(self):
        self.go_in()
        w = self.world
        self.step(field=0)
        self.assertEqual((self.state(), self.d.ILCT_VisitStands(1)), ((THERE, 1, 1), 1), 'a menu ends nothing')
        self.step(world=theirs(10, NEXT), location=NEXT, number=2)
        self.assertEqual((len(w.begun), self.d.ILCT_VisitStands(1), self.d.ILCT_VisitStands(2)), (1, 1, 0), 'not under an open menu')
        self.step(field=1)
        self.assertEqual((w.went()[1][0], self.state(), self.d.ILCT_VisitStands(2)), (NEXT, (ON_THE_WAY, 1, 1), 0))
        self.step(world=theirs(11, THEIRS), location=THEIRS, number=3)
        self.assertEqual(len(w.begun), 2, 'one area at a time')
        w.arrives()
        self.step()
        w.arrives()
        self.step()
        self.assertEqual(([p for p, _ in w.went()], self.state(), self.d.ILCT_VisitStands(3)), ([THEIRS, NEXT, THEIRS], (THERE, 1, 1), 1))
        self.step(world=None)
        self.step(world=theirs(11, THEIRS))
        self.assertEqual(len(w.begun), 3, 'the same number is the same world')

    def test_the_host_ends_it_while_the_area_loads(self):
        own = self.world.own()
        self.assertEqual(self.step(), BEGAN)
        for _ in range(5):
            self.assertEqual(self.step(stay=0, world=None), NOTHING)
        self.assertEqual(len(self.world.begun), 1)
        self.world.arrives()
        self.step()
        self.assertEqual((self.world.went()[1], self.state()), ([OURS, own], (GOING_HOME, 1, 1)))

    def test_home_from_a_party_that_is_down(self):
        self.go_in()
        self.step(stay=0, field=0)
        self.assertEqual(len(self.world.begun), 1)
        self.step(down=1)
        self.assertEqual(len(self.world.begun), 2)

    def test_the_player_loads_a_save_of_their_own(self):
        self.go_in()
        self.d.ILCT_OnlineStartWorld()
        self.put(FILE_TASK, 3)
        self.assertEqual((self.step(), self.state()), (LEFT, (HOME, 1, 0)))
        self.assertEqual(self.d.ILCT_VisitWord(5), 0)
        for _ in range(3):
            self.assertEqual((self.step(), self.state(), self.d.ILCT_VisitBusy()), (NOTHING, (HOME, 1, 0), 1), 'the load is not over')
        self.put(FILE_TASK, 0)
        self.step(stay=0)
        self.assertEqual((self.state(), self.d.ILCT_VisitBusy(), len(self.world.begun)), ((HOME, 0, 0), 0, 1))

    def files_left(self, left: int = 0) -> int:
        """The game's start of an area asks what is still on the way."""
        return self.d.ILCT_OnlineFilesLeft(left)

    def early(self, seed: int = 10, location: int = NEXT, number: int = 2) -> bytes:
        """On the way with the host, and the area has loaded."""
        self.d.ILCT_VisitEarly(1)
        self.addCleanup(self.d.ILCT_VisitEarly, 0)
        world = theirs(seed, location)
        self.step(world=world, location=location, number=number)
        self.assertEqual((self.state(), self.files_left(5), self.files_left()), ((ON_THE_WAY, 1, 1), 5, 1))
        return world

    def final(self, world: bytes, *changes: tuple[int, bytes]) -> bytes:
        self.d.ILCT_VisitEarly(0)
        for at, value in changes:
            world = world[:at] + value + world[at + len(value):]
        return world

    def test_along_before_the_host_stands_there(self):
        self.go_in()
        w, (at, n) = self.world, SETTINGS
        early = self.early()
        self.assertEqual(w.went()[1][0], NEXT)
        for _ in range(3):
            self.step()
            self.step(world=None)
            self.assertEqual((self.files_left(), self.state()), (1, (ON_THE_WAY, 1, 1)), 'the host is not there yet')
        mine = bytes(range(n))
        w.image.put_global(WORKING + at, mine)
        w.image.put_global(WORKING + 0x1262, b'\x21')
        party = ctypes.string_at(w.image.va(WORKING + 0xE240), IMAGE_BYTES - 0xE240)
        final = self.final(early, (0x204, b'the door is open'), (0x1260, b'\2\0\4'), (0xE240, b'\x77' * 0x200), (0x20000, b'not this'))
        worlds = self.d.ILCT_VisitWord(1)
        self.step(world=final)
        self.assertEqual((self.files_left(), len(w.begun), self.d.ILCT_VisitWord(1)), (0, 2, worlds), 'the same world goes on')
        head = bytearray(final[:0xE240])
        head[at:at + n], head[0x1261], head[0x1262] = mine, 1, 0x24
        self.assertEqual(w.working()[:0xE240], bytes(head), "the host's values, this player's settings")
        self.assertEqual(w.working()[0xE240:], party)
        self.assertEqual(ctypes.string_at(w.image.va(FLAGS), 0x200), b'\x77' * 0x200)
        self.assertEqual(self.d.ILCT_VisitStands(2), 0)
        w.arrives()
        self.step()
        self.assertEqual((self.state(), self.d.ILCT_VisitStands(2), len(w.begun)), ((THERE, 1, 1), 1, 2))

    def test_the_host_is_there_first(self):
        self.go_in()
        self.d.ILCT_VisitEarly(1)
        early = theirs(10, NEXT)
        self.step(world=early, location=NEXT, number=2)
        self.d.ILCT_VisitEarly(0)
        self.step()
        self.assertEqual(self.files_left(2), 2)
        self.assertEqual((self.files_left(), self.step(), self.files_left()), (1, NOTHING, 0), 'the final values wait for the area')

    def test_home_while_the_area_waits(self):
        own = self.world.own()
        self.go_in()
        self.early()
        w = self.world
        self.assertEqual((self.step(stay=0, world=None), self.state(), self.files_left()), (NOTHING, (ON_THE_WAY, 1, 1), 0), 'it goes on first')
        self.step(field=0)
        w.game.place(THEIRS)
        self.assertEqual((self.d.ILCT_OnlineExitsAreFree(), len(w.begun)), (1, 2), 'a scene may lead on to another area')
        w.arrives()
        self.step(field=0)
        self.assertEqual((len(w.begun), self.state()), (2, (ON_THE_WAY, 1, 1)))
        self.step(field=1)
        self.assertEqual((w.went()[2], self.state(), self.d.ILCT_OnlineExitsAreFree()), ([OURS, own], (GOING_HOME, 1, 1), 0))
        w.arrives()
        self.assertEqual((self.step(), self.state()), (OVER, (HOME, 1, 0)))
        self.step()
        self.assertEqual((self.state(), self.d.ILCT_VisitBusy(), self.d.ILCT_OnlineStartHeld()), ((HOME, 0, 0), 0, 0))

    def test_the_host_went_on_and_sends_no_world_yet(self):
        self.go_in()
        self.early()
        self.d.ILCT_VisitEarly(2)
        self.step(world=None)
        self.assertEqual((self.files_left(), self.d.ILCT_OnlineExitsAreFree(), self.state()), (0, 1, (ON_THE_WAY, 1, 1)))

    def test_the_wrong_area_waits(self):
        other = theirs(12, THEIRS)
        for name, early, world, where in (('the host went on', 1, other, THEIRS), ('the host is somewhere else', 0, other, THEIRS),
                                          ('another way in', 0, None, NEXT)):
            with self.subTest(name):
                self.new_world()
                self.go_in()
                first = self.early()
                world = world or self.final(first, (0x1248, b'\x09'))
                self.d.ILCT_VisitEarly(early)
                self.step(world=world, location=where, number=2 if where == NEXT else 3)
                self.assertEqual((self.files_left(), len(self.world.begun)), (0, 2))
                self.world.arrives()
                self.step()
                self.assertEqual((len(self.world.begun), self.world.went()[-1][0], self.files_left()), (3, where, early))

    def test_the_area_does_not_wait(self):
        for name in ('another mod', 'it went on by itself', 'it never asked'):
            with self.subTest(name):
                self.reset(*(['MT-02'] if name == 'another mod' else []))
                self.go_in()
                self.d.ILCT_VisitEarly(1)
                w, early = self.world, theirs(10, NEXT)
                self.step(world=early, location=NEXT, number=2)
                self.assertEqual(len(w.begun), 1 if name == 'another mod' else 2)
                if name == 'it went on by itself':
                    self.assertEqual([self.files_left() for _ in range(2001)][-1], 0)
                for _ in range(3):
                    w.arrives()
                    self.step()
                self.assertEqual(len(w.begun), 1 if name == 'another mod' else 2, 'not twice from the same early image')
                self.assertEqual(self.d.ILCT_VisitStands(2), 0)
                self.step(world=self.final(early))
                self.assertEqual((w.went()[-1][0], len(w.begun)), (NEXT, 2 if name == 'another mod' else 3), 'as without an early one')
                w.arrives()
                self.step()
                self.assertEqual((self.state(), self.d.ILCT_VisitStands(2)), ((THERE, 1, 1), 1))

    def test_the_way_in_takes_no_early_world(self):
        self.d.ILCT_VisitEarly(1)
        self.addCleanup(self.d.ILCT_VisitEarly, 0)
        self.assertEqual((self.step(), self.state()), (NOTHING, (HOME, 0, 0)))

    def test_explored_squares_stay_in_the_world_they_belong_to(self):
        w, before, there = self.world, bytes(range(1, 33)), bytes(range(101, 133))
        w.explore(before)
        self.assertEqual(self.step(), BEGAN)
        w.area_ends()
        self.assertEqual(w.squares(), self.wish['world'][EXPLORED:EXPLORED + 32], "the host's, as they came")
        w.arrives()
        self.step()
        w.explore(there)
        self.step(stay=0)
        w.area_ends()
        self.assertEqual(w.squares(), before, 'the own ones, with the last steps before the visit')

    def test_explored_squares_and_a_save_loaded_by_the_player(self):
        w = self.world
        for away in (1, 0):
            with self.subTest(away=away):
                self.new_world()
                w = self.world
                if away:
                    self.go_in()
                w.explore(bytes(range(101, 133)))
                w.image.put_global(WORKING + EXPLORED, b'\7' * 32)
                self.d.ILCT_OnlineStartWorld()
                w.area_ends()
                self.assertEqual(w.squares() == b'\7' * 32, away == 1, 'without a visit the game does as always')

    def test_any_order_ends_at_home_with_the_own_world(self):
        for seed in range(60):
            r = random.Random(seed)
            self.new_world()
            own, w = self.world.own(), self.world
            for _ in range(80):
                if r.random() < 0.3:
                    w.arrives()
                self.d.ILCT_VisitEarly(int(r.random() < 0.4))
                for _ in range(r.choice((0, 0, 1, 3000))):
                    self.files_left()
                number = r.randrange(1, 4)
                end = self.step(stay=int(r.random() < 0.8), field=int(r.random() < 0.8), down=int(r.random() < 0.1), number=number,
                                location=(THEIRS, NEXT, OURS)[number - 1], world=theirs(20 + number, (THEIRS, NEXT, OURS)[number - 1]))
                where, locked, held = self.state()
                self.assertEqual((held, locked or where == HOME), (int(where != HOME), 1), (seed, end))
            self.d.ILCT_VisitEarly(0)
            for _ in range(8):
                w.arrives()
                self.step(stay=0, field=1, down=0)
            self.assertEqual((self.state(), self.d.ILCT_VisitBusy()), ((HOME, 0, 0), 0), seed)
            if w.begun:
                self.assertEqual(w.went()[-1], [OURS, own], seed)


NO_WORLD, LOADING, CUTSCENE, MENU, IN_FIELD, PARTY_DOWN = range(1, 7)
GOES_ON, IN_MENU, IN_SHOP, TALKING, IN_SCENE, PAUSED, LOADS, AT_TITLE = range(8)


@unittest.skipUnless(pe.NATIVE and pe.GAME, 'requires the pinned MSYS2 g++ and IVALICE_LEGACY_GAME')
class WhyStillTest(unittest.TestCase):
    def test_what_stops_the_hosts_world(self):
        world = World(pe.Twin.get().dll)
        for phase, screen, why in ((0, {}, GOES_ON), (NO_WORLD, {}, AT_TITLE), (LOADING, {}, LOADS), (CUTSCENE, {}, IN_SCENE), (IN_FIELD, {}, GOES_ON),
                                   (PARTY_DOWN, {}, GOES_ON), (IN_FIELD, {'paused': 5}, PAUSED), (MENU, {'paused': 5}, PAUSED), (MENU, {}, TALKING),
                                   (MENU, {'id_': 2, 'reasons': 1 << 13}, IN_MENU), (MENU, {'id_': 10}, IN_SHOP), (MENU, {'id_': 0x8002}, IN_MENU),
                                   (MENU, {'id_': 1}, GOES_ON), (MENU, {'id_': 1, 'reasons': 1}, IN_MENU), (MENU, {'id_': 4, 'reasons': 1 << 10}, GOES_ON),
                                   (MENU, {'id_': 3, 'reasons': 1 << 2}, IN_MENU)):
            world.screen(**screen)
            self.assertEqual(world.dll.ILCT_OnlineWhyStill(ctypes.c_uint64(world.image.base), phase), why, (phase, screen))


@unittest.skipUnless(pe.NATIVE and pe.GAME, 'requires the pinned MSYS2 g++ and IVALICE_LEGACY_GAME')
class BetweenGamesTest(online.OnlineCase):
    PLACE, OWN = 346, 500

    def hosts(self, **options):
        host = self.open(**options)
        host.do('world', foes=4)
        host.do('world', 'save', 5, self.PLACE)
        return host

    def visitor(self, host, name: str = 'Party One', hooks: bool = True, **options):
        friend = self.game(**options)
        if hooks:
            self.assertEqual(friend.do('hooks'), pe.OK)
        friend.do('world', foes=4, location=self.OWN)
        friend.do('world', 'save', 2, self.OWN)
        friend.do('world', 'visits')
        friend.own = [self.OWN, friend.do('world', 'own')]
        self.let_in(host, friend, name)
        return friend

    def let_in(self, host, friend, name: str):
        self.assertEqual(friend.connect(self.port, name=name), 0)
        asks = host.wait(lambda s: s['asks_name'] == name)
        host.do('command', 'ANSWER', peer=asks['asks'], accept=1)
        friend.wait(lambda s: s['state'] != 'ASKING')

    def until(self, what, timeout: float = 6):
        end = time.time() + timeout
        while not (value := what()):
            self.assertLess(time.time(), end)
            time.sleep(0.01)
        return value

    def comes(self, friend, times: int) -> list:
        """The game started its next world, and its area has loaded."""
        self.until(lambda: len(friend.do('world', 'went')) == times and friend.do('world', 'loads'))
        self.assertEqual(friend.do('call', 'ILCT_OnlineSaveLocked'), 1)
        friend.do('world', 'arrives')
        return friend.do('world', 'went')[-1]

    def shows(self, host, friend, hp: int):
        host.do('world', 'set', 1, hp=hp)
        self.until(lambda: friend.do('world', 'hp', 1) == hp)

    def test_in_along_and_home(self):
        host = self.hosts()
        friend = self.visitor(host)
        self.assertEqual(self.comes(friend, 1), [self.PLACE, host.do('world', 'own')])
        self.shows(host, friend, 777)
        self.assertIn("online: in the host's world", friend.do('log'))
        host.do('world', 'jumps', 940)
        time.sleep(0.3)
        self.assertEqual((friend.do('scene')['location'], len(friend.do('world', 'went'))), (self.PLACE, 1), 'the new name alone says nothing')
        host.do('world', 'arrives')
        self.assertEqual(self.comes(friend, 2), [940, host.do('world', 'own')])
        self.shows(host, friend, 778)
        host.do('world', 'jumps', 940)
        time.sleep(0.05)
        host.do('world', 'arrives')
        self.assertEqual(self.comes(friend, 3)[0], 940, 'the same place, entered again')
        self.shows(host, friend, 779)
        host.do('command', 'CLOSE')
        self.assertEqual(friend.wait(lambda s: s['state'] == 'OFF')['text'], 'The host left.')
        self.assertEqual(friend.do('open', 'HOST', 'LAN', online.CODE), 0)
        self.assertEqual(friend.wait(lambda s: s['reason'] == 'NOT_HOME')['text'], 'Wait until you are back in your own game.')
        self.assertEqual(self.comes(friend, 4), friend.own)
        self.until(lambda: friend.do('awake') == 0)
        self.assertEqual([friend.do('call', f'ILCT_{n}') for n in ('VisitWhere', 'VisitBusy', 'OnlineSaveLocked', 'OnlineWorldHeld')], [0, 0, 0, 0])
        self.assertIn('online: in the own world', friend.do('log'))

    def waits(self, friend, times: int):
        """The next area has loaded and holds."""
        self.until(lambda: len(friend.do('world', 'went')) == times and friend.do('call', 'ILCT_OnlineStartHeld') == 1)
        self.assertEqual(friend.do('call', 'ILCT_OnlineFilesLeft', 0), 1)

    def test_along_at_once(self):
        host = self.hosts()
        friend = self.visitor(host)
        self.comes(friend, 1)
        self.shows(host, friend, 777)
        host.do('world', 'leaves', 940)
        time.sleep(0.3)
        self.assertEqual(len(friend.do('world', 'went')), 1, 'it may open with a scene')
        host.do('world', 'arrives')
        self.comes(friend, 2)
        self.shows(host, friend, 778)
        for times, place in ((3, self.PLACE), (4, 940)):
            host.do('world', 'leaves', place)
            self.waits(friend, times)
            self.assertEqual(friend.do('world', 'went')[-1][0], place)
            host.do('world', 'door', times)
            host.do('world', 'arrives')
            self.until(lambda: friend.do('call', 'ILCT_OnlineFilesLeft', 0) == 0)
            self.assertEqual(friend.do('world', 'head'), host.do('world', 'head'))
            friend.do('world', 'arrives')
            self.shows(host, friend, 780 + times)
            self.assertEqual(len(friend.do('world', 'went')), times)
            self.assertEqual([friend.do('log').count(s) for s in ('waits here for the host', 'goes on here')], [times - 2] * 2)
        host.do('world', 'leaves', self.PLACE)
        self.waits(friend, 5)
        host.do('command', 'CLOSE')
        self.until(lambda: friend.do('call', 'ILCT_OnlineFilesLeft', 0) == 0)
        friend.do('world', 'arrives')
        self.assertEqual(self.comes(friend, 6), friend.own)
        self.until(lambda: friend.do('awake') == 0)
        self.assertEqual([friend.do('call', f'ILCT_{n}') for n in ('VisitWhere', 'VisitBusy', 'OnlineSaveLocked', 'OnlineWorldHeld')], [0, 0, 0, 0])

    def test_a_film_that_opens_an_area(self):
        host = self.hosts()
        friend = self.visitor(host)
        self.comes(friend, 1)
        self.shows(host, friend, 777)
        friend.do('world', 'films')
        host.do('world', 'jumps', 940)
        host.do('call', 'ILCT_OnlineForceField', 2)
        time.sleep(0.1)
        host.do('world', 'arrives')
        self.until(lambda: friend.do('scene')['location'] == 940)
        host.do('world', 'film', 40, 3)
        self.until(lambda: friend.do('world', 'film_here') == [3, 1, 40])
        self.until(lambda: (friend.do('call', 'ILCT_OnlineStill'), friend.do('call', 'ILCT_WaitHeldForHost')) == (IN_SCENE, 1))
        host.do('world', 'film', 0xFFFFFFFF, 0)
        host.do('call', 'ILCT_OnlineForceField', 1)
        time.sleep(1.5)
        self.assertEqual((friend.do('world', 'film_here'), len(friend.do('world', 'went'))), ([3, 1, 40], 1), 'no area loads under a film')
        friend.do('world', 'film_ends')
        self.assertEqual(self.comes(friend, 2)[0], 940)
        self.shows(host, friend, 778)
        self.assertEqual(friend.do('world', 'film_here')[1], 1, 'once')

    def test_a_second_friend_disturbs_nobody(self):
        host = self.hosts()
        first = self.visitor(host)
        self.comes(first, 1)
        self.shows(host, first, 801)
        second = self.visitor(host, 'Party Two')
        self.comes(second, 1)
        for hp in (802, 803):
            self.shows(host, first, hp)
            self.shows(host, second, hp)
        self.assertEqual((len(first.do('world', 'went')), len(second.do('world', 'went'))), (1, 1))
        second.do('command', 'CLOSE')
        self.assertEqual(self.comes(second, 2), second.own)
        self.shows(host, first, 804)
        self.assertEqual(len(first.do('world', 'went')), 1)

    def test_in_again_from_home(self):
        host = self.hosts()
        friend = self.visitor(host)
        self.comes(friend, 1)
        friend.do('command', 'CLOSE')
        self.comes(friend, 2)
        host.wait(lambda s: not s['peers'])
        self.let_in(host, friend, 'Party One')
        self.assertEqual(self.comes(friend, 3)[0], self.PLACE)
        self.shows(host, friend, 640)

    def test_a_lost_line_changes_no_world(self):
        host = self.hosts(speed=10)
        friend = self.visitor(host, speed=10)
        self.comes(friend, 1)
        self.shows(host, friend, 611)
        self.assertEqual(friend.do('log').count("online: the host's world came"), 1)
        host.order('stall', 3.5)
        friend.wait(lambda s: s['returning'])
        self.assertEqual(friend.do('log_lines', 9000), ['Connection lost, trying again'])
        self.assertEqual([friend.do('call', f'ILCT_{n}') for n in ('VisitWhere', 'OnlineSaveLocked', 'OnlineWorldHeld')], [THERE, 1, 1], 'the place is kept')
        host.answer()
        friend.wait(lambda s: s['state'] == 'JOINED')
        self.shows(host, friend, 612)
        self.assertEqual(friend.do('log').count("online: the host's world came"), 2, 'it was sent again')
        self.assertEqual(len(friend.do('world', 'went')), 1, 'nothing loads again')

    def test_a_friend_goes_on_while_the_host_is_in_a_menu(self):
        host = self.hosts()
        self.assertEqual(host.do('call', 'ILCT_OnlineShared'), 0, 'alone the own Wait setting counts')
        friend = self.visitor(host)
        self.comes(friend, 1)
        self.shows(host, friend, 511)
        waits = lambda: (friend.do('call', 'ILCT_OnlineStill'), friend.do('call', 'ILCT_WaitHeldForHost'))
        self.assertEqual((waits(), host.do('call', 'ILCT_OnlineShared'), friend.do('call', 'ILCT_OnlineShared')), ((GOES_ON, 0), 1, 1))
        self.assertEqual(friend.do('log_lines', 1000), [])
        at = 2000
        for id_, why, line in ((2, IN_MENU, 'Player One is in the menu'), (10, IN_SHOP, 'Player One is in a shop')):
            host.do('world', 'screen', id_)
            host.do('call', 'ILCT_OnlineForceField', 0)
            self.until(lambda: waits() == (why, 0))
            self.until(lambda: friend.do('log_lines', at)[-1:] == [line])
            self.assertEqual(friend.do('call', 'ILCT_ClockWaits'), 1, 'what wears off in time waits for the host')
            for _ in range(20):
                at += 5000
                self.assertEqual(friend.do('log_lines', at)[-1:], [line], 'one line for as long as it lasts')
            at += 100
            host.do('call', 'ILCT_OnlineForceField', 1)
            host.do('world', 'screen')
            self.until(lambda: waits() == (GOES_ON, 0))
            self.assertEqual(friend.do('call', 'ILCT_ClockWaits'), 0)
            self.shows(host, friend, 512 + id_)
        lines = friend.do('log_lines', at + 100)
        self.assertEqual(lines, ['Player One is in the menu', 'Player One is in a shop'])
        host.do('call', 'ILCT_OnlineForceField', 2)
        self.until(lambda: waits() == (IN_SCENE, 1))
        second = self.visitor(host, 'Party Two')
        self.until(lambda: second.do('call', 'ILCT_OnlineStill') == IN_SCENE, 10)
        host.do('command', 'CLOSE')
        friend.wait(lambda s: s['state'] == 'OFF')
        self.assertEqual(waits()[1], 0, 'nobody left to wait for')

    def test_a_friend_without_a_character_is_told_and_gets_one(self):
        host = self.hosts()
        host.do('phase', IN_FIELD)
        friend = self.visitor(host)
        self.comes(friend, 1)
        self.shows(host, friend, 511)
        watches = lambda: friend.do('call', 'ILCT_Watches')
        self.assertEqual((watches(), friend.do('log_lines', 1000)), (0, []), 'the seats of the host may still change')
        self.until(lambda: watches() == 1)
        self.until(lambda: friend.do('log_lines', 1100) == ['You play once somebody joins'])
        host.do('phase', IN_FIELD, 2)
        self.until(lambda: watches() == 0)
        host.do('phase', IN_FIELD)
        self.until(lambda: watches() == 1)
        friend.do('command', 'CLOSE')
        self.until(lambda: watches() == 0)

    def test_a_menu_that_stays_open_while_the_host_goes_on(self):
        host = self.hosts()
        friend = self.visitor(host)
        self.comes(friend, 1)
        self.shows(host, friend, 511)
        friend.do('world', 'screen', 2)
        friend.do('call', 'ILCT_OnlineForceField', 0)
        time.sleep(1.5)
        self.assertEqual(friend.status()['text'], '', 'the host is still here')
        host.do('world', 'jumps', 940)
        host.do('world', 'arrives')
        self.assertTrue(friend.wait(lambda s: s['text'] == 'The host went on. Close the menu.'))
        self.assertEqual(len(friend.do('world', 'went')), 1)
        friend.do('world', 'screen')
        friend.do('call', 'ILCT_OnlineForceField', 1)
        self.assertEqual(self.comes(friend, 2)[0], 940)
        self.assertEqual(friend.status()['text'], '')
        self.shows(host, friend, 512)

    def test_more_speed_is_voted_on(self):
        host = self.hosts()
        host.do('world', 'speed', 2)
        friend = self.visitor(host)
        friend.do('world', 'speed', 0)
        self.comes(friend, 1)
        self.shows(host, friend, 511)
        speeds = lambda: [g.do('world', 'speed') for g in (host, friend)]
        shown = lambda: [tuple(g.do('call', 'ILCT_VoteShown').to_bytes(4, 'little')) for g in (host, friend)]
        self.until(lambda: speeds() == [0, 0])
        for first, second in ((friend, host), (host, friend)):
            first.do('call', 'ILCT_VotePressed', 2)
            self.until(lambda: shown() == [(2, 1, 2, int(g is first)) for g in (host, friend)])
            self.assertEqual(speeds(), [0, 0])
            second.do('call', 'ILCT_VotePressed', 3)
            self.until(lambda: speeds() == [2, 2])
            self.until(lambda: shown() == [(0, 0, 0, 0)] * 2)
            time.sleep(2.1)
            self.assertEqual(speeds(), [2, 2])
            first.do('call', 'ILCT_VotePressed', 3)
            self.until(lambda: speeds() == [0, 0])
        host.do('call', 'ILCT_VotePressed', 2)
        self.until(lambda: shown()[1][0] == 2)
        host.do('command', 'CLOSE')
        friend.wait(lambda s: s['state'] == 'OFF')
        self.until(lambda: shown() == [(0, 0, 0, 0)] * 2)

    def test_everybody_reads_who_waits_at_an_exit(self):
        host = self.hosts()
        friend = self.visitor(host)
        self.comes(friend, 1)
        self.shows(host, friend, 512)
        now = 10_000

        def lines(here: int, ticks: int) -> list:
            nonlocal now
            for _ in range(ticks):
                now += 100
                host.do('call', 'ILCT_OnlineMayLeave', here, 2, now)
            time.sleep(0.2)
            return [g.do('log_lines', now)[-1:] for g in (host, friend)]

        self.assertEqual(lines(0, 1), [['Party One joined'], []])
        self.assertEqual(lines(1, 1), [['Leaving: 1 of 2 here, 20']] * 2)
        self.assertEqual(lines(1, 60), [['Leaving: 1 of 2 here, 14']] * 2, 'the same line, another number')
        self.assertEqual(lines(1, 70), [['Leaving: 1 of 2 here, 7']] * 2)
        self.assertEqual([len(g.do('log_lines', now)) for g in (host, friend)], [2, 1], 'one line, below who joined')
        friend.do('command', 'CLOSE')
        host.wait(lambda s: not s['peers'])
        self.assertEqual(host.do('call', 'ILCT_OnlineLeaving'), 0)
        self.assertEqual(host.do('log_lines', now)[-1:], ['Party One left'])

    def test_what_the_way_in_waits_for(self):
        host = self.hosts()
        friend = self.visitor(host, field=0)
        self.assertTrue(friend.wait(lambda s: s['text'] == 'You go in as soon as no menu or scene is open.'))
        friend.do('call', 'ILCT_OnlineForceField', 1)
        self.comes(friend, 1)
        self.assertEqual(friend.status()['text'], '')

    def test_a_game_that_cannot_be_held_stays_out(self):
        host = self.hosts()
        friend = self.visitor(host, hooks=False)
        s = friend.wait(lambda s: s['state'] == 'OFF')
        self.assertEqual((s['reason'], s['text']), ('BLOCKED', 'Another mod changes a part of the game that this needs.'))
        self.assertEqual((friend.do('world', 'went'), friend.do('world', 'own')), ([], friend.own[1]))
        host.wait(lambda s: not s['peers'])

    def test_a_save_of_their_own_ends_it(self):
        host = self.hosts()
        friend = self.visitor(host)
        self.comes(friend, 1)
        self.shows(host, friend, 555)
        friend.do('call', 'ILCT_OnlineStartWorld')
        self.assertEqual(friend.wait(lambda s: s['state'] == 'OFF')['text'], "You loaded another save, so you left the host's game.")
        self.until(lambda: friend.do('awake') == 0)
        self.assertEqual((len(friend.do('world', 'went')), friend.do('call', 'ILCT_OnlineSaveLocked')), (1, 0))

    def test_one_game_records_itself_and_visits_the_recording(self):
        """The recorder instead of the network: first as the host, then, in another run, as a friend."""
        tape = support.folder() / f'{self.id()}.bin'
        host = self.hosts(net='recorder', recording=tape)
        host.wait(lambda s: s['peers'])
        first = host.do('world', 'own')
        time.sleep(0.3)
        for hp in (701, 702):
            host.do('world', 'set', 1, hp=hp)
            time.sleep(0.4)
        host.do('world', 'jumps', 940)
        host.do('world', 'arrives')
        second = host.do('world', 'own')
        time.sleep(1.6)
        host.do('world', 'set', 1, hp=703)
        time.sleep(1.2)
        host.do('command', 'CLOSE')
        host.wait(lambda s: s['state'] == 'OFF')
        self.assertGreater(tape.stat().st_size, 10_000)

        for friend in (self.game(net='recorder', recording=tape), host):
            with self.subTest(same_run=friend is host):
                self.assertEqual(friend.do('hooks'), pe.OK)
                friend.do('world', foes=4, location=self.OWN)
                friend.do('world', 'save', 2, self.OWN)
                friend.do('world', 'visits')
                own = [self.OWN, friend.do('world', 'own')]
                self.assertEqual(friend.connect(), 0)
                self.assertEqual(self.comes(friend, 1), [self.PLACE, first])
                self.until(lambda: friend.do('world', 'hp', 1) == 702)
                self.assertEqual(self.comes(friend, 2), [940, second])
                self.until(lambda: friend.do('world', 'hp', 1) == 703)
                self.assertEqual(friend.wait(lambda s: s['state'] == 'OFF')['text'], 'The host left.')
                self.assertEqual(self.comes(friend, 3), own)
                self.until(lambda: friend.do('awake') == 0)


if __name__ == '__main__':
    unittest.main()
