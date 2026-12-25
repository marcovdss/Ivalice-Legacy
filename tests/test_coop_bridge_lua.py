"""bridge.lua against a stand-in for the loader's memory API: discovery, refused calls and the timed revive."""
from __future__ import annotations

import unittest
from pathlib import Path

try:
    from lupa import LuaRuntime
except ImportError:
    LuaRuntime = None

ROOT = Path(__file__).resolve().parents[1]
LUA = ROOT / 'package/x64/scripts/IvaliceLegacy/coop'

LOADER = r'''
local C, M = ...
local env = {timers = {}, delays = {}, refuse = 0, hellos = 0, changes = {}}
local game = M.GAME
local GMH, GPA, HANDLE, FN = 0x7000, 0x7100, 0x9000, 0xA000
local cells = {[game.base] = 0x5A4D, [game.base + 0x3C] = 0x180, [game.base + 0x180] = 0x4550,
               [game.base + 0x188] = game.timestamp, [game.iat_gmhw] = GMH, [game.iat_gpa] = GPA}
local view = setmetatable({}, {__index = function(_, a) return cells[a] or 0 end})
local nextBuf, reply = 0x100000, ''
local hello = C.encode('ilc_hello_reply', {header = C.header('HELLO_REPLY', C.size('ilc_hello_reply')),
                                           settings_size = C.size('ilc_settings'), schema_id = C.schema.schema_id})
env.memory = {
  u16 = view, u32 = view, u64 = view, arg = {pointer = 1, u32 = 2, s32 = 3},
  allocData = function() nextBuf = nextBuf + 0x2000 return nextBuf end,
  deallocData = function() end,
  writeString = function() return true end, writeWString = function() return true end,
  writeArray = function() return true end,
  readArray = function(_, n) return {reply:byte(1, n)} end,
  execute = function(fn, ...)
    if fn == GMH then return HANDLE end
    if fn == GPA then return FN end
    if env.refuse > 0 then env.refuse = env.refuse - 1 return nil end
    local op = select(3, ...)
    if op == C.enums.op.HELLO then env.hellos = env.hellos + 1 reply = hello return #hello end
    reply = '' return 0
  end}
env.after = function(ms, fn) env.timers[#env.timers + 1] = fn; env.delays[#env.delays + 1] = ms end
env.run = function() local fn = table.remove(env.timers, 1); if fn then fn() end end
env.bridge = M.create({memory = env.memory, after = env.after, codec = C,
                       on_change = function(s) env.changes[#env.changes + 1] = s.state end})
return env
'''


@unittest.skipIf(LuaRuntime is None, 'requires lupa')
class BridgeLuaTest(unittest.TestCase):
    def setUp(self):
        self.lua = LuaRuntime(unpack_returned_tuples=True)
        load = self.lua.eval('function(src, name) return assert(load(src, "@" .. name, "t", _ENV))() end')
        schema = load((LUA / 'schema_data.lua').read_text(encoding='utf-8'), 'schema_data')
        self.C = load((LUA / 'codec.lua').read_text(encoding='utf-8'), 'codec').new(schema)
        self.M = load((LUA / 'bridge.lua').read_text(encoding='utf-8'), 'bridge')
        run = self.lua.eval('function(src, ...) return assert(load(src, "@loader", "t", _ENV))(...) end')
        self.env = run(LOADER, self.C, self.M)
        self.B = self.env.bridge

    def stop(self):
        self.env.refuse = self.M.MAX_CONSECUTIVE_FAILURES
        for _ in range(self.M.MAX_CONSECUTIVE_FAILURES):
            self.assertIsNone(self.B.get_status()[0])
        self.assertEqual(self.B.status.state, 'error')

    def test_discovery_reaches_ready(self):
        self.B.start()
        self.assertTrue(self.B.is_ready())
        self.assertEqual(self.env.hellos, 1)

    def test_a_single_refused_call_does_not_stop_the_bridge(self):
        self.B.start()
        self.env.refuse = self.M.MAX_CONSECUTIVE_FAILURES - 1
        for _ in range(self.M.MAX_CONSECUTIVE_FAILURES - 1):
            self.B.get_status()
        self.assertTrue(self.B.is_ready())
        self.assertEqual(len(self.env.timers), 0)

    def test_a_stopped_bridge_comes_back_after_the_pause(self):
        self.B.start()
        self.stop()
        self.assertFalse(self.B.is_ready())
        self.assertEqual(self.env.delays[len(self.env.delays)], self.M.REVIVE_MS)
        self.env.run()
        self.assertTrue(self.B.is_ready())
        self.assertEqual(self.env.hellos, 2)

    def test_the_revive_is_limited(self):
        self.B.start()
        for _ in range(self.M.MAX_REVIVES):
            self.stop()
            self.assertEqual(len(self.env.timers), 1)
            self.env.run()
            self.assertTrue(self.B.is_ready())
        self.stop()
        self.assertEqual(len(self.env.timers), 0, 'no further revive this session')
        self.assertFalse(self.B.is_ready())

    def test_a_revive_that_is_refused_again_stays_stopped(self):
        self.B.start()
        self.stop()
        self.env.refuse = 10
        while len(self.env.timers) > 0:
            self.env.run()
        self.assertFalse(self.B.is_ready())
        self.assertEqual(self.B.status.state, 'error')


if __name__ == '__main__':
    unittest.main()
