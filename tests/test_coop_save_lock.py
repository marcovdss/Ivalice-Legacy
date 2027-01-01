"""The save lock (SV-01..SV-04): the game's own save, delete and autosave code with and without it, instruction by instruction."""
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

SAVE_TASK, DELETE_TASK = (0x3BAEB0, 0x3BB1D3), (0x3BA5F0, 0x3BA677)
GIVE, CLOSE, WRITER = (0x862620, 0x86265C), (0x8620E0, 0x862129), (0x866200, 0x8666AB)
APPEND, FREE, DELETE, CAN_AUTOSAVE = 0x866AD0, 0x19C570, 0x862130, 0x20E500
FRAME_TIME, FAST_SAVES, STACK_CHECK = 0x17D270, 0x583920, 0x808C40
CODE_END = 0x8C2000   # an unloaded image's import table points past it
RESULT, HANDLE, STATE, ERROR, ITEMS, ITEM, WAITED = 0x2EAF8E0, 0x2EAF8E8, 0x2B40E14, 0x2B40E18, 0x2B40EC8, 0x2B40FE4, 0x2B4112C
NAME, DATA, SIZE, STACK_AT = pe.SCRATCH + 0x100000, pe.SCRATCH + 0x110000, 353_936, pe.STACK + 0x80000
OPEN_FILE = pe.SCRATCH + 0x120000
DONE = 9
FILE_TASK_RUNS, BUSY = 0x3BB430, 0x2B40E10


class Imported(Exception):
    """The game's code reached Windows or the C library."""


class SaveLockCodeTest(unittest.TestCase):
    def test_no_untagged_address_constant(self):
        for src in (pe.COOP / 'src' / 'online').iterdir():
            bad = [(n, line) for n, line in enumerate(src.read_text(encoding='utf-8').splitlines(), 1) if pe.untagged_constants(line)]
            self.assertEqual(bad, [], src.name)

    def test_boot_prepares_it_and_never_locks(self):
        boot = (pe.COOP / 'src' / 'boot' / 'boot.cpp').read_text(encoding='utf-8')
        self.assertEqual((boot.count('online::save_lock_attach(g_host.image_base);'), boot.count('save_lock()')), (1, 0))


@unittest.skipUnless(pe.NATIVE and pe.GAME and unicorn is not None and pe.capstone is not None,
                     'requires the pinned MSYS2 g++, IVALICE_LEGACY_GAME, unicorn and capstone')
class SaveLockTest(unittest.TestCase):
    def setUp(self):
        self.twin = pe.Twin.get()
        self.twin.reset()
        self.addCleanup(self.twin.reset)
        self.d = self.twin.dll
        self.addCleanup(self.d.ILCT_OnlineSaveUnlock)

    def install(self, base=pe.TWIN_BASE):
        report = self.twin.call('ILCT_PatchInstall')
        self.assertEqual(report.result, pe.OK)
        self.d.ILCT_OnlineSaveAttach(ctypes.c_uint64(base))
        return report

    def emulator(self):
        with quiet_faulthandler():
            self.emu = pe.Emulator(self.twin)
        return self.emu

    def play(self, start, *inside, stop=None, **registers):
        """Runs game code with memory kept. Out: the calls that left `inside`, and rax."""
        emu, uc = self.emu, self.emu.uc
        ours = [emu.dll, *((p, p + pe.PAGE) for p in emu.buffers), *inside]
        gpr = {n: 0x1100 + 0x11 * k for k, n in enumerate(pe.GPRS)}
        gpr.update(RSP=STACK_AT, **registers)
        uc.mem_write(STACK_AT, struct.pack('<Q', pe.SCRATCH + 0x10))

        def callee(_uc, at):
            if not pe.TWIN_BASE <= at < CODE_END:
                raise Imported(hex(at))

        out = emu.run(start, lambda x: any(a <= x < b for a, b in ours), {'gpr': gpr, 'xmm': [0] * 16, 'rflags': 0x202}, on_callee=callee)
        for at, value in out['final'].items():
            uc.mem_write(at, bytes([value]))
        self.assertEqual(out['exit'], stop or pe.SCRATCH + 0x10)
        return out['calls'], out['gpr']['RAX']

    def word(self, at):
        return struct.unpack('<i', self.emu.uc.mem_read(at, 4))[0]

    def begin_save(self):
        """The task with the file opened and the data ready."""
        uc = self.emu.uc
        uc.mem_write(OPEN_FILE, struct.pack('<IIQ', 0, 0, NAME))
        uc.mem_write(HANDLE, struct.pack('<Q', OPEN_FILE))
        uc.mem_write(ITEMS, bytes(0x38))
        uc.mem_write(ITEMS + 0x28, struct.pack('<QII', DATA, SIZE, 0))
        for at, value in ((ITEM, 0), (STATE, 6), (ERROR, 0), (RESULT, 0)):
            uc.mem_write(at, struct.pack('<i', value))

    def save_step(self, *inside):
        return self.play(SAVE_TASK[0], SAVE_TASK, *inside, RCX=self.word(RESULT) & 0xFFFFFFFF)[0]

    def test_a_locked_game_saves_nothing_and_believes_it_did(self):
        self.install()
        self.assertEqual((self.d.ILCT_OnlineSaveLock(), self.d.ILCT_OnlineSaveLocked()), (1, 1))
        self.emulator()
        self.begin_save()
        self.assertEqual(self.save_step(GIVE), [], 'neither the data nor the Lua side files')
        self.assertEqual((self.word(STATE), self.word(RESULT)), (7, SIZE))
        self.emu.uc.mem_write(WAITED, struct.pack('<f', 1e9))
        self.assertEqual(self.save_step(GIVE, CLOSE, WRITER), [FRAME_TIME, FAST_SAVES, FREE, STACK_CHECK], 'no file is touched')
        self.assertEqual((self.word(STATE), self.word(RESULT), self.word(ERROR), self.word(HANDLE)), (DONE, 0, 0, 0))

    def test_an_unlocked_game_saves_as_ever(self):
        self.install()
        self.assertEqual(self.d.ILCT_OnlineSaveLocked(), 0)
        self.emulator()
        self.begin_save()
        self.assertEqual(self.save_step(GIVE), [APPEND])
        self.emu.uc.mem_write(WAITED, struct.pack('<f', 1e9))
        self.emu.uc.mem_write(RESULT, struct.pack('<i', SIZE))
        with self.assertRaises(Imported):
            self.save_step(GIVE, CLOSE, WRITER)

    def test_deleting_a_save(self):
        self.install()
        for locked, calls in ((0, [DELETE]), (1, [])):
            if locked:
                self.assertEqual(self.d.ILCT_OnlineSaveLock(), 1)
            self.emulator()
            self.emu.uc.mem_write(STATE, struct.pack('<i', 1))
            self.assertEqual(self.play(DELETE_TASK[0], DELETE_TASK)[0], calls)
            self.assertEqual(self.word(STATE), 12, 'the task goes on')

    def test_an_area_change(self):
        self.install()
        ask, saves, goes_on = 0x31476E, 0x31477D, 0x3147EE
        for locked, calls, then in ((0, [CAN_AUTOSAVE], saves), (1, [], goes_on)):
            if locked:
                self.assertEqual(self.d.ILCT_OnlineSaveLock(), 1)
            self.emulator()
            self.assertEqual(self.play(ask, (ask, saves), stop=then)[0], calls)

    def test_a_host_hears_of_an_area_change_and_saves_as_ever(self):
        d, ask, saves = self.d, 0x31476E, 0x31477D
        d.ILCT_OnlineExitSeen.restype = ctypes.c_uint64
        seen = d.ILCT_OnlineExitSeen()
        self.install()
        self.addCleanup(d.ILCT_OnlineWatchExits, 0)
        for on, locked, heard, calls, then in ((1, 0, 512, [CAN_AUTOSAVE], saves), (0, 0, 0, [CAN_AUTOSAVE], saves), (1, 1, 0, [], 0x3147EE), (1, 0, 512, [CAN_AUTOSAVE], saves)):
            with self.subTest(on=on, locked=locked):
                d.ILCT_OnlineWatchExits(on)
                self.assertEqual((d.ILCT_OnlineSaveLock if locked else d.ILCT_OnlineSaveUnlock)(), 1)
                self.emulator()
                self.emu.uc.mem_write(seen, bytes(4))
                self.assertEqual((self.play(ask, (ask, saves), stop=then, RCX=512)[0], self.word(seen)), (calls, heard))

    def test_the_lock_outlives_co_op(self):
        d = self.d
        self.install()
        self.assertEqual(d.ILCT_OnlineSaveLock(), 1)
        for name, step in (('started', lambda: d.ILCT_PatchSetArmed(1)), ('a mode', lambda: d.ILCT_PatchSetMode(1)),
                           ('settings', lambda: d.ILCT_PatchApplySubsystems(0)), ('a fault', lambda: d.ILCT_PatchFault(0xFFFFFFFF)),
                           ('stopped', lambda: d.ILCT_PatchSetArmed(0))):
            step()
            self.assertEqual(d.ILCT_OnlineSaveLocked(), 1, name)
        self.emulator()
        self.begin_save()
        self.assertEqual(self.save_step(GIVE), [])
        d.ILCT_OnlineSaveUnlock()
        d.ILCT_PatchSetArmed(1)
        self.assertEqual(d.ILCT_OnlineSaveLocked(), 0)
        self.emulator()
        self.begin_save()
        self.assertEqual(self.save_step(GIVE), [APPEND])

    def test_a_file_task_that_runs_is_left_alone(self):
        """Changed between the data and the close step, a save would end half done."""
        def busy(on):
            ctypes.c_uint32.from_address(BUSY).value = on

        self.install()
        self.addCleanup(busy, 0)
        busy(2)
        self.assertEqual((self.d.ILCT_OnlineSaveLock(), self.d.ILCT_OnlineSaveLocked()), (0, 0))
        busy(0)
        self.assertEqual((self.d.ILCT_OnlineSaveLock(), self.d.ILCT_OnlineSaveLocked()), (1, 1))
        busy(7)
        self.assertEqual((self.d.ILCT_OnlineSaveUnlock(), self.d.ILCT_OnlineSaveLock(), self.d.ILCT_OnlineSaveLocked()), (0, 1, 1))
        busy(0)
        self.assertEqual((self.d.ILCT_OnlineSaveUnlock(), self.d.ILCT_OnlineSaveLocked()), (1, 0))

    def test_what_says_that_a_file_task_runs(self):
        self.install()
        self.emulator()
        for value in (0, 2, 7):
            self.emu.uc.mem_write(BUSY, struct.pack('<I', value))
            self.assertEqual(self.play(FILE_TASK_RUNS, (FILE_TASK_RUNS, FILE_TASK_RUNS + 16))[1], value)

    def test_a_point_another_mod_owns(self):
        for row, enough in (('SV-01', 0), ('SV-02', 0), ('SV-03', 0), ('SV-04', 1)):
            with self.subTest(row):
                self.twin.reset()
                at = pe.TWIN_BASE + self.twin.rows[self.twin.index[row]]['rva']
                self.twin.poke(at, b'\xE9\x01\x02\x03\x00')
                self.install()
                self.assertEqual((self.d.ILCT_OnlineSaveLock(), self.d.ILCT_OnlineSaveLocked()), (enough, enough))
                self.d.ILCT_OnlineSaveUnlock()

    def test_nothing_locks_before_the_hooks_are_in(self):
        self.d.ILCT_OnlineSaveAttach(ctypes.c_uint64(pe.TWIN_BASE))
        self.assertEqual((self.d.ILCT_OnlineSaveLock(), self.d.ILCT_OnlineSaveLocked()), (0, 0))


if __name__ == '__main__':
    unittest.main()
