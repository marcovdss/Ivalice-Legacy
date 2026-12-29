from pathlib import Path
import unittest

try:
    from lupa.lua55 import LuaRuntime
except ImportError:  # pragma: no cover
    LuaRuntime = None

ROOT = Path(__file__).resolve().parents[1]
FORGE = '''return function(formula)
  if formula.target.augments.damageSpikes == 0 or formula.target.removedHp == -1 then return end
  local amount = formula.target.removedHp // 20
  if formula.caster.removedHp ~= -1 then amount = amount + formula.caster.removedHp end
  formula.caster.removedHp = math.min(amount, 9999)
end'''
WORLD = '''
SECOND = {}
memory = {getSymbol = function(name) if name == 'sa_saveMem' then return 0x1000 end error('unregistered') end,
          u16 = setmetatable({}, {__index = function(_, at) return SECOND[at] or 0xFFFF end})}
function hit(o)
  local f = {target = {augments = {damageSpikes = o.spikes or 1}, removedHp = o.removed or 1000},
             caster = {removedHp = o.recoil or -1}}
  adapter(f, {type = 1, address = 1}, {type = o.foe and 1 or 0, address = o.address or 2, accessory = o.worn,
                                       identifier = o.id or 0}, {}, {}, {})
  return f.caster.removedHp
end
'''


@unittest.skipIf(LuaRuntime is None, 'requires Lupa Lua5.5')
class ReflectBracersTest(unittest.TestCase):
    def setUp(self):
        self.lua = LuaRuntime()
        g = self.lua.globals()
        g.FORGE, g.SOURCE = FORGE, (ROOT/'prototypes/forge_accessory_301.lua').read_text(encoding='utf-8')
        self.lua.execute('''local env = setmetatable({loadfile = function(path)
          assert(path == 'scripts/TheInsurgentsForge/functions/301.lua') return load(FORGE) end}, {__index = _G})
          adapter = load(SOURCE, '301', 't', env)()''')
        self.lua.execute(WORLD)

    def hit(self, **options):
        return self.lua.globals().hit(self.lua.table_from(options))

    def test_a_party_wearer_returns_a_fifth(self):
        self.assertEqual(self.hit(worn=4448), 200)
        self.assertEqual(self.hit(worn=4448, recoil=30), 230)
        self.assertEqual(self.hit(worn=4448, removed=99999), 9999)

    def test_the_second_accessory_slot_counts(self):
        self.lua.execute('SECOND[0x1000 + 3 * 4] = 4448')
        self.assertEqual(self.hit(worn=4470, id=3), 200)
        self.assertEqual(self.hit(worn=4470, id=2), 50)

    def test_everyone_else_keeps_the_forge_function(self):
        self.assertEqual(self.hit(worn=4470), 50)
        self.assertEqual(self.hit(worn=4448, foe=True), 50)
        self.assertEqual(self.hit(worn=4448, address=0), 50)
        self.assertEqual(self.hit(worn=4448, spikes=0), -1)
        self.assertEqual(self.hit(worn=4448, removed=-1), -1)


if __name__ == '__main__':
    unittest.main()
