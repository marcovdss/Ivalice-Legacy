"""Online co-op: a friend takes over the host's settings of other mods, and gets their own back."""
import json
import unittest
from pathlib import Path

try:
    from lupa import LuaRuntime
except ImportError:
    LuaRuntime = None

ROOT = Path(__file__).resolve().parents[1]
SCRIPTS = ROOT / 'package/x64/scripts'
OURS = 'scripts/config/IvaliceLegacy/host_settings.json'
BOUNTIFUL = 'scripts/config/TheInsurgentsBountifulBundleConfig.json'
MANIFESTO = 'scripts/config/TheInsurgentsManifestoConfig.lua'
COMPANIONS = 'scripts/config/TheInsurgentsCompanionsConfig.lua'
SWITCHES = ['alwaysChain', 'alwaysSpawnRareGame', 'alwaysStealEverything', 'autoLoot', 'foesDropAllItems', 'foesRespawnOnSight',
            'fullyRevealedMaps', 'godMode', 'infiniteChocoboTime', 'infiniteSummonTime', 'noAntiLibra', 'noMagickFields',
            'noMinimapInterference', 'oneHitKill', 'peacefulMode', 'quickRespawn', 'unlimitedQuickeningChains', 'unlimitedStealableFoeItems']


def dump(value):
    return json.dumps(value, indent=4, sort_keys=True)


def files():
    bundle = {k: {'state': k == 'noAntiLibra'} for k in SWITCHES}
    bundle |= {'expMultiplier': {'parameter': 1.0, 'state': False}, 'lpMultiplier': {'parameter': 1.25, 'state': True},
               'partyMovementSpeedMultiplier': {'parameter': 1.5, 'state': False}}
    return {
        BOUNTIFUL: dump(bundle),
        MANIFESTO: 'local configStates = {\r\n  smartStealingGambits = true,\r\n  trueInvisibility = true,\r\n  thirtySixGambitsAndOneSet = true,\r\n'
                   '  hideEquipmentOutOfBattle = false,\r\n  noChainLootPickupPunishment = true,\r\n  noAutoPause = false\r\n}\r\n\r\n'
                   'local configParameters = {\r\n  customAutoSheatheDelay = 1\r\n}\r\n\r\nreturn configStates, configParameters\r\n',
        COMPANIONS: 'local configStates = {\n  partyInTowns = true,\n  partyEquipmentInTowns = false,\n  esperWithFullParty = true,\n'
                    '  collectGuestEquipment = true\n}\n\nlocal configParameters = {\n  --0:Leader Only, 1:Full Party\n  partyInTowns = 1,\n\n'
                    '  --0:Hide, 1:Show\n  partyEquipmentInTowns = 0\n}\n\nreturn configStates, configParameters\n',
        **{f'scripts/TheInsurgents{n}.lua': '--' for n in ('BountifulBundle', 'Manifesto', 'Companions')},
    }


@unittest.skipIf(LuaRuntime is None, 'requires Lupa Lua5.5')
class HostSettingsTest(unittest.TestCase):
    def setUp(self):
        self.files, self.locked, self.rules, self.printed = files(), set(), {}, []
        self.own = dict(self.files)
        self.game()

    def put(self, path, text):
        if path in self.locked:
            return False
        self.files[path] = text
        return True

    def game(self):
        """A start of the game: a new Lua state, the init script, then the co-op script's part."""
        self.lua = lua = LuaRuntime(unpack_returned_tuples=True)
        g = lua.globals()

        def table(v):
            return lua.table_from({k: table(x) for k, x in v.items()}) if isinstance(v, dict) else v

        def plain(v):
            return {k: plain(x) for k, x in v.items()} if hasattr(v, 'items') else v

        def load_json(path):
            return table(json.loads(self.files[path])) if path in self.files else None

        def save_json(path, value):
            value = plain(value)
            return bool(value) and self.put(path, dump(value))
        g.READ, g.PUT, g.LOAD, g.SAVE, g.PRINT = self.files.get, self.put, load_json, save_json, self.printed.append
        g.SOURCE = lambda p: (ROOT / 'package/x64' / p).read_text(encoding='utf-8') if (ROOT / 'package/x64' / p).is_file() else None
        g.RULE = self.rules.get
        lua.execute('''
          print = PRINT
          config = {loadJson = LOAD, saveJson = SAVE}
          io = {open = function(p, mode)
            if mode == 'wb' then
              return {write = function(f, text) return PUT(p, text) and f or nil end, close = function() return true end}
            end
            local text = READ(p)
            return text and {read = function() return text end, close = function() return true end}
          end}
          loadfile = function(p, mode, env) local s = SOURCE(p) if not s then return nil, p end return load(s, '@' .. p, mode, env) end
        ''')
        lua.execute((SCRIPTS / 'init/IvaliceLegacyHostSettings.lua').read_text(encoding='utf-8'))
        self.assertIs(g.init(0), True)
        self.H = lua.eval("loadfile('scripts/IvaliceLegacy/coop/host_settings.lua', 't', _ENV)()")
        self.slots = {e.key + (' value' if e.number else ''): e.slot for e in self.H.LIST.values()}
        g.H = self.H
        self.X = lua.eval("H.create({config = config, read = READ, write = PUT, rule = RULE, "
                          "text = loadfile('scripts/IvaliceLegacy/coop/page.lua', 't', _ENV)()})")

    def host(self, **values):
        """The host runs the same settings as this player began with, but for these."""
        self.rules.clear()
        base = {k: 0 for k in self.slots} | {k: 1 for k in ('noAntiLibra', 'lpMultiplier', 'expMultiplier value', 'partyInTowns value')}
        base |= {k: 1 for k in ('smartStealingGambits', 'trueInvisibility', 'thirtySixGambitsAndOneSet', 'noChainLootPickupPunishment',
                                'partyInTowns', 'esperWithFullParty', 'collectGuestEquipment')}
        base |= {'lpMultiplier value': 1.25, 'partyMovementSpeedMultiplier value': 1.5}
        for k, v in (base | {k.replace('__', ' '): v for k, v in values.items()}).items():
            self.rules[self.slots[k]] = v

    def names(self):
        return list(self.X.differ()[0].values())

    def bundle(self):
        return json.loads(self.files[BOUNTIFUL])

    def test_there_and_back(self):
        self.host()
        self.assertEqual(self.names(), [])
        self.assertIs(self.X.take(), False)
        self.host(godMode=1, expMultiplier=1, expMultiplier__value=2, trueInvisibility=0, partyInTowns__value=0)
        self.assertEqual(self.names(), ['Bountiful Bundle', 'Manifesto', 'Companions'])
        self.assertIs(self.X.take(), True)
        self.assertEqual({p: self.files[p] for p in self.own}, self.own, 'nothing of theirs changes before the restart')
        self.game()
        want = json.loads(self.own[BOUNTIFUL])
        want['godMode']['state'], want['expMultiplier'] = True, {'parameter': 2.0, 'state': True}
        self.assertEqual(self.files[BOUNTIFUL], dump(want), 'only these, and a multiplier stays a float')
        self.assertEqual(self.files[MANIFESTO], self.own[MANIFESTO].replace('trueInvisibility = true', 'trueInvisibility = false'))
        self.assertEqual(self.files[COMPANIONS], self.own[COMPANIONS].replace('partyInTowns = 1', 'partyInTowns = 0'))
        self.assertEqual((self.names(), self.X.planned(), self.X.keeps()), ([], None, True))
        self.game()
        self.assertEqual(self.bundle(), want, 'once')
        self.assertIs(self.X.giveBack(), True)
        self.game()
        self.assertEqual({p: self.files[p] for p in self.own}, self.own)
        self.assertEqual((self.X.keeps(), self.X.planned(), self.X.giveBack()), (False, None, False))
        del self.printed[:]
        self.game()
        self.assertEqual(self.printed, [], 'and never again')

    def test_taken_back_before_the_restart(self):
        self.host(godMode=1)
        self.X.take()
        self.assertEqual((self.X.planned(), self.X.cancel(), self.X.planned()), ('host', True, None))
        self.game()
        self.assertEqual({p: self.files[p] for p in self.own}, self.own)

    def test_a_second_host_does_not_replace_the_own_values(self):
        self.host(godMode=1, lpMultiplier__value=3)
        self.X.take()
        self.game()
        self.host(godMode=0, lpMultiplier__value=5, autoLoot=1)
        self.assertEqual(self.names(), ['Bountiful Bundle'])
        self.X.take()
        self.game()
        b = self.bundle()
        self.assertEqual((b['godMode']['state'], b['lpMultiplier']['parameter'], b['autoLoot']['state']), (False, 5.0, True))
        self.X.giveBack()
        self.game()
        self.assertEqual(self.files[BOUNTIFUL], self.own[BOUNTIFUL])

    def test_a_mod_that_is_missing(self):
        self.host(godMode=1, trueInvisibility=0)
        self.X.take()
        self.game()
        script = self.files.pop('scripts/TheInsurgentsBountifulBundle.lua')   # its settings file stays behind
        self.game()
        self.assertIsNone(self.X.here()[self.slots['godMode']])
        self.X.giveBack()
        self.game()
        self.assertEqual(self.files[MANIFESTO], self.own[MANIFESTO])
        self.assertIs(self.X.keeps(), False, 'nothing to offer while it is gone')
        self.files['scripts/TheInsurgentsBountifulBundle.lua'] = script
        self.game()
        self.assertIs(self.X.giveBack(), True)
        self.game()
        self.assertEqual(self.files[BOUNTIFUL], self.own[BOUNTIFUL])
        self.rules.clear()
        self.assertEqual(self.names(), [], 'a host without the mod tells nothing')

    def test_a_file_that_cannot_be_written(self):
        self.host(godMode=1, trueInvisibility=0)
        self.locked = {OURS}
        self.assertEqual((self.X.take(), self.X.planned()), (False, None))
        self.locked = set()
        self.X.take()
        self.locked = {OURS}
        self.game()
        self.assertEqual({p: self.files[p] for p in self.own}, self.own, 'own values not kept, so nothing is touched')
        self.locked = {MANIFESTO}
        self.game()
        self.assertEqual((self.files[MANIFESTO], self.bundle()['godMode']['state']), (self.own[MANIFESTO], True))
        self.assertIn('but not for Manifesto', self.printed[-1])
        self.locked = {BOUNTIFUL}
        self.X.giveBack()
        self.game()
        self.assertIs(self.X.keeps(), True, 'a way back that failed can be tried again')
        self.locked = set()
        self.X.giveBack()
        self.game()
        self.assertEqual({p: self.files[p] for p in self.own}, self.own)

    def test_values_no_mod_can_take_are_passed_over(self):
        self.host(godMode=7, lpMultiplier__value=4294967, expMultiplier=1, expMultiplier__value=0, partyInTowns__value=0.5)
        self.assertEqual(dict(self.X.differ()[1]), {'expMultiplier': True})
        self.files[OURS] = dump({'next': 'host', 'host': {'partyInTowns value': 0.5, 'godMode': 'yes', 'noAutoPause': True}})
        self.game()
        self.assertEqual({p: self.files[p] for p in self.own}, self.own)

    def test_what_runs_is_read_from_the_code(self):
        for relative in (True, False):
            g = self.lua.globals()
            g.RELATIVE = relative
            got = self.lua.execute('''
              local U8, F = {}, {}
              local function put(at, text) for i = 1, #text do U8[at + i - 1] = text:byte(i) end end
              local function option(id, number) return ("return {id = '%s', patches = {{blockCode = 'x'}, {target = 0x1000, originalBytes = {1, 2, 3, 4, 5}, blockCode = 'x'}}}"):format(id) end
              local memory = {float = F, readArray = function(at, n) local t = {} for i = 1, n do t[i] = U8[at + i - 1] or 0 end return t end}
              local live = H.live(function(p, mode, env)
                if p:find('ExpMultiplier', 1, true) then return load(option('expMultiplier'), p, mode, env) end
              end, memory)
              local state, number, gone
              for _, e in ipairs(H.LIST) do
                if e.key == 'expMultiplier' then if e.number then number = e else state = e end elseif e.key == 'godMode' then gone = e end
              end
              put(0x1000, '\\1\\2\\3\\4\\5')
              local off, none = live(state), live(number)
              put(0x1000, '\\xE9' .. string.pack('<i4', 0x5000 - 0x1005))
              put(0x5000, '\\x48\\x8B\\x8F\\x98\\6\\0\\0' .. (RELATIVE and '\\xF3\\x0F\\x10\\5' .. string.pack('<i4', 0x6000 - 0x500F)
                                                              or '\\xF3\\x0F\\x59\\4\\x25' .. string.pack('<i4', 0x6000)))
              F[0x6000] = 2.5
              local on, value = live(state), live(number)
              F[0x6000] = 1e9
              return off, none, on, value, live(number), live(gone)
            ''')
            self.assertEqual(got, (False, None, True, 2.5, None, None), relative)


if __name__ == '__main__':
    unittest.main()
