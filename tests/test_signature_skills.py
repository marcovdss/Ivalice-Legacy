import json
from pathlib import Path
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parent))
import deployed_scripts as D  # noqa: E402
import runtime_world  # noqa: E402
from test_accessory_effects import EXTRA, prototype  # noqa: E402
from test_combat_rules import COMMON  # noqa: E402

try:
    from lupa.lua55 import LuaRuntime
except ImportError:
    LuaRuntime = None

FORGE_STEPS = (62, 65, 79, 92, 93, 95, 96, 97, 113, 126)

WORLD = r'''
local real_load = load
local ELEMENT = {'fire', 'lightning', 'ice', 'earth', 'water', 'wind', 'holy', 'dark'}
local FIELD8 = {formula=0x08, chargeTime=0x09, mpOrMistCost=0x0A, power=0x10, category=0x1E, areaOfEffectSize=0x06}
local FIELD16 = {requiredContent=0x22, castAnimation=0x24, inventoryMenuDescription=0x2E, name=0x34, battleMenuDescription=0x00}
function row(bytes)
  local elements = setmetatable({}, {__index=function(_, k)
    for i, name in ipairs(ELEMENT) do if name == k then return bytes[0x13] >> (i - 1) & 1 end end
  end})
  WRITES = WRITES or 0
  local raw = setmetatable({}, {__index=function(_, at) return bytes[at] end,
                                __newindex=function(_, at, v) WRITES = WRITES + 1; bytes[at] = v end})
  local bits = setmetatable({}, {__index=function() return 0 end})
  return setmetatable({u8=raw, elements=elements, flags1=bits, flags2=bits, flags3=bits, bytes=bytes}, {__index=function(_, k)
    if FIELD8[k] then return bytes[FIELD8[k]] end
    if FIELD16[k] then return bytes[FIELD16[k]] | bytes[FIELD16[k] + 1] << 8 end
  end})
end
function blank(set)
  local b = {}
  for i = 0, 0x3B do b[i] = 0 end
  for at, v in pairs(set) do b[at] = v end
  return b
end
function quickening(id)
  local n = id - 208
  return blank({[0x00]=0x37 + n, [0x01]=0x10, [0x05]=0x64, [0x06]=0x0A, [0x08]=92, [0x0A]=n % 3 + 1, [0x0C]=0x88, [0x0D]=0x56,
                [0x0F]=0x60, [0x10]=0x5A, [0x12]=0x64, [0x1E]=6, [0x22]=n, [0x23]=0xC0, [0x24]=0xD2, [0x2D]=0x04,
                [0x2E]=0xCA + n, [0x2F]=0x27, [0x34]=id})
end
for id = 208, 225 do bpack.section14[id] = row(quickening(id)) end
bpack.section14[18] = row(blank({[0x08]=7, [0x09]=23, [0x10]=48, [0x13]=1, [0x1E]=1, [0x22]=18, [0x23]=0x30}))  -- Fire
bpack.section14[27] = row(blank({[0x08]=7, [0x09]=38, [0x10]=103, [0x13]=1, [0x1E]=1, [0x22]=27, [0x23]=0x30}))
bpack.section14[20] = row(blank({[0x08]=7, [0x09]=23, [0x10]=48, [0x13]=16, [0x1E]=1, [0x22]=20, [0x23]=0x30}))  -- Water
for i = 0, 63 do local w = bpack.section13[i]; w.formula, w.offhandCategory = 65 - 45, 0; w.elements = w.elements or flags() end

-- one strike of 100 before anything else: power 1, multiplier 150, Defense 50
helpers.getElementalAffinitiesMatch = function(elements, held)
  for _, name in ipairs(ELEMENT) do if elements[name] == 1 and held[name] == 1 then return true end end
  return false
end
helpers.modifyMistCharges = function(address, n) MIST[address] = (MIST[address] or 0) + n end
helpers.getCharacterType = function() return 0 end
MIST = {}
STEPS = {
  [65] = function(f, c, t) f.power, f.multiplier, f.modifier = 1, c.attackPower, t.defense end,
  [92] = function() end, [93] = function() end, [96] = function(f, c, t)
    if f.target.statusEffects.oil == 1 and bpack.section13[c.weapon - 0x1000].elements.fire == 1 then f.power = f.power * 3 end
  end,
  [97] = function() end,
  [95] = function(f, c, t)
    local e, held = bpack.section14[f.action].elements, t.permanentElementalAffinities
    if helpers.getElementalAffinitiesMatch(e, held.immune) then f.outcomeType = 10 return end
    if helpers.getElementalAffinitiesMatch(e, held.weak) then f.power = f.power * 2 end
    if helpers.getElementalAffinitiesMatch(e, held.half) then f.power = f.power * 0.5 end
    if helpers.getElementalAffinitiesMatch(e, held.absorb) then f.absorbState = 1 end
  end,
  [113] = function(f, c, t)
    if f.outcomeType == 10 then return end
    local amount = f.power * math.max(0, f.multiplier - f.modifier)
    if f.target.statusEffects.reverse == 1 then f.target.addedHp = amount else f.target.removedHp = amount end
  end,
}
for n, text in pairs(FORGE or {}) do STEPS[n] = real_load(text, '@forge' .. n, 't', _ENV)() end
STEPS[126] = STEPS[126] or STEPS[113]

JOBS = {}
local execute = memory.execute
SPELLS = {[0x3012]=true}
memory.arg.pointer = 'pointer'
memory.execute = function(fn, ret, ...)
  local a = {...}
  if fn == 0x320A40 then return 0x700000 + a[2] * 0x1000 end
  if fn == 0x309B60 then return SPELLS[a[2]] and 1 or 0 end
  if fn == 0x323EC0 then return 1 end
  if fn == 0x300B80 then ADDED = ADDED or {}; ADDED[#ADDED + 1] = a[2]; SPELLS[a[2]] = true return 1 end
  if fn == 0x31B860 then return works[a[2]] and 0x500000 + (a[2] - 1008) // 0x1C8 * 0x2000 or 0 end
  return execute(fn, ret, ...)
end
local byte = setmetatable({}, {__index=function(_, at)
  for member, j in pairs(JOBS) do
    if at == 0x700000 + member * 0x1000 + 0x1C3 then return j[1] end
    if at == 0x700000 + member * 0x1000 + 0x1C4 then return j[2] or 255 end
  end
  return 0
end})
memory.u8 = byte
memory.u16 = setmetatable({}, {__index=function(_, at)
  if at >= 1000 + 0x5A5A and at < 1000 + 0x5A62 then return PARTY_IDS and PARTY_IDS[(at - 1000 - 0x5A5A) // 2 + 1] or 0xFFFF end
  return 0
end})
-- What a member's battle work holds: the action under way, the one its menu sent last, and whether that one still waits.
function act(id, current, sent, waits)
  local at = 0x500000 + id * 0x2000
  memory.u16[at + 0x714], memory.u16[at + 0xBA0], memory.u64[at] = current, sent, waits and 1 << 14 or 0
end
for id = 0, 5 do act(id, 0xFFFF, 0, false) end
FLAGS = {}
event.getFlag = function(name) return FLAGS[name] end
event.createFlag = function(name, v) if FLAGS[name] == nil then FLAGS[name] = v end return true end
event.setFlag = function(name, v) FLAGS[name] = v return true end
config = {loadJson=function() return SAVED end, saveJson=function(_, t) SAVED = {enabled=t.enabled, allies=t.allies, chosen=t.chosen} end}
BLOCK = {}
memory.alloc = function() return 0x900000 end
memory.registerGlobalSymbol = function() return true end
memory.writeArray = function() end
memory.u32 = setmetatable({}, {__index=function(_, at) return BLOCK[at] or battleTicks(_, at) end, __newindex=function(_, at, v) BLOCK[at] = v end})

-- The game has no global R or Family: the script may only use the ones S.attach hands over.
S = load(SKILLS, '@skills', 't', setmetatable({}, {__newindex=_ENV, __index=function(_, k)
  if k == 'R' or k == 'Family' then return nil end
  return _ENV[k]
end}))()
Chain = S.Chain
assert(S.attach(R, Family))
rawset(_G, 'IvaliceLegacySignature', S)
FLAGS['IvaliceLegacy.skills.site'] = 1

local affinity = {'immune', 'weak', 'half', 'absorb', 'potency'}
function outfit(u, t)
  u.attackPower, u.defense, u.magickResist = t.attack or 150, t.defense or 50, t.resist or 50
  u.strength, u.speed = 50, 30
  u.permanentElementalAffinities = {}
  for _, k in ipairs(affinity) do u.permanentElementalAffinities[k] = flags(t[k] and {[t[k]]=true}) end
  return u
end
function hero(id, job, t)
  t = t or {}
  t.weapon, t.job1 = t.weapon or 0x1001, job
  JOBS[id] = {job, t.job2}
  PARTY_IDS = PARTY_IDS or {}
  for _, have in ipairs(PARTY_IDS) do if have == id then goto known end end
  PARTY_IDS[#PARTY_IDS + 1] = id
  ::known::
  return outfit(party(id, t), t)
end
function enemy(t)
  t = t or {}
  t.type, t.address, t.id, t.hp, t.maxHp, t.maxMp = 1, t.address or 900, t.id or 9, t.hp or 90000, 90000, t.maxMp or 200
  t.mp = t.mp or 200
  local u = outfit(unit(t), t)
  works[u.address].focusIdentifier = 77
  works[u.address].battleActorWork = {battleActorModel={battleActorKeep={currentPosition={x=t.x or 0, y=0, z=0}}}}
  return u
end
function sit() S.step() end
function use(caster, foe, slot, t)
  t = t or {}
  local status = {}
  for name, id in pairs(STATUS) do if foe.temporaryStatusEffects[id] == 1 then status[name] = true end end
  for _, name in ipairs(t.status or {}) do status[name] = true end
  local f = F({action=S.ROWS[caster.identifier] + (slot or 1) - 1, initial=foe.address,
               target={removedHp=-1, addedHp=-1, identifier=foe.identifier, work=works[foe.address], status=status}})
  f.caster.maxHp, f.absorbState = caster.maxHp, 0
  f.caster.augments, f.target.augments = flags(), flags()
  f.caster.keep = {reverseTargetFlags={}}
  assert(S.hit(f, caster, foe, STEPS, classes, helpers), 'the row holds no skill')
  return f
end
function later(seconds) for _ = 1, seconds * 4 do NOW = NOW + 250000; runTicks() end end
'''


@unittest.skipIf(LuaRuntime is None, 'requires Lupa Lua5.5')
class SkillWorld(unittest.TestCase):
    FORGE = False

    def run_lua(self, code):
        lua = LuaRuntime(unpack_returned_tuples=True)
        lua.globals().FAMILY = prototype('family_identities')
        lua.globals().SKILLS = prototype('signature_skills')
        if self.FORGE:
            lua.globals().FORGE = lua.table_from(
                {n: D.read(f'{D.SCRIPTS}/TheInsurgentsForge/functions/{n}.lua') for n in FORGE_STEPS})
        runtime_world.world(lua, loader=prototype, overrides={
            'accessory_effects': prototype('accessory_effects'), 'status_resist': prototype('status_resist'),
            'signature_chain': prototype('signature_chain'), 'pair_skills': prototype('pair_skills')})
        lua.execute(EXTRA)
        lua.execute(COMMON)
        lua.execute(WORLD)
        return lua.execute(code)


class RowTest(SkillWorld):
    def test_off_leaves_the_rows_as_the_game_has_them(self):
        same, writes = self.run_lua('''
          hero(0, 4)
          FLAGS['IvaliceLegacy.skills.site'] = 0
          sit(); sit()
          local same = true
          for id = 208, 225 do
            local want = quickening(id)
            for at = 0, 0x3B do same = same and bpack.section14[id].bytes[at] == want[at] end
          end
          return same, WRITES
        ''')
        self.assertTrue(same)
        self.assertEqual(writes, 0)

    def test_a_single_job_fills_the_first_row_and_hides_the_others(self):
        got = self.run_lua('''
          hero(0, 4); sit()
          local r, second, third = bpack.section14[208], bpack.section14[209], bpack.section14[210]
          local raw = r.bytes
          return r.mpOrMistCost, r.areaOfEffectSize, r.castAnimation, r.name, r.inventoryMenuDescription, r.battleMenuDescription,
                 raw[0x0F] & 0x40, raw[0x2D] & 0x01, raw[0x2D] & 0x20, raw[0x13], r.requiredContent, r.category, second.category,
                 third.category, raw[0x3A]
        ''')
        self.assertEqual(got, (1, 0, 370, 549, 10255, 4326, 0, 1, 0, 64, 0xC000, 6, 0xFF, 0xFF, 0))

    def test_the_second_job_keeps_the_licence_rule_of_the_second_row(self):
        got = self.run_lua('''
          hero(1, 4, {job2=2}); sit()
          local r = bpack.section14[221]
          return r.name, r.requiredContent, r.bytes[0x2D] & 0x20, r.category, bpack.section14[222].category
        ''')
        self.assertEqual(got, (547, 0xC00D, 0, 6, 6))

    def test_a_hybrid_is_ready_with_as_many_skills_as_licences(self):
        got = self.run_lua(self.OWNED + '''
          hero(1, 4, {job2=2}); sit()
          BYTES[1008 + 0x1C8 + 0x4E], BLOCK[1008 + 0x1C8 + 0x48] = 3, 500
          local function count(a, b, c) licences(1, a, b, c); local list = S.ready(1); return list and #list or 0 end
          local none, other, one, two, three = count(0, 0, 0), count(0, 0, 0xFC), count(1, 0, 0), count(1, 0, 2), count(3, 1, 0)
          BLOCK[1008 + 0x1C8 + 0x3C] = 1 << 27             -- gear that keeps its wearer Berserk
          return none, other, one, two, three, count(3, 1, 0)
        ''')
        self.assertEqual(got, (0, 0, 1, 2, 3, 0))

    def test_the_rows_return_exactly_when_switched_off(self):
        same = self.run_lua('''
          for id = 0, 5 do hero(id, id, {job2=id + 6}) end
          sit()
          assert(bpack.section14[208].castAnimation ~= 210)
          FLAGS['IvaliceLegacy.skills.enabled'] = 1; sit()
          FLAGS['IvaliceLegacy.skills.enabled'] = 2; sit()
          assert(SAVED.enabled == 0 and SAVED.chosen == 2, 'the choice is kept')
          for id = 208, 225 do
            local want = quickening(id)
            for at = 0, 0x3B do
              if bpack.section14[id].bytes[at] ~= want[at] then return id .. ':' .. at end
            end
          end
          return 'same'
        ''')
        self.assertEqual(same, 'same')

    def test_closing_the_game_does_not_switch_the_skills_off(self):
        got = self.run_lua("""
          hero(0, 4)
          FLAGS['IvaliceLegacy.skills.enabled'], FLAGS['IvaliceLegacy.skills.allies'] = 1, 1; sit()
          local before = SAVED
          for name in pairs(FLAGS) do if name ~= S.STATE.mode then FLAGS[name] = 0 end end   -- the loader's own clean-up, while a timer is still due
          sit()
          return SAVED == before, IvaliceLegacySignature.settings.enabled
        """)
        self.assertEqual(got, (True, 1))

    def test_a_row_another_mod_changed_keeps_the_feature_off(self):
        mode, writes = self.run_lua('''
          bpack.section14[215].bytes[0x08] = 93
          hero(0, 4); sit(); sit()
          return S.mode(), WRITES
        ''')
        self.assertEqual((mode, writes), ('refused', 0))

    def test_rows_wait_while_a_skill_is_under_way(self):
        during, after = self.run_lua('''
          local knight = hero(0, 4, {charge=1}); sit()
          use(knight, enemy())
          act(0, 208, 0); JOBS[0] = {2}; sit()
          local during = bpack.section14[208].name
          act(0, 0xFFFF, 0); sit()
          return during, bpack.section14[208].name
        ''')
        self.assertEqual((during, after), (549, 547))

    def test_a_skill_the_menu_sent_holds_the_rows_only_until_it_starts(self):
        got = self.run_lua('''
          hero(0, 4, {charge=1}); sit()
          act(0, 0xFFFF, 208, true); FLAGS['IvaliceLegacy.skills.enabled'] = 1; sit()
          FLAGS['IvaliceLegacy.skills.enabled'] = 2; sit()
          local waiting = S.live()
          act(0, 0xFFFF, 208, false); sit()
          return waiting, S.live(), bpack.section14[208].castAnimation
        ''')
        self.assertEqual(got, (True, False, 210))

    def test_the_first_skill_of_a_session_holds_the_rows_before_it_lands(self):
        self.assertTrue(self.run_lua('''
          hero(0, 4, {charge=1}); sit(); act(0, 208, 208)
          FLAGS['IvaliceLegacy.skills.enabled'] = 1; sit()
          FLAGS['IvaliceLegacy.skills.enabled'] = 2; sit()
          return S.live()
        '''))

    OWNED = '''
      BYTES = {}
      local plain = memory.u8
      memory.u8 = setmetatable({}, {__index=function(_, at) return BYTES[at] or plain[at] end})
      function licences(id, a, b, c) local at = 1008 + id * 0x1C8 + 0x194; BYTES[at], BYTES[at + 1], BYTES[at + 2] = a, b, c end
    '''

    def test_a_licence_bought_with_the_skills_on_still_grants_its_quickening(self):
        got = self.run_lua(self.OWNED + '''
          hero(0, 4); hero(1, 2); sit(); local none = ADDED and #ADDED or 0
          SPELLS[0xC000] = true; licences(0, 0x01, 0, 0); sit(); local first = ADDED and #ADDED or 0
          licences(0, 0x01, 0, 0x02); sit(); local second = ADDED[1]
          licences(0, 0x01, 0x80, 0x02); licences(1, 0, 0, 0xFC); sit()
          return none, first, second, ADDED[2], #ADDED
        ''')
        self.assertEqual(got, (0, 0, 0xC001, 0xC002, 2))

    def test_the_grant_comes_before_the_rows_return(self):
        got = self.run_lua(self.OWNED + '''
          hero(1, 2); sit(); SPELLS[0xC00C] = true
          FLAGS['IvaliceLegacy.skills.enabled'] = 1; sit()
          licences(1, 0x03, 0, 0); FLAGS['IvaliceLegacy.skills.enabled'] = 2; sit()
          return S.live(), ADDED and ADDED[1]
        ''')
        self.assertEqual(got, (False, 0xC00D))

    def test_the_original_rows_grant_for_themselves(self):
        self.assertIsNone(self.run_lua(self.OWNED + '''
          FLAGS['IvaliceLegacy.skills.site'] = 0; hero(0, 4); licences(0, 0x07, 0, 0); sit()
          return ADDED
        '''))

    def test_a_reloaded_battle_pack_is_filled_again(self):
        self.assertEqual(self.run_lua('''
          hero(0, 4); sit()
          for id = 208, 225 do bpack.section14[id] = row(quickening(id)) end
          sit()
          return bpack.section14[208].castAnimation
        '''), 370)

    def test_every_skill_looks_different_and_has_one_element(self):
        self.run_lua('''
          local casts, titles = {}, {}
          for line = 0, 77 do
            local s = S.SKILLS[line]
            assert(not casts[s.cast] and not titles[s.title], s.title)
            casts[s.cast], titles[s.title] = true, true
            assert(s.body >= 0 and s.body <= 2 and s.aura >= 1 and s.aura <= 8, s.title)
            assert(s.element & (s.element - 1) == 0 and s.element > 0 and s.element < 256, s.title)
          end
        ''')

    def test_the_row_carries_its_job_s_body_aura_and_effect(self):
        for job in range(12):
            with self.subTest(job=job):
                body, aura, cast, name, want = self.run_lua(f'''
                  hero(0, {job}); sit()
                  local r, s = bpack.section14[208], S.SKILLS[{job}]
                  return r.bytes[0x1C], r.bytes[0x21], r.castAnimation, r.name, s.body .. ',' .. s.aura .. ',' .. s.cast
                ''')
                self.assertEqual((f'{body},{aura},{cast}', name), (want, 545 + job))


class PairTest(SkillWorld):
    SCENE = '''
      function pair(index, t)
        local jobs = H.PARENTS[12 + index]
        t = t or {}; t.job2, t.charge, t.maxMp = jobs[2], t.charge or 1, t.maxMp or 100
        return hero(0, jobs[1], t)
      end
    '''

    def test_the_third_row_is_the_pair_s_skill_for_two_charges(self):
        got = self.run_lua(self.SCENE + '''
          pair(3); sit()
          local r = bpack.section14[210]
          return r.name, r.mpOrMistCost, r.castAnimation, bpack.section14[209].mpOrMistCost, S.skillOf(210).title, r.requiredContent
        ''')
        self.assertEqual(got, (545 + 15, 2, 56, 1, 'Oath of Light', 0xC002))

    def test_every_pair_skill_lands_on_ailing_and_clean_foes(self):
        self.run_lua(self.SCENE + '''
          for index = 0, 65 do
            for _, ailing in ipairs({false, true}) do
              NOW = NOW + 60000000; Chain.reset()
              local held = ailing and {[STATUS.poison]=true, [STATUS.slow]=true, [STATUS.haste]=true, [STATUS.protect]=true} or nil
              local who = pair(index, {hp=400, maxHp=1000, status=ailing and {[STATUS.blind]=true, [STATUS.shell]=true} or nil})
              local ally = hero(1, 3, {hp=0, maxHp=1000, status={[STATUS.ko]=true}})
              local foe = enemy({status=held, charge=100, resist=0})
              foe.level = 12
              enemy({address=901, id=10, x=3}); sit()
              local ok, f = pcall(use, who, foe, 3)
              assert(ok, S.PAIRS[index].title .. ': ' .. tostring(f))
              assert(f.target.removedHp > 0, S.PAIRS[index].title)
            end
          end
        ''')

    def test_a_fallen_ally_stands_up_with_half_its_hp(self):
        got = self.run_lua(self.SCENE + '''
          local who, ally = pair(1), hero(1, 3, {hp=0, maxHp=1000, status={[STATUS.ko]=true}}); sit()
          local order = {}
          local remove, heal = helpers.removeStatusEffect, helpers.modifyHp
          helpers.removeStatusEffect = function(u, id) order[#order + 1] = 'status ' .. id; return remove(u, id) end
          helpers.modifyHp = function(by, u, n, ...) order[#order + 1] = 'hp ' .. n; return heal(by, u, n, ...) end
          use(who, enemy(), 3)
          return table.concat(order, ', ')
        ''')
        self.assertEqual(got, 'status 0, hp 500')

    def test_the_price_of_hellgate_never_fells_its_user(self):
        got = self.run_lua(self.SCENE + '''
          local paid = {}
          helpers.modifyHp = function(_, u, n) paid[#paid + 1] = n end
          use(pair(14, {hp=1000, maxHp=1000}), (function() local e = enemy(); sit(); return e end)(), 3)
          use(pair(14, {hp=30, maxHp=1000}), enemy(), 3)
          return paid[1], paid[2]
        ''')
        self.assertEqual(got, (-200, -29))

    def test_a_breaking_skill_stops_only_a_move_that_can_be_stopped(self):
        got = self.run_lua(self.SCENE + '''
          local who, foe = pair(12), enemy(); sit()
          local at, out = works[foe.address].address + 0xB90, {}
          for i, flags in ipairs({0, 1 << 10, 1 << 10 | 1 << 15}) do
            BLOCK[at] = flags; use(who, foe, 3); out[i] = BLOCK[at]
          end
          return table.unpack(out)
        ''')
        self.assertEqual(got, (0, 1 << 10 | 1 << 13, 1 << 10 | 1 << 15))

    def test_death_s_whisper_fells_only_ordinary_foes_that_can_die_of_it(self):
        got = self.run_lua(self.SCENE + '''
          local who = pair(36); sit()
          local function dealt(t) return use(who, enemy(t), 3).target.removedHp end
          return dealt({hp=20000}), dealt({hp=20000, immune={STATUS.ko}}) < 20000, dealt({hp=40000}) < 20000
        ''')
        self.assertEqual(got, (20000, True, True))

    def test_the_pair_s_skill_waits_for_its_second_charge(self):
        got = self.run_lua(RowTest.OWNED + self.SCENE + '''
          pair(3); sit(); licences(0, 7, 0, 0)
          local function count(charges)
            BYTES[1008 + 0x4E], BLOCK[1008 + 0x48] = charges, 500
            local list = S.ready(0); return list and #list or 0
          end
          return count(0), count(1), count(2)
        ''')
        self.assertEqual(got, (0, 2, 3))


class DamageTest(SkillWorld):
    def test_the_log_follows_the_number_over_the_foe_for_three_seconds(self):
        lines = self.run_lua('''
          local knight, foe = hero(0, 4), enemy(); sit()
          local said, wide, old = {}, memory.u64, print
          print = function(s) said[#said + 1] = s end
          local actor = helpers.getBattleUnitWork(foe.address) + 0x10
          memory.u64 = setmetatable({}, {__index = function(_, at)
            if at == actor or at == 0x600000 + 3 * 0x50 then return 0xABC end
            if at == S.NUMBERS then return 0x600000 end
            return wide[at]
          end})
          local age = 0x600000 + 3 * 0x50 + 0x38
          memory.u16[age] = 7
          BLOCK[S.NUMBER_ALPHA] = 0x3F800000
          use(knight, foe)
          for i = 1, 20 do
            if i == 3 then memory.u16[age] = 9 end
            if i == 6 then BLOCK[S.NUMBER_ALPHA] = 0 end
            sit()
          end
          print = old
          local n, line = 0, nil
          for _, s in ipairs(said) do if s:find('number', 1, true) then n, line = n + 1, s end end
          return n .. ' ' .. tostring(line)
        ''')
        self.assertEqual(lines, '1 Legacy class skills: number over the foe: 7@3F800000 x2, 9@3F800000 x3, 9@00000000 x7')

    def test_the_blow_is_the_share_of_an_ordinary_hit(self):
        want = {1: 200, 3: 150, 4: 175, 6: 150, 7: 200, 8: 150, 10: 200, 11: 150, 0: 100}
        for job, damage in want.items():
            with self.subTest(job=job):
                self.assertEqual(self.run_lua(f'local c = hero(0, {job}); sit(); return use(c, enemy()).target.removedHp'), damage)

    def test_gunner_ignores_defense_and_hits_a_staggered_foe_harder(self):
        got = self.run_lua('''
          local gunner, foe = hero(0, 2), enemy(); sit()
          local plain = use(gunner, foe).target.removedHp
          later(30)
          R.stagger(foe.address, 5, classes, helpers)
          return plain, use(gunner, foe).target.removedHp
        ''')
        self.assertEqual(got, (262, 337))

    def test_mystic_is_measured_against_magick_resist(self):
        self.assertEqual(self.run_lua('''
          local mystic = hero(0, 5); sit()
          return use(mystic, enemy({defense=140, resist=0})).target.removedHp
        '''), 300)

    def test_hunter_counts_up_to_three_states(self):
        got = self.run_lua('''
          local hunter = hero(0, 8); sit()
          local out = {}
          for i, list in ipairs({{}, {'blind'}, {'blind', 'poison'}, {'blind', 'poison', 'slow', 'sap'}}) do
            out[i] = use(hunter, enemy({address=900 + i, id=9 + i}), 1, {status=list}).target.removedHp
          end
          return table.unpack(out)
        ''')
        self.assertEqual(got, (150, 175, 200, 225))

    def test_weak_and_half_scale_the_element(self):
        got = self.run_lua('''
          local knight = hero(0, 4); sit()
          return use(knight, enemy({weak='holy'})).target.removedHp,
                 use(knight, enemy({address=901, id=10, half='holy'})).target.removedHp
        ''')
        self.assertEqual(got, (350, 87))

    def test_an_immune_or_absorbing_foe_takes_the_plain_blow_and_keeps_no_element(self):
        got = self.run_lua('''
          local knight = hero(0, 4); sit()
          local out = {}
          for i, how in ipairs({'immune', 'absorb'}) do
            local foe = enemy({address=900 + i, id=9 + i, [how]='holy'})
            local f = use(knight, foe)
            out[#out + 1], out[#out + 2] = f.target.removedHp, Chain.state(foe.address, foe.maxHp, foe.level, R.playClock()) == nil
          end
          return table.unpack(out)
        ''')
        self.assertEqual(got, (175, True, 175, True))

    def test_oil_triples_a_fire_skill_only(self):
        got = self.run_lua('''
          local gunner, knight = hero(0, 2), hero(1, 4, {weapon=0x1007}); sit()
          return use(gunner, enemy({address=901, id=10}), 1, {status={'oil'}}).target.removedHp,
                 use(knight, enemy({address=902, id=11}), 1, {status={'oil'}}).target.removedHp
        ''')
        self.assertEqual(got, (787, 175))

    def test_a_reversed_foe_is_healed_and_starts_nothing(self):
        got = self.run_lua('''
          local knight, foe = hero(0, 4), enemy(); sit()
          local f = use(knight, foe, 1, {status={'reverse'}})
          return f.target.removedHp, f.target.addedHp, Chain.state(foe.address, foe.maxHp, foe.level, R.playClock()) == nil
        ''')
        self.assertEqual(got, (-1, 175, True))

    def test_black_mage_uses_the_strongest_spell_it_owns(self):
        got = self.run_lua('''
          local mage = hero(0, 9); sit()
          local weak = S.spellPower(mage)
          SPELLS[0x301B] = true
          return weak, S.spellPower(mage)
        ''')
        self.assertEqual(got, (48, 103))


class EffectTest(SkillWorld):
    def test_knight_draws_foes_and_lancer_disables(self):
        got = self.run_lua('''
          local knight, lancer = hero(0, 4), hero(1, 1); sit()
          local a, b = use(knight, enemy()), use(lancer, enemy({address=901, id=10}))
          return a.caster.addedStatusEffects[STATUS.lure], b.target.addedStatusEffects[STATUS.disable],
                 b.target.statusEffectDurations[STATUS.disable]
        ''')
        self.assertEqual(got, (1, 1, 50))

    def test_a_foe_immune_to_disable_is_staggered_instead(self):
        added, staggered = self.run_lua('''
          local lancer, foe = hero(0, 1), enemy({immune={STATUS.disable}, charge=100}); sit()
          local f = use(lancer, foe)
          return f.target.addedStatusEffects[STATUS.disable], (R.foeStaggered(foe.address, classes, helpers))
        ''')
        self.assertEqual(added, 0)
        self.assertTrue(staggered)

    def test_warrior_breaks_for_twenty_seconds(self):
        got = self.run_lua('''
          local warrior, foe = hero(0, 7), enemy(); sit()
          use(warrior, foe)
          later(19); local held = R.isBroken(foe, R.playClock())
          later(2)
          return held, R.isBroken(foe, R.playClock())
        ''')
        self.assertEqual(got, (True, False))

    def test_green_mage_burns_mp_and_less_on_a_boss(self):
        got = self.run_lua('''
          local mage = hero(0, 3); sit()
          return use(mage, enemy()).target.removedMp, use(mage, enemy({address=901, id=10, name='bossy'})).target.removedMp,
                 use(mage, enemy({address=902, id=11, mp=5})).target.removedMp
        ''')
        self.assertEqual(got, (40, 20, 5))

    def test_vossler_and_king_bomb_count_as_bosses(self):
        got = self.run_lua('''
          local mage = hero(0, 3); sit()
          return use(mage, enemy({name=16399})).target.removedMp, use(mage, enemy({address=901, id=10, name=16859})).target.removedMp
        ''')
        self.assertEqual(got, (20, 20))

    def test_a_foe_without_mp_shows_no_burn(self):
        self.assertNotEqual(self.run_lua('''
          local mage = hero(0, 3); sit()
          return use(mage, enemy({maxMp=0, mp=0})).target.mpUpdateState
        '''), 1)

    def test_mystic_peaks_the_counter_only_with_a_pole(self):
        got = self.run_lua('''
          local calls, real = 0, Family.peakFlow
          Family.peakFlow = function(...) calls = calls + 1 return real(...) end
          Family.deps = function() return {category=function(u) return u.pole and 'pole' or 'sword' end} end
          local mystic = hero(0, 5); sit()
          use(mystic, enemy()); local bare = calls
          mystic.pole = true; use(mystic, enemy())
          return bare, calls
        ''')
        self.assertEqual(got, (0, 1))

    def test_white_mage_heals_the_party_a_fifth(self):
        self.assertEqual(self.run_lua('''
          local mage = hero(0, 0); hero(1, 4, {hp=100}); sit()
          use(mage, enemy())
          return keeps[1000 + 8 + 0x1C8].currentHp
        '''), 300)

    def test_time_mage_gives_the_party_haste_and_twice_as_long_on_a_slowed_foe(self):
        got = self.run_lua('''
          local mage, knight = hero(0, 6), hero(1, 4)
          local seen = {}
          helpers.addStatusEffect = function(by, unit, id, duration)
            seen[#seen + 1] = (unit == mage.address and 'mage' or unit == knight.address and 'knight' or '?') .. ' ' .. id
              .. ' ' .. duration / helpers.getStatusEffectDuration(by, id)
          end
          sit(); use(mage, enemy()); use(mage, enemy({address=901, id=10, has={[STATUS.slow]=50}}))
          return table.concat(seen, ', ')
        ''')
        self.assertEqual(got, 'mage 20 0.5, knight 20 0.5, mage 20 1.0, knight 20 1.0')

    def test_a_hit_shows_its_number_while_the_hud_is_hidden(self):
        self.assertEqual(self.run_lua('''
          local knight, seen = hero(0, 4), {}; sit()
          for i, status in ipairs({{}, {'reverse'}}) do
            memory.u8[0x01EFE31D] = 0
            use(knight, enemy({address=900 + i, id=9 + i}), 1, {status=status})
            seen[i] = memory.u8[0x01EFE31D]
          end
          return table.concat(seen, ' ')
        '''), '2 2', 'damage, and healing on a Reversed foe')

    def test_black_mage_splashes_near_foes_only(self):
        got = self.run_lua('''
          local mage = hero(0, 9)
          local foe, near, far = enemy({resist=0}), enemy({address=901, id=10, x=9}), enemy({address=902, id=11, x=11})
          R.seeFoe(near.address); R.seeFoe(far.address); sit()
          local hit = use(mage, foe).target.removedHp
          return hit > 0, near.maxHp - near.currentHp, far.maxHp - far.currentHp, hit
        ''')
        self.assertTrue(got[0])
        self.assertEqual(got[2], 0)
        self.assertAlmostEqual(got[1], got[3] / 2, delta=1)

    def test_the_splash_leaves_out_foes_that_shrug_off_the_element(self):
        got = self.run_lua('''
          local mage = hero(0, 9)
          local foe, proof, eater, frail = enemy({resist=0}), enemy({address=901, id=10, x=2, immune='fire'}),
            enemy({address=902, id=11, x=3, absorb='fire'}), enemy({address=903, id=12, x=4})
          for _, f in ipairs({proof, eater, frail}) do R.seeFoe(f.address) end
          sit(); use(mage, foe)
          return proof.maxHp - proof.currentHp, eater.maxHp - eater.currentHp, frail.currentHp < frail.maxHp
        ''')
        self.assertEqual(got, (0, 0, True))

    def test_chemist_copies_ailments_to_two_near_foes(self):
        got = self.run_lua('''
          local chemist = hero(0, 11)
          local foe = enemy({has={[STATUS.slow]=80}})
          local out = {}
          for i = 1, 3 do local f = enemy({address=900 + i, id=9 + i, x=i}); R.seeFoe(f.address); out[i] = f end
          sit(); use(chemist, foe)
          for i = 1, 3 do out[i] = out[i].temporaryStatusEffects[STATUS.slow] == 1 and out[i].statusEffectDurations[STATUS.slow] or 0 end
          return table.unpack(out)
        ''')
        self.assertEqual(got, (40, 40, 0))


class ChainTest(SkillWorld):
    def test_two_players_close_a_finisher(self):
        got = self.run_lua('''
          local knight, gunner, foe = hero(0, 4), hero(1, 2), enemy({has={[STATUS.haste]=50}}); sit()
          use(knight, foe); later(2)
          local f = use(gunner, foe)
          return f.target.removedHp, f.target.removedStatusEffects[STATUS.haste], S.hud(R.playClock()).foes[1].code
        ''')
        self.assertEqual(got, (int(262.5 + 0.5 * (175 + 262.5) / 2), 1, 9))

    def test_the_finisher_adds_a_quarter_to_one_matching_spell_per_member(self):
        got = self.run_lua('''
          local knight, gunner, foe = hero(0, 4), hero(1, 2), enemy(); sit()
          use(knight, foe); later(1); use(gunner, foe); later(1)
          local a = spell(gunner, foe, 18, 1000).target.removedHp
          local b = spell(gunner, foe, 18, 1000).target.removedHp
          local c = spell(knight, foe, 20, 1000).target.removedHp
          return a, b, c
        ''')
        self.assertEqual(got, (1250, 1000, 1000))

    def test_the_hud_offers_the_finisher_to_a_member_who_can_pay(self):
        got = self.run_lua('''
          local knight, gunner, foe = hero(0, 4), hero(1, 2), enemy(); sit()
          use(knight, foe)
          local none = S.hud(R.playClock()).members[1]
          local plain = memory.u8
          memory.u8 = setmetatable({}, {__index=function(_, at) if at == 1000 + 8 + 0x1C8 + 0x4E or at == 1000 + 8 + 0x1C8 + 0x194 then return 1 end return plain[at] end})
          BLOCK[1000 + 8 + 0x1C8 + 0x48] = 500
          return none, S.hud(R.playClock()).members[1]
        ''')
        self.assertEqual(got, (None, 9))


class GearTest(SkillWorld):
    """Pieces that change their wearer's class skills."""
    WEAR = """
      function wear(member, id, slot) memory.u16[member.address + 0x50 + (slot or 0) * 2] = id end
      MASAMUNE, BURNING_BOW, HOLY_LANCE, GENJI_SHIELD, TRANGO = 0x1022, 0x104A, 0x1032, 0x10D5, 0x10B1
      MAGI, RANCOR, DEMON_SHIELD, FOMALHAUT, LORDLY, GRAND = 0x108A, 0x115F, 0x10D8, 0x1061, 0x1141, 0x1153
    """

    def run_lua(self, code):
        return super().run_lua(self.WEAR + code)

    def test_a_piece_lets_its_wearer_finish_with_its_element_only(self):
        got = self.run_lua('''
          local knight, lancer, foe = hero(0, 4), hero(1, 1), enemy(); wear(lancer, BURNING_BOW); sit()
          use(knight, foe); later(1); use(lancer, foe)
          local finished = S.hud(R.playClock()).foes[1].code
          Chain.reset()
          use(lancer, foe); later(1)
          return finished, S.hud(R.playClock()).foes[1].code
        ''')
        self.assertEqual(got, (9, 2), 'inferno; the skill itself stays Lightning')

    def test_one_member_chains_alone_with_the_masamune(self):
        for worn, want in (('MASAMUNE', 9), ('0', 1)):
            got = self.run_lua(f'''
              local me, foe = hero(0, 4, {{job2=2}}), enemy(); wear(me, {worn}); sit()
              use(me, foe); later(1); use(me, foe, 2)
              return S.hud(R.playClock()).foes[1].code
            ''')
            self.assertEqual(got, want, worn)

    def test_the_chain_waits_longer_after_the_genji_shield(self):
        got = self.run_lua('''
          local knight, gunner, foe = hero(0, 4), hero(1, 2), enemy(); wear(knight, GENJI_SHIELD, 1); sit()
          use(knight, foe); later(10); use(gunner, foe)
          local waited = S.hud(R.playClock()).foes[1].code
          later(10)
          return waited, #S.hud(R.playClock()).foes
        ''')
        self.assertEqual(got, (9, 0))

    def test_a_finisher_pays_one_charge_back(self):
        got = self.run_lua('''
          local knight, gunner, foe = hero(0, 4), hero(1, 2), enemy(); wear(knight, TRANGO); wear(gunner, TRANGO); sit()
          use(knight, foe); later(1); use(gunner, foe)
          return MIST[knight.address], MIST[gunner.address] == gunner.maxMp
        ''')
        self.assertEqual(got, (None, True))

    def test_what_a_piece_adds_comes_on_top(self):
        got = self.run_lua('''
          local lancer, foe = hero(0, 1), enemy({has={[STATUS.haste]=50}}); sit()
          local function time(f) return f.target.addedStatusEffectDurations and f.target.addedStatusEffectDurations[STATUS.disable] end
          local plain = use(lancer, foe)
          local kept = plain.target.removedStatusEffects[STATUS.haste]
          wear(lancer, DEMON_SHIELD, 1)
          local shield = use(lancer, foe)
          return kept, shield.target.removedStatusEffects[STATUS.haste], S.with({splash = 0.5}, {splash = 0.5}).splash,
            S.with({missing = 1.5}, {missing = 1}).missing, #S.with({party = {'shell'}}, {party = {'protect'}}).party
        ''')
        self.assertEqual(got, (0, 1, 1.0, 1.5, 2))

    def test_the_masamune_ends_a_chain_like_everybody_else(self):
        got = self.run_lua('''
          local me, foe = hero(0, 4, {job2=2}), enemy(); wear(me, MASAMUNE); sit()
          local seen = {}
          for i = 1, 12 do use(me, foe, i % 2 + 1); later(1); seen[i] = (S.hud(R.playClock()).foes[1] or {code=0}).code end
          return table.concat(seen, ' ')
        ''')
        self.assertEqual(got.split()[1:].count('9'), len([c for c in got.split() if c == '9']))
        self.assertEqual(set(got.split()[1:8]), {'9'}, 'one finisher, and nothing links behind it')

    def test_the_bracelet_staggers_the_target_only(self):
        got = self.run_lua('''
          local lancer, foe, near = hero(0, 1), enemy(), enemy({address=1300, id=10, x=3}); wear(lancer, RANCOR, 4); sit()
          local hit, plain = {}, R.stagger
          R.stagger = function(address, ...) hit[#hit + 1] = address; return plain(address, ...) end
          use(lancer, foe)
          R.stagger = plain
          return #hit, hit[1] == foe.address
        ''')
        self.assertEqual(got, (1, True))

    def test_every_piece_works_with_every_skill(self):
        got = self.run_lua('''
          local n = 0
          for id in pairs(S.GEAR) do
            for job = 0, 11 do
              for job2 = 0, 11 do
                if job ~= job2 then
                  local me = hero(0, job, {job2=job2}); hero(1, 2)
                  local foe, near = enemy({has={[STATUS.haste]=50, [STATUS.poison]=50}}), enemy({address=1300, id=10, x=3})
                  wear(me, id); sit(); use(me, foe, 3); n = n + 1
                end
              end
            end
          end
          return n
        ''')
        self.assertEqual(got, 19 * 132)

    def test_each_piece_says_what_it_does(self):
        notes = json.loads((Path(__file__).resolve().parents[1] / 'patches/item_notes.json').read_text(encoding='utf-8'))['notes']
        for piece in self.run_lua('local out = {} for id in pairs(S.GEAR) do out[#out + 1] = id end return table.unpack(out)'):
            self.assertRegex(notes[str(piece)], 'class skill|chain')


class AnswerTest(SkillWorld):
    """What an ally could answer with, and whose landing counts as a player's."""
    READY = '''
      function pays(id) BARS = BARS or {}; BARS[1000 + 8 + id * 0x1C8 + 0x4E] = 1; BARS[1000 + 8 + id * 0x1C8 + 0x196] = 2; BLOCK[1000 + 8 + id * 0x1C8 + 0x48] = 500 end
      local plain = memory.u8
      memory.u8 = setmetatable({}, {__index=function(_, at) return BARS and BARS[at] or plain[at] end})
      BLOCK64 = {}
      local wide = memory.u64
      memory.u64 = setmetatable({}, {__index=function(_, at) return BLOCK64[at] or wide[at] end,
                                     __newindex=function(_, at, v) BLOCK64[at] = v end})
    '''

    def test_an_ally_that_can_pay_is_offered_and_the_opener_is_not(self):
        got = self.run_lua(self.READY + '''
          local knight, foe = hero(0, 4), enemy(); hero(1, 2); hero(2, 8); pays(0); pays(1); sit()
          use(knight, foe); later(1)
          local list = S.answers(R.playClock())
          return #list, list[1].member, list[1].action, list[1].handle, list[1].step
        ''')
        self.assertEqual(got, (1, 1, 220, 77, 1))

    def test_a_charge_from_an_esper_alone_is_not_offered(self):
        got = self.run_lua(self.READY + '''
          local knight, foe = hero(0, 4), enemy(); hero(1, 2); pays(1); sit()
          BARS[1000 + 8 + 0x1C8 + 0x196] = 0xFC
          use(knight, foe); later(1)
          return #S.answers(R.playClock()), S.hud(R.playClock()).members[1]
        ''')
        self.assertEqual(got, (0, None))

    def test_a_fallen_foe_takes_no_answer_from_a_living_one(self):
        got = self.run_lua(self.READY + '''
          local knight, foe, fallen = hero(0, 4), enemy(), enemy({address=901, id=10}); hero(1, 2); local other = hero(2, 4); pays(1); sit()
          works[901].focusIdentifier = 88
          use(knight, foe); later(1); use(other, fallen); fallen.currentHp = 0; later(1)
          local list, view = S.answers(R.playClock()), S.hud(R.playClock())
          return #list, list[1] and list[1].handle, #view.foes
        ''')
        self.assertEqual(got, (1, 77, 1))

    def test_the_latest_chain_is_answered_whatever_its_window(self):
        got = self.run_lua(GearTest.WEAR + self.READY + '''
          local knight, gunner = hero(0, 4), hero(1, 2); hero(2, 4); pays(2)
          local a, b = enemy(), enemy({address=901, id=10}); wear(knight, GENJI_SHIELD, 1); sit()
          works[901].focusIdentifier = 88
          use(knight, a); later(3); use(gunner, b); later(1)
          local list = S.answers(R.playClock())
          return #list, list[1] and list[1].handle
        ''')
        self.assertEqual(got, (1, 88))

    def test_an_order_counts_for_one_skill(self):
        got = self.run_lua(self.READY + '''
          local knight, foe = hero(0, 4), enemy(); hero(1, 2); pays(1); sit(); S.publish(R.playClock())
          BLOCK[0x900000 + S.SHARE.ASKED] = 0 | 208 << 16
          memory.u64[0x900000 + S.SHARE.ASKED_AT] = event.getClock()
          use(knight, enemy({address=905, id=12})); later(10)
          use(knight, foe); later(1)
          return #S.answers(R.playClock())
        ''')
        self.assertEqual(got, 1)

    def test_nobody_is_offered_when_the_switch_is_off(self):
        self.assertEqual(self.run_lua(self.READY + '''
          local knight, foe = hero(0, 4), enemy(); hero(1, 2); pays(1); sit()
          FLAGS['IvaliceLegacy.skills.allies'] = 1; sit()
          FLAGS['IvaliceLegacy.skills.allies'] = 2; sit()
          use(knight, foe); later(1)
          return #S.answers(R.playClock())
        '''), 0)

    def test_a_chain_an_ally_opened_is_not_answered(self):
        self.assertEqual(self.run_lua(self.READY + '''
          local knight, foe = hero(0, 4), enemy(); hero(1, 2); pays(1); sit(); S.publish(R.playClock())
          BLOCK[0x900000 + S.SHARE.ASKED] = 0 | 208 << 16
          memory.u64[0x900000 + S.SHARE.ASKED_AT] = event.getClock()
          use(knight, foe); later(1)
          return #S.answers(R.playClock())
        '''), 0)

    def test_the_block_carries_the_offer(self):
        got = self.run_lua(self.READY + '''
          local knight, foe = hero(0, 4), enemy(); hero(1, 2); pays(1); sit()
          use(knight, foe); later(1)
          local at = 0x900000
          local head = BLOCK[at + 16]
          return BLOCK[at + 8], head & 0xFF, head >> 8 & 0xFF, head >> 16, BLOCK[at + 20], BLOCK[at + 4] % 2
        ''')
        self.assertEqual(got, (1, 1, 1, 220, 77, 0))


class AdapterTest(SkillWorld):
    LOAD = '''
      sources['scripts/TheInsurgentsForge/functions/104.lua'] = 'return function() return "game" end'
      sources['scripts/IvaliceLegacy/signature_skills.lua'] = SKILLS
      rawset(_G, 'IvaliceLegacySignature', nil)
      local hit = load(ADAPTER, '@adapter', 't', _ENV)()
    '''

    def run_lua(self, code):
        return super().run_lua(f'ADAPTER = [==[{prototype("forge_signature_104")}]==]' + code)

    def test_an_unfilled_row_keeps_the_original_hit(self):
        self.assertEqual(self.run_lua(self.LOAD + '''
          local knight, foe = hero(0, 4), enemy()
          return hit(F({action=208}), knight, foe, STEPS, classes, helpers)
        '''), 'game')

    def test_a_failed_hit_falls_back_and_says_so(self):
        got = self.run_lua(self.LOAD + '''
          S = rawget(_G, 'IvaliceLegacySignature')
          local knight, foe = hero(0, 4), enemy(); sit()
          S.strike = function() error('broken') end
          return hit(F({action=208}), knight, foe, STEPS, classes, helpers), said('hit failed')
        ''')
        self.assertEqual(got, ('game', True))

    def test_the_original_stays_when_the_script_cannot_load(self):
        self.assertEqual(self.run_lua(self.LOAD.replace('= SKILLS', '= "error(1)"') + '''
          return hit(F({action=208}), hero(0, 4), enemy(), STEPS, classes, helpers)
        '''), 'game')


class GaugeTest(SkillWorld):
    def test_attacks_fill_the_gauge_and_keep_the_fraction(self):
        got = self.run_lua('''
          local knight, foe = hero(0, 4, {maxMp=100}), enemy(); sit()
          hit(knight, foe); local one = MIST[knight.address]
          later(2); hit(knight, foe); later(2); hit(knight, foe)
          return one, MIST[knight.address]
        ''')
        self.assertEqual(got, (4, 14))

    def test_a_combo_counts_once(self):
        self.assertEqual(self.run_lua('''
          local knight, foe = hero(0, 4, {maxMp=100}), enemy(); sit()
          hit(knight, foe); hit(knight, foe, {combo=1}); hit(knight, foe, {combo=2})
          return MIST[knight.address]
        '''), 4)

    def test_nothing_is_added_while_the_skills_are_off(self):
        self.assertIsNone(self.run_lua('''
          FLAGS['IvaliceLegacy.skills.site'] = 0
          local knight, foe = hero(0, 4, {maxMp=100}), enemy(); sit()
          hit(knight, foe)
          return MIST[knight.address]
        '''))


@unittest.skipUnless(D.installed(f'{D.SCRIPTS}/TheInsurgentsForge/functions/113.lua'), D.SKIP_REASON)
class ForgeStepTest(DamageTest):
    """The same damage through the installed Forge's own steps; only the weapon's power roll is fixed."""
    FORGE = True

    def run_lua(self, code):
        return super().run_lua('''
          STEPS[65] = function(f, c, t) f.power, f.multiplier, f.modifier = 1, c.attackPower, t.defense end
        ''' + code)


if __name__ == '__main__':
    unittest.main()
