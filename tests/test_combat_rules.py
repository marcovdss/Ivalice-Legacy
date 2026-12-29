from pathlib import Path
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parent))
import runtime_world  # noqa: E402
from test_accessory_effects import EXTRA, prototype  # noqa: E402

try:
    from lupa.lua55 import LuaRuntime
except ImportError:  # pragma: no cover
    LuaRuntime = None

COMMON = r'''
bpack.section14[1] = {category=1, mpOrMistCost=24, elements=flags()}    -- a healing spell
Family = load(FAMILY, '@family', 't', _ENV)()
rawset(_G, 'IvaliceLegacyFamily', Family)
rawset(_G, 'IvaliceLegacyProficiency', R)
function names(list, unit)
  local out = {}
  for _, a in ipairs(list) do
    for name, id in pairs(STATUS) do if id == a.id and (not unit or a.unit == unit) then out[#out + 1] = name end end
  end
  table.sort(out)
  return table.concat(out, ',')
end
function heal(caster, target, amount)
  local f = F({action=1, initial=target.address, target={addedHp=amount}})
  R.hook222(f, caster, target)
  hook(110, f, caster, target)
  return f
end
function lineJobs(name)
  for a = 0, 11 do for b = a + 1, 11 do
    local id = R.lineOf(a, b)
    if id and H.LINES[id - H.FIRST_ID + 1].line == name then return a, b end
  end end
end
'''


class CombatRules(unittest.TestCase):
    OVERRIDES = ('accessory_effects',)

    def run_lua(self, code, rank=12):
        lua = LuaRuntime(unpack_returned_tuples=True)
        lua.globals().FAMILY = prototype('family_identities')
        runtime_world.world(lua, rank=rank, loader=prototype, overrides={n: prototype(n) for n in self.OVERRIDES})
        lua.execute(EXTRA)
        lua.execute(COMMON)
        return lua.execute(code)


@unittest.skipIf(LuaRuntime is None, 'requires Lupa Lua5.5')
class BubbleTest(CombatRules):
    def test_a_heal_inside_the_doubled_bar_does_not_overflow(self):
        inside, inside_mp, past, past_mp = self.run_lua('''
          PARTY_IDS = {0, 1}
          local mage = party(0, {job1=0, mp=20})
          local ally = party(1, {job1=4, maxHp=1000, hp=1500, status={bubble=true}})
          heal(mage, ally, 300)
          local a, m = names(LOG.added), mpGain()
          reset(); ally.currentHp = 1900
          heal(mage, ally, 300)
          return a, m, names(LOG.added), mpGain()
        ''')
        self.assertEqual((inside, inside_mp), ('', 0))
        self.assertIn('regen', past)
        self.assertEqual(past_mp, 10, '5% of the 200 HP past the doubled maximum')

    def test_a_permanent_bubble_counts_too_and_disease_does_not_change_the_maximum(self):
        self.assertEqual(self.run_lua('''
          local belt = party(1, {maxHp=1000, hp=1500})
          belt.permanentStatusEffects = flags({bubble=true})
          local sick = party(2, {maxHp=1000, hp=400, status={disease=true}})
          return R.maxHp(belt), R.hpPct(belt), R.maxHp(sick), R.hpPct(sick)
        '''), (2000, 75, 1000, 40))

    def test_mistflow_ring_spills_only_what_passes_the_doubled_bar(self):
        inside, past = self.run_lua('''
          PARTY_IDS = {0, 1, 2}
          local mage = party(0, {job1=9})
          local ally = wear(party(1, {job1=9, maxHp=1000, hp=1500, status={bubble=true}}), R.Accessory.ID.mistflow)
          party(2, {job1=9, maxHp=1000, hp=300})
          heal(mage, ally, 300)
          local n = #LOG.hp
          ally.currentHp = 1950
          heal(mage, ally, 300)
          return n, #LOG.hp
        ''')
        self.assertEqual((inside, past), (0, 1))

    def test_a_bubbled_ally_at_half_is_hurt(self):
        self.assertEqual(self.run_lua('''
          PARTY_IDS = {0, 1}
          local mystic = party(0, {job1=5})
          party(1, {job1=0, maxHp=1000, hp=1000, status={bubble=true}})
          local p = R.party(classes, helpers)[2]
          return p.hpPct, p.maxHp, R.base(mystic, flags(), classes, helpers).casterHpPct
        '''), (50, 2000, 100))

    def test_critical_hp_is_a_quarter_of_the_doubled_bar(self):
        early, crossed = self.run_lua('''
          PARTY_IDS = {0, 1}
          party(0, {job1=4})
          local ally = party(1, {job1=9, maxHp=1000, hp=900, status={bubble=true}})
          local foe = unit({type=1, address=900, id=9})
          hook(165, F({initial=ally.address, target={removedHp=350}}), foe, ally)
          local a = names(LOG.added)
          reset()
          hook(165, F({initial=ally.address, target={removedHp=450}}), foe, ally)
          return a, names(LOG.added)
        ''')
        self.assertEqual(early, '')
        self.assertIn('lure', crossed)

    def test_the_accessory_critical_test_reads_the_doubled_bar(self):
        self.assertEqual(self.run_lua('''
          PARTY_IDS = {0}
          local m = wear(party(0, {job1=9, maxHp=1000, hp=900, status={bubble=true}}), R.Accessory.ID.shinobi)
          hook(165, F({initial=m.address, target={removedHp=450}}), unit({type=1, address=900, id=9}), m)
          return names(LOG.added)
        '''), 'invisible')


@unittest.skipIf(LuaRuntime is None, 'requires Lupa Lua5.5')
class CriticalTest(CombatRules):
    def test_a_lethal_hit_is_not_a_drop_to_critical(self):
        lethal, exact, alive = self.run_lua('''
          PARTY_IDS = {0, 1}
          party(0, {job1=4})
          local ally = party(1, {job1=9, maxHp=1000, hp=400})
          local foe = unit({type=1, address=900, id=9})
          local function struck(amount)
            reset()
            hook(165, F({initial=ally.address, target={removedHp=amount}}), foe, ally)
            return names(LOG.added)
          end
          return struck(900), struck(400), struck(399)
        ''')
        self.assertEqual((lethal, exact), ('', ''))
        self.assertEqual(alive, 'bravery,lure,protect')

    def test_the_struck_member_hears_no_drop_when_the_hit_kills(self):
        lethal, alive = self.run_lua('''
          local seen
          local decide = P.decide
          P.decide = function(ev, s, l) if ev == 'struck' then seen = s.dropCritical end return decide(ev, s, l) end
          local a, b
          for x = 0, 11 do for y = x + 1, 11 do if R.listens(R.lineOf(x, y), 'struck') then a, b = x, y end end end
          PARTY_IDS = {0}
          local m = party(0, {job1=a, job2=b, maxHp=1000, hp=400})
          local foe = unit({type=1, address=900, id=9})
          hook(165, F({initial=m.address, target={removedHp=900}}), foe, m)
          local first = seen
          hook(165, F({initial=m.address, target={removedHp=200}}), foe, m)
          return first, seen
        ''')
        self.assertEqual((lethal, alive), (False, True))


FISTS = r'''
for i, name in ipairs(Family.CATEGORY_NAMES) do if name == 'unarmed' then bpack.section13[9] = {category=i - 1, chargeTime=30} end end
assert(Family.register() == true)
local wrapped = Family.wrap165(R.wrap(165, function() end))
function punch(caster, foe, damage)
  NOW = NOW + 1000000
  local f = F({action=150, initial=foe.address, target={removedHp=damage, identifier=9, work=works[foe.address]}})
  wrapped(f, caster, foe, nil, classes, helpers)
  return f
end
'''


@unittest.skipIf(LuaRuntime is None, 'requires Lupa Lua5.5')
class KillTest(CombatRules):
    def test_a_blow_only_the_fist_streak_makes_lethal_is_a_kill(self):
        plain, streak, dealt = self.run_lua(FISTS + '''
          PARTY_IDS = {0}
          local a, b = lineJobs('Crusade')
          local monk = party(0, {job1=a, job2=b, weapon=0x1009, mp=20, maxMp=200})
          local foe = unit({type=1, address=900, id=9, hp=9000, maxHp=9000})
          punch(monk, foe, 100); punch(monk, foe, 100)
          local before = mpGain()
          foe.currentHp = 110
          local f = punch(monk, foe, 100)
          return before, mpGain(), f.target.removedHp
        ''')
        self.assertEqual(plain, 0)
        self.assertGreaterEqual(dealt, 110)
        self.assertEqual(streak, 10, 'the kill stage pays its 5% of max MP, and once')

    def test_reading_the_streak_does_not_move_it(self):
        self.assertEqual(self.run_lua(FISTS + '''
          PARTY_IDS = {0}
          local monk = party(0, {job1=4, weapon=0x1009})
          local foe = unit({type=1, address=900, id=9, hp=9000, maxHp=9000})
          local out = {}
          for i = 1, 4 do
            NOW = NOW + 1000000
            local f = F({action=150, target={removedHp=1000}})
            local read = Family.cadenceScale(f, monk, foe)
            assert(read == Family.cadenceScale(f, monk, foe))
            local steps = Family.cadenceStep(monk, foe, {clock=function() return NOW end}).steps
            out[i] = math.floor(1000 * read) == math.floor(1000 * (1 + steps * Family.CADENCE_STEP))
          end
          return table.unpack(out)
        '''), (True, True, True, True))

    MAGE = '''
      PARTY_IDS = {0, 1}
      local a, b = lineJobs('Ignite')
      local mage = party(0, {job1=a, job2=b, mp=20, maxMp=200})
      local foe = unit({type=1, address=900, id=9, hp=1100, maxHp=9000})
      unit({type=1, address=901, id=10, hp=9000, maxHp=9000})
    '''

    def test_a_spell_only_the_nishijin_belt_makes_lethal_is_a_kill(self):
        bare, belt, dealt = self.run_lua(self.MAGE + '''
          local ally = party(1, {job1=4, weapon=0x1007})
          hit(ally, foe)                       -- the ally's Fire
          reset(); spell(mage, foe, 60, 1000)
          local bare = mpGain()
          reset(); NOW = NOW + 1000000
          hit(ally, foe); reset()
          wear(mage, R.Accessory.ID.nishijin)
          local f = spell(mage, foe, 60, 1000)
          return bare, mpGain(), f.target.removedHp
        ''')
        self.assertEqual((bare, belt, dealt), (0, 5, 1200))

    def test_the_armed_spellcatcher_boost_counts_and_is_spent_once(self):
        paid, dealt, after = self.run_lua(self.MAGE + '''
          party(1, {job1=4})
          wear(mage, R.Accessory.ID.rubicante)
          local s = R.accessoryBase(mage, flags(), classes, helpers)
          s.now = NOW
          R.Accessory.reflected(s)
          local f = spell(mage, foe, 60, 1000)
          local paid = mpGain()
          NOW = NOW + 1000000
          local g = spell(mage, foe, 60, 1000)
          return paid, f.target.removedHp, g.target.removedHp
        ''')
        self.assertEqual((paid, dealt, after), (5, 1250, 1000))

    def test_a_black_mage_payoff_that_kills_decides_the_cast_once(self):
        """The payoff's own 15% turns the third spell into a kill; its refund and chain step still happen once."""
        refunds, chain, dealt = self.run_lua('''
          PARTY_IDS = {0}
          local mage = party(0, {job1=P.JOB.blackMage, mp=20, maxMp=200})
          local foe = unit({type=1, address=900, id=9, hp=9000, maxHp=9000})
          spell(mage, foe, 60, 100); NOW = NOW + 1000000
          spell(mage, foe, 60, 100); NOW = NOW + 1000000
          foe.currentHp = 1100
          local out, dealt = {}, nil
          for i = 3, 6 do
            reset()
            local f = spell(mage, foe, 60, 1000)
            NOW = NOW + 1000000
            if i == 3 then dealt = f.target.removedHp; foe.currentHp = 9000 end
            out[#out + 1] = #LOG.mp
          end
          return out[1], table.concat(out, ',', 2), dealt
        ''')
        self.assertEqual((refunds, chain, dealt), (1, '0,0,1', 1150))

    def test_a_blow_lethal_by_itself_pays_the_kill_once(self):
        self.assertEqual(self.run_lua(FISTS + '''
          PARTY_IDS = {0}
          local a, b = lineJobs('Crusade')
          local monk = party(0, {job1=a, job2=b, weapon=0x1009, mp=20, maxMp=200})
          local foe = unit({type=1, address=900, id=9, hp=100, maxHp=9000})
          punch(monk, foe, 500)
          return mpGain()
        '''), 10)


@unittest.skipIf(LuaRuntime is None, 'requires Lupa Lua5.5')
class FoeMarkTest(CombatRules):
    SETUP = '''
      PARTY_IDS = {0, 1}
      local a, b
      for i, line in ipairs(H.LINES) do
        local st = line[1]
        if st[1] == 'hit' and st[2] and #st[2] == 1 and st[2][1] == 'firstHit' then
          for x = 0, 11 do for y = x + 1, 11 do if R.lineOf(x, y) == H.FIRST_ID + i - 1 then a, b = x, y end end end
          break
        end
      end
      local first = party(0, {job1=a, job2=b, weapon=0x1008})
      local other = party(1, {job1=4, weapon=0x1008})
      local function spawn(address, maxHp) return unit({type=1, address=address or 900, id=9, hp=maxHp or 9000, maxHp=maxHp or 9000}) end
      local function marks(foe)          -- does this hit count as the member's first on the foe?
        NOW = NOW + 1000000
        local was = P.decide
        local seen
        P.decide = function(ev, s, l) local r = was(ev, s, l) if ev == 'hit' and s.self == first.address then seen = r ~= nil end return r end
        hit(first, foe)
        P.decide = was
        return seen
      end
    '''

    def test_another_members_kill_ends_your_first_hit_mark(self):
        self.assertEqual(self.run_lua(self.SETUP + '''
          local foe = spawn()
          local one, two = marks(foe), marks(foe)
          hit(other, foe, {damage=9000})
          return one, two, marks(spawn())
        '''), (True, False, True))

    def test_a_foe_that_died_out_of_sight_loses_its_marks_when_its_identifier_returns(self):
        body, address, size = self.run_lua(self.SETUP + '''
          local foe = spawn(); marks(foe)
          foe.currentHp = 0
          hit(other, unit({type=1, address=950, id=12, hp=9000, maxHp=9000}))   -- the corpse is seen while others fight
          local body = marks(spawn())
          local address = marks(spawn(901))
          return body, address, marks(spawn(901, 5000))
        ''')
        self.assertEqual((body, address, size), (True, True, True))

    def test_a_living_foe_keeps_its_mark(self):
        self.assertEqual(self.run_lua(self.SETUP + '''
          local foe = spawn(); marks(foe)
          hit(other, foe, {damage=8000}); foe.currentHp = 1000
          return marks(foe)
        '''), False)

    def test_a_gunner_kill_still_carries_its_count(self):
        """Suppression III at its top level: the next target takes over the count, whatever identifier it has."""
        reused, other = self.run_lua('''
          PARTY_IDS = {0}
          local gun = party(0, {job1=P.JOB.gunner, weapon=0x1008})
          local was = P.rules[P.JOB.gunner].hit
          local slot
          P.rules[P.JOB.gunner].hit = function(s, a, help) was(s, a, help); slot = help.slot(s.actorId) end
          local function go(id)
            P.reset()
            local function shoot(foe, id, damage)
              NOW = NOW + 1000000
              hook(165, F({initial=foe.address, target={removedHp=damage, identifier=id, work=works[foe.address]}}), gun, foe)
            end
            local foe = unit({type=1, address=900, hp=9000, maxHp=9000})
            shoot(foe, 9, 100); shoot(foe, 9, 9000)
            shoot(unit({type=1, address=900, hp=9000, maxHp=9000}), id, 100)
            return slot.count
          end
          return go(9), go(10)
        ''')
        self.assertEqual((reused, other), (2, 2))


@unittest.skipIf(LuaRuntime is None, 'requires Lupa Lua5.5')
class PlayClockTest(CombatRules):
    """Windows given in seconds count seconds of play: the pause and Wait menus do not use them up."""
    OVERRIDES = ('accessory_effects', 'status_resist')
    SETUP = FISTS + '''
      local S = R.Resist
      memory.u8[S.GAME_MODE], memory.u64[S.PAUSE_A], memory.u64[S.PAUSE_B] = 2, 0, 0
      function pause(on) memory.u64[S.PAUSE_A] = on and 0x20000 or 0 end
      function wait(seconds)
        for _ = 1, seconds * 4 do NOW = NOW + 250000; runTicks() end
      end
      function paused(seconds) pause(true); wait(seconds); pause(false) end
      function off() S.settings.enabled = 0; S.settings.observe = 0; assert(S.mode() == 'off') end
      function on() S.settings.enabled = 1; assert(S.mode() ~= 'off') end
      function elapsed(fn) local t = R.playClock(); fn(); return (R.playClock() - t) / 1000000 end
      runTicks()
    '''

    def test_the_clock_stops_in_a_pause_with_status_resistance_on_or_off(self):
        got = self.run_lua(self.SETUP + '''
          local out = {}
          for _, set in ipairs({on, off}) do
            set(); wait(1)
            out[#out + 1] = elapsed(function() wait(12) end)
            out[#out + 1] = elapsed(function() paused(60) end)
          end
          return table.unpack(out)
        ''')
        for value, expected in zip(got, (12, 0, 12, 0)):
            self.assertAlmostEqual(value, expected, delta=0.5)

    def test_the_wait_menu_stops_it_too(self):
        self.assertLessEqual(self.run_lua(self.SETUP + '''
          on(); wait(1)
          return elapsed(function() memory.u32[S.REASONS_HELD] = S.WAIT_BIT; wait(30) end)
        '''), 0.5)

    def test_the_freeze_of_a_skill_stops_it(self):
        self.assertLessEqual(self.run_lua(self.SETUP + '''
          on(); wait(1)
          return elapsed(function() memory.u32[S.REASONS_HELD] = S.FREEZE_BIT; wait(30) end)
        '''), 0.5)

    def check(self, body):
        for mode in ('on', 'off'):
            with self.subTest(status_resistance=mode):
                held, ended = self.run_lua(self.SETUP + f'{mode}() wait(1)\n' + body)
                self.assertTrue(held, 'a minute in the menu does not end it')
                self.assertFalse(ended, 'its seconds of play do')

    def test_broken(self):
        self.check('''
          local foe = unit({type=1, address=900, id=9, hp=9000, maxHp=9000})
          Family.noteBroken(foe, Family.deps().clock(), 5)
          wait(4); paused(60)
          local held = R.isBroken(foe, R.playClock()) and Family.isBroken(foe, Family.deps().clock())
          wait(8)
          return held, R.isBroken(foe, R.playClock())
        ''')

    def test_cadence(self):
        self.check('''
          PARTY_IDS = {0}
          local monk = party(0, {job1=4, weapon=0x1009})
          local foe = unit({type=1, address=900, id=9, hp=9000, maxHp=9000})
          punch(monk, foe, 100); punch(monk, foe, 100)
          wait(4); paused(60)
          local held = punch(monk, foe, 100).target.removedHp > 100
          wait(12)
          return held, punch(monk, foe, 100).target.removedHp > 100
        ''')

    def test_a_combo_is_still_told_by_the_time_between_its_hits(self):
        self.assertEqual(self.run_lua(self.SETUP + '''
          on(); wait(1)
          local monk = party(0, {job1=4, weapon=0x1009})
          local foe = unit({type=1, address=900, id=9, hp=9000, maxHp=9000})
          local d = Family.deps()
          local a = Family.cadenceStep(monk, foe, d).fresh
          NOW = NOW + 200000
          local b = Family.cadenceStep(monk, foe, d).fresh
          pause(true); wait(2); pause(false)
          return a, b, Family.cadenceStep(monk, foe, d).fresh
        '''), (True, False, True))

    def test_hermes_fight_gap(self):
        self.check('''
          PARTY_IDS = {0}
          local m = party(0, {job1=4, weapon=0x1008})
          local foe = unit({type=1, address=900, id=9, hp=9000, maxHp=9000})
          hit(m, foe); local fight = R.Accessory.fight()
          wait(4); paused(60); hit(m, foe)
          local held = R.Accessory.fight() == fight
          wait(32); hit(m, foe)
          return held, R.Accessory.fight() == fight
        ''')

    def test_spotter_and_burst(self):
        self.check('''
          PARTY_IDS = {0, 1}
          local m, ally = wear(party(0, {weapon=0x1008}), R.Accessory.ID.cameo), party(1, {weapon=0x1008})
          local foe = unit({type=1, address=900, hp=9000, maxHp=9000})
          local x = F(); x.identifier = 20
          hit(m, foe, {critical=true}); wait(2); paused(60)
          local held = R.spotter34(x, ally, foe, classes, helpers)
          wait(1); hit(m, foe, {critical=true}); wait(8)
          return held, R.spotter34(x, ally, foe, classes, helpers)
        ''')
        self.check('''
          PARTY_IDS = {0, 1}
          local mage, ally = wear(party(0, {}), R.Accessory.ID.nishijin), party(1, {weapon=0x1007})
          local foe = unit({type=1, address=900, hp=90000, maxHp=90000})
          hit(ally, foe); wait(2); paused(60)
          local held = spell(mage, foe, 60).target.removedHp == 1200
          wait(1); hit(ally, foe); wait(7)
          return held, spell(mage, foe, 60).target.removedHp == 1200
        ''')

    def test_the_hud_counts_broken_down_in_play_and_its_tags_in_real_time(self):
        before, after, tags, stale = self.run_lua(self.SETUP + '''
          on(); wait(1)
          local foe = unit({type=1, address=900000, id=9, hp=9000, maxHp=9000})
          Family.noteBroken(foe, Family.deps().clock(), 5)
          Family.noteProc('SUNDER', 1008, NOW)
          local function view() return Family.hudStates(R.playClock(), 1000, NOW) end
          wait(2)
          local a, tags = view().foes[1].broken_s, #view().procs
          paused(60)
          return a, view().foes[1].broken_s, tags, #view().procs
        ''')
        self.assertEqual((before, tags, stale), (after, 1, 0))
        self.assertEqual(before, 8)


@unittest.skipIf(LuaRuntime is None, 'requires Lupa Lua5.5')
class TimerTest(CombatRules):
    """One read that raises inside a timer must not end the feature for the session."""
    # runTicks as the game runs it: a callback that raised is gone
    CHARGE = '''
      party(0, {charge=100, required=1000})
      party(1, {charge=100, required=1000})
      local a, b = works[1008], works[1008 + 0x1C8]
      local broken = true
      local real = classes.getBattleUnitWork
      classes.getBattleUnitWork = function(x) if broken and x == 1008 then error('unreadable') end return real(x) end
      broken = false; module.armCharge(1008, 0.2, classes, helpers); module.armCharge(1008 + 0x1C8, 0.2, classes, helpers)
      broken = true
      a.currentChargeTime, b.currentChargeTime = 50, 50
      runTicks()
      local other = b.currentChargeTime
      broken = false; runTicks()
      local same = a.currentChargeTime
      module.armCharge(1008, 0.2, classes, helpers)
      a.currentChargeTime = 40; runTicks()
      return other, same, a.currentChargeTime
    '''

    def test_the_next_action_charge_survives_a_failed_read(self):
        for module in ('R', 'Family'):
            with self.subTest(module=module):
                self.assertEqual(self.run_lua(f'local module = {module}' + self.CHARGE), (250, 250, 240))

    def test_the_gear_text_timer_survives_a_failed_read(self):
        self.assertEqual(self.run_lua('''
          local reads, real = 0, memory.readArray
          memory.readArray = function() reads = reads + 1; error('unreadable') end
          runTicks()
          local failed = reads
          memory.readArray = function(...) reads = reads + 1; return real(...) end
          runTicks()
          return failed, reads > failed
        '''), (1, True))


@unittest.skipIf(LuaRuntime is None, 'requires Lupa Lua5.5')
class LateDamageTest(CombatRules):
    """Forge 302 (30% off under Stoneskin) and 166 run after every kill and critical test."""

    def test_the_knight_reacts_when_the_cut_keeps_the_ally_alive(self):
        cut, bare, unhurt = self.run_lua('''
          PARTY_IDS = {0, 1}
          party(0, {job1=4})
          local ally = party(1, {job1=9, maxHp=1000, hp=400})
          local foe = unit({type=1, address=900, id=9})
          local function struck(amount, stoneskin)
            reset()
            local f = F({initial=ally.address, target={removedHp=amount}})
            f.target.augments = {stoneskin=stoneskin}
            hook(165, f, foe, ally)
            return names(LOG.added)
          end
          return struck(500, 1), struck(500, 0), struck(200, 1)     -- 350, 500 and 140 HP lost
        ''')
        self.assertEqual((cut, bare, unhurt), ('bravery,lure,protect', '', ''))

    def test_the_accessory_critical_reaction_follows_the_cut(self):
        self.assertEqual(self.run_lua('''
          PARTY_IDS = {0}
          local m = wear(party(0, {job1=9, maxHp=1000, hp=400}), R.Accessory.ID.shinobi)
          local f = F({initial=m.address, target={removedHp=500}})
          f.target.augments = {stoneskin=1}
          hook(165, f, unit({type=1, address=900, id=9}), m)
          return names(LOG.added)
        '''), 'invisible')

    KILL = '''
      PARTY_IDS = {0}
      local a, b = lineJobs('Crusade')
      local m = party(0, {job1=a, job2=b, weapon=0x1008, mp=20, maxMp=200})
      local function blow(hp, damage, stoneskin, t)
        reset(); m.currentMp = 20; NOW = NOW + 1000000
        t = t or {}
        local foe = unit({type=1, address=900, id=9, hp=hp, maxHp=9000})
        local f = F({action=t.action, initial=foe.address, target={removedHp=damage, identifier=9, work=works[900]}})
        f.identifier, f.target.augments = t.formula, {stoneskin=stoneskin}
        hook(165, f, m, foe)
        return mpGain()
      end
    '''

    def test_a_foe_the_cut_keeps_alive_pays_no_kill(self):
        self.assertEqual(self.run_lua(self.KILL + '''
          return blow(1000, 1200, 1), blow(1000, 1200, 0), blow(840, 1200, 1), blow(841, 1200, 1),
                 blow(63, 90, 1), blow(1000, 1200, 1, {action=179})
        '''), (0, 10, 10, 0, 10, 10))

    def test_a_spell_the_cut_makes_survivable_pays_no_kill(self):
        self.assertEqual(self.run_lua('''
          PARTY_IDS = {0}
          local a, b = lineJobs('Ignite')
          local mage = party(0, {job1=a, job2=b, mp=20, maxMp=200})
          local foe = unit({type=1, address=900, id=9, hp=1000, maxHp=9000})
          local function cast(stoneskin)
            reset(); NOW = NOW + 1000000
            local f = F({action=60, initial=900, target={removedHp=1200, identifier=9, work=works[900]}})
            f.target.augments = {stoneskin=stoneskin}
            R.hook222(f, mage, foe); hook(170, f, mage, foe)
            return mpGain()
          end
          return cast(1), cast(0)
        '''), (0, 5))

    def test_forge_166_is_counted_for_its_two_formulas_only(self):
        self.assertEqual(self.run_lua(self.KILL + '''
          bpack.section14[70] = {category=2, amountMultiplier=50}
          return blow(1500, 1000, 0, {action=70, formula=103}), blow(1501, 1000, 0, {action=70, formula=103}),
                 blow(1500, 1000, 0, {action=70, formula=22}), blow(1050, 1000, 1, {action=70, formula=64})
        '''), (10, 0, 0, 10))

    def test_a_foe_the_cut_keeps_alive_keeps_its_first_hit_marks(self):
        survived, died = self.run_lua(FoeMarkTest.SETUP + '''
          local function strike(foe, stoneskin)
            local f = F({initial=900, target={removedHp=2500, identifier=9, work=works[900]}})
            f.target.augments = {stoneskin=stoneskin}
            hook(165, f, other, foe)
          end
          local foe = spawn(); marks(foe); foe.currentHp = 2000
          strike(foe, 1); foe.currentHp = 250
          local survived = marks(foe)
          foe.currentHp = 2000; strike(foe, 0)
          return survived, marks(spawn())
        ''')
        self.assertEqual((survived, died), (False, True))


@unittest.skipIf(LuaRuntime is None, 'requires Lupa Lua5.5')
class SplashTest(CombatRules):
    def test_a_foe_killed_by_splash_gets_the_ko_status_once(self):
        self.assertEqual(self.run_lua('''
          local m = party(0, {})
          local foe = unit({type=1, address=901, id=10, hp=150, maxHp=9000})
          local function kos() local n = 0 for _, a in ipairs(LOG.added) do if a.id == 0 and a.unit == 901 then n = n + 1 end end return n end
          local function splash(n)
            R.apply({others={{op='hp', unit=901, amount=-n}}}, F(), m, classes, helpers, foe)
            return kos()
          end
          local alive, dead = splash(100), splash(100)
          return alive, dead, splash(100), foe.currentHp
        '''), (0, 1, 1, 0))

    def test_a_foe_already_gone_takes_no_more_splash(self):
        self.assertEqual(self.run_lua('''
          local m = party(0, {})
          local calls, real = 0, helpers.modifyHp
          helpers.modifyHp = function(...) calls = calls + 1; return real(...) end
          local function splash(foe, times)
            calls = 0
            local list = {}
            for i = 1, times do list[i] = {op='hp', unit=foe.address, amount=-100} end
            R.apply({others=list}, F(), m, classes, helpers, foe)
            return calls
          end
          local out = {splash(unit({type=1, address=901, hp=50, maxHp=9000}), 2),
                       splash(unit({type=1, address=902, hp=250, maxHp=9000}), 2)}
          for _, id in ipairs({0, 1, 31}) do
            out[#out + 1] = splash(unit({type=1, address=903, hp=500, maxHp=9000, status={[id]=true}}), 1)
          end
          return table.unpack(out)
        '''), (1, 2, 0, 0, 0))

    def test_a_heal_adds_nothing(self):
        self.assertEqual(self.run_lua('''
          local m, ally = party(0, {}), party(1, {hp=100})
          R.apply({others={{op='hp', unit=ally.address, amount=200}}}, F(), m, classes, helpers, ally)
          return #LOG.added, ally.currentHp
        '''), (0, 300))


@unittest.skipIf(LuaRuntime is None, 'requires Lupa Lua5.5')
class CastIdTest(CombatRules):
    SETUP = '''
      PARTY_IDS = {0}
      local symbol = memory.getSymbol
      memory.getSymbol = function(name) if name == 'tif_fpa' then return 0x70000 end return symbol(name) end
      local mage = party(0, {job1=0})
      local aimed, near = unit({type=1, address=900, id=9}), unit({type=1, address=901, id=10})
      function see(stage, target, action)
        memory.u8[0x70012] = stage
        R.hook222(F({action=action or 60, initial=aimed.address}), mage, target)
        return R.castId(mage, action or 60)
      end
    '''

    def test_an_area_spell_is_one_cast_whichever_target_is_struck_first(self):
        same, following, other = self.run_lua(self.SETUP + '''
          local id = see(1, aimed); see(1, near)
          local same = see(2, near) == id and see(2, aimed) == id and see(2, near) == id
          local nextId = see(1, aimed)
          local after = see(2, aimed) == nextId
          return same, nextId == id + 1 and after, see(1, aimed, 61) == nextId + 1
        ''')
        self.assertEqual((same, following, other), (True, True, True))

    def test_a_hit_without_a_cast_stage_is_still_a_new_cast(self):
        self.assertEqual(self.run_lua(self.SETUP + '''
          local a = see(2, aimed)
          local b = see(2, aimed)
          memory.u8[0x70012] = nil
          return b - a, see(nil, aimed) - b
        '''), (1, 1))


if __name__ == '__main__':
    unittest.main()
