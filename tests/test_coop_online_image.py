"""The host's world as one block: the same bytes the game's own save code gathers, and what its load code makes of them."""
from __future__ import annotations

import ctypes
import random
import struct
import time
import unittest

import test_coop_patch_engine as pe
from coop_native_support import native_test, quiet_faulthandler
from coop_online_support import coop_dll
from coop_online_world import IMAGE_BYTES, PARTY_BYTES, SECOND_SET, WORKING, save_state
from coop_session_support import Image

try:
    import unicorn
    from unicorn import x86_const as X
except ImportError:
    unicorn = None

GATHER, GATHER_MORE, SCATTER, STAGING = 0x229B40, 0x584580, 0x5843E0, 0x21BA940
CODE = ((0x229B40, 0x229D15), (0x584580, 0x58460F), (0x5843E0, 0x58448E), (0x2EF620, 0x2EF628), (0x2EF640, 0x2EF648), (0x16D6A0, 0x16D6A3),
        (0x234ED0, 0x2350B9), (0x25D8E0, 0x25D944), (0x233440, 0x233544), (0x2EF540, 0x2EF56C), (0x2EF3C0, 0x2EF401), (0x236760, 0x236771),
        (0x394450, 0x394458), (0x2EF410, 0x2EF499), (0x269A20, 0x269A84), (0x233550, 0x2335CF))
# The start of a world from the image: what it changes in memory. Fades, sound, loader and unit code are left out.
SETTLE, START, END_SCRIPTS = 0x584210, 0x36FCC0, 0x26B8E0
START_CODE = (*CODE, (0x584210, 0x5843DE), (0x36FCC0, 0x36FD42), (0x2678C0, 0x267923), (0x233C10, 0x233CE6), (0x235AF0, 0x235DB1), (0x268320, 0x268378),
              (0x267C90, 0x267C95), (0x314530, 0x3145DD), (0x2EF2B0, 0x2EF2C4), (0x26B8E0, 0x26B940), (0x238B00, 0x238B1D))
TAILS = (0x379CF0, 0x2DE050, 0x182D80, 0x2E1690, 0x226280)   # left out too, but jumped to
FROM_A_SAVE, NEXT_AREA, JUMP_LOCK, STARTED = 0x209AC10, 0x1EED064, 0x2099DA7, 0x1E0C3EC
MEMSET = 0x861EC0
SECOND, TIMERS, PARTY_AT = 0x2E450, 0x4E660, 0x4E68C
PARTY, VARIABLES, MORE = 0x2EBF190, 0x208E698, 0x208E690
BLOCKS = pe.SCRATCH + 0x200000
LOCATION = 568
ANYWHERE = pe.SCRATCH + 0x10


def check_sum(image: bytes) -> int:
    h = 14695981039346656037
    for (value,) in struct.iter_unpack('<Q', image):
        h = (h ^ value) * 1099511628211 & 0xFFFFFFFFFFFFFFFF
        h ^= h >> 29
    return (h ^ h >> 32) & 0xFFFFFFFF


def native(state: dict, image: Image) -> None:
    party = image.va(WORKING + PARTY_AT)
    for at in (a for a in state if isinstance(a, int)):
        image.put_global(at, state[at])
    image.put_global(WORKING + PARTY_AT, state['party'])
    image.put_global(PARTY, struct.pack('<Q', party))
    for pointer, name in ((VARIABLES, 'variables'), (MORE, 'more')):
        block = 0
        if name in state:
            block = image.alloc(0x9400)
            image.put(block, state[name])
        image.put_global(pointer, struct.pack('<Q', block))


@native_test
class ImageTest(unittest.TestCase):
    def setUp(self):
        self.dll = ctypes.WinDLL(str(coop_dll()))
        self.image = Image()
        self.addCleanup(self.image.close)
        self.addCleanup(self.dll.ILCT_OnlineTakeWorld, b'', 0)

    def gather(self) -> tuple[int, bytes]:
        out = ctypes.create_string_buffer(IMAGE_BYTES)
        return self.dll.ILCT_OnlineGather(ctypes.c_uint64(self.image.base), out), out.raw

    def packed(self, world: int = 3, location: int = LOCATION) -> tuple[int, bytes]:
        out, n = ctypes.create_string_buffer(IMAGE_BYTES + 256), ctypes.c_uint32()
        result = self.dll.ILCT_OnlinePackWorld(ctypes.c_uint64(self.image.base), location, world, out, ctypes.byref(n))
        return result, out.raw[:n.value]

    def taken(self):
        out = (ctypes.c_uint32 * 3)()
        self.dll.ILCT_OnlineWorld.restype = ctypes.c_void_p
        at = self.dll.ILCT_OnlineWorld(out)
        return (ctypes.string_at(at, IMAGE_BYTES), *out) if at else None

    def test_there_and_back(self):
        native(save_state(11, LOCATION), self.image)
        result, image = self.gather()
        self.assertEqual(result, 0)
        result, data = self.packed()
        self.assertEqual((result, self.dll.ILCT_OnlineTakeWorld(data, len(data))), (0, 1))
        self.assertEqual(self.taken(), (image, LOCATION, 3, len(data) - 24))
        self.assertLess(len(data), IMAGE_BYTES // 4)

    def early(self, world: int = 3) -> bytes:
        out, n = ctypes.create_string_buffer(IMAGE_BYTES + 256), ctypes.c_uint32()
        self.assertEqual(self.dll.ILCT_OnlinePackEarly(ctypes.c_uint64(self.image.base), LOCATION, world, out, ctypes.byref(n)), 0)
        return out.raw[:n.value]

    def change(self) -> bytes:
        out = ctypes.create_string_buffer(IMAGE_BYTES + 256)
        n = self.dll.ILCT_OnlinePackChange(out)
        return out.raw[:n]

    def test_what_differs_from_the_early_one(self):
        native(save_state(11, LOCATION), self.image)
        take = lambda data: self.dll.ILCT_OnlineTakeWorld(data, len(data))
        self.image.put_global(JUMP_LOCK, b'\1')
        early = self.early()
        self.image.put_global(JUMP_LOCK, b'\0')
        self.image.put_global(WORKING + 0x900, b'a door is open')
        self.image.put_global(0x2099FF0, b'\x55' * 9)
        image, whole, change = self.gather()[1], self.packed()[1], self.change()
        self.assertLess(len(change), 200)
        for before in ((), (whole,), (early, whole)):
            self.assertEqual([take(data) for data in before], [1] * len(before))
            self.assertEqual((take(change), self.taken()), (0, None), 'only on top of the early one')
        bad = bytearray(change)
        bad[-5] ^= 1
        self.assertEqual((take(early), take(bytes(bad)), self.taken()), (1, 0, None))
        self.assertEqual((take(early), take(change), self.taken()), (1, 1, (image, LOCATION, 3, len(change) - 24)))
        self.assertEqual(take(change), 0, 'once')
        self.early(4)
        self.packed(3)
        self.assertEqual(self.change(), b'', 'another world')

    def test_what_it_costs(self):
        native(save_state(14, LOCATION), self.image)
        out, n = ctypes.create_string_buffer(IMAGE_BYTES + 256), ctypes.c_uint32()
        times = {'packing': [], 'taking': []}
        for _ in range(200):
            begun = time.perf_counter()
            self.dll.ILCT_OnlinePackWorld(ctypes.c_uint64(self.image.base), LOCATION, 1, out, ctypes.byref(n))
            packed = time.perf_counter()
            self.assertEqual(self.dll.ILCT_OnlineTakeWorld(out, n.value), 1)
            times['packing'].append(packed - begun)
            times['taking'].append(time.perf_counter() - packed)
        for name, values in times.items():
            typical = sorted(values)[len(values) // 2] * 1000
            print(f'\n{name} a world of {n.value // 1024} KB: {typical:.2f} ms, once per friend who comes in')
            self.assertLess(typical, 2)

    def test_when_there_is_nothing_to_send(self):
        for name, change in (('second set', lambda s: s['party'].__setitem__(slice(4, 8), struct.pack('<I', SECOND_SET))),
                             ('no party', lambda s: s['party'].__setitem__(slice(0, 4), bytes(4))),
                             ('a sheet that is none', lambda s: s['party'].__setitem__(slice(0x7370, 0x7374), struct.pack('<i', 3))),
                             ('no save block', lambda s: s.__setitem__(WORKING, bytes(0x68) + b'abcdefgh' + s[WORKING][0x70:]))):
            with self.subTest(name):
                state = save_state(12, LOCATION)
                state['party'] = bytearray(state['party'])
                change(state)
                state['party'] = bytes(state['party'])
                native(state, self.image)
                self.assertEqual(self.packed()[0], 1)
        native(save_state(12, LOCATION), self.image)
        self.assertEqual((self.packed()[0], self.packed(location=LOCATION + 1)[0]), (0, 1), 'another area: the game is between two')
        self.image.put_global(PARTY, bytes(8))
        self.assertEqual(self.packed()[0], 2)

    def test_damage_is_refused(self):
        native(save_state(13, LOCATION), self.image)
        data = self.packed()[1]
        r = random.Random(5)
        for _ in range(400):
            bad = bytearray(data)
            how = r.randrange(3)
            if how == 0:
                bad = bad[:r.randrange(len(bad))]
            elif how == 1:
                at = r.randrange(16)   # all but the world's number
                bad[at] ^= 1 << r.randrange(8)
            else:
                at = r.randrange(24, len(bad))
                bad[at] ^= 1 << r.randrange(8)
            self.assertEqual(self.dll.ILCT_OnlineTakeWorld(bytes(bad), len(bad)), 0)
            self.assertIsNone(self.taken())

    def test_a_sheet_the_game_has_not(self):
        """0x234ED0 would read far outside the party block."""
        native(save_state(15, LOCATION), self.image)
        image = self.gather()[1]
        for member, sheet in ((0, 3), (17, 0x7FFFFFFF), (39, 0xFFFFFFFF), (39, 2)):
            forged = bytearray(image)
            struct.pack_into('<I', forged, PARTY_AT + 0x7370 + 4 * member, sheet)
            out = ctypes.create_string_buffer(IMAGE_BYTES + 256)
            n = self.dll.ILCT_OnlinePackZeros(bytes(forged), IMAGE_BYTES, out, IMAGE_BYTES + 256)
            data = struct.pack('<6I', IMAGE_BYTES, n, check_sum(forged), LOCATION, 1, 0) + out.raw[:n]
            self.assertEqual(self.dll.ILCT_OnlineTakeWorld(data, len(data)), int(sheet == 2), (member, sheet))

    def test_packing(self):
        r = random.Random(6)
        cases = [b'', b'\0', b'x', bytes(7), bytes(8), bytes(200_000), r.randbytes(200_000), bytes(65535), bytes(65536), b'x' * 65536,
                 b'x' * 65535 + bytes(9), (bytes(7) + b'x') * 20_000, (bytes(8) + b'x') * 20_000, b'x' * 65532 + bytes(7) + b'yy']
        cases += [b''.join(bytes(r.randrange(30)) + r.randbytes(r.randrange(30)) for _ in range(r.randrange(1, 60))) for _ in range(2000)]
        for data in cases:
            out, back = ctypes.create_string_buffer(len(data) + 64), ctypes.create_string_buffer(len(data) + 1)
            n = self.dll.ILCT_OnlinePackZeros(data, len(data), out, len(data) + 64)
            self.assertTrue(n or not data, len(data))
            self.assertEqual(self.dll.ILCT_OnlineUnpackZeros(out.raw[:n], n, back, len(data)), 1)
            self.assertEqual(back.raw[:len(data)], data)
            if data:
                self.assertEqual(self.dll.ILCT_OnlineUnpackZeros(out.raw[:n], n, back, len(data) - 1), 0)
                self.assertEqual(self.dll.ILCT_OnlinePackZeros(data, len(data), out, n - 1), 0)
        for _ in range(20_000):
            bad, back = r.randbytes(r.randrange(40)), ctypes.create_string_buffer(b'\x55' * 72, 72)
            self.dll.ILCT_OnlineUnpackZeros(bad, len(bad), back, 64)
            self.assertEqual(back.raw[64:], b'\x55' * 8)


@unittest.skipUnless(pe.NATIVE and pe.GAME and unicorn is not None and pe.capstone is not None,
                     'requires the pinned MSYS2 g++, IVALICE_LEGACY_GAME, unicorn and capstone')
class GameCodeTest(ImageTest):
    """The exe's own gather and scatter over the same memory."""

    @classmethod
    def setUpClass(cls):
        twin = pe.Twin.get()
        twin.reset()
        report = twin.call('ILCT_PatchInstall')
        if report.result != pe.OK:
            raise AssertionError(report.result)
        with quiet_faulthandler():
            cls.emu = pe.Emulator(twin)
        cls.emu.budget = 5_000_000
        cls.addClassCleanup(twin.reset)

    test_there_and_back = test_when_there_is_nothing_to_send = test_damage_is_refused = test_packing = test_what_it_costs = None

    def load(self, state: dict):
        uc = self.emu.uc
        for at in (a for a in state if isinstance(a, int)):
            uc.mem_write(at, state[at])
        uc.mem_write(WORKING + PARTY_AT, state['party'])
        uc.mem_write(PARTY, struct.pack('<Q', WORKING + PARTY_AT))
        for k, (pointer, name) in enumerate(((VARIABLES, 'variables'), (MORE, 'more'))):
            at = BLOCKS + k * 0x10000
            uc.mem_write(at, state.get(name, bytes(0x9400)))
            uc.mem_write(pointer, struct.pack('<Q', at if name in state else 0))

    def play(self, start: int, rcx: int = 0, code=CODE) -> list[int]:
        uc, calls = self.emu.uc, []

        def callee(_uc, at):
            if at == MEMSET:
                to, value, n = (uc.reg_read(r) for r in (X.UC_X86_REG_RCX, X.UC_X86_REG_RDX, X.UC_X86_REG_R8))
                uc.mem_write(to, bytes([value & 0xFF]) * n)
            else:
                calls.append(at)

        gpr = {n: 0 for n in pe.GPRS}
        gpr.update(RSP=pe.STACK + 0x80000, RCX=rcx)
        uc.mem_write(pe.STACK + 0x80000, struct.pack('<Q', ANYWHERE))
        out = self.emu.run(start, lambda x: any(a <= x < b for a, b in code), {'gpr': gpr, 'xmm': [0] * 16, 'rflags': 0x202}, on_callee=callee)
        self.assertEqual(out['exit'], ANYWHERE)
        for at, value in out['final'].items():
            uc.mem_write(at, bytes([value]))
        return calls

    def test_the_same_bytes_as_a_save(self):
        for seed, without in ((1, ()), (2, ()), (3, ('variables',)), (4, ('variables', 'more'))):
            with self.subTest(seed=seed):
                state = {k: v for k, v in save_state(seed, LOCATION).items() if k not in without}
                self.load(state)
                self.emu.uc.mem_write(STAGING, bytes(IMAGE_BYTES))
                self.assertEqual(self.play(GATHER, 0) + self.play(GATHER_MORE), [])
                game = bytes(self.emu.uc.mem_read(STAGING, IMAGE_BYTES))
                native(state, self.image)
                result, ours = self.gather()
                self.assertEqual(result, 0)
                different = [hex(i) for i in range(IMAGE_BYTES) if game[i] != ours[i]]
                self.assertEqual(different[:8], [])
                self.assertGreater(sum(1 for b in ours if b), 4000)

    def test_the_game_s_load_puts_it_back(self):
        host = save_state(21, LOCATION)
        native(host, self.image)
        image = self.gather()[1]
        own = save_state(22, 12)   # what the friend's game had before
        self.load(own)
        self.emu.uc.mem_write(WORKING, image)
        self.play(SCATTER)
        read = self.emu.uc.mem_read
        self.assertEqual(bytes(read(0x2099FF0, 0x200)), host[0x2099FF0])
        self.assertEqual(bytes(read(0x2089370, 4)), host[0x2089370])
        self.assertEqual(bytes(read(0x208D455, 1)), host[0x208D455])
        self.assertEqual(bytes(read(BLOCKS, 0x9400)), host['variables'])
        self.assertEqual(bytes(read(BLOCKS + 0x10000, 0x9400)), own['more'], 'saved, but no load of the game reads it')


    def test_the_game_starts_the_world_it_was_given(self):
        host = save_state(31, LOCATION)
        native(host, self.image)
        image = self.gather()[1]
        self.load(save_state(32, 12))
        uc = self.emu.uc
        uc.mem_write(WORKING, image)
        uc.mem_write(PARTY, struct.pack('<Q', WORKING + PARTY_AT))
        for at, value in ((FROM_A_SAVE, 1), (NEXT_AREA, 0xFFFFFFFF), (STARTED, 1)):
            uc.mem_write(at, struct.pack('<I', value))
        uc.mem_write(JUMP_LOCK, b'\0')
        for at in TAILS:
            self.emu.write_code(at, b'\xC3')
        ours = (self.emu.dll, *((page, page + pe.PAGE) for page in self.emu.buffers))
        for at, rcx in ((SCATTER, 0), (SETTLE, 0), (START, 0), *((END_SCRIPTS, k) for k in range(4))):
            self.play(at, rcx, (*START_CODE, *((at, at + 1) for at in TAILS), *ours))
        now = lambda at, n: bytes(uc.mem_read(at, n))
        self.assertEqual(struct.unpack('<iI', now(NEXT_AREA, 4) + now(FROM_A_SAVE, 4)), (LOCATION, 1))
        self.assertEqual(now(JUMP_LOCK, 1), b'\1', 'until the new area starts')
        self.assertEqual(now(0x2099FF0, 0x200), host[0x2099FF0], 'the script flags are kept')
        self.assertEqual(now(BLOCKS, 0x9400), host['variables'])
        self.assertEqual(now(WORKING + PARTY_AT, 0x8000), image[PARTY_AT:PARTY_AT + 0x8000], 'the party of the host, byte for byte')


if __name__ == '__main__':
    unittest.main()
