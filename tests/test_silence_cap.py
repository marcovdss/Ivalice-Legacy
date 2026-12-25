import unittest

import test_status_resist as SR

try:
    from lupa.lua55 import LuaRuntime
except ImportError:
    LuaRuntime = None

CAP = r'''
SILENCE, BLIND, DISEASE = 9, 7, 16
-- A party weapon hit that adds nothing: every hit on the foe reaches Forge 324.
function hit(target, caster)
  local f = formula()
  commit(f, caster or hero, target, {}, classes, helpers)
  return f
end
function silenced(target) return lit(target, SILENCE) end
'''


@unittest.skipIf(LuaRuntime is None, 'requires Lupa Lua5.5')
class SilenceCapTest(unittest.TestCase):
    def setUp(self):
        self.lua = LuaRuntime(unpack_returned_tuples=True)
        SR.world(self.lua)
        self.lua.execute(CAP)

    def run_lua(self, code):
        return self.lua.execute(code)

    def test_the_module_carries_the_cap(self):
        self.assertEqual(self.lua.eval('S.version'), '0.1.1')
        self.assertEqual(self.lua.eval('S.CAP_US'), 60000000)

    def test_silence_lifts_at_60_s_of_battle_time_then_30_s_immune(self):
        self.run_lua('''
          local boss = foe(900, 16500)
          land(boss, SILENCE); assert(silenced(boss))
          wait(59.5); hit(boss); assert(silenced(boss), 'still on at 59.5 s')
          wait(0.75); hit(boss); assert(not silenced(boss), 'lifted at 60 s')
          assert(logged('silence left foe 16500 (lifted after 60 s): refused for 30 s'))
          land(boss, SILENCE); assert(not silenced(boss), 'immune right after the lift')
          wait(29); land(boss, SILENCE); assert(not silenced(boss), 'still immune at 29 s')
          wait(1.5); land(boss, SILENCE); assert(silenced(boss), 'lands again after 30 s')
          assert(dur(boss, SILENCE) == FULL, 'never shortened')
          wait(59.5); hit(boss); assert(silenced(boss), 'a fresh 60 s')
          wait(0.75); hit(boss); assert(not silenced(boss), 'lifted again')
        ''')

    def test_the_cap_counts_battle_time_not_wall_time(self):
        self.run_lua('''
          local boss = foe(900, 16500)
          land(boss, SILENCE)
          memory.u32[0x01FD46D4] = 1                       -- Wait: battle menu held
          wait(120); hit(boss); assert(silenced(boss), 'two minutes in the battle menu do not count')
          memory.u32[0x01FD46D4] = 0
          memory.u64[0x0209AD28] = 0x140000000              -- the pause screen
          wait(120); hit(boss); assert(silenced(boss), 'the pause screen does not count')
          memory.u64[0x0209AD28] = 0
          memory.u8[0x02064AD3] = 4                         -- not in play
          wait(120); hit(boss); assert(silenced(boss), 'outside play does not count')
          memory.u8[0x02064AD3] = 2
          wait(59.5); hit(boss); assert(silenced(boss), '59.5 s of battle so far')
          wait(0.75); hit(boss); assert(not silenced(boss), 'lifted once 60 s of battle passed')
        ''')

    def test_the_poll_never_writes_and_the_next_hit_lifts(self):
        self.run_lua('''
          local boss = foe(900, 16500)
          land(boss, SILENCE)
          wait(300)
          assert(silenced(boss), 'the poll thread leaves the bit alone')
          local f = hit(boss)
          assert(not silenced(boss), 'the first formula on the foe lifts it')
          assert(f.target.removedStatusEffects[SILENCE] == 0, 'later functions do not see a cure by this caster')
          wait(29); land(boss, SILENCE); assert(not silenced(boss), 'the window started at the lift, not at 60 s')
        ''')

    def test_any_formula_on_the_foe_lifts_it_even_its_own(self):
        self.run_lua('''
          local boss = foe(900, 16500)
          land(boss, SILENCE); wait(61)
          hit(boss, boss)
          assert(not silenced(boss))
          assert(logged('(lifted after 60 s)'))
        ''')

    def test_commons_blind_and_disease_are_untouched(self):
        self.run_lua('''
          local imp = foe(800, 16600)
          land(imp, SILENCE); wait(120); hit(imp)
          assert(silenced(imp), 'a Common stays Silenced')
          local boss = foe(900, 16500)
          land(boss, BLIND); land(boss, DISEASE); wait(120); hit(boss)
          assert(lit(boss, BLIND) and lit(boss, DISEASE), 'Blind and Disease keep their rule')
          local unlisted = foe(801, 17000)
          land(unlisted, SILENCE); wait(120); hit(unlisted)
          assert(silenced(unlisted), 'unlisted foes unchanged')
        ''')

    def test_the_phase_cleanse_still_starts_the_window_and_clears_the_cap(self):
        self.run_lua('''
          local boss = foe(900, 16500)
          land(boss, SILENCE); wait(20)
          local f = formula(); f.target.removedStatusEffects[SILENCE] = 1
          commit(f, boss, boss, {}, classes, helpers)
          assert(not silenced(boss) and logged('silence left foe 16500 (cleansed)'))
          land(boss, SILENCE); assert(not silenced(boss), 'refused after the cleanse')
          wait(31); land(boss, SILENCE); assert(silenced(boss))
          wait(59.5); hit(boss); assert(silenced(boss), 'the new landing has its own 60 s')
          wait(0.75); hit(boss); assert(not silenced(boss))
        ''')

    def test_a_party_cure_in_the_same_formula_keeps_its_own_flag(self):
        self.run_lua('''
          local boss = foe(900, 16500)
          land(boss, SILENCE); wait(61)
          local f = formula(); f.target.removedStatusEffects[SILENCE] = 1
          commit(f, hero, boss, {}, classes, helpers)
          assert(not silenced(boss))
          assert(f.target.removedStatusEffects[SILENCE] == 1, 'the cure is still the caster\\'s')
          assert(logged('silence left foe 16500 (removed)'))
        ''')

    def test_multiple_foes_are_independent(self):
        self.run_lua('''
          local a, b = foe(900, 16500), foe(901, 16501)
          land(a, SILENCE); wait(30); land(b, SILENCE)
          wait(30.5); hit(a); hit(b)
          assert(not silenced(a) and silenced(b), 'only the first lifts at its 60 s')
          land(a, SILENCE); assert(not silenced(a), 'a is immune')
          wait(30); hit(b); assert(not silenced(b), 'b lifts at its own 60 s')
          land(b, SILENCE); assert(not silenced(b), 'b is immune')
          land(a, SILENCE); assert(silenced(a), 'a has left its window')
        ''')

    def test_a_status_spell_in_the_window_reads_immune(self):
        self.run_lua('''
          local boss = foe(900, 16500)
          land(boss, SILENCE); wait(61); hit(boss)
          local spell = R.wrap(181, function(f) f.target.addedStatusEffects[SILENCE] = 1 end)
          local f = formula(); spell(f, hero, boss, {}, classes, helpers)
          assert(f.target.addedStatusEffects[SILENCE] == 0 and f.skipState == 1 and f.outcomeType == 10)
          assert(not R.mayAdd(boss, SILENCE, flags(), helpers), 'Proficiency is told too')
        ''')

    def test_a_direct_add_arms_the_cap_too(self):
        self.run_lua('''
          local boss = foe(900, 16500)
          R.apply({others={{op='add', unit=900, id=SILENCE, scale=1}}}, nil, hero, classes, helpers, boss)
          assert(silenced(boss))
          wait(61); hit(boss); assert(not silenced(boss))
        ''')

    def test_a_removal_that_does_not_take_falls_back_to_today(self):
        self.run_lua('''
          local boss = foe(900, 16500)
          land(boss, SILENCE); wait(61)
          helpers.removeStatusEffect = function() end         -- the commit leaves the bit on
          for _ = 1, 6 do hit(boss); wait(1) end
          assert(silenced(boss), 'stays on, as before the cap')
          assert(not S.broken, 'the module keeps working')
          assert(logged('silence on foe 16500 did not lift: it stays until cured'))
          local tries = 0
          helpers.removeStatusEffect = function(u, id) tries = tries + 1 end
          hit(boss); hit(boss)
          assert(tries == 0, 'no more tries for this landing')
          land(boss, 15); assert(lit(boss, 15), 'other ailments still follow the module')
        ''')

    def test_an_error_in_the_cap_leaves_statuses_native(self):
        self.run_lua('''
          local boss = foe(900, 16500)
          land(boss, SILENCE); wait(61)
          boss.permanentStatusEffects = setmetatable({}, {__index=function() error('bad keep') end})
          hit(boss)
          assert(S.broken and logged('off after an error'))
          assert(silenced(boss), 'nothing removed')
        ''')

    def test_permanent_silence_is_never_lifted(self):
        self.run_lua('''
          local boss = foe(900, 16500)
          land(boss, SILENCE); boss.permanentStatusEffects[SILENCE] = 1
          wait(61); hit(boss)
          assert(silenced(boss))
        ''')

    def test_observe_and_off_never_lift(self):
        self.run_lua('''
          S.set('observe', 1)
          local boss = foe(900, 16500)
          land(boss, SILENCE); wait(61); hit(boss)
          assert(silenced(boss), 'observe writes nothing')
          S.set('observe', 0); S.set('enabled', 0)
          local mark = foe(901, 16501)
          land(mark, SILENCE); wait(61); hit(mark)
          assert(silenced(mark), 'Off is native')
        ''')

    def test_map_load_and_new_game_forget_the_cap(self):
        self.run_lua('''
          local function armed(address)
            local b = foe(address, 16500)
            land(b, SILENCE); wait(30)
            return b
          end
          local b = armed(900); handlers.onMapJump(12); wait(31); hit(b)
          assert(silenced(b), 'map jump: state wiped, nothing lifted')
          b = armed(901); handlers.onSaveLoad(); wait(31); hit(b)
          assert(silenced(b), 'save load')
          b = armed(902); handlers.onNewGameStart(); wait(31); hit(b)
          assert(silenced(b), 'new game')
          clear(b, SILENCE); land(b, SILENCE); wait(61); hit(b)
          assert(not silenced(b), 'a new landing after the wipe is capped again')
        ''')

    def test_view_reports_the_time_left(self):
        r = self.run_lua('''
          local boss = foe(900, 16500)
          land(boss, SILENCE); wait(20)
          local v = S.view(900)[SILENCE]
          return v.on, v.liftsIn
        ''')
        self.assertEqual(r[0], True)
        self.assertEqual(r[1], 40000000)

    def test_new_files_use_lf(self):
        for rel in ('prototypes/status_resist.lua', 'tests/test_silence_cap.py'):
            self.assertNotIn(b'\r\n', (SR.ROOT / rel).read_bytes(), rel)


if __name__ == '__main__':
    unittest.main()
