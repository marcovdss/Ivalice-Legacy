"""The host's seats in the online tests: the module's session and steering on a World, and bodies that go the way they are steered."""
from __future__ import annotations

import ctypes
import math
import struct
import time

from coop_session_support import CHAR_AUTO, CHAR_NONE, SEATF, Record, SeatConfig
from test_coop_movement import PlanOutputs


class Seats:
    def __init__(self, dll, place, with_pad=()):
        self.dll, self.place, self.at = dll, place, time.perf_counter()
        for name in ('ILCT_SesStart', 'ILCT_MoveStart'):
            getattr(dll, name).argtypes = [ctypes.c_uint64, ctypes.c_uint64]
        dll.ILCT_SesStep.argtypes = dll.ILCT_MoveStep.argtypes = [ctypes.c_uint64]
        dll.ILCT_NowMs.restype = ctypes.c_uint64
        config = SeatConfig()
        config.enabled = 1
        for s in range(4):
            config.character[s] = CHAR_AUTO if s == 0 or s in with_pad else CHAR_NONE
            config.has_input |= 1 << s if s == 0 or s in with_pad else 0
        now = dll.ILCT_NowMs()
        dll.ILCT_SesStart(place.image.base, now)
        dll.ILCT_SesConfigure(ctypes.byref(config))
        dll.ILCT_SesForceMovementLive(1)
        dll.ILCT_MoveStart(place.image.base, now)

    def record(self) -> Record:
        out = Record()
        assert self.dll.ILCT_SesRecord(ctypes.byref(out))
        return out

    def beat(self):
        now = self.dll.ILCT_NowMs()
        self.dll.ILCT_SesStep(now)
        self.dll.ILCT_MoveStep(now)
        plan, (last, self.at) = PlanOutputs(), (self.at, time.perf_counter())
        self.dll.ILCT_MoveLast(ctypes.byref(plan))
        for k in range(3):
            e = plan.record.slot[k]
            if plan.record.active >> k & 1 and e.magnitude:
                way = e.magnitude * 60 * (self.at - last)
                x, y, z = struct.unpack('<3f', ctypes.string_at(e.actor + 0xD0, 12))
                to = struct.pack('<3f', x + way * math.sin(e.heading), y, z + way * math.cos(e.heading))
                self.place.image.put(e.actor + 0xD0, to)
                self.place.image.put(e.phys, to)

    def show(self, seat: int) -> dict:
        e = self.record().seat[seat]
        at = list(struct.unpack('<3f', ctypes.string_at(e.actor + 0xD0, 12))) if e.actor else None
        return {'member': e.member, 'at': at, **{n.lower(): bool(e.flags & SEATF[n]) for n in ('REMOTE', 'MANUAL', 'STEERS', 'BENCHED', 'IN_SESSION')}}
