-- Class skills: each job's skill, and that of the pair, sits on its member's Quickening rows, costs Mist and links into chains.
local S = {version = '0.1.0'}
local Chain = assert(loadfile('scripts/IvaliceLegacy/signature_chain.lua', 't', _ENV))()
S.Chain = Chain

local FIRE, LIGHTNING, ICE, EARTH, WATER, WIND, HOLY, DARK = 1, 2, 4, 8, 16, 32, 64, 128
local SECOND = 1000000
S.ATTACK = 150
S.FIRST, S.LAST = 208, 225
S.ROWS = {[0] = 208, [1] = 220, [2] = 211, [3] = 214, [4] = 217, [5] = 223}  -- party member -> its first of three rows
S.HELP_BATTLE, S.HELP_MENU = 4322, 10251  -- section 14 help ids of job 0's skill; the other jobs and the pairs follow
S.NAME = 545            -- section 14 name id of job 0's skill
S.FIRST_PAIR = 12       -- skills are numbered like the Proficiency lines: 12 jobs, then 66 pairs
S.NEAR = 10            -- metres
S.TICK_MS = 250
S.COMBO_WINDOW = 350000
S.SPELL_BONUS = 1.25
S.ASKED_WINDOW = 15 * SECOND

-- By line id. cast: battle effect with a hit moment; body: 0 weapon swing, 1 cast, 2 item throw; strike: share of an ordinary hit.
S.SKILLS = {
  [0] = {title = "Saint's Mercy", element = HOLY, cast = 94, body = 1, aura = 1, strike = 1.0, partyHeal = 0.2},
  [1] = {title = 'Levin Thrust', element = LIGHTNING, cast = 85, body = 0, aura = 5, strike = 2.0, foe = {'disable'}},
  [2] = {title = 'Piercing Flare', element = FIRE, cast = 341, body = 0, aura = 6, strike = 1.75, staggered = 2.25, pierces = true},
  [3] = {title = 'Soul Leech', element = DARK, cast = 90, body = 1, aura = 2, strike = 1.5, burn = 0.2, burnTough = 0.1},
  [4] = {title = 'Holy Bulwark', element = HOLY, cast = 370, body = 0, aura = 3, strike = 1.75, lure = 1},
  [5] = {title = 'Quaking Palm', element = EARTH, cast = 288, body = 0, aura = 7, strike = 2.0, magickResist = true,
         counterFor = 10 * SECOND},
  [6] = {title = 'Hastening Tide', element = WATER, cast = 88, body = 1, aura = 5, strike = 1.5, haste = 0.5, hasteHeld = 1},
  [7] = {title = 'Earthbreaker', element = EARTH, cast = 86, body = 0, aura = 7, strike = 2.0, breakFor = 20 * SECOND},
  [8] = {title = 'Gale Fangs', element = WIND, cast = 364, body = 0, aura = 4, strike = 1.5, perState = 0.25, states = 3},
  [9] = {title = 'Cinderfall', element = FIRE, cast = 93, body = 1, aura = 6, strike = 1.25, spell = true, splash = 0.5},
  [10] = {title = 'Winter Moon', element = ICE, cast = 84, body = 0, aura = 1, strike = 2.0, tireFor = 10 * SECOND},
  [11] = {title = 'Contagion', element = WATER, cast = 87, body = 2, aura = 8, strike = 1.5, spreadTo = 2, spreadTime = 0.5},
}
S.PAIRS = assert(loadfile('scripts/IvaliceLegacy/pair_skills.lua', 't', _ENV))()
for i, skill in pairs(S.PAIRS) do S.SKILLS[S.FIRST_PAIR + i] = skill end
-- What a worn piece adds to its wearer's class skills. also, twice and wait: rules of the chain; adds: fields of the skill.
S.GEAR = {
  [0x1006] = {also = DARK},       -- Blood Sword
  [0x100A] = {also = ICE},        -- Icebrand
  [0x104A] = {also = FIRE},       -- Burning Bow
  [0x103D] = {also = WIND},       -- Zephyr Pole
  [0x1032] = {also = HOLY},       -- Holy Lance
  [0x1089] = {also = LIGHTNING},  -- Cloud Staff
  [0x113B] = {also = WATER},      -- Jade Gown
  [0x113C] = {also = EARTH},      -- Gaia Gear
  [0x1022] = {twice = true},      -- Masamune
  [0x10D5] = {wait = 12 * SECOND},             -- Genji Shield
  [0x10B1] = {refund = true},                  -- Great Trango
  [0x108A] = {adds = {full = true}},           -- Staff of the Magi
  [0x115F] = {adds = {staggerFoe = true}},     -- Breaker's Armlet
  [0x1041] = {adds = {breaks = true}},         -- Whale Whisker
  [0x10D8] = {adds = {strip = true}},          -- Demon Shield
  [0x1061] = {adds = {splash = 0.5}},          -- Fomalhaut
  [0x1141] = {adds = {partyHeal = 0.1}},       -- Lordly Robes
  [0x112C] = {adds = {missing = 1}},           -- Brave Suit
  [0x1153] = {adds = {party = {'protect'}}},   -- Grand Armor
}
local WORN, WORN_SLOTS = 0x50, 5  -- u16 each: weapon, off hand, head, body, accessory

-- What the member with this record wears, put together. `also` is always there.
function S.gear(at, member)
  local out = {also = 0, adds = {}}
  local function wear(id)
    for key, v in pairs(S.GEAR[id] or {}) do
      if key == 'also' then out.also = out.also | v
      elseif key == 'adds' then for field, more in pairs(v) do out.adds[field] = more end
      else out[key] = v end
    end
  end
  for slot = 0, WORN_SLOTS - 1 do wear(memory.u16[at + WORN + slot * 2]) end
  wear(R.secondAccessory({identifier = member}))
  return out
end

-- A skill with the fields its wearer's gear adds: a share grows up to one attack, a list gets longer.
function S.with(skill, adds)
  if not next(adds) then return skill end
  local out = {}
  for key, v in pairs(skill) do out[key] = v end
  for key, more in pairs(adds) do
    local own = skill[key]
    if type(more) == 'number' then out[key] = math.max(own or 0, math.min(1, (own or 0) + more))
    elseif type(more) == 'table' and own then
      out[key] = table.move(more, 1, #more, #own + 1, table.move(own, 1, #own, 1, {}))
    else out[key] = more end
  end
  return out
end

S.HALF = 0.5  -- of a status's usual time
local function time(skill) return skill.full and 1 or S.HALF end
S.STRIP = {'haste', 'protect', 'shell', 'regen', 'reflect', 'bravery', 'faith'}
S.FINISH_HEAL, S.FINISH_BURN, S.FINISH_BURN_TOUGH, S.FINISH_SLOW = 0.1, 0.1, 0.05, 0.5

-- Forge's power function per weapon formula; formula 23 (axe, hammer, hand-bomb) damages through 126.
local POWER = {[20] = 65, [21] = 66, [22] = 67, [23] = 68, [24] = 69, [25] = 66, [26] = 65, [27] = 70, [28] = 71,
               [29] = 72, [64] = 65}

local R, Family  -- the shared runtimes, bound by S.attach
local env        -- Forge's classes and helpers, from the last formula
local logged = 0
local function log(text)
  if logged < 400 then logged = logged + 1; print('Legacy class skills: ' .. text) end
end

-- ---------------------------------------------------------------- rows
-- Row bytes: help 0, area 6, cost 0xA, flags1 0xC, element 0x13, body 0x1C, page 0x1E, aura 0x21, content 0x22, cast 0x24, flags2 0x2C, menu 0x2E, name 0x34.
S.ROW_SIZE = 0x3C
local NO_PAGE = 0xFF
local rowSkill, rowCost, filled, vanilla = {}, {}, {}, nil

function S.cost(line) return line >= S.FIRST_PAIR and 2 or 1 end
local function put16(b, at, v) b[at], b[at + 1] = v & 0xFF, v >> 8 end

-- The bytes of a member's row for this skill, or of an empty slot when line is nil. `own`: the row's vanilla bytes, whose
-- content and licence rule stay: the n-th skill needs the n-th licence.
function S.build(own, line)
  local b = {}
  for i = 0, S.ROW_SIZE - 1 do b[i] = own[i] end
  local skill = line and S.SKILLS[line]
  if not skill then b[0x1E] = NO_PAGE return b end
  put16(b, 0x00, S.HELP_BATTLE + line)
  b[0x06], b[0x0A] = 0, S.cost(line)
  b[0x0F] = b[0x0F] & ~0x40                                       -- no cinematic
  if skill.spell then b[0x0D] = b[0x0D] & ~0x40 | 0x20 end        -- stopped by magick immunity instead of physical
  b[0x13], b[0x1C], b[0x21] = skill.element, skill.body, skill.aura
  put16(b, 0x24, skill.cast)
  b[0x2D] = b[0x2D] | 0x01                                        -- the battle holds still
  put16(b, 0x2E, S.HELP_MENU + line)
  put16(b, 0x34, S.NAME + line)
  b[0x3A] = 0                                                     -- vanilla raises AI flag 15 on the foe: no big move could be broken
  return b
end

local function readRow(id)
  local row, b = bpack.section14[id], {}
  if not row then return nil end
  for i = 0, S.ROW_SIZE - 1 do
    b[i] = row.u8[i]
    if type(b[i]) ~= 'number' then return nil end
  end
  return b
end

local function word(b, at) return b[at] | b[at + 1] << 8 end
local function untouched(b, id)
  return b[0x08] == 92 and b[0x1E] == 6 and b[0x0F] & 0x40 ~= 0 and word(b, 0x22) == 0xC000 + id - S.FIRST
    and word(b, 0x24) == 210
end

-- The cinematic flag goes first when a skill comes in and last when the Quickening returns.
local function writeRow(id, b, back)
  local row = bpack.section14[id]
  if not back then row.u8[0x0F] = b[0x0F] end
  for i = 0, S.ROW_SIZE - 1 do
    if i ~= 0x0F and row.u8[i] ~= b[i] then row.u8[i] = b[i] end
  end
  if back then row.u8[0x0F] = b[0x0F] end
end

local MEMBER_KEEP, JOB1, JOB2 = 0x320A40, 0x1C3, 0x1C4
local function jobsOf(member)
  local ok, keep = pcall(memory.execute, MEMBER_KEEP, memory.arg.pointer, memory.arg.s32, member)
  if not ok or type(keep) ~= 'number' or keep <= 0 then return nil end
  return memory.u8[keep + JOB1], memory.u8[keep + JOB2]
end

local ROOT, RECORD, PARTY = 0x02EBF190, 0x1C8, 0x5A5A
local function activeMembers()
  local out, root = {}, memory.u64[ROOT]
  if type(root) ~= 'number' or root <= 0 then return out end
  for i = 0, 3 do
    local id = memory.u16[root + PARTY + i * 2]
    if id <= 5 then out[#out + 1] = id end
  end
  return out
end

local PRESENTATION = 0x022C2160  -- 5 or 6 while a Quickening or Esper scene runs
local BATTLE_WORK, CURRENT, SENT, WAITS = 0x31B860, 0x714, 0xBA0, 1 << 14
local function ours(action) return action >= S.FIRST and action <= S.LAST end
-- Whether a skill is on its way. SENT keeps the last menu order for good; only the WAITS bit says it has yet to start.
local function busy()
  local scene = memory.u32[PRESENTATION]
  if scene == 5 or scene == 6 then return true end
  for _, id in ipairs(activeMembers()) do
    local w = memory.execute(BATTLE_WORK, memory.arg.pointer, memory.arg.pointer, memory.u64[ROOT] + 8 + id * RECORD)
    if w ~= 0 and (ours(memory.u16[w + CURRENT]) or memory.u64[w] & WAITS ~= 0 and ours(memory.u16[w + SENT])) then return true end
  end
  return false
end

local function refuse(why)
  S.refused = why
  log('off: ' .. why)
end

-- Fills or gives back the eighteen rows; they change only between skills.
function S.fill(on)
  if S.refused or (not on and not next(filled)) then return end
  if not vanilla then
    local rows = {}
    for id = S.FIRST, S.LAST do
      rows[id] = readRow(id)
      if not rows[id] then return end
      if not untouched(rows[id], id) then return refuse('row ' .. id .. ' is not the Quickening it should be') end
    end
    vanilla = rows
  end
  local held
  for member, first in pairs(S.ROWS) do
    local job1, job2
    if on then job1, job2 = jobsOf(member) end
    local key = job1 and S.SKILLS[job1] and job1 .. ':' .. (job2 or 255) or nil
    local stale = false
    for slot = 1, 3 do
      local want = filled[member] and filled[member].cast[slot]
      if want and word({[0] = bpack.section14[first + slot - 1].u8[0x24], bpack.section14[first + slot - 1].u8[0x25]}, 0) ~= want then
        stale = true
      end
    end
    if stale or key ~= (filled[member] and filled[member].key) then
      if held == nil then held = busy() end
      if held then return end
      local cast = {}
      for slot = 1, 3 do
        local id = first + slot - 1
        local line = nil
        if key and slot == 1 then line = job1
        elseif key and S.SKILLS[job2] then line = slot == 2 and job2 or R.lineOf(job1, job2) end
        local b = key and S.build(vanilla[id], line) or vanilla[id]
        writeRow(id, b, key == nil)
        rowSkill[id], rowCost[id] = line and S.SKILLS[line] or nil, line and S.cost(line) or nil
        cast[slot] = word(b, 0x24)
      end
      filled[member] = key and {key = key, cast = cast} or nil
      log(string.format('member %d: %s', member, key and 'jobs ' .. key or 'Quickenings back'))
    end
  end
end
function S.skillOf(action) return rowSkill[action] end

local CONTENT_COUNT, ADD_CONTENT, QUICKENINGS = 0x309B60, 0x300B80, 0xC000
local LICENCES = 0x194
local paid = {}  -- member -> its Quickening licences when last looked at
-- Licences 0 to 17 of a member, the Quickenings, as bits.
local function licences(at)
  return memory.u8[at + LICENCES] | memory.u8[at + LICENCES + 1] << 8 | (memory.u8[at + LICENCES + 2] & 3) << 16
end

-- Saves from older versions can hold a Quickening licence without its ability. Grants the member's own ones.
function S.grantOwn()
  local root = memory.u64[ROOT]
  if type(root) ~= 'number' or root <= 0 then return end
  for member, first in pairs(S.ROWS) do
    local bits = licences(root + 8 + member * RECORD)
    if bits ~= paid[member] then
      paid[member] = bits
      local n = 0
      while bits ~= 0 do n, bits = n + (bits & 1), bits >> 1 end
      for slot = 0, math.min(n, 3) - 1 do
        local content = QUICKENINGS + first - S.FIRST + slot
        if memory.execute(CONTENT_COUNT, memory.arg.s32, memory.arg.u32, content) == 0 then
          memory.execute(ADD_CONTENT, memory.arg.s32, memory.arg.u32, content, memory.arg.s32, 1, memory.arg.s32, 0)
          log(string.format('member %d: Quickening %d granted', member, slot + 1))
        end
      end
    end
  end
end
function S.live() return next(filled) ~= nil end

-- ---------------------------------------------------------------- damage
local function matches(helpers, elements, affinity)
  return helpers.getElementalAffinitiesMatch(elements, affinity)
end

-- Whether a unit is hurt by the action's element at all.
local function takes(helpers, action, unit)
  local elements, held = bpack.section14[action].elements, unit.permanentElementalAffinities
  return not (matches(helpers, elements, held.immune) or matches(helpers, elements, held.absorb))
end

local MAY_USE = 0x323EC0
-- The power of the strongest attack spell a member may cast (Forge formulas 7 and 63); Fire's when it knows none.
function S.spellPower(caster)
  local best = 0
  for id = 0, 81 do
    local row = bpack.section14[id]
    if row and row.category == 1 and (row.formula == 7 or row.formula == 63) and row.power > best
       and memory.execute(CONTENT_COUNT, memory.arg.s32, memory.arg.u32, row.requiredContent) > 0
       and memory.execute(MAY_USE, memory.arg.s32, memory.arg.pointer, caster.address, memory.arg.u32, id) ~= 0 then
      best = row.power
    end
  end
  return best > 0 and best or bpack.section14[18].power
end

local function statesOn(status, broken, staggered)
  local n = (broken and 1 or 0) + (staggered and 1 or 0)
  for _, name in ipairs(R.Proficiency.LANDED) do
    if status[R.Proficiency.STATUS[name]] == 1 then n = n + 1 end
  end
  return n
end

-- One blow of the skill. Returns its damage before and after the element, or nil when the foe turned it into healing;
-- the third value says whether the foe took the element at all.
function S.strike(skill, formula, caster, target, functions, classes, helpers, share)
  local status = formula.target.statusEffects
  local oil = status.oil
  local step = 113
  status.oil = 0  -- Forge would add Oil for the weapon's element; the skill's own counts
  if skill.spell then
    local power = S.spellPower(caster)
    formula.power = ((caster.magickPower * (caster.magickPower + caster.level)) / 256) + 2
    formula.multiplier = power + helpers.getRandomNumber(math.floor(power * 100 / 8)) / 100
    formula.modifier = skill.pierces and 0 or target.magickResist
    functions[92](formula, caster, target, functions, classes, helpers)
    functions[93](formula, caster, target, functions, classes, helpers)
  else
    local weapon = bpack.section13[caster.weapon - 0x1000]
    functions[POWER[weapon.formula] or 65](formula, caster, target, functions, classes, helpers)
    functions[96](formula, caster, target, functions, classes, helpers)
    functions[97](formula, caster, target, functions, classes, helpers)
    if weapon.formula == 23 then step = 126 end
    if skill.pierces then formula.modifier = 0 elseif skill.magickResist then formula.modifier = target.magickResist end
  end
  status.oil = oil
  local power = formula.power * share
  local taken = takes(helpers, formula.action, target)
  local scale = 1
  if taken then
    formula.power = 1
    functions[95](formula, caster, target, functions, classes, helpers)
    scale = formula.power
    if oil == 1 and skill.element == FIRE then scale = scale * 3 end
  end
  formula.power = power
  functions[step](formula, caster, target, functions, classes, helpers)
  local plain = formula.target.removedHp
  if plain == -1 then return nil end
  return plain, plain * scale, taken
end

local function position(address, classes, helpers)
  local ok, x, y, z = pcall(function()
    local w = classes.getBattleUnitWork(helpers.getBattleUnitWork(address))
    local p = w.battleActorWork.battleActorModel.battleActorKeep.currentPosition
    return p.x, p.y, p.z
  end)
  if ok and type(x) == 'number' then return x, y, z end
end

-- Living foes within S.NEAR of this one, nearest first.
function S.near(foe, classes, helpers)
  local x, y, z = position(foe, classes, helpers)
  local out = {}
  if not x then return out end
  for _, other in ipairs(R.foes(classes, foe)) do
    local ox, oy, oz = position(other.address, classes, helpers)
    local far = ox and math.sqrt((ox - x) ^ 2 + (oy - y) ^ 2 + (oz - z) ^ 2)
    if far and far <= S.NEAR then out[#out + 1] = {address = other.address, far = far} end
  end
  table.sort(out, function(a, b) return a.far < b.far end)
  return out
end

local function push(a, op) a.others[#a.others + 1] = op end

local function heal(a, share, x)
  for _, p in ipairs(R.party(x.classes, x.helpers)) do
    push(a, {op = 'hp', unit = p.address, amount = math.floor(p.maxHp * share)})
  end
end

local function burn(a, share, x) a.targetMpLoss = (a.targetMpLoss or 0) + math.floor(x.target.maxMp * share) end

local function lands(x, name)
  local id = R.Proficiency.STATUS[name]
  return R.mayAdd(x.target, id, x.formula.target.statusEffects, x.helpers), id
end

local function stagger(x) R.stagger(x.target.address, x.caster.address, x.classes, x.helpers) end

local function each(names, fn)
  for _, name in ipairs(names or {}) do fn(R.Proficiency.STATUS[name], name) end
end

-- Active members who have fallen, by address and full HP.
function S.fallen(classes, helpers)
  local out = {}
  for i = 0, 3 do
    local id = helpers.getActivePartyMember(i)
    if type(id) == 'number' and id >= 0 and id <= 39 then
      local address = helpers.getBattleUnitKeep(id)
      local k = classes.getBattleUnitKeep(address)
      if k.maxHp > 0 and k.temporaryStatusEffects[R.Proficiency.STATUS.ko] == 1 then
        out[#out + 1] = {address = address, maxHp = k.maxHp}
      end
    end
  end
  return out
end

-- What a skill does for the party, on top of its damage.
local function helpParty(skill, a, x)
  local STATUS, caster = R.Proficiency.STATUS, x.caster
  local party = R.party(x.classes, x.helpers)
  if skill.partyHeal then heal(a, skill.partyHeal, x) end
  for _, p in ipairs(party) do
    each(skill.party, function(id) push(a, {op = 'add', unit = p.address, id = id, scale = time(skill)}) end)
    if skill.partyMp then push(a, {op = 'mp', unit = p.address, amount = math.floor(p.maxMp * skill.partyMp)}) end
    if skill.othersHeal and p.address ~= caster.address then
      push(a, {op = 'hp', unit = p.address, amount = math.floor(p.maxHp * skill.othersHeal)})
    end
    if skill.feed then push(a, {op = 'hp', unit = p.address, amount = math.floor(x.dealt * skill.feed)}) end
    if skill.quick then push(a, {op = 'quick', unit = p.address, fraction = skill.quick}) end
    local gone = 0
    each((skill.cure or skill.pass) and R.Proficiency.LANDED, function(id, name)
      if not p.status[name] or gone >= (skill.cure or 99) then return end
      gone = gone + 1
      push(a, {op = 'remove', unit = p.address, id = id})
      if skill.pass and lands(x, name) then a.targetAdd[id] = time(skill) end
    end)
    if skill.cureHeal and gone > 0 then
      push(a, {op = 'hp', unit = p.address, amount = math.floor(p.maxHp * skill.cureHeal * gone)})
    end
    each(skill.renewParty and R.Proficiency.BUFFS, function(id, name)
      if p.status[name] then push(a, {op = 'add', unit = p.address, id = id, scale = 1}) end
    end)
  end
  local down = skill.raise and S.fallen(x.classes, x.helpers)[1]
  if down then
    push(a, {op = 'remove', unit = down.address, id = STATUS.ko})
    push(a, {op = 'hp', unit = down.address, amount = math.max(1, math.floor(down.maxHp * skill.raise))})
  end
end

-- What it does to the foes near the one it hit.
local function reachNear(skill, a, x)
  local STATUS, target, caster = R.Proficiency.STATUS, x.target, x.caster
  if not (skill.splash or skill.spreadTo or skill.near or skill.stagger) then return end
  local near = x.near()
  for i, foe in ipairs(near) do
    local keep = x.classes.getBattleUnitKeep(foe.address)
    local counted = not skill.levels
    for _, n in ipairs(skill.levels or {}) do counted = counted or keep.level % n == 0 end
    if skill.splash and counted and takes(x.helpers, x.formula.action, keep) then
      push(a, {op = 'hp', unit = foe.address, amount = -math.max(1, math.floor(x.plain * skill.splash))})
    end
    each(skill.near, function(id) push(a, {op = 'add', unit = foe.address, id = id, scale = time(skill)}) end)
    if skill.breakNear then Family.noteBroken(keep, x.now, caster.address) end
    if skill.stagger then R.stagger(foe.address, caster.address, x.classes, x.helpers) end
    each(i <= (skill.spreadTo or 0) and R.Proficiency.LANDED, function(id)
      if target.temporaryStatusEffects[id] == 1 then
        local full = x.helpers.getStatusEffectDuration(caster.address, id)
        local left = math.min(full, target.statusEffectDurations[id])
        push(a, {op = 'add', unit = foe.address, id = id, scale = full > 0 and (skill.full and 1 or skill.spreadTime) * left / full or 1})
      end
    end)
  end
end

-- What the skill leaves behind, on top of its damage.
function S.leave(skill, a, x)
  local STATUS, target, caster = R.Proficiency.STATUS, x.target, x.caster
  a.targetRemove = a.targetRemove or {}
  a.casterAdd = {}
  each(skill.me, function(id) a.casterAdd[id] = time(skill) end)
  if skill.lure then
    a.casterAdd[STATUS.lure] = skill.lure
    Family.freshGuard(caster.address)
  end
  if skill.foe then
    local held = false
    each(skill.foe, function(_, name)
      local may, id = lands(x, name)
      if may then a.targetAdd[id], held = time(skill), true end
    end)
    if not held then stagger(x) end
  end
  if skill.stagger or skill.staggerFoe then stagger(x) end
  if skill.breakFor then Family.breakFor(target, x.now, caster.address, skill.breakFor) end
  if skill.tireFor then Family.tireFoe(target, x.now, skill.tireFor) end
  local deps = skill.counterFor and Family.deps()
  if deps and deps.category(caster) == 'pole' then Family.peakFlow(caster.address, x.now, skill.counterFor) end
  if skill.burn then burn(a, x.tough and skill.burnTough or skill.burn, x) end
  if skill.haste then
    local status = x.formula.target.statusEffects
    local held = status[STATUS.slow] == 1 or status[STATUS.stop] == 1 or x.staggered
    for _, p in ipairs(R.party(x.classes, x.helpers)) do
      push(a, {op = 'add', unit = p.address, id = STATUS.haste, scale = held and skill.hasteHeld or math.max(skill.haste, skill.full and 1 or 0)})
    end
  end
  local keeps = {}
  each(skill.take, function(id) keeps[id] = true end)
  each(skill.strip and S.STRIP or skill.take, function(id)
    if target.temporaryStatusEffects[id] ~= 1 then return end
    a.targetRemove[#a.targetRemove + 1] = id
    for _, p in ipairs(keeps[id] and R.party(x.classes, x.helpers) or {}) do
      push(a, {op = 'add', unit = p.address, id = id, scale = time(skill)})
    end
    if skill.mpPerBuff then push(a, {op = 'mp', unit = caster.address, amount = math.floor(caster.maxMp * skill.mpPerBuff)}) end
  end)
  if skill.renewFoe then
    a.targetRenew, a.renewScale = {}, 1
    each(R.Proficiency.LANDED, function(id) a.targetRenew[#a.targetRenew + 1] = id end)
  end
  if skill.drain then a.healHp = math.floor(x.dealt * skill.drain) end
  if skill.pay then
    push(a, {op = 'hp', unit = caster.address, amount = -math.min(math.floor(caster.maxHp * skill.pay), caster.currentHp - 1)})
  end
  if skill.again then a.casterCharge = 1 end
  local work = x.formula.target.battleUnitWork.address
  if skill.breaks then R.breakMove(work, target, caster) end
  if skill.unsteady then R.unsteady(work) end
  helpParty(skill, a, x)
  reachNear(skill, a, x)
end

-- The skill's share of an ordinary hit, for what the foe and the party carry now. Also the ailments it burns away.
function S.share(skill, x)
  local STATUS, status = R.Proficiency.STATUS, x.formula.target.statusEffects
  local caster, target, share = x.caster, x.target, skill.strike
  local broken = R.isBroken(target, x.now)
  if skill.staggered and x.staggered then share = skill.staggered end
  if skill.broken and broken then share = skill.broken end
  if skill.finish and target.currentHp <= target.maxHp * skill.under then share = skill.finish end
  if skill.held and (status[STATUS.stop] == 1 or status[STATUS.sleep] == 1 or status[STATUS.disable] == 1
     or status[STATUS.immobilize] == 1) then share = skill.held end
  if skill.perState then share = share + skill.perState * math.min(skill.states, statesOn(status, broken, x.staggered)) end
  if skill.missing then share = share + skill.missing * (1 - math.min(1, caster.currentHp / math.max(1, caster.maxHp))) end
  if skill.perFallen then share = share + skill.perFallen * #S.fallen(x.classes, x.helpers) end
  if skill.perFoe then share = share + skill.perFoe * math.min(skill.foes, #x.near()) end
  if skill.perLink then
    local chain = Chain.state(target.address, target.maxHp, target.level, x.now)
    share = share + skill.perLink * (chain and chain.step or 0)
  end
  local burnt = {}
  each(skill.burst and R.Proficiency.LANDED, function(id)
    if target.temporaryStatusEffects[id] == 1 and #burnt < skill.bursts then burnt[#burnt + 1] = id end
  end)
  return share + (skill.burst or 0) * #burnt, burnt
end

local FINISH = {
  inferno = function(a, x)
    for _, name in ipairs(S.STRIP) do
      local id = R.Proficiency.STATUS[name]
      if x.target.temporaryStatusEffects[id] == 1 then a.targetRemove[#a.targetRemove + 1] = id return end
    end
  end,
  windburst = function(_, x) stagger(x) end,
  cataclysm = function(_, x) Family.noteBroken(x.target, x.now, x.caster.address) end,
  torrent = function(a, x)
    local may, id = lands(x, 'slow')
    if may then a.targetAdd[id] = S.FINISH_SLOW end
  end,
  luminescence = function(a, x) heal(a, S.FINISH_HEAL, x) end,
  blackHole = function(a, x) burn(a, x.tough and S.FINISH_BURN_TOUGH or S.FINISH_BURN, x) end,
}
local TAG = {inferno = 'INFERNO', windburst = 'WINDBURST', cataclysm = 'CATACLYSM', torrent = 'TORRENT',
             luminescence = 'LUMINESCENCE', blackHole = 'BLACK_HOLE', arkBlast = 'ARK_BLAST'}

-- Forge 104 for a filled row: the blow, the chain, then what both leave. False when the row holds no class skill.
function S.hit(formula, caster, target, functions, classes, helpers)
  local skill = rowSkill[formula.action]
  local member = skill and caster.type == 0 and R.partyActor(caster)
  if not member then return false end
  env = {classes = classes, helpers = helpers}
  local gear = S.gear(caster.address, member)
  skill = S.with(skill, gear.adds)
  R.seeFoe(target.address)
  local x = {formula = formula, caster = caster, target = target, classes = classes, helpers = helpers,
             now = R.playClock(true), tough = R.isTough(target.address, classes, helpers),
             staggered = R.foeStaggered(target.address, classes, helpers)}
  local around
  x.near = function() around = around or S.near(target.address, classes, helpers) return around end
  local share, burnt = S.share(skill, x)
  local asked = S.asked(member, formula.action)
  local plain, damage, taken = S.strike(skill, formula, caster, target, functions, classes, helpers, share)
  if plain and skill.magick then
    local spell = {spell = true, element = skill.element}
    local more, moreDamage = S.strike(spell, formula, caster, target, functions, classes, helpers, skill.magick)
    plain, damage = plain + (more or 0), damage + (moreDamage or 0)
  end
  memory.u8[S.NUMBER_SHOWN] = 2
  if not plain then return true end
  x.plain = plain
  local link = taken and Chain.land({foe = target.address, hp = target.maxHp, level = target.level, member = member,
                                     element = skill.element, now = x.now, human = not asked,
                                     also = gear.also, twice = gear.twice, wait = gear.wait,
                                     strike = plain, tough = x.tough}) or {kind = 'none', bonus = 0, step = 0}
  S.handles[target.address] = formula.target.battleUnitWork.focusIdentifier
  x.dealt = math.floor(damage + link.bonus)
  if skill.fell and not x.tough and target.currentHp <= target.maxHp * skill.fell
     and target.permanentStatusEffectImmunities[R.Proficiency.STATUS.ko] ~= 1 then
    -- Forge 302 takes 30% off a hit on a foe with Stoneskin.
    local stone = formula.target.augments and formula.target.augments.stoneskin == 1
    x.dealt = math.max(x.dealt, stone and (target.currentHp * 10 + 6) // 7 or target.currentHp)
  end
  formula.target.removedHp = x.dealt
  local a = {others = {}, targetAdd = {}, targetRemove = burnt}
  S.leave(skill, a, x)
  if link.finisher then
    if FINISH[link.finisher] then FINISH[link.finisher](a, x) end
    Family.noteProc(TAG[link.finisher], target.address, event.getClock())
    if gear.refund then helpers.modifyMistCharges(caster.address, caster.maxMp) end
  end
  local lost = math.min(a.targetMpLoss or 0, target.currentMp)
  a.targetMpLoss = lost > 0 and lost or nil
  if skill.siphon and lost > 0 then push(a, {op = 'mp', unit = caster.address, amount = lost}) end
  R.apply(a, formula, caster, classes, helpers, target)
  R.run('windup104', function() R.windup(104, formula, caster, target) end)
  S.watchNumber(target.address, helpers)
  log(string.format('member %d %s: %d damage (%d before the element), %s%s step %d bonus %d', member, skill.title,
    formula.target.removedHp, math.floor(plain), link.kind, link.finisher and ' ' .. link.finisher or '', link.step, link.bonus))
  return true
end

-- ---------------------------------------------------------------- the gauge
local carry, lastHit, credited = {}, {}, {}

-- `percent` of one charge; the game itself adds the MP a hit hands back.
function S.credit(caster, percent, returned, helpers)
  local points = (carry[caster.address] or 0) + caster.maxMp * percent / 100 - math.max(0, returned or 0)
  local whole = math.max(0, math.floor(points))
  carry[caster.address] = math.max(0, points - whole)
  if whole > 0 then helpers.modifyMistCharges(caster.address, whole) end
end

local function firstOfAttack(formula, caster, target)
  local now, last = event.getClock(), lastHit[caster.address]
  lastHit[caster.address] = {at = now, target = target.address}
  if last and last.target == target.address and now - last.at < S.COMBO_WINDOW then return false end
  return formula.initialTargetPointer == 0 or formula.initialTargetPointer == target.address
end

local function spellHit(n, formula, caster, target, before)
  local row = bpack.section14[formula.action]
  if not row or row.category ~= 1 then return nil end
  if n == 170 then return formula.target.removedHp > 0 and row or nil end
  if n == 110 then return formula.target.addedHp > 0 and row or nil end
  for id = 0, 31 do
    if formula.target.addedStatusEffects[id] == 1 and not (before and before[id]) then return row end
  end
end

-- After Forge step n (165 weapon damage, 170 spell damage, 110 healing, 181 statuses) and before Proficiency's hook.
function S.landed(n, formula, caster, target, before, classes, helpers)
  if caster.type ~= 0 or not S.live() then return end
  local member = R.partyActor(caster)
  if not member then return end
  env = {classes = classes, helpers = helpers}
  if n == 165 then
    if formula.action ~= S.ATTACK or formula.causeType == 2 or target.type ~= 1 or formula.target.removedHp <= 0
       or not firstOfAttack(formula, caster, target) then return end
    local weapon = bpack.section13[caster.weapon - 0x1000]
    local back = formula.caster.addedMp
    return S.credit(caster, (weapon.chargeTime + 12) / 9, back, helpers)
  end
  if n ~= 170 and n ~= 110 and n ~= 181 then return end
  local row = spellHit(n, formula, caster, target, before)
  if not row then return end
  if n == 170 and target.type == 1 then
    local element = R.element(formula.action)
    if Chain.spell(target.address, target.maxHp, target.level, member, element, R.playClock(true)) then
      formula.target.removedHp = math.floor(formula.target.removedHp * S.SPELL_BONUS)
      log(string.format('member %d: spell %d inside the finisher, %d damage', member, formula.action, formula.target.removedHp))
    end
  end
  local cast = R.castId(caster, formula.action)
  if cast and credited[caster.address] ~= cast then
    credited[caster.address] = cast
    S.credit(caster, (row.chargeTime + 12) / 18, 0, helpers)
  end
end

-- ---------------------------------------------------------------- screen and allies
S.handles = {}
local BARS, HP, STATUS_WORD = 0x4E, 0x48, 0x64
-- KO, Stone, Petrify, Stop, Sleep, Confuse, Disable, Berserk, X-Zone: the member cannot choose an action.
local UNABLE = 1 << 0 | 1 << 1 | 1 << 2 | 1 << 3 | 1 << 4 | 1 << 5 | 1 << 13 | 1 << 27 | 1 << 31

-- A member's n-th skill needs n Quickening licences; a charge alone can also come from an Esper.
local function licensed(at)
  local bits, n = licences(at), 0
  while bits ~= 0 do n, bits = n + (bits & 1), bits >> 1 end
  return n
end

-- A member's class skills when it can use one now, else nil.
function S.ready(member)
  local root = memory.u64[ROOT]
  if type(root) ~= 'number' or root <= 0 then return nil end
  local at = root + 8 + member * RECORD
  local charges = memory.u8[at + BARS]
  if charges < 1 or memory.u32[at + HP] == 0 or memory.u32[at + STATUS_WORD] & UNABLE ~= 0 then return nil end
  local out, own = {}, licensed(at)
  if own == 0 then return nil end
  local gear = S.gear(at, member)
  for slot = 1, math.min(own, 3) do
    local id = S.ROWS[member] + slot - 1
    local skill = rowSkill[id]
    if skill and charges >= rowCost[id] then
      out[#out + 1] = {slot = slot, element = skill.element, ready = true, also = gear.also, twice = gear.twice}
    end
  end
  return out
end

-- Open chains on foes that still stand.
local function openChains(now)
  local out = {}
  for _, c in ipairs(Chain.open(now)) do
    local ok, hp = pcall(function() return env.classes.getBattleUnitKeep(c.foe).currentHp end)
    if ok and hp > 0 then out[#out + 1] = c else Chain.drop(c.foe) end
  end
  return out
end

-- The open chain with the latest link.
local function newest(now, humanOnly)
  local best
  for _, c in ipairs(openChains(now)) do
    if (not best or c.at > best.at) and (not humanOnly or Chain.state(c.foe, c.hp, c.level, now).human) then best = c end
  end
  return best
end

-- For the HUD: open chains, and the finisher each member would make on the newest one.
function S.hud(now)
  local out = {foes = openChains(now), members = {}}
  local c = newest(now)
  if not c then return out end
  for _, member in ipairs(activeMembers()) do
    local tier = 0
    for _, skill in ipairs(S.ready(member) or {}) do
      local p = Chain.preview(c.foe, c.hp, c.level, member, skill.element, now, skill)
      local f = p and p.finisher and Chain.FINISHERS[p.finisher]
      if f and f.tier > tier then tier, out.members[member] = f.tier, f.code end
    end
  end
  return out
end

-- The answers allies could give to a player's chain, for the co-op module to pick from.
function S.answers(now)
  local c = S.settings.allies == 1 and newest(now, true)
  if not c then return {} end
  local state, out = Chain.state(c.foe, c.hp, c.level, now), {}
  for _, member in ipairs(activeMembers()) do
    local slot = Chain.answer(c.foe, c.hp, c.level, member, S.ready(member) or {}, now)
    if slot then
      out[#out + 1] = {member = member, action = S.ROWS[member] + slot - 1, handle = S.handles[c.foe] or 0,
                       step = state.step, age = now - state.at}
    end
  end
  return out
end

-- One block for both directions: this script writes the answers, the co-op script writes the ask it sent.
S.SHARE_SYMBOL = 'ilc_skill_share'
S.SHARE = {MAGIC = 0x31414C49, SEQ = 4, COUNT = 8, LIST = 16, ENTRY = 16, MAX = 4, ASKED = 80, ASKED_AT = 88, SIZE = 96}
local share, seq = nil, 0

function S.publish(now)
  local L = S.SHARE
  if share == nil then
    share = memory.alloc(L.SIZE)
    if not share or share == 0 or memory.registerGlobalSymbol(S.SHARE_SYMBOL, share) ~= true then
      share = false
      log('answers are not shared: no block')
      return
    end
    memory.writeArray(share, {string.rep('\0', L.SIZE):byte(1, -1)})
    memory.u32[share] = L.MAGIC
  end
  if not share then return end
  local list = S.answers(now)
  if #list == 0 and memory.u32[share + L.COUNT] == 0 then return end
  seq = seq + 1 & 0x7FFFFFFF
  memory.u32[share + L.SEQ] = seq << 1 | 1
  for i, e in ipairs(list) do
    local at = share + L.LIST + (i - 1) * L.ENTRY
    memory.u32[at], memory.u32[at + 4] = e.member | e.step << 8 | e.action << 16, e.handle
    memory.u32[at + 8] = e.age // 1000
  end
  memory.u32[share + L.COUNT] = #list
  memory.u32[share + L.SEQ] = seq + 1 << 1
end

-- Whether the co-op script sent this skill for an ally a moment ago. Each order counts once.
function S.asked(member, action)
  if not share then return false end
  local sent, at = memory.u32[share + S.SHARE.ASKED], memory.u64[share + S.SHARE.ASKED_AT]
  if type(sent) ~= 'number' or type(at) ~= 'number' or at == 0 then return false end
  if sent ~= member | action << 16 then return false end
  memory.u64[share + S.SHARE.ASKED_AT] = 0
  return event.getClock() - at <= S.ASKED_WINDOW
end

-- ---------------------------------------------------------------- the number over the foe
-- 64 entries of 0x50 bytes: actor 0x00, age in ticks 0x38 (it leaves at 37). NUMBER_ALPHA: how visible all of them are.
S.NUMBERS, S.NUMBER_ALPHA, S.WATCH_TICKS = 0x02B457D0, 0x01EFE320, 12
-- Bit 1: the numbers fade in, else out. The held battle clears it with the HUD, and the HUD's return sets it again.
S.NUMBER_SHOWN = 0x01EFE31D
local watched

function S.watchNumber(foe, helpers)
  local ok, actor = pcall(function() return memory.u64[helpers.getBattleUnitWork(foe) + 0x10] end)
  watched = ok and type(actor) == 'number' and actor > 0 and {actor = actor, left = S.WATCH_TICKS, seen = {}} or nil
end

function S.logNumber()
  if not watched then return end
  local list, ages = memory.u64[S.NUMBERS], {}
  for i = 0, type(list) == 'number' and list > 0 and 63 or -1 do
    local at = list + i * 0x50
    if memory.u64[at] == watched.actor then ages[#ages + 1] = memory.u16[at + 0x38] end
  end
  local seen = watched.seen
  local now = string.format('%s@%08X', #ages > 0 and table.concat(ages, '+') or 'none', memory.u32[S.NUMBER_ALPHA] or 0)
  if seen[#seen] and seen[#seen].what == now then seen[#seen].times = seen[#seen].times + 1 else seen[#seen + 1] = {what = now, times = 1} end
  watched.left = watched.left - 1
  if watched.left > 0 then return end
  local parts = {}
  for i, s in ipairs(seen) do parts[i] = s.what .. ' x' .. s.times end
  log('number over the foe: ' .. table.concat(parts, ', '))
  watched = nil
end

-- ---------------------------------------------------------------- switches
S.SETTINGS_FILE = 'scripts/config/IvaliceLegacy/class_skills.json'
S.settings = {enabled = 1, allies = 1}
S.REQUEST = {enabled = 'IvaliceLegacy.skills.enabled', allies = 'IvaliceLegacy.skills.allies'}
S.STATE = {enabled = 'IvaliceLegacy.skills.state.enabled', allies = 'IvaliceLegacy.skills.state.allies',
           mode = 'IvaliceLegacy.skills.state.mode'}
S.SITE = 'IvaliceLegacy.skills.site'  -- set by the co-op script while the module's entry fix is live
local shown, asks = {}, {}

-- The loader empties every flag while the game closes, before the last timers run.
local function closing()
  local ok, v = pcall(event.getFlag, S.STATE.mode)
  return shown[S.STATE.mode] ~= nil and (not ok or v ~= shown[S.STATE.mode])
end

local function flag(name)
  local ok, v = pcall(event.getFlag, name)
  if not ok then return nil end
  if v == true then return 1 elseif v == false then return 0 end
  return math.tointeger(v)
end

local function show(name, value)
  if shown[name] == value then return end
  if shown[name] == nil then pcall(event.createFlag, name, value) else pcall(event.setFlag, name, value) end
  shown[name] = value
end

function S.loadSettings()
  local data = config and config.loadJson and config.loadJson(S.SETTINGS_FILE)
  if type(data) == 'table' and data.chosen ~= 1 then return end   -- without the mark, closing the game may have written the zeros
  for key in pairs(S.settings) do
    local v = type(data) == 'table' and math.tointeger(data[key])
    if v == 0 or v == 1 then S.settings[key] = v end
  end
end

-- 'on', 'off' (switched off), 'waiting' (no entry fix yet) or 'refused' (the rows are not the game's own).
function S.mode()
  if S.refused then return 'refused' end
  if S.settings.enabled ~= 1 then return 'off' end
  return flag(S.SITE) == 1 and 'on' or 'waiting'
end

local function followSwitches()
  if closing() then return end
  for key, name in pairs(S.REQUEST) do
    local v = flag(name)
    if (v == 0 or v == 1) and v ~= asks[key] then
      local first = asks[key] == nil
      asks[key] = v
      if not first and S.settings[key] ~= v then
        S.settings[key] = v
        if config and config.saveJson then
          pcall(config.saveJson, S.SETTINGS_FILE, {enabled = S.settings.enabled, allies = S.settings.allies, chosen = 1})
        end
      end
    end
    show(S.STATE[key], S.settings[key])
  end
  show(S.STATE.mode, S.mode())
end

function S.step()
  followSwitches()
  S.logNumber()
  if S.live() and R.inCampaign() then S.grantOwn() end
  S.fill(S.mode() == 'on' and (R.inCampaign() or R.World.away()))
  if S.live() or (share and memory.u32[share + S.SHARE.COUNT] ~= 0) then S.publish(R.playClock()) end
end

function S.reset()
  Chain.reset()
  carry, lastHit, credited, paid, S.handles, logged, watched = {}, {}, {}, {}, {}, 0, nil
end

function S.attach(runtime, family)
  R, Family = runtime, family
  S.loadSettings()
  local ok = event.registerEventSync('onSaveLoad', function() S.reset() return true end) == true
  ok = event.registerEventSync('onNewGameStart', function() S.reset() return true end) == true and ok
  local function arrive() Chain.reset() S.handles = {} return true end
  ok = event.registerEventAsync('onMapJump', arrive) == true and ok
  R.World.watch(arrive)
  if ok then event.executeAfterMs(S.TICK_MS, function() R.tick('classSkills', S.TICK_MS, S.step) end) end
  return ok
end

return S
