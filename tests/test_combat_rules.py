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


if __name__ == '__main__':
    unittest.main()
