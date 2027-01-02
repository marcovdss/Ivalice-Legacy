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
WORKING, IMAGE_BYTES, PARTY_BYTES, PARTY_MAGIC, SECOND_SET = 0x2164280, 0x56690, 0x8000, 0x05071901, 1 << 12
KEEP_WEATHER = 0x1261
SQUARES, MAP_IN_USE, EXPLORED = 0x2B45978, 0x2B45A00, 0x84C4   # the explored squares in use, and one area's place in the image
U16, U32, F = ctypes.c_uint16, ctypes.c_uint32, ctypes.c_float


class Unit(ctypes.Structure):
    _fields_ = [('number', U32), ('member', U16), ('foe', U16), ('copy', U16), ('type', ctypes.c_uint8), ('level', ctypes.c_uint8),
                ('hp', U32), ('hp_max', U32), ('mp', ctypes.c_int16), ('mp_max', ctypes.c_int16), ('mist', ctypes.c_int16), ('moved', U16),
                ('timed', U32), ('lasting', U32), ('left_ms', U32 * 32), ('at', F * 3), ('heading', F), ('facing', F), ('speed', F)]


class Scene(ctypes.Structure):
    _fields_ = [('entered', U32), ('location', U32), ('visit', U32), ('world', U32), ('count', U32), ('checks_ok', U32), ('checks_bad', U32),
                ('layout', U16 * 9), ('leader', U16), ('units', Unit * 64)]


def scene(dll) -> dict:
    s = Scene()
    dll.ILCT_OnlineScene(ctypes.byref(s))
    out = {n: getattr(s, n) for n in ('entered', 'location', 'visit', 'world', 'count', 'checks_ok', 'checks_bad', 'leader')}
    units = {}
    for u in s.units[:s.count]:
        units[str(u.number)] = {n: list(v) if isinstance(v := getattr(u, n), ctypes.Array) else v for n, _ in Unit._fields_}
    return {**out, 'layout': list(s.layout), 'units': units}


def hits(dll) -> list[tuple]:
    """The hits this friend's game was told: target, caster, action, result, and each number with how it is shown."""
    raw = ctypes.create_string_buffer(64 * 48)
    n = dll.ILCT_OnlineHits(raw)
    assert n <= 64, n
    rows = [struct.unpack_from('<IIHHB3x' + 'iB3x' * 4, raw, 48 * k) for k in range(n)]
    return [(*r[:4], [r[5 + 2 * k:7 + 2 * k] for k in range(r[4])]) for r in rows]


def save_state(seed: int, location: int, party: bytes | None = None) -> dict:
    """What a save is made of: {address: bytes}, with 'party', 'variables' and 'more' for the blocks behind pointers."""
    r = random.Random(seed)

    def sparse(n: int) -> bytearray:
        out = bytearray(n)
        for _ in range(n // 400):
            at, some = r.randrange(n), r.randbytes(r.randrange(1, 40))
            out[at:at + len(some)] = some[:n - at]
        return out

    image, block = sparse(IMAGE_BYTES), bytearray(party or sparse(PARTY_BYTES))
    struct.pack_into('<II', image, 0x68, 0x131F3EA, 0x4818)
    struct.pack_into('<I', image, 0x1244, location)
    image[0x57] &= 0xFE
    struct.pack_into('<II', block, 0, PARTY_MAGIC, r.getrandbits(32) & ~SECOND_SET)
    struct.pack_into('<40i', block, 0x7370, *[r.randrange(3) for _ in range(40)])
    return {WORKING: bytes(image), 0x2099FF0: bytes(sparse(0x200)), 0x2089370: r.randbytes(4), 0x208D455: bytes([r.choice((0, 3, 0xFF))]),
            0x21B28E4: struct.pack('<I', location), 'party': bytes(block), 'variables': bytes(sparse(0x9400)), 'more': bytes(sparse(0x9400))}


def world(dll) -> dict:
    """The last world the host sent, as this game holds it."""
    out = (U32 * 3)()
    dll.ILCT_OnlineWorld.restype = ctypes.c_void_p
    image = dll.ILCT_OnlineWorld(out)
    return {'location': out[0], 'world': out[1], 'packed': out[2],
            'hash': hashlib.sha256(ctypes.string_at(image, IMAGE_BYTES)).hexdigest() if image else None}


def open_hooks(dll) -> int:
    """The real hook rows, installed on a copy of the game that nothing runs."""
    import test_coop_patch_engine as pe
    file = (pe.Path(pe.GAME) / 'x64' / 'FFXII_TZA.exe').read_bytes()
    dll.ILCT_PatchTwinMap.argtypes, dll.ILCT_PatchTwinMap.restype = [ctypes.c_char_p, ctypes.c_uint64], ctypes.c_uint64
    dll.ILCT_PatchInstall.argtypes = [ctypes.c_uint64, ctypes.c_void_p]
    assert dll.ILCT_PatchTwinMap(file, len(file)) == pe.TWIN_BASE
    return dll.ILCT_PatchInstall(pe.TWIN_BASE, ctypes.byref(pe.Report()))


# What a friend's game calls to show the host's world: status, order, start, gambits, sound, effects, word, number, flinch, gear,
# strokes, then what puts gear on, sets gambits, buys a licence and changes the music.
SHOWN = (0x30E360, 0x311CF0, 0x30F760, 0x311AF0, 0x249C60, 0x30AD90, 0x2EACD0, 0x328480, 0x3283D0, 0x312170, 0x329F70, 0x28E920,
         0x31A410, 0x31A510, 0x30F9A0, 0x30C410, 0x309EC0, 0x3008A0, 0x30FED0, 0x31B860, 0x324470, 0x324380,
         0x3282D0, 0x323D10, 0x3235C0, 0x3614E0, 0x2DEE50, 0x361170, 0x360E50)
FLAGS, SETTINGS, NEXT_AREA, JUMP_LOCK, FILE_TASK, FROM_A_SAVE = 0x2099FF0, (0x8208, 0x28), 0x1EED064, 0x2099DA7, 0x2B40E10, 0x209AC10


class World:
    def __init__(self, dll, foes: int = 6, location: int = 346, seed: int = 1):
        self.dll = dll
        self.random = random.Random(seed)
        self.image = Image()
        self.game = GameWorld(self.image)
        self.game.battle = self.image.alloc(PARTY_BYTES, page=True)
        self.game.roots(True)
        self.image.put_global(TICK_SCALE, struct.pack('<I', 1))
        self.units: dict[int, dict] = {}
        self.names: dict[int, Actor] = {}
        self.members = [0, 2, 3]
        self.game.layout(self.members)
        self.roster(self.members)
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
        if foe is not None:
            row = img.alloc(0x60)
            img.p16(row + 0x52, foe)
            img.p64(actor.actor + 0xE68, row)
        self.set(index, level=u['level'], hp=1000 + index, hp_max=2000, mp=50, mp_max=120, mist=7, timed=0, lasting=0, left=[0] * 32,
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
                               ('timed', 0x64, '<I'), ('lasting', 0x3C, '<I'), ('level', 0x1C2, '<B')):
            if name in values:
                img.put(actor.battle + at, struct.pack(form, values[name]))
        if 'left' in values:
            img.put(actor.battle + 0xBC, struct.pack('<32i', *values['left']))
        if 'at' in values:
            actor.set_position(values['at'])
        if 'turn' in values:
            # The game leaves the actor's own speed at 0 for whoever is steered by a stick: only the body has it.
            speed, heading, facing = values['turn']
            img.put(actor.actor + 0x158, struct.pack('<3f', 0, 0, 0))
            img.put(actor.phys + 0xA4, struct.pack('<2f', heading, facing))
            img.put(actor.phys + 0xD0, struct.pack('<f', speed))

    def remove(self, index: int, how: str = 'gone'):
        if how == 'hidden':
            self.image.p64(self.names[index].actor, ACTIVE | HIDDEN)
        elif how == 'inactive':
            self.image.p64(self.names[index].actor, 0)
        del self.units[index]
        if how == 'gone':
            self.game_list()

    def screen(self, id_: int = 0, reasons: int = 0, paused: int = 0):
        """The full-screen menu that is up, the pauses the game holds, and its pause screen."""
        for at, form, value in ((0x2092730, '<I', id_), (0x2092734, '<I', int(id_ != 0)), (0x1FD46D4, '<I', reasons), (0x209AD28, '<Q', paused)):
            self.image.put_global(at, struct.pack(form, value))

    def film(self, number: int, state: int):
        """The host's film player."""
        at = self.image.alloc(16)
        self.image.put(at, struct.pack('<II', number, state))
        self.image.put_global(0x1F81218, struct.pack('<Q', at))

    def films(self):
        """This game has a film player: 1 loads, 2 ready, 3 runs. Nothing else is behind its functions."""
        self.player = self.image.alloc(16)
        at = b'\x48\xB8' + struct.pack('<Q', self.player)
        becomes = lambda state: at + b'\xC7\x00' + struct.pack('<I', state)
        code = {0x184860: at + b'\x8B\x00', 0x1848A0: becomes(1) + b'\xFF\x40\x04\x89\x48\x08', 0x184880: becomes(2), 0x1848C0: becomes(3),
                0x1848E0: becomes(0), **dict.fromkeys((0x2E1C40, 0x2DDC70, 0x1DBA60, 0x2EFA70), b'\x31\xC0')}
        for va, does in code.items():
            self.image.put_global(va, does + b'\xC3')
            self.image.protect(self.image.va(va), 32, 0x40)

    def film_ends(self):
        self.image.put(self.player, bytes(4))

    def film_here(self) -> list:
        """Its state, how many were loaded, the last one's number."""
        return list(struct.unpack('<III', ctypes.string_at(self.player, 12)))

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

    def save(self, seed: int = 1, location: int = 346):
        """Gives the world everything a save is made of. The party block keeps what the game world put there."""
        img = self.image
        state = save_state(seed, location, ctypes.string_at(self.game.battle, PARTY_BYTES))
        for at in (a for a in state if isinstance(a, int)):
            img.put_global(at, state[at])
        img.put(self.game.battle, state['party'])
        for pointer, name in ((0x208E698, 'variables'), (0x208E690, 'more')):
            block = img.alloc(0x9400)
            img.put(block, state[name])
            img.put_global(pointer, struct.pack('<Q', block))

    def visits(self):
        """This game can go into other worlds: the hook rows find it, and a small copy of the game's start of a world runs on it."""
        img, d = self.image, self.dll
        for at, value in ((NEXT_AREA, -1), (FILE_TASK, 0), (FROM_A_SAVE, 0), (MAP_IN_USE, 0)):
            img.put_global(at, struct.pack('<i', value))
        img.put_global(JUMP_LOCK, b'\0')
        img.put_global(0x305CB4, b'\xC3')
        for at in SHOWN:
            img.put_global(at, b'\x31\xC0\xC3')
            img.protect(img.va(at), 3, 0x40)
        for attach in (d.ILCT_OnlineSaveAttach, d.ILCT_OnlineHoldAttach, d.ILCT_OnlineStartAttach, d.ILCT_OnlineAreaAttach):
            attach(ctypes.c_uint64(img.base))
        self.calls, self.begun, self.put_there, self.told = [], [], [], []
        note = lambda name: lambda *args: self.calls.append((name, *args))
        self.fakes = (ctypes.CFUNCTYPE(None)(self.scatters), ctypes.CFUNCTYPE(None)(note('settle')), ctypes.CFUNCTYPE(None)(self.begins),
                      ctypes.CFUNCTYPE(None, ctypes.c_int32)(note('end')),
                      ctypes.CFUNCTYPE(None, ctypes.c_uint64, ctypes.POINTER(F * 3), ctypes.c_int32, ctypes.c_int32)(self.puts),
                      ctypes.CFUNCTYPE(None)(self.stores))
        d.ILCT_VisitCalls(*self.fakes)
        self.title_fakes = [ctypes.CFUNCTYPE(None)(note(n)) for n in ('party', 'menus', 'close', 'ready')]
        self.title_fakes += [ctypes.CFUNCTYPE(None)(f) for f in (self.goes, note('settings'), note('title'))]
        d.ILCT_VisitTitleCalls(*self.title_fakes)

    def working(self) -> bytes:
        return ctypes.string_at(self.image.va(WORKING), IMAGE_BYTES)

    def scatters(self):
        """0x5843E0, as far as a start needs it: the flags."""
        self.calls.append(('scripts',))
        self.image.put_global(0x2099FF0, self.working()[0xE240:0xE440])

    def begins(self):
        """0x36FCC0: the new place has its name at once, and the area loads from then on."""
        world = self.working()
        self.calls.append(('start', self.dll.ILCT_OnlineSaveLocked(), self.dll.ILCT_OnlineWorldHeld(), self.word(FROM_A_SAVE)))
        self.begun.append(world)
        self.told.append((self.dll.ILCT_VisitWord(0), self.dll.ILCT_VisitWord(1)))
        self.dll.ILCT_OnlineStartWorld()
        self.game.place(struct.unpack_from('<I', world, 0x1244)[0])
        self.image.put_global(JUMP_LOCK, b'\1')

    def goes(self):
        """0x314530 from the title: the area is queued and nothing is locked."""
        self.calls.append(('area', self.dll.ILCT_OnlineSaveLocked(), self.dll.ILCT_OnlineWorldHeld(), self.word(FROM_A_SAVE)))
        self.begun.append(self.working())
        self.told.append((self.dll.ILCT_VisitWord(0), self.dll.ILCT_VisitWord(1)))
        self.game.place(struct.unpack_from('<I', self.begun[-1], 0x1244)[0])

    def explore(self, squares: bytes):
        """What the player uncovers stays outside the image until the game stores it."""
        self.image.put_global(SQUARES, squares)
        self.image.put_global(MAP_IN_USE, struct.pack('<I', 7))

    def stores(self):
        """0x3C8670, with a fixed place for the area's squares."""
        self.image.put_global(WORKING + EXPLORED, ctypes.string_at(self.image.va(SQUARES), 32))

    def area_ends(self):
        """What 0x3C5E50 does to the image when the field leaves its area."""
        if self.word(MAP_IN_USE) & 1:
            self.stores()
        self.image.put_global(MAP_IN_USE, struct.pack('<I', self.word(MAP_IN_USE) & ~1))

    def squares(self) -> bytes:
        return self.working()[EXPLORED:EXPLORED + 32]

    def puts(self, actor: int, at, home: int, always: int):
        self.put_there.append((actor, list(at.contents), home, always))

    def nothing_loads(self):
        """No party is being built."""
        self.image.put_global(0x2EBF400, bytes(8))

    def last_put(self):
        return self.put_there[-1] if self.put_there else None

    def speed(self, mode: int | None = None) -> int:
        """The speed this game runs in: 0 normal, 1 x2, 2 x4."""
        if mode is not None:
            for at, value in ((0x1FD4A98, mode), (0x208E6B4, int(mode != 0))):
                self.image.put_global(at, struct.pack('<I', value))
        return self.word(0x1FD4A98) if self.word(0x208E6B4) else 0

    def word(self, at: int) -> int:
        return struct.unpack('<i', ctypes.string_at(self.image.va(at), 4))[0]

    def loads(self) -> bool:
        return ctypes.string_at(self.image.va(JUMP_LOCK), 1) != b'\0'

    def hp(self, index: int) -> int:
        return struct.unpack('<I', ctypes.string_at(self.names[index].battle + 0x48, 4))[0]

    def arrives(self):
        self.image.put_global(JUMP_LOCK, b'\0')

    def started_with(self) -> bytes:
        """The last world this game started, as the host sent it: without the order to keep its weather."""
        world = self.begun[-1]
        assert world[KEEP_WEATHER] == 1
        return world[:KEEP_WEATHER] + b'\0' + world[KEEP_WEATHER + 1:]

    def went(self) -> list:
        """Every world this game started: its place, and the image without the player's settings and the order to keep its weather."""
        at, n = SETTINGS
        assert all(w[KEEP_WEATHER] == 1 for w in self.begun)
        return [[struct.unpack_from('<I', w, 0x1244)[0], hashlib.sha256(w[:KEEP_WEATHER] + b'\0' + w[KEEP_WEATHER + 1:at] + w[at + n:]).hexdigest()] for w in self.begun]

    def own(self) -> str:
        """What would be kept of this world now, without the player's settings."""
        out, (at, n) = ctypes.create_string_buffer(IMAGE_BYTES), SETTINGS
        assert self.dll.ILCT_OnlineGather(ctypes.c_uint64(self.image.base), out) == 0
        return hashlib.sha256(out.raw[:at] + out.raw[at + n:]).hexdigest()

    def jumps(self, location: int):
        """The host's area change, in two calls: the name at once, the new units with arrives()."""
        self.game.place(location)
        self.image.put_global(WORKING + 0x1244, struct.pack('<I', location))
        self.image.put_global(0x21B28E4, struct.pack('<I', location))
        self.image.put_global(JUMP_LOCK, b'\1')

    def leaves(self, location: int):
        """The same with the game's stop before its autosave, where the image already names the next area."""
        self.image.put_global(WORKING + 0x1244, struct.pack('<I', location))
        self.dll.ILCT_OnlineHostExit(location)
        self.jumps(location)

    def door(self, value: int):
        """The area's scripts change something while it starts."""
        self.image.put_global(WORKING + 0x900, struct.pack('<I', value))
        self.image.put_global(0x2099FF0, struct.pack('<I', value))

    def head(self) -> str:
        """The image in use, without the player's settings, the two bytes of this start and the copy of the party, and the flags."""
        world, (at, n) = bytearray(self.working()[:0xE240]), SETTINGS
        world[at:at + n], world[0x1261:0x1263], world[0x2200:0x8200] = bytes(n), bytes(2), bytes(0x6000)
        return hashlib.sha256(world + ctypes.string_at(self.image.va(0x2099FF0), 0x200)).hexdigest()

    def hook(self, which: int, **regs):
        from test_coop_hud_battle_log_hits import ALL_ROWS, ctx
        self.dll.ILCT_BlHitHandler.argtypes = [ctypes.c_uint32, ctypes.c_void_p, ctypes.c_uint32]
        self.dll.ILCT_BlSetHitRows(ALL_ROWS)
        assert self.dll.ILCT_BlHitHandler(which, ctypes.byref(ctx(**regs)), 1) == 0

    def number(self, unit: int, amount: int, heals: int = 0, mp: int = 0):
        self.hook(3, rcx=self.names[unit].actor, rdx=amount & 0xFFFFFFFF, r8=heals, r9=mp)

    def hit(self, caster: int, target: int, action: int, result: int = 0, numbers=(), late=(), falls=None):
        """The game's hit 0x307300. `numbers` before the outcome, as with the Forge, `late` after it, as the game does it. `falls`: EXP and LP."""
        a, b = self.names[caster].actor, self.names[target].actor
        slot = ctypes.create_string_buffer(struct.pack('<QI', 0, 0xABCD0000 | result), 32)
        self.hook(1, rcx=action, rdx=a, r8=b)
        for n in numbers:
            self.number(*n)
        if falls:
            self.hook(6, rcx=self.units[target]['number'], rdx=falls[0], r8=falls[1])
        self.hook(2, rdi=a, rbx=b, r15=action, r14=ctypes.addressof(slot), r13=0, rax=0)
        for n in late:
            self.number(*n)
        self.hook(5)

    def second_set(self, on: bool):
        self.image.p32(self.game.battle + 4, SECOND_SET if on else 0)

    def gathered(self) -> str:
        out = ctypes.create_string_buffer(IMAGE_BYTES)
        result = self.dll.ILCT_OnlineGather(ctypes.c_uint64(self.image.base), out)
        return hashlib.sha256(out.raw).hexdigest() if result == 0 else f'result {result}'

    def lead(self, member: int, *members: int):
        self.game.leader(member)
        if members:
            self.game.layout(list(members))
            self.roster(list(members))
            self.members = list(members)
            for index in range(1, 5):
                if index in self.units:
                    self.units[index]['member'] = ([*members, *[NONE] * 4])[index - 1]

    def roster(self, front: list, behind: list = ()):
        self.image.put(self.game.battle + 0x5A48, struct.pack('<9H', *front, *[NONE] * (4 - len(front)), *behind, *[NONE] * (5 - len(behind))))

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
