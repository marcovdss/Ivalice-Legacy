"""bridge.lua against a stand-in for the loader's memory API: discovery, refused calls and the timed revive."""
from __future__ import annotations

import sys
import unittest
from pathlib import Path

try:
    from lupa import LuaRuntime
except ImportError:
    LuaRuntime = None

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'native/coop/schema'))
from codec import Schema  # noqa: E402

S = Schema()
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


    ORDERS = '''
      local B, C = ...
      local E, QUEUE, SENT = C.enums, {}, {}
      B.get_status = function() return {events_pending = #QUEUE} end
      B.pop_events = function() local r = {count = #QUEUE, pending_after = 0, events = QUEUE}; QUEUE = {}; return r end
      B.command = function(name, rid, seat, a0, a1) SENT[#SENT + 1] = {name, rid, seat, a0, a1}; if REFUSE then return nil, 'BUSY' end return '' end
      function event(kind, generation, a, b) QUEUE[#QUEUE + 1] = {kind = E.event_kind[kind], generation = generation, a = a, b = b or 0} end
    '''

    def orders(self, code):
        return self.lua.eval('function(src, ...) return assert(load(src, "@orders", "t", setmetatable({}, {__index = _G})))(...) end')(
            self.ORDERS + code, self.B, self.C)

    def test_a_class_skill_order_names_member_action_and_target(self):
        got = self.orders('''
          local rid = B.use_skill(2, 214, 77)
          local s = SENT[1]
          return s[1], s[2] == rid, s[3], s[4], s[5], B.use_result(rid)
        ''')
        self.assertEqual(tuple(got), ('USE_SKILL', True, 0, 2 | 214 << 16, 77, None))

    def test_a_refused_order_says_why(self):
        self.assertEqual(tuple(self.orders('REFUSE = true; return B.use_skill(2, 214, 77)')), (None, 'BUSY'))

    def test_the_page_and_the_orders_each_get_their_own_events(self):
        got = self.orders('''
          local rid = B.use_skill(2, 214, 77)
          event('PAIRING_RESULT', 5, 1); event('COMMAND_RESULT', rid, 10, 9)
          local first = B.use_result(rid)
          event('CAPTURE_RESULT', 6, 1)
          local page = B.poll().events
          local second = B.use_skill(3, 211, 77)
          event('COMMAND_RESULT', second, 10, 1); event('COMMAND_RESULT', 7, 3)
          local rest = B.poll().events
          return first, #page, page[1].generation, page[2].generation, #rest, rest[1].generation, B.use_result(second), B.use_result(rid)
        ''')
        self.assertEqual(tuple(got), ('ACTING', 2, 5, 6, 1, 7, 'SENT', None))


    ONLINE = '''
      local B, C, env = ...
      local WRITES, REPLY, RESULT = {}, '', 0
      local function bytes(t) local s = {} for i, v in ipairs(t) do s[i] = string.char(v) end return table.concat(s) end
      B.start()
      env.memory.writeArray = function(_, t) WRITES[#WRITES + 1] = bytes(t) return true end
      env.memory.readArray = function(_, n) return {REPLY:byte(1, n)} end
      env.memory.execute = function() if RESULT ~= 0 then return RESULT end return #REPLY end
    '''

    def online(self, code):
        run = self.lua.eval('function(src, ...) return assert(load(src, "@online", "t", setmetatable({}, {__index = _G})))(...) end')
        return run(self.ONLINE + code, self.B, self.C, self.env)

    def test_online_commands_carry_their_fields(self):
        got = self.online('''
          local out = {}
          local function hex(s) return (s:gsub('.', function(c) return string.format('%02x', c:byte()) end)) end
          local function run(ok, why)
            out[#out + 1] = tostring(ok) .. '|' .. tostring(why) .. '|' .. hex(WRITES[1] or '') .. '|' .. #WRITES
            WRITES = {}
          end
          run(B.online_host('LAN')); run(B.online_connect_copied('STEAM')); run(B.online_copy_code())
          run(B.online_answer(5, true, true)); run(B.online_answer(5, false, true)); run(B.online_rights(5, false))
          run(B.online_kick(5)); run(B.online_close())
          RESULT = C.enums.error.NOT_READY
          run(B.online_host('LAN')); run(B.online_host('PIGEON')); run(B.online_connect_copied('NONE'))
          return table.concat(out, ' ')
        ''')
        rows = [row.split('|') for row in got.split(' ') if row.count('|') == 3]
        self.assertEqual(len(rows), 9)
        records = [S.decode('ilc_online_command', bytes.fromhex(row[2])) for row in rows]
        action = {v: k for k, v in S.enums['online_action'].items()}
        self.assertEqual([(action[r['action']], r['route'], r['peer'], r['accept'], r['rights']) for r in records],
                         [('HOST', 1, 0, 0, 0), ('CONNECT', 2, 0, 0, 0), ('COPY_CODE', 0, 0, 0, 0), ('ANSWER', 0, 5, 1, 3), ('ANSWER', 0, 5, 0, 0),
                          ('RIGHTS', 0, 5, 0, 1), ('KICK', 0, 5, 0, 0), ('CLOSE', 0, 0, 0, 0), ('HOST', 1, 0, 0, 0)])
        self.assertEqual([row[0] for row in rows], ['true'] * 8 + ['nil'])
        self.assertEqual(rows[8][1], 'NOT_READY')
        self.assertIn('nil|unknown route PIGEON|', got)
        self.assertIn('nil|unknown route NONE|', got)

    def test_the_online_status_in_words(self):
        got = self.online('''
          local E = C.enums
          local record = {state = E.online_state.HOSTING, route = E.online_route.LAN, reason = E.online_reason.LEFT, text = 'Party One left.',
                          notice = 7, ready = 1, available = 1, rights = 3, peer_count = 1, asks_peer = 9, asks_count = 2, asks_name = 'Party Two',
                          peers = {{peer = 4, name = 'Party Three', present = 1, rights = 1, round_trip_ms = 31, silent_ms = 12}}}
          REPLY = C.encode('ilc_online', record)
          local s = B.get_online()
          local p = s.peers[1]
          record.asks_peer = 0
          REPLY = C.encode('ilc_online', record)
          return s.state, s.route, s.reason, s.text, s.notice, s.ready, s.available, s.returning, s.extra, s.asks.peer, s.asks.name, s.asks.waiting,
                 #s.peers, p.peer, p.name, p.present, p.extra, p.round_trip_ms, p.silent_ms, B.get_online().asks
        ''')
        self.assertEqual(tuple(got), ('HOSTING', 'LAN', 'LEFT', 'Party One left.', 7, True, True, False, True, 9, 'Party Two', 2,
                                      1, 4, 'Party Three', True, False, 31, 12, None))


if __name__ == '__main__':
    unittest.main()
