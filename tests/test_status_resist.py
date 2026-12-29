from pathlib import Path
import unittest

try:
    from lupa.lua55 import LuaRuntime
except ImportError:
    LuaRuntime = None

ROOT = Path(__file__).resolve().parents[1]
MODULES = ('proficiency', 'proficiency_runtime', 'clan_rank', 'hybrid_proficiency', 'status_resist')

SETUP = r'''
printed, handlers, ticks, saved = {}, {}, {}, {}
print = function(s) printed[#printed+1] = s end
local real_load = load
loadfile = function(p, mode, env)
  if p:match('functions/324%.lua$') then return real_load('return ORIGINAL324') end
  return sources[p] and real_load(sources[p], '@'..p, mode, env) or nil
end
local function zeros() return setmetatable({}, {__index=function() return 0 end}) end
memory = {u8=zeros(), u32=zeros(), u64=zeros(), readArray=function() return {} end, execute=function() return 0 end}
memory.u8[0x02064AD3] = 2
arg = {s32=0}
NOW = 1000000
event = {registerEventSync=function(name, fn) handlers[name] = fn return true end,
         registerEventAsync=function(name, fn) handlers[name] = fn return true end,
         registerLoadHandler=function(_, fn) handlers.load = fn return true end,
         registerSaveHandler=function() return true end,
         getClock=function() return NOW end, executeAfterMs=function(ms, fn) ticks[#ticks+1] = fn end}
config = {loadJson=function(p) return SETTINGS end, saveJson=function(p, t) saved[#saved+1] = {path=p, data=t} return true end}
spawnListeners = {}
package.loaded['scripts.InstancedFoes.Helper'] = {onSpawn=function(fn) spawnListeners[#spawnListeners+1] = fn end}
function flags(set)
  local f = zeros()
  for id, v in pairs(set or {}) do f[id] = v end
  return f
end
local function record() return {flags1={isNegative=1, isNotApplicableToFoes=0, isRefreshable=1}, absentStatusEffects=flags()} end
bpack = {section15=setmetatable({}, {__index=function() return record() end}), section14={}}

keeps, works = {}, {}
function foe(address, name, t)
  t = t or {}
  local k = {type=1, address=address, identifier=address, currentHp=1000, maxHp=1000,
             temporaryStatusEffects=flags(), permanentStatusEffects=flags(), permanentStatusEffectImmunities=flags(),
             statusEffectDurations=flags(), temporaryAugments=flags(), permanentAugments=flags()}
  keeps[address] = k
  works[address] = {address=address + 1, ardUnit={name=name}, ardClass={bestiaryIdentifier=t.bestiary or 0}}
  return k
end
hero = {type=0, address=100, identifier=1, currentHp=1000, temporaryStatusEffects=flags(),
        permanentStatusEffects=flags(), permanentStatusEffectImmunities=flags(), statusEffectDurations=flags(),
        temporaryAugments=flags(), permanentAugments=flags()}
keeps[100] = hero
FULL = 1000
helpers = {getBattleUnitWork=function(a) return a end,
           getStatusEffectDuration=function() return FULL end, getStatusEffectTickDuration=function() return 0 end,
           getStatusEffectsMatch=function() return false end, getRandomNumber=function() return 99 end,
           addStatusEffect=function(c, u, id, d)
             local k = keeps[u]; if k then k.temporaryStatusEffects[id] = 1; k.statusEffectDurations[id] = d end
           end,
           removeStatusEffect=function(u, id) local k = keeps[u]; if k then k.temporaryStatusEffects[id] = 0 end end,
           modifyHp=function() end, modifyMp=function() end}
classes = {getBattleUnitKeep=function(a) return keeps[a] end,
           getBattleUnitWork=function(a) return works[a] or {address=0} end}

function ORIGINAL324(formula, caster, target, functions, classes, helpers)
  for i = 0, 31 do
    if formula.target.addedStatusEffects[i] == 1 then
      local d = formula.target.statusEffectDurations[i]
      if d == -1 then d = helpers.getStatusEffectDuration(caster.address, i) end
      helpers.addStatusEffect(caster.address, target.address, i, d, 0)
    end
    if formula.target.removedStatusEffects[i] == 1 then helpers.removeStatusEffect(target.address, i) end
  end
end

function plus() return {statusEffects=flags(), addedStatusEffects=flags(), removedStatusEffects=flags(),
                        statusEffectDurations=setmetatable({}, {__index=function() return -1 end})} end
function formula() return {caster=plus(), target=plus(), action=1, identifier=2, skipState=0, outcomeType=0} end

R = real_load(sources['scripts/IvaliceLegacy/proficiency_runtime.lua'], '@runtime', 't', _ENV)()
assert(R.register())
S = R.Resist
commit = R.wrapCommit(ORIGINAL324)

-- A party ailment through the commit, as a spell, an on-hit rider or a Proficiency grant arrives there.
function land(target, id, caster, queued)
  local f = formula()
  f.target.addedStatusEffects[id] = 1
  if queued then f.target.statusEffectDurations[id] = queued end
  commit(f, caster or hero, target, {}, classes, helpers)
  return f
end
function clear(target, id) target.temporaryStatusEffects[id] = 0 end
-- Time passes as the 250 ms poll sees it.
function wait(seconds)
  local left = math.floor(seconds * 1000000)
  while left > 0 do
    local step = math.min(left, 250000)
    NOW = NOW + step; S.poll(); left = left - step
  end
end
function lit(target, id) return target.temporaryStatusEffects[id] == 1 end
function dur(target, id) return target.statusEffectDurations[id] end
function logged(text) for _, l in ipairs(printed) do if l:find(text, 1, true) then return true end end return false end
'''


def world(lua, without=(), settings=None):
    sources = {f'scripts/IvaliceLegacy/{n}.lua': (ROOT / f'prototypes/{n}.lua').read_text(encoding='utf-8')
               for n in MODULES if n not in without}
    sources['scripts/IvaliceLegacy/clan_rank.lua'] = 'return {MARKS_FN=0, read=function() return {rank=12} end}'
    sources['scripts/DynamicFoes/Foes.lua'] = 'return {[16500]="boss", [16501]="mark", [16502]="rare", [16600]="common"}'
    lua.globals().sources = lua.table_from(sources)
    lua.globals().SETTINGS = lua.table_from(settings) if settings else None
    lua.execute(SETUP)


@unittest.skipIf(LuaRuntime is None, 'requires Lupa Lua5.5')
class StatusResistTest(unittest.TestCase):
    def setUp(self):
        self.lua = LuaRuntime(unpack_returned_tuples=True)
        world(self.lua)

    def run_lua(self, code):
        return self.lua.execute(code)

    def test_steps_shorten_each_landing_down_to_a_quarter(self):
        r = self.run_lua('''
          local boss, out = foe(900, 16500), {}
          for i = 1, 5 do
            land(boss, 15)
            out[#out + 1] = dur(boss, 15)
            clear(boss, 15); wait(0.3); wait(31)
          end
          return table.concat(out, ',')
        ''')
        self.assertEqual(r, '1000,750,500,250,250')

    def test_every_timed_control_shortens_and_the_floor_is_at_least_one_tick(self):
        r = self.run_lua('''
          local out = {}
          for _, id in ipairs({3, 4, 5, 13, 14, 15, 27}) do
            local boss = foe(1000 + id, 16500)
            land(boss, id); clear(boss, id); wait(0.3); wait(31)
            land(boss, id); out[#out + 1] = dur(boss, id)
          end
          FULL = 2
          local tiny = foe(990, 16500)
          for i = 1, 4 do land(tiny, 13); clear(tiny, 13); wait(0.3); wait(31) end
          land(tiny, 13)
          out[#out + 1] = dur(tiny, 13)
          return table.concat(out, ',')
        ''')
        self.assertEqual(r, '750,750,750,750,750,750,750,1')

    def test_one_step_fades_per_full_minute_without_the_ailment(self):
        r = self.run_lua('''
          local boss = foe(900, 16501)
          for i = 1, 4 do land(boss, 15); clear(boss, 15); wait(0.3); wait(31) end
          wait(59)                         -- 90 s since it left: one step back
          land(boss, 15); local a = dur(boss, 15)
          clear(boss, 15); wait(0.3); wait(125)   -- two full minutes: two steps back
          land(boss, 15); local b = dur(boss, 15)
          return a, b
        ''')
        self.assertEqual(r, (500, 750))

    def test_window_follows_any_removal_and_never_blocks_a_first_landing(self):
        self.run_lua('''
          local boss = foe(900, 16502)
          land(boss, 15); assert(dur(boss, 15) == FULL, 'first landing is full')
          assert(lit(boss, 15))
          -- wears off
          clear(boss, 15); wait(0.3)
          land(boss, 15); assert(not lit(boss, 15), 'refused inside the window')
          assert(not R.mayAdd(boss, 15, flags(), helpers), 'Proficiency is told too')
          wait(29); land(boss, 15); assert(not lit(boss, 15), 'still refused at 29 s')
          wait(1.5); land(boss, 15); assert(lit(boss, 15), 'back after 30 s')
          assert(dur(boss, 15) == 750)
          -- cured by the party
          local f = formula(); f.target.removedStatusEffects[15] = 1
          commit(f, hero, boss, {}, classes, helpers)
          land(boss, 15); assert(not lit(boss, 15), 'a cure opens the window')
          -- other ailments and other foes are untouched
          land(boss, 13); assert(lit(boss, 13) and dur(boss, 13) == FULL)
          local other = foe(901, 16500)
          land(other, 15); assert(lit(other, 15) and dur(other, 15) == FULL)
          -- untimed ailments: the first lasts as long as it lasts; refused for 30 s after it leaves
          land(boss, 9); assert(lit(boss, 9) and dur(boss, 9) == FULL)
          clear(boss, 9); wait(0.3); land(boss, 9); assert(not lit(boss, 9))
          wait(31); land(boss, 9); assert(lit(boss, 9) and dur(boss, 9) == FULL, 'Silence is never shortened')
        ''')

    def test_phase_cleanse_starts_the_window_and_steps_carry_on(self):
        self.run_lua('''
          local boss = foe(900, 16500)
          land(boss, 3); land(boss, 15)
          local f = formula(); f.target.removedStatusEffects[3] = 1; f.target.removedStatusEffects[15] = 1
          commit(f, boss, boss, {}, classes, helpers)     -- the foe's own cleanse
          assert(not lit(boss, 3) and not lit(boss, 15))
          assert(logged('cleansed'))
          land(boss, 3); land(boss, 15)
          assert(not lit(boss, 3) and not lit(boss, 15), 'the new phase opens clean')
          wait(31)
          land(boss, 3); land(boss, 15)
          assert(dur(boss, 3) == 750 and dur(boss, 15) == 750, 'steps are not reset')
        ''')

    def test_refresh_while_on_is_not_a_landing_and_never_extends_it(self):
        self.run_lua('''
          local boss = foe(900, 16500)
          land(boss, 3); assert(dur(boss, 3) == 1000)
          boss.statusEffectDurations[3] = 600                 -- 400 ticks have passed
          land(boss, 3); assert(dur(boss, 3) == 600, 'no extension past the landing allowance')
          land(boss, 3, hero, 200); assert(dur(boss, 3) == 600, 'a shorter refresh never cuts it short')
          clear(boss, 3); wait(0.3); wait(31)
          land(boss, 3); assert(dur(boss, 3) == 750, 'the refreshes did not count')
          -- a landing shortened by its source may be topped up to its allowance
          clear(boss, 3); wait(0.3); wait(31)
          land(boss, 3, hero, 300); assert(dur(boss, 3) == 300)
          boss.statusEffectDurations[3] = 250
          land(boss, 3); assert(dur(boss, 3) == 450, 'allowance 500 minus the 50 that passed')
        ''')

    def test_scope_is_tough_foes_party_sources_and_controls(self):
        self.run_lua('''
          local imp = foe(800, 16600)
          for i = 1, 3 do land(imp, 15); clear(imp, 15); wait(0.3) end
          land(imp, 15); assert(lit(imp, 15) and dur(imp, 15) == FULL, 'commons unchanged')
          local unlisted = foe(801, 17000)
          land(unlisted, 15); clear(unlisted, 15); wait(0.3); land(unlisted, 15)
          assert(lit(unlisted, 15), 'unlisted foes unchanged')
          for _, name in ipairs({16399, 16859}) do               -- Vossler, King Bomb
            local b = foe(802 + name, name)
            land(b, 15); clear(b, 15); wait(0.3); land(b, 15); assert(not lit(b, 15), tostring(name))
          end
          local king = foe(805, 18000, {bestiary=300})
          land(king, 15); clear(king, 15); wait(0.3); land(king, 15); assert(not lit(king, 15), 'Bestiary King')
          local boss = foe(900, 16500)
          for _, id in ipairs({8, 10, 11, 12, 6, 17}) do        -- Poison, Sap, Oil, Reverse, Doom, Lure
            land(boss, id); assert(dur(boss, id) == FULL)
            clear(boss, id); wait(0.3); land(boss, id); assert(lit(boss, id), 'excluded ' .. id)
          end
          -- a foe's own Berserk is not a party landing
          land(boss, 27, boss); clear(boss, 27); wait(0.3)
          land(boss, 27); assert(lit(boss, 27) and dur(boss, 27) == FULL)
        ''')

    def test_status_spell_reads_immune_and_rider_stays_silent(self):
        self.run_lua('''
          local boss = foe(900, 16500)
          land(boss, 15); clear(boss, 15); wait(0.3)
          local function adds(id) return function(f) f.target.addedStatusEffects[id] = 1 end end
          local spell = R.wrap(181, adds(15))
          local f = formula()
          spell(f, hero, boss, {}, classes, helpers)
          assert(f.target.addedStatusEffects[15] == 0 and f.skipState == 1 and f.outcomeType == 10)
          local both = R.wrap(181, function(f) f.target.addedStatusEffects[15] = 1; f.target.addedStatusEffects[7] = 1 end)
          f = formula(); both(f, hero, boss, {}, classes, helpers)
          assert(f.target.addedStatusEffects[15] == 0 and f.target.addedStatusEffects[7] == 1 and f.skipState == 0)
          local rider = R.wrap(182, adds(15))
          f = formula(); rider(f, hero, boss, {}, classes, helpers)
          assert(f.target.addedStatusEffects[15] == 0 and f.skipState == 0 and f.outcomeType == 0)
        ''')

    def test_detonate_stop_and_contagion_go_through_the_same_rules(self):
        self.run_lua('''
          local boss = foe(900, 16500)
          -- Detonate's Stop is a Proficiency grant into the formula, committed by 324
          local f = formula()
          R.apply({targetAdd={[3]=1}}, f, hero, classes, helpers, boss)
          assert(f.target.addedStatusEffects[3] == 1)
          commit(f, hero, boss, {}, classes, helpers)
          assert(lit(boss, 3) and dur(boss, 3) == 1000)
          clear(boss, 3); wait(0.3)
          f = formula()
          R.apply({targetAdd={[3]=1}}, f, hero, classes, helpers, boss)
          assert(f.target.addedStatusEffects[3] == 0, 'refused in the window')
          wait(31)
          f = formula()
          R.apply({targetAdd={[3]=1}}, f, hero, classes, helpers, boss)
          commit(f, hero, boss, {}, classes, helpers)
          assert(dur(boss, 3) == 750, 'second Stop at three quarters')
          -- Contagion adds directly through the helper after R.mayAdd
          land(boss, 15); clear(boss, 15); wait(0.3)
          R.apply({others={{op='add', unit=900, id=15, scale=1}}}, formula(), hero, classes, helpers, boss)
          assert(not lit(boss, 15), 'the direct add is refused too')
        ''')

    def test_refreshes_after_a_top_up_still_run_out(self):
        r = self.run_lua('''
          local boss, out = foe(900, 16500), {}
          land(boss, 3, nil, 500)                           -- Detonate's half Stop
          out[#out + 1] = dur(boss, 3)
          for _, remaining in ipairs({400, 800, 700, 600}) do
            boss.statusEffectDurations[3] = remaining        -- 100 ticks pass before each recast
            land(boss, 3)
            out[#out + 1] = dur(boss, 3)
          end
          return table.concat(out, ',')
        ''')
        self.assertEqual(r, '500,900,800,700,600')

    def test_refresh_through_a_direct_add_rebases_too(self):
        r = self.run_lua('''
          local boss, out = foe(900, 16500), {}
          local slow = {others={{op='add', unit=900, id=15, scale=0.5}}}
          R.apply(slow, nil, hero, classes, helpers, boss); out[#out + 1] = dur(boss, 15)
          boss.statusEffectDurations[15] = 100
          land(boss, 15); out[#out + 1] = dur(boss, 15)
          boss.statusEffectDurations[15] = 500
          land(boss, 15); out[#out + 1] = dur(boss, 15)
          return table.concat(out, ',')
        ''')
        self.assertEqual(r, '500,600,500')

    def test_direct_adds_on_tough_foes_follow_the_steps_and_the_window(self):
        self.run_lua('''
          local boss = foe(900, 16500)
          local slow = {others={{op='add', unit=900, id=15, scale=1.5}}}   -- Detonate II-4's longer Slow
          R.apply(slow, nil, hero, classes, helpers, boss)
          assert(lit(boss, 15) and dur(boss, 15) == 1000, 'clamped to the first landing')
          clear(boss, 15); wait(0.3)
          R.apply(slow, nil, hero, classes, helpers, boss)
          assert(not lit(boss, 15), 'refused in the window')
          wait(31)
          R.apply(slow, nil, hero, classes, helpers, boss)
          assert(dur(boss, 15) == 750, 'the second landing counted the first')
          -- a hybrid reaction Stop on the foe that struck
          local mark = foe(901, 16501)
          local stop = {others={{op='add', unit=901, id=3, scale=0.5}}}
          R.apply(stop, nil, hero, classes, helpers)
          assert(lit(mark, 3) and dur(mark, 3) == 500, 'half Stop lands')
          clear(mark, 3); wait(0.3)
          R.apply(stop, nil, hero, classes, helpers)
          assert(not lit(mark, 3), 'reaction Stop refused in the window')
          wait(31)
          land(mark, 3); assert(dur(mark, 3) == 750, 'the reaction Stop was a landing')
          -- a regular foe keeps the native length
          local imp = foe(950, 16600)
          R.apply({others={{op='add', unit=950, id=15, scale=1.5}}}, nil, hero, classes, helpers)
          assert(dur(imp, 15) == 1500)
        ''')

    def test_observe_mode_logs_direct_adds_as_seen(self):
        self.run_lua('''
          S.set('observe', 1)
          local boss = foe(900, 16500)
          R.apply({others={{op='add', unit=900, id=15, scale=1.5}}}, nil, hero, classes, helpers, boss)
          assert(dur(boss, 15) == 1500, 'observe writes nothing')
          assert(logged('seen landing foe=16500 id=15 (slow) src=party1'))
          wait(0.3); assert(not logged('unseen landing'))
        ''')

    def test_a_recast_before_the_poll_sees_the_wear_off_is_refused(self):
        self.run_lua('''
          local boss = foe(900, 16500)
          land(boss, 3); clear(boss, 3)
          land(boss, 3); assert(not lit(boss, 3), 'commit')
          assert(logged('stop left foe 16500 (wore off)'))
          land(boss, 15); clear(boss, 15)
          local spell = R.wrap(181, function(f) f.target.addedStatusEffects[15] = 1 end)
          local f = formula(); spell(f, hero, boss, {}, classes, helpers)
          assert(f.target.addedStatusEffects[15] == 0 and f.outcomeType == 10, 'status spell')
          land(boss, 13); clear(boss, 13)
          R.apply({others={{op='add', unit=900, id=13, scale=1}}}, nil, hero, classes, helpers)
          assert(not lit(boss, 13), 'direct add')
        ''')

    def test_classification_is_cached_per_address_and_name(self):
        r = self.run_lua('''
          local reads = 0
          local boss = foe(900, 16700)
          works[900].ardClass = setmetatable({}, {__index=function() reads = reads + 1 return 300 end})
          for _ = 1, 5 do land(boss, 15); clear(boss, 15); wait(0.3) end
          local first = reads
          works[900].ardUnit.name = 16701                     -- another foe at the same keep
          land(boss, 15)
          return first, reads
        ''')
        self.assertEqual(tuple(r), (1, 2))

    def test_spawn_waits_for_the_keep_pointer(self):
        self.run_lua('''
          local b = foe(904, 16500)
          land(b, 15); clear(b, 15); wait(0.3)
          spawnListeners[1]({buw=0x6000})                     -- keep not written yet
          land(b, 15); assert(not lit(b, 15), 'still the old foe')
          memory.u64[0x6000 + 0x698] = 904
          wait(0.3)
          land(b, 15); assert(lit(b, 15) and dur(b, 15) == FULL, 'forgotten once the keep is set')
          spawnListeners[1]({buw='bad'})
        ''')

    def test_the_module_registers_no_page_and_publishes_itself(self):
        self.run_lua('''
          local added = 0
          modmenu = {addTable=function() added = added + 1 return true end}
          S.tick()
          assert(added == 0, 'its switches live on the Foes and Co-op pages')
          assert(S.page == nil)
        ''')

    def test_map_load_new_game_and_spawn_forget_everything(self):
        self.run_lua('''
          local function primed(address)
            local b = foe(address, 16500)
            land(b, 15); clear(b, 15); wait(0.3)
            return b
          end
          local b = primed(900); handlers.onMapJump(12)
          land(b, 15); assert(lit(b, 15) and dur(b, 15) == FULL, 'map jump')
          b = primed(901); handlers.onSaveLoad()
          land(b, 15); assert(lit(b, 15) and dur(b, 15) == FULL, 'save load')
          b = primed(902); handlers.onNewGameStart()
          land(b, 15); assert(lit(b, 15) and dur(b, 15) == FULL, 'new game')
          b = primed(903)
          memory.u64[0x5000 + 0x698] = 903
          spawnListeners[1]({buw=0x5000})
          land(b, 15); assert(lit(b, 15) and dur(b, 15) == FULL, 'spawn at that keep')
          b = primed(904)
          works[904].ardUnit.name = 16501                    -- another foe now holds the keep
          land(b, 15); assert(lit(b, 15) and dur(b, 15) == FULL, 'new name at the keep')
          b = primed(905)
          b.temporaryStatusEffects[0] = 1; wait(0.3); b.temporaryStatusEffects[0] = 0
          land(b, 15); assert(lit(b, 15) and dur(b, 15) == FULL, 'KO drops the foe')
        ''')

    def test_game_clock_stops_while_paused_and_falls_back_to_wall_time(self):
        self.run_lua('''
          local boss = foe(900, 16500)
          land(boss, 15); clear(boss, 15); wait(0.3)
          memory.u32[0x01FD46D4] = 1                       -- Wait: the battle menu holds reason 0
          wait(60)
          land(boss, 15); assert(not lit(boss, 15), 'a paused minute does not count')
          memory.u32[0x01FD46D4] = 0
          memory.u64[0x0209AD28] = 0x140000000              -- the pause screen
          wait(60); land(boss, 15); assert(not lit(boss, 15))
          memory.u64[0x0209AD28] = 0
          memory.u8[0x02064AD3] = 4
          wait(60); land(boss, 15); assert(not lit(boss, 15), 'not in play')
          memory.u8[0x02064AD3] = 2
          wait(31); land(boss, 15); assert(lit(boss, 15), 'running time counts')
          clear(boss, 15); wait(0.3)
          memory.u32 = setmetatable({}, {__index=function() error('unreadable') end})
          wait(31); land(boss, 15); assert(lit(boss, 15), 'wall time when the pause state is unreadable')
          assert(logged('pause state unreadable'))
        ''')

    def test_clock_reads_only_the_wait_reason_and_garbage_counts_wall_time(self):
        self.run_lua('''
          local boss = foe(900, 16500)
          land(boss, 15); clear(boss, 15); wait(0.3)
          memory.u32[0x01FD46D4] = 0x800                   -- an event reason: battle time still runs
          wait(31); land(boss, 15); assert(lit(boss, 15), 'other reasons do not stop the clock')
          assert(not logged('pause state unreadable'))
          clear(boss, 15); wait(0.3)
          memory.u32[0x01FD46D4] = 0
          memory.u8[0x02064AD3] = 200                      -- not a game mode: another exe
          wait(31); land(boss, 15); assert(lit(boss, 15), 'garbage reads count wall time')
          assert(logged('pause state unreadable'))
        ''')

    def test_formulas_resolving_move_a_held_clock_and_one_step_is_capped(self):
        self.run_lua('''
          local boss = foe(900, 16500)
          land(boss, 15); clear(boss, 15); wait(0.3)
          memory.u32[0x01FD46D4] = 1                       -- read as paused, yet the battle resolves hits
          for _ = 1, 124 do NOW = NOW + 250000; S.refuses(900, 15) end
          land(boss, 15); assert(lit(boss, 15), 'formulas resolving count as battle time')
          clear(boss, 15); wait(0.3)
          memory.u32[0x01FD46D4] = 0
          NOW = NOW + 60000000                             -- one late step after a long gap
          land(boss, 15); assert(not lit(boss, 15), 'one step adds at most a second')
        ''')

    def test_errors_and_the_switch_leave_statuses_native(self):
        self.run_lua('''
          local boss = foe(900, 16500)
          land(boss, 15); clear(boss, 15); wait(0.3)
          S.set('enabled', 0)
          land(boss, 15); assert(lit(boss, 15) and dur(boss, 15) == FULL, 'Off is native')
          assert(saved[#saved].data.enabled == 0 and saved[#saved].path:find('status_resist.json'))
          S.set('enabled', 1)
          clear(boss, 15); land(boss, 15); assert(lit(boss, 15), 'switching back starts fresh')
          classes.getBattleUnitWork = function() error('broken work') end
          clear(boss, 15); wait(0.3)
          land(boss, 15); assert(lit(boss, 15) and dur(boss, 15) == FULL)
          assert(S.broken and logged('off after an error'))
          land(boss, 15); assert(lit(boss, 15))
        ''')

    def test_observe_mode_writes_nothing_and_logs_landings(self):
        self.run_lua('''
          S.set('observe', 1)
          local boss = foe(900, 16500)
          land(boss, 15); assert(logged('seen landing foe=16500 id=15 (slow) src=party1'))
          clear(boss, 15); wait(0.3)
          land(boss, 15); assert(lit(boss, 15) and dur(boss, 15) == FULL, 'nothing refused or shortened')
          wait(0.3)
          boss.temporaryStatusEffects[13] = 1                -- appears without a commit
          wait(0.3)
          assert(logged('unseen landing foe=16500 id=13 (disable)'))
          assert(not logged('unseen landing foe=16500 id=15'))
          S.set('clockLog', 1)
          wait(0.3); wait(5); wait(6)
          assert(logged('clock: wall +'))
        ''')

    def test_settings_are_read_and_only_the_switch_is_saved(self):
        lua = LuaRuntime(unpack_returned_tuples=True)
        world(lua, settings={'enabled': 0, 'observe': 1, 'clockLog': 7})
        r = lua.execute('''
          local enabled, observe, clockLog = S.settings.enabled, S.settings.observe, S.settings.clockLog
          S.set('observe', 1)
          local data = saved[#saved].data
          return enabled, observe, clockLog, data.enabled, data.observe, data.clockLog
        ''')
        self.assertEqual(r, (0, 0, 0, 0, None, None))

    def test_missing_module_leaves_the_commit_native(self):
        lua = LuaRuntime(unpack_returned_tuples=True)
        world(lua, without=('status_resist',))
        lua.execute('''
          assert(R.Resist == nil)
          local boss = foe(900, 16500)
          land(boss, 15); clear(boss, 15); land(boss, 15)
          assert(lit(boss, 15) and dur(boss, 15) == FULL)
        ''')

    def test_adapter_loads_the_shared_runtime_and_runs_the_original(self):
        self.lua.globals().ADAPTER = (ROOT / 'prototypes/forge_resist_324.lua').read_text(encoding='utf-8')
        r = self.run_lua('''
          rawset(_G, 'IvaliceLegacyProficiency', R)
          return load(ADAPTER)()
        ''')
        self.lua.globals().f324 = r
        self.run_lua('''
          local boss = foe(900, 16500)
          local f = formula(); f.target.addedStatusEffects[15] = 1
          f324(f, hero, boss, {}, classes, helpers)
          assert(lit(boss, 15))
          clear(boss, 15); wait(0.3)
          f = formula(); f.target.addedStatusEffects[15] = 1
          f324(f, hero, boss, {}, classes, helpers)
          assert(not lit(boss, 15))
        ''')

    def test_new_files_use_lf(self):
        for rel in ('prototypes/status_resist.lua', 'prototypes/forge_resist_324.lua', 'tests/test_status_resist.py'):
            self.assertNotIn(b'\r\n', (ROOT / rel).read_bytes(), rel)


if __name__ == '__main__':
    unittest.main()
