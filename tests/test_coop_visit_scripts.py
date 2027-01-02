"""Online co-op: what the scripts do while this game shows another host's world, and that this player's save data comes through."""
import unittest

import king_spoils_support as kings
import runtime_world
import test_coop_class_skills_lua as allies
import test_king_spoils as spoils
import test_signature_skills as skills
import test_status_resist as resist
from test_signature_skills import LuaRuntime, prototype

LUA = kings.LUA
SHARE = (LUA / 'world_share.lua').read_text(encoding='utf-8')
WORDS = 0xA00000
VISIT = '''
  local symbols = memory.getSymbol
  memory.getSymbol = function(name) if name == 'ilc_world_share' then return 0xA00000 end return symbols and symbols(name) or 0 end
  WORLDS = 0
  function away(on)
    WORLDS = WORLDS + 1
    memory.u32[0xA00000], memory.u32[0xA00004] = on and 1 or 0, WORLDS
    runTicks()
  end
  -- The host's rules as the module writes them: nil takes them away.
  function told(slot, value)
    memory.u32[0xA00000 + 4 * 1932] = value and 1 or 0
    memory.u32[0xA00000 + 4 * (1934 + 64 + slot - 1)] = value and 1 + 1000 * value or 0
  end
'''


@unittest.skipIf(LuaRuntime is None, 'requires Lupa Lua5.5')
class ShareTest(unittest.TestCase):
    def setUp(self):
        self.lua = LuaRuntime(unpack_returned_tuples=True)
        self.lua.execute('''
          SYMBOLS, U32, TIMERS, HEARD = {}, {}, {}, {}
          memory = {u32 = U32, getSymbol = function(n) if not SYMBOLS[n] then error('no ' .. n) end return SYMBOLS[n] end,
                    registerGlobalSymbol = function(n, at) if REFUSED then return false end SYMBOLS[n] = at return true end}
          event = {executeAfterMs = function(ms, fn) TIMERS[#TIMERS + 1] = {ms, fn} end}
          function tick() local t = TIMERS; TIMERS = {}; for _, e in ipairs(t) do e[2]() end return #t end
          function words(a, n) U32[0xA00000], U32[0xA00004] = a, n end
        ''')
        self.lua.globals().SHARE = SHARE
        self.lua.execute("W = load(SHARE, '@share', 't', _ENV)()")

    def test_one_copy_for_every_script_of_a_state(self):
        self.assertTrue(self.lua.execute("W.watch(print) W.watch(print) return load(SHARE, '@share', 't', _ENV)() == W and #TIMERS == 1"))

    def test_without_the_module_it_is_never_another_world(self):
        got = self.lua.execute('W.watch(function(a) HEARD[#HEARD + 1] = a end) tick() tick() return W.away(), #HEARD, TIMERS[1][1]')
        self.assertEqual(got, (False, 0, 1000))

    def test_every_change_is_told_once(self):
        got = self.lua.execute('''
          words(0, 0)
          SYMBOLS.ilc_world_share = 0xA00000
          W.watch(function() error('a broken script') end)
          W.watch(function(a) HEARD[#HEARD + 1] = a end)
          tick() tick() local quiet, ms = #HEARD, TIMERS[1][1]
          words(1, 1) local at_once = W.away() tick() tick()
          words(1, 2) tick() words(1, 3) tick() words(0, 3) tick() tick()
          return quiet, ms, at_once, #HEARD, HEARD[1], HEARD[2], HEARD[3], HEARD[4]
        ''')
        self.assertEqual(got, (0, 100, True, 4, True, True, True, False))

    def test_a_script_that_starts_during_a_visit_hears_of_it(self):
        got = self.lua.execute('''
          words(1, 5) SYMBOLS.ilc_world_share = 0xA00000
          W.watch(function(a) HEARD[#HEARD + 1] = a end) tick() tick()
          return #HEARD, HEARD[1]
        ''')
        self.assertEqual(got, (1, True))

    def test_the_co_op_script_gives_the_words_their_name(self):
        got = self.lua.execute('''
          words(0, 0)
          READY, ADDRESS = false, 0
          W.offer({is_ready = function() return READY end, get_online = function() return {world_words = ADDRESS} end})
          tick() READY = true tick() local none = SYMBOLS.ilc_world_share
          ADDRESS = 0xA00000 REFUSED = true tick() local refused = #TIMERS
          REFUSED = nil tick()
          return none, refused, SYMBOLS.ilc_world_share, #TIMERS
        ''')
        self.assertEqual(got, (None, 1, WORDS, 0))

    def test_the_hosts_rules_count_only_in_their_world(self):
        got = self.lua.execute('''
          setmetatable(U32, {__index = function() return 0 end})
          words(0, 0) local unknown = W.tellRules({1})
          SYMBOLS.ilc_world_share = 0xA00000 W.start() tick()
          local unasked = W.tellRules({1})
          U32[0xA00000 + 4 * 1930] = 1
          local said = W.tellRules({0, 1.25, [64] = 10})
          local function at(i) return U32[0xA00000 + 4 * i] end
          local sent = table.concat({at(1931), at(1934), at(1935), at(1936), at(1997), at(1998)}, ' ')
          for i = 0, 63 do U32[0xA00000 + 4 * (1998 + i)] = at(1934 + i) end
          local early = W.rule(1)
          words(1, 1) local untold = W.rule(1)
          U32[0xA00000 + 4 * 1932] = 1
          local there = {W.rule(1), W.rule(2), W.rule(64), W.rule(3)}
          words(0, 1)
          return unknown, unasked, said, sent, early, untold, there[1], there[2], there[3], there[4], W.rule(1)
        ''')
        self.assertEqual(got, (False, False, True, '1 1 1251 0 10001 0', None, None, 0, 1.25, 10, None, None))


@unittest.skipIf(LuaRuntime is None, 'requires Lupa Lua5.5')
class ProficiencyTest(unittest.TestCase):
    def test_a_hosts_writs_do_not_raise_this_players_rank(self):
        lua = LuaRuntime(unpack_returned_tuples=True)
        runtime_world.world(lua, loader=prototype, overrides={'world_share': SHARE})
        lua.execute(VISIT + 'runTicks()')
        got = lua.execute('''
          keys[0x81F1], keys[0x81F2] = nil, nil
          handlers.load('C:/saves/LEGCY_000', {schema=1, campaign='LEGCY_000', claimedRank=3})
          handlers.onMapJump(400)
          local own = handlers.save().claimedRank
          keys[0x81F1], keys[0x81F2] = true, true
          away(true)
          handlers.onMapJump(401) runTicks()
          local there = {R.active(), R.inCampaign(), R.effective(), handlers.save().claimedRank}
          away(true) handlers.onMapJump(302) runTicks() runTicks()
          keys[0x81F1], keys[0x81F2] = nil, nil
          away(false)
          return own, there[1], there[2], there[3], there[4], handlers.save().claimedRank, handlers.save().campaign, R.active(), R.inCampaign(),
                 R.effective()
        ''')
        self.assertEqual(got, (3, False, False, 0, 3, 3, 'LEGCY_000', True, True, 3))


class SkillTest(skills.SkillWorld):
    def run_visit(self, code):
        old = runtime_world.world
        def world(lua, **kw):
            kw['overrides'] = dict(kw['overrides'], world_share=SHARE)
            old(lua, **kw)
        runtime_world.world = world
        try:
            return self.run_lua(VISIT + 'runTicks()\n' + code)
        finally:
            runtime_world.world = old

    def test_the_skills_of_the_hosts_party_show_but_nothing_is_granted(self):
        got = self.run_visit(skills.RowTest.OWNED + '''
          hero(0, 4) sit()
          away(true)
          SPELLS[0xC000] = nil
          hero(0, 2) licences(0, 0x01, 0x80, 0x02) sit() sit()
          local shown, granted = bpack.section14[208].name, ADDED and #ADDED or 0
          away(false) sit()
          return shown, granted, #ADDED
        ''')
        self.assertEqual((got[1], got[2] > 0), (0, True))
        self.assertNotEqual(got[0], 0)
        self.assertEqual(got[0], self.run_visit("hero(0, 2) sit() return bpack.section14[208].name"))


    def test_class_skills_follow_the_host_and_come_back(self):
        got = self.run_visit('''
          hero(0, 4) sit()
          local function seen() sit() return S.mode() .. S.chosen('allies') .. (bpack.section14[208].bytes[0x24] == quickening(208)[0x24] and '-' or '+') end
          local own = bpack.section14[208].name
          local out = {seen()}
          away(true) told(5, 0) told(6, 0) out[2] = seen()
          told(5, 1) out[3] = seen()
          told(5, 0) away(false) out[4] = seen()
          return table.concat(out, ' '), S.settings.enabled, S.settings.allies, bpack.section14[208].name == own
        ''')
        self.assertEqual(got[1:], (1, 1, True))
        self.assertEqual(got[0], 'on1+ off0- on0+ on1+')


@unittest.skipIf(LuaRuntime is None, 'requires Lupa Lua5.5')
class ResistTest(unittest.TestCase):
    def test_status_resistance_follows_the_host_and_comes_back(self):
        lua = LuaRuntime(unpack_returned_tuples=True)
        setup = resist.SETUP
        resist.SETUP = f'sources["scripts/IvaliceLegacy/world_share.lua"] = [==[{SHARE}]==]\n' + setup
        try:
            resist.world(lua, settings={'enabled': 0})
        finally:
            resist.SETUP = setup
        lua.execute('function runTicks() local t = ticks ticks = {} for _, fn in ipairs(t) do fn() end end' + VISIT + 'runTicks()')
        lua.execute('''
          local function second(address)
            local boss = foe(address, 16500)
            land(boss, 15) clear(boss, 15) runTicks()
            land(boss, 15) return lit(boss, 15)
          end
          assert(S.mode() == 'off' and second(900), 'own choice')
          away(true) told(4, 1) runTicks()
          assert(S.mode() == 'live' and not second(901), 'as the host plays')
          told(4, 0) runTicks()
          assert(S.mode() == 'off' and second(902))
          told(4, 1) away(false) runTicks()
          assert(S.mode() == 'off' and second(901), 'own choice again')
          assert(#saved == 0 and S.settings.enabled == 0, 'nothing is saved')
        ''')


@unittest.skipIf(LuaRuntime is None, 'requires Lupa Lua5.5')
class SpoilsTest(unittest.TestCase):
    def test_a_hosts_loot_closes_no_reward_of_this_player(self):
        old = kings.sources
        kings.sources = lambda *a: dict(old(*a), world_share=SHARE)
        try:
            rt = kings.runtime()
        finally:
            kings.sources = old
        self.assertTrue(rt.eval('timers ~= nil and #timers > 0'), 'the stand-in keeps timers')
        rt.execute('function runTicks() local t = timers timers = {} for _, e in ipairs(t) do (type(e) == "table" and (e.fn or e[2]) or e)() end end')
        rt.execute(VISIT + 'runTicks()')
        foe, king = spoils.king_foe(rt, spoils.NEKHBET)
        kings.set_loot(rt, king['spoil'], owned=0, sold=0)
        rt.execute('away(true)')
        kings.set_loot(rt, king['spoil'], owned=1)
        rt.execute('L.spoils.observe(229)')
        kings.spawn(rt, foe)
        self.assertEqual(list(foe.unit.drops.values())[king['spoilSlot'] - 1], king['native'][king['spoilSlot']], "a guest's foe is left as it is")
        kings.set_loot(rt, king['spoil'], owned=0)
        rt.execute('away(false)')
        self.assertEqual(rt.eval("#saveHandlers['IvaliceLegacySpoils']().received"), 0)
        self.assertTrue(rt.eval('L.spoils.spoilOpen(%d)' % king['spoil']))


@unittest.skipIf(LuaRuntime is None, 'requires Lupa Lua5.5')
class AllyTest(unittest.TestCase):
    def test_a_guests_game_sends_no_allies(self):
        lua = LuaRuntime(unpack_returned_tuples=True)
        load = lua.eval('function(src, name) return assert(load(src, "@" .. name, "t", _ENV)) end')
        harness = allies.HARNESS.replace('P = module.create({', 'P = module.create({away = function() return AWAY end,')
        load(harness, 'harness')(load((allies.COOP / 'class_skills.lua').read_text(encoding='utf-8'), 'class_skills')())
        got = lua.execute('AWAY = true offer(2600, 1, 2) tick(4) local there = #SENT AWAY = false offer(2600, 1, 2) tick(2) return there, #SENT')
        self.assertEqual(got, (0, 1))


@unittest.skipIf(LuaRuntime is None, 'requires Lupa Lua5.5')
class SecondAccessoryTest(unittest.TestCase):
    def test_the_players_own_come_back(self):
        lua = LuaRuntime(unpack_returned_tuples=True)
        lua.globals().KEEP = (LUA / 'coop/visit_keep.lua').read_text(encoding='utf-8')
        got = lua.execute('''
          local U32, U64, FN, LATER, WORDS, SEEN = {}, {}, nil, {}, nil, {}
          for i = 0, 39 do U32[0x5000 + 4 * i] = 1000 + i end
          local V = load(KEEP, '@keep', 't', _ENV)().create({log = print, world = {watch = function(fn) FN = fn end, words = function() return WORDS end},
            after = function(ms, fn) LATER[#LATER + 1] = fn end, memory = {u32 = U32, u64 = U64, getSymbol = function(n) return n == 'sa_saveMem' and 0x5000 or 0 end}})
          V.share(2)
          WORDS = 0x9000
          LATER[1]()
          FN(true)
          SEEN[1] = U32[0x9010]
          U32[0x5000], U32[0x5000 + 156] = 7, 8
          FN(true) U32[0x9014] = 1 FN(false)
          SEEN[2] = U32[0x9010]
          local back = U32[0x5000] == 1000 and U32[0x5000 + 156] == 1039
          U32[0x5000] = 9 FN(false)
          local quiet = U32[0x5000]
          FN(true) U32[0x5000] = 5 U32[0x9014] = 0 FN(false)
          return back, quiet, U64[0x9008], SEEN[1], SEEN[2], #LATER, U32[0x5000], U32[0x9010]
        ''')
        self.assertEqual(got, (True, 9, 0x5000, 1, 0, 1, 5, 0), 'the slots of a loaded save stay')


if __name__ == '__main__':
    unittest.main()
