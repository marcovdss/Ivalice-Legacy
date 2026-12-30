"""The game's own functions that put gear on, on a small world: a bag, licences and two hands."""
from __future__ import annotations

import ctypes
import struct

U16, I32, U64, I64 = ctypes.c_uint16, ctypes.c_int32, ctypes.c_uint64, ctypes.c_int64
NONE, FISTS = 0xFFFF, 0x1000
SWORD, BOW, ARROWS, SHIELD, CAP, MAIL, RING = 0x1001, 0x1002, 0x1003, 0x1004, 0x1005, 0x1006, 0x1007
TWO_HANDS = {BOW: ARROWS}


def between_frames(image, battle: int):
    """No menu, area change or party change: the party may change now."""
    for at, form, value in ((0x1EED064, '<i', -1), (0x22CB720, '<I', 0), (0x2092734, '<I', 0), (0x2EBF400, '<Q', 0)):
        image.put_global(at, struct.pack(form, value))
    image.p32(battle + 0x5B04, 0)


class Calls(ctypes.Structure):
    _fields_ = [('put_on', ctypes.CFUNCTYPE(I64, ctypes.c_uint8, I32, U16)), ('put_on_listed', ctypes.CFUNCTYPE(I64, I32, I32, U16, ctypes.c_uint32)),
                ('back_in_bag', ctypes.CFUNCTYPE(I64, U16)), ('out_of_bag', ctypes.CFUNCTYPE(I64, U16)), ('in_bag', ctypes.CFUNCTYPE(I32, U16)),
                ('add', ctypes.CFUNCTYPE(I32, U16, I32, I32, I32, I32)), ('count_again', ctypes.CFUNCTYPE(U64, U64, ctypes.c_uint32)),
                ('body_of', ctypes.CFUNCTYPE(U64, U64)), ('changed', ctypes.CFUNCTYPE(None, U64)), ('bodies', ctypes.CFUNCTYPE(None))]


class Gear:
    def __init__(self, image, battle: int, bodies: dict[int, int], bag: dict[int, int]):
        self.image, self.battle, self.bodies = image, battle, bodies
        self.owned, self.licences, self.calls = dict(bag), None, []
        self.worn = {}
        self.second = 0
        self.fns = Calls(*[kind(f) for (_, kind), f in zip(Calls._fields_, (
            self.put_on, self.put_on_second, lambda i: self.count(i, -1), lambda i: self.count(i, 1), self.spare, self.add,
            lambda at, what: self.calls.append(('stats', self.member(at), what)) or 0, lambda at: self.bodies.get(self.member(at), 0),
            lambda actor: self.calls.append(('changed', actor)), self.load))])

    def has_second(self, *members: int):
        """The second accessory: {u16 worn, u16 seized} for 40 members, and the party list its place comes from."""
        self.second = self.image.alloc(160)
        self.image.put(self.second, struct.pack('<80H', *[NONE] * 80))
        self.image.put(self.battle + 0x5A7E, struct.pack('<9H', *members, *[NONE] * (9 - len(members))))

    def seconds(self, member: int, item: int | None = None) -> int:
        if item is not None:
            self.count(item, 1)
            self.image.p16(self.second + 4 * member, item)
        return struct.unpack('<H', ctypes.string_at(self.second + 4 * member, 2))[0]

    def put_on_second(self, place: int, slot: int, item: int, flags: int) -> int:
        assert (slot, flags) == (5, 1)
        member = struct.unpack_from('<9H', ctypes.string_at(self.battle + 0x5A7E, 18))[place]
        if item != NONE and self.spare(item) < 1:
            return -1
        self.count(self.seconds(member), -1)
        self.seconds(member, item)
        self.calls.append(('changed', self.bodies.get(member, 0)))
        return 0

    def load(self):
        self.calls.append(('bodies',))
        self.image.put_global(0x2EBF400, struct.pack('<Q', 64))

    def loaded(self):
        self.image.put_global(0x2EBF400, struct.pack('<Q', 0))

    def at(self, member: int) -> int:
        return self.battle + 8 + member * 0x1C8

    def member(self, at: int) -> int:
        return (at - self.battle - 8) // 0x1C8

    def wears(self, member: int, *gear: int) -> list[int]:
        if gear:
            self.image.p8(self.at(member) + 5, 0)
            self.image.put(self.at(member) + 0x50, struct.pack('<5H', *gear))
            for item in gear:
                self.count(item, 1)
        return list(struct.unpack('<5H', ctypes.string_at(self.at(member) + 0x50, 10)))

    def count(self, item: int, by: int) -> int:
        if item in (NONE, FISTS):
            return 0
        self.worn[item] = min(max(self.worn.get(item, 0) + by, 0), self.owned.get(item, 0))
        return self.worn[item]

    def spare(self, item: int) -> int:
        return self.owned.get(item, 0) - self.worn.get(item, 0)

    def add(self, item: int, count: int, set_: int, mode: int, flags: int) -> int:
        assert (set_, mode, flags) == (0, 1, 0)
        self.owned[item] = self.owned.get(item, 0) + count
        return self.owned[item]

    def put_on(self, member: int, slot: int, item: int) -> int:
        """0x31A410: licence and stock, then the other hand."""
        if item not in (NONE, FISTS) and (self.spare(item) < 1 or (self.licences is not None and item not in self.licences)):
            return -1
        worn = self.wears(member)
        self.count(worn[slot], -1)
        self.count(item, 1)
        worn[slot] = FISTS if slot == 0 and item == NONE else item
        if slot == 0 and worn[1] != NONE and (worn[1] == ARROWS) != (item in TWO_HANDS):
            self.count(worn[1], -1)
            worn[1] = NONE
        self.image.put(self.at(member) + 0x50, struct.pack('<5H', *worn))
        self.calls.append(('changed', self.bodies.get(member, 0)))
        return 0
