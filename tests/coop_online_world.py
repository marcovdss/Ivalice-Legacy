"""A host's world in memory of its own, and the reading side: what a friend's game knows about it."""
from __future__ import annotations

import ctypes
import hashlib
import random
import struct

from coop_session_support import NONE, Actor, GameWorld, Image

TICK_SCALE = 0x1DFE0B4
FOE_CLASS = 0x00300000
ACTIVE, HIDDEN = 1, 2
U16, U32, F = ctypes.c_uint16, ctypes.c_uint32, ctypes.c_float


class Unit(ctypes.Structure):
    _fields_ = [('number', U32), ('member', U16), ('foe', U16), ('copy', U16), ('type', ctypes.c_uint8), ('level', ctypes.c_uint8),
                ('hp', U32), ('hp_max', U32), ('mp', ctypes.c_int16), ('mp_max', ctypes.c_int16), ('mist', ctypes.c_int16), ('moved', U16),
                ('timed', U32), ('lasting', U32), ('left_ms', U32 * 32), ('at', F * 3), ('heading', F), ('facing', F), ('speed', F)]


class Scene(ctypes.Structure):
    _fields_ = [('entered', U32), ('location', U32), ('visit', U32), ('count', U32), ('checks_ok', U32), ('checks_bad', U32),
                ('layout', U16 * 9), ('leader', U16), ('units', Unit * 64)]


def scene(dll) -> dict:
    s = Scene()
    dll.ILCT_OnlineScene(ctypes.byref(s))
    out = {n: getattr(s, n) for n in ('entered', 'location', 'visit', 'count', 'checks_ok', 'checks_bad', 'leader')}
    units = {}
    for u in s.units[:s.count]:
        units[str(u.number)] = {n: list(v) if isinstance(v := getattr(u, n), ctypes.Array) else v for n, _ in Unit._fields_}
    return {**out, 'layout': list(s.layout), 'units': units}


class World:
    def __init__(self, dll, foes: int = 6, location: int = 346, seed: int = 1):
        self.random = random.Random(seed)
        self.image = Image()
        self.game = GameWorld(self.image)
        self.game.roots(True)
        self.image.put_global(TICK_SCALE, struct.pack('<I', 1))
        self.units: dict[int, dict] = {}
        self.names: dict[int, Actor] = {}
        self.members = [0, 2, 3]
        self.game.layout(self.members)
        self.game.leader(0)
        self.game.place(location)
        for slot, member in enumerate(self.members):
            self.add(slot + 1, slot, member, None)
        for i in range(foes):
            self.add(10 + i, 0xFF, NONE, 100 + i // 2)
        dll.ILCT_OnlineSetImage(ctypes.c_uint64(self.image.base))
        dll.ILCT_OnlineForceWorld(1)

    def add(self, index: int, slot: int = 0xFF, member: int = NONE, foe: int | None = 100, generation: int = 0) -> int:
        img = self.image
        actor = self.names.get(index)
        if actor is None:
            actor = self.names[index] = Actor(img, index, slot)
        actor.set_handle(FOE_CLASS + (generation << 24) | index if slot > 3 else 0x00100000 | index)
        self.units[index] = u = {'number': struct.unpack('<I', ctypes.string_at(actor.actor + 8, 4))[0], 'member': member,
                                 'foe': 0xFFFF if foe is None else foe, 'copy': index % 5 if foe else 0, 'type': 1 if foe else 0, 'level': 10 + index}
        img.p64(actor.actor, ACTIVE)
        img.p8(actor.root + 0x0E, 0x30 | u['type'])
        img.p32(actor.root + 0x100, u['copy'])
        img.p8(actor.battle + 0x1C2, u['level'])
        if foe is not None:
            row = img.alloc(0x60)
            img.p16(row + 0x52, foe)
            img.p64(actor.actor + 0xE68, row)
        self.set(index, hp=1000 + index, hp_max=2000, mp=50, mp_max=120, mist=7, timed=0, lasting=0, left=[0] * 32,
                 at=[float(index), 1.0, 2.0], turn=[0.0, 0.5, 0.5])
        self.game_list()
        return u['number']

    def game_list(self):
        manager = self.image.alloc(8 + 8 * 256)
        self.image.p32(manager, max(self.names) + 1)
        for index, actor in self.names.items():
            if index in self.units:
                self.image.p64(manager + 8 + 8 * index, actor.entry)
        self.image.put_global(0x2098E18, struct.pack('<Q', manager))

    def set(self, index: int, **values):
        img, actor, u = self.image, self.names[index], self.units[index]
        u.update(values)
        for name, at, form in (('hp', 0x48, '<I'), ('hp_max', 0x24, '<I'), ('mp', 0x4C, '<h'), ('mp_max', 0x28, '<h'), ('mist', 0x06, '<h'),
                               ('timed', 0x64, '<I'), ('lasting', 0x3C, '<I')):
            if name in values:
                img.put(actor.battle + at, struct.pack(form, values[name]))
        if 'left' in values:
            img.put(actor.battle + 0xBC, struct.pack('<32i', *values['left']))
        if 'at' in values:
            img.put(actor.actor + 0xD0, struct.pack('<3f', *values['at']))
        if 'turn' in values:
            img.put(actor.actor + 0x158, struct.pack('<3f', *values['turn']))

    def remove(self, index: int, how: str = 'gone'):
        if how == 'hidden':
            self.image.p64(self.names[index].actor, ACTIVE | HIDDEN)
        elif how == 'inactive':
            self.image.p64(self.names[index].actor, 0)
        del self.units[index]
        if how == 'gone':
            self.game_list()

    def go(self, location: int, loading: bool = False):
        self.game.place(location, 0xFFFFFFFF if loading else location)

    def fight(self, changes: int):
        """Random changes to random units, as a fight makes them."""
        r = self.random
        for _ in range(changes):
            index = r.choice(list(self.units))
            what = r.randrange(7)
            if what == 0:
                self.set(index, hp=r.randrange(3000))
            elif what == 1:
                self.set(index, mp=r.randrange(-3, 200), mist=r.randrange(300))
            elif what == 2:
                bits = r.getrandbits(32)
                self.set(index, timed=bits, left=[r.randrange(-5, 40000) for _ in range(32)], lasting=r.getrandbits(32))
            elif what in (3, 4):
                self.set(index, at=[r.uniform(-900, 900) for _ in range(3)], turn=[r.uniform(0, 2), r.uniform(-3, 3), r.uniform(-3, 3)])
            elif what == 5 and index >= 10 and len(self.units) > 5:
                self.remove(index, r.choice(('gone', 'hidden', 'inactive')))
            elif what == 6 and (free := [i for i in range(10, 30) if i not in self.units]):
                self.add(r.choice(free), generation=r.randrange(1, 100))

    def lead(self, member: int, *members: int):
        self.game.leader(member)
        if members:
            self.game.layout(list(members))
            self.members = list(members)

    def truth(self) -> dict:
        """The same shape as scene()['units']."""
        single = lambda v: struct.unpack('<f', struct.pack('<f', v))[0]
        out = {}
        for u in self.units.values():
            left = [n * 10 // 3 if u['timed'] >> i & 1 and n > 0 else 0 for i, n in enumerate(u['left'])]
            out[str(u['number'])] = {**{n: u[n] for n in ('number', 'member', 'foe', 'copy', 'type', 'level', 'hp', 'hp_max', 'mp', 'mp_max', 'mist',
                                                       'timed', 'lasting')},
                                     'left_ms': left, 'at': [single(v) for v in u['at']], 'speed': single(u['turn'][0]),
                                     'heading': single(u['turn'][1]), 'facing': single(u['turn'][2]), 'moved': 1}
        return out

    def digest(self) -> str:
        return hashlib.sha256(ctypes.string_at(self.image.heap, self.image.HEAP)).hexdigest()
