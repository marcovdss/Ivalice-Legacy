-- Enemy layer on the Instanced Foes API: crowns, HP/MP/size rolls, tints and EXP share. Spawns settle 1 ms later so every
-- other spawn listener has run; a kind is rolled only when Dynamic Bosses does not roll it.
local L = {version = '0.1.0'}

local function log(text) print('Legacy foes: ' .. text) end
L.log = log

-- ---------------------------------------------------------------- facts (VA, as the Lua Loader addresses them)
-- Current location id: save image 0x2164280 + 0x200 + 0x1044 (the native getter 0x3148F0 reads the u32 at the block
-- 0x2EF2B0 returns, +0x1044, and clamps a negative id to 0).
L.LOCATION = 0x021654C4
-- The native town predicate 0x377C20: the area table pointer at VA 0x2ADD100, u32 count at +4, and for location n the
-- u16 at table + 8 + 3n; bit 15 is the town bit. An id past the count, or no table, is not a town.
L.AREA_TABLE = 0x02ADD100
-- Story progress: the word variable of the VM's variable group 3 (the reader 0x264640, called from the group
-- dispatcher 0x321190 case 3): valid while the byte at VA 0x2098E20 has bit 0 set and the table pointer at VA
-- 0x2098E58 is non-null; the value is the u16 at index 0 of that table.
L.STORY_FLAG, L.STORY_TABLE = 0x02098E20, 0x02098E58
-- Trial Mode stages: maps tri_a01..tri_t05 fill exactly location ids 1155..1311 (location-to-map table VA 0x1EE23A0).
-- An unreadable location is unknown, which blocks the story crown.
L.TRIAL_FIRST, L.TRIAL_LAST = 1155, 1311
-- Dynamic Bosses' ready flag follows Instanced Foes' naming; the name is inferred and only logged.
L.DYNAMIC_FLAG = 'fehdead_dynamicbosses.ready'
-- No story value marks the opening, so nothing is exempt (0).
L.QUIET_BELOW_STORY = 0

L.DYNAMIC_SETTINGS = 'scripts/config/DynamicFoes/modMenu.json'
L.DYNAMIC_KINDS = 'scripts/DynamicFoes/Foes.lua'
L.OWN_SETTINGS = 'scripts/config/IvaliceLegacy/foes.json'
L.OWNER = 'IvaliceLegacy.Foes'

L.MP_CAP = 999                           -- the stat builder at 0x2FEF30 clamps keep max MP to 0..999 (VA 0x2FF817)
L.HP_CAP = 1000000000                    -- foe HP cap of the same builder (VA 0x2FF7C3)
L.VARIATION = {low = 1, high = 1.5}      -- HP and MP of every kind; Vitality and Defence of commons only
-- A party of one. The enemy files give early foes about twice the original Strength, and the first mark more Defence than a Dagger hits for.
L.SOLO = {common = {hpLow = 0.4, hpHigh = 0.5, strength = 0.5, defense = 1}, mark = {hpLow = 0.5, hpHigh = 0.5, strength = 0.75, defense = 0.6},
          crown = {hp = 0.3, offence = 0.75}}
L.SIZE = {low = 0.95, high = 1.10}
L.KING_FLOOR = {offence = 1.25, other = 1}

-- EXP: the divisor a native party has (three active members) and the bounds of the scale factor.
L.EXP = {native = 3, low = 0.25, high = 9}
-- () -> members Full Party EXP Share divides by, and () -> its guests; nil while it is not detected. Injectable.
L.eligibleReader = nil
L.guestReader = nil
L.memberReader = nil

L.settings = {crownStoryBosses = 1, storyHp = 0, foeVariation = 1, foeTint = 1, kingThreat = 1, expShare = 1}
-- crownStoryBosses, storyHp, foeTint and kingThreat have no menu row: they stay at these values.
L.dynamic = nil
L.kinds = nil
L.crownTable = {}
L.rng = {
  uniform = function(low, high) return low + (high - low) * math.random() end,
  int = function(low, high) return math.random(low, high) end,
  sign = function() return math.random(0, 1) == 0 and -1 or 1 end,
}
L.moduleLoader = function(name)
  local chunk, err = loadfile('scripts/IvaliceLegacy/' .. name .. '.lua', 't', _ENV)
  if not chunk then error(err) end
  return chunk()
end

-- ---------------------------------------------------------------- the world
function L.location()
  local value = memory.s32[L.LOCATION]
  if type(value) ~= 'number' then return nil end
  return value < 0 and 0 or value
end

function L.isTown(location)
  if not location then return false end
  local table = memory.u64[L.AREA_TABLE]
  if type(table) ~= 'number' or table == 0 then return false end
  local count = memory.u32[table + 4]
  if location >= count then return false end
  local word = memory.u8[table + 8 + 3 * location] | (memory.u8[table + 9 + 3 * location] << 8)
  return (word >> 15) & 1 == 1
end

-- L.trialPredicate (location -> boolean) may replace the id range; an error or non-boolean counts as unknown.
L.trialPredicate = nil

function L.isTrial(location)
  if not location then return nil end
  if type(L.trialPredicate) == 'function' then
    local ok, answer = pcall(L.trialPredicate, location)
    if ok and type(answer) == 'boolean' then return answer end
    return nil
  end
  return location >= L.TRIAL_FIRST and location <= L.TRIAL_LAST
end

function L.story()
  if memory.u8[L.STORY_FLAG] & 1 ~= 1 then return nil end
  local table = memory.u64[L.STORY_TABLE]
  if type(table) ~= 'number' or table == 0 then return nil end
  return memory.u16[table]
end

-- ---------------------------------------------------------------- settings
local function integerIn(value, low, high, fallback)
  if math.type(value) == 'float' and value == math.floor(value) then value = math.tointeger(value) end
  if math.type(value) ~= 'integer' or value < low or value > high then return fallback end
  return value
end

-- nil unless a table with the five keys this layer depends on.
function L.readDynamic()
  local data = config and config.loadJson and config.loadJson(L.DYNAMIC_SETTINGS)
  if type(data) ~= 'table' then return nil end
  local read = {
    randomizeCommons = integerIn(data.randomizeCommons, 0, 1),
    ignoreBosses = integerIn(data.ignoreBosses, 0, 1),
    ignoreMarks = integerIn(data.ignoreMarks, 0, 1),
    ignoreRareGames = integerIn(data.ignoreRareGames, 0, 1),
    ignoreAllies = integerIn(data.ignoreAllies, 0, 1),
    superExp = integerIn(data.superExp, 0, 100, 3),
  }
  for _, key in ipairs({'randomizeCommons', 'ignoreBosses', 'ignoreMarks', 'ignoreRareGames'}) do
    if read[key] == nil then return nil end
  end
  return read
end

function L.refreshDynamic()
  local read = L.readDynamic()
  if not read then
    if L.dynamic ~= false then log('Dynamic Bosses settings are unreadable; foe rolls and the story crown are off until they are') end
    L.dynamic = false
    return false
  end
  local before = L.dynamic
  L.dynamic = read
  if not before or before == false or before.ignoreBosses ~= read.ignoreBosses then
    if read.ignoreBosses == 0 then
      log('Dynamic Bosses rolls bosses itself (ignoreBosses 0): the story crown stays off so nothing is rolled twice')
    end
  end
  return true
end

-- Does Dynamic Bosses roll this kind itself? Allies are never touched.
function L.dynamicRolls(kind)
  local d = L.dynamic
  if not d then return true end
  if kind == 'common' then return d.randomizeCommons == 1 end
  if kind == 'mark' then return d.ignoreMarks == 0 end
  if kind == 'boss' then return d.ignoreBosses == 0 end
  if kind == 'rare' then return d.ignoreRareGames == 0 end
  return true
end

function L.loadOwnSettings()
  local data = config and config.loadJson and config.loadJson(L.OWN_SETTINGS)
  if type(data) ~= 'table' then return end
  L.settings.foeVariation = integerIn(data.foeVariation, 0, 1, L.settings.foeVariation)
  L.settings.expShare = integerIn(data.expShare, 0, 1, L.settings.expShare)
end

function L.saveOwnSettings()
  if config and config.saveJson then
    local ok, failure = pcall(config.saveJson, L.OWN_SETTINGS, {
      foeVariation = L.settings.foeVariation, expShare = L.settings.expShare,
    })
    if not ok or failure == false then log('settings were not saved (' .. tostring(failure) .. ')') end
  end
end

-- ---------------------------------------------------------------- one foe
-- HP and MP for every rolled kind; Vitality and Defence only for commons (marks, bosses and Kings keep their values).
local function draw(foe, kind)
  local stats, extra = foe.defaultStats, foe.additiveStats
  local names = {{'maxHp', L.HP_CAP}, {'maxMp', L.MP_CAP}}
  if kind == 'common' then
    names[#names + 1] = {'vitality', 99}
    names[#names + 1] = {'defense', 99}
  end
  local V = L.VARIATION
  for _, entry in ipairs(names) do
    local name, cap = entry[1], entry[2]
    local times = L.rng.uniform(V.low, V.high)
    stats[name] = L.crown.clamp(L.crown.round(stats[name] * times), 0, cap)
    if extra then extra[name] = L.crown.clamp(L.crown.round(extra[name] * times), 0, cap) end
  end
end

-- Replaces draw() for a foe met by a party of one; no stat that was there falls to 0.
local function fitOne(foe, O)
  local hp = L.rng.uniform(O.hpLow, O.hpHigh)
  for _, stats in pairs({foe.defaultStats, foe.additiveStats}) do
    for name, times in pairs({maxHp = hp, strength = O.strength, defense = O.defense}) do
      local value = stats[name]
      stats[name] = L.crown.clamp(L.crown.round(value * times), math.min(value, 1), value)
    end
  end
end

local function resize(foe)
  local times = L.rng.uniform(L.SIZE.low, L.SIZE.high)
  local unit = foe.unit
  for _, axis in ipairs({'sizeX', 'sizeY', 'sizeZ'}) do
    unit[axis] = L.crown.clamp(L.crown.round(unit[axis] * times), 1, 65535)
  end
end

function L.kingThreat(foe, party)
  local stats, F = foe.defaultStats, L.KING_FLOOR
  for _, name in ipairs(L.crown.OFFENCE) do
    local want = L.crown.round(party[name] * F.offence)
    if want > stats[name] then stats[name] = L.crown.clamp(want, 0, 99) end
  end
  for _, name in ipairs({'vitality', 'speed'}) do
    local want = L.crown.round(party[name] * F.other)
    if want > stats[name] then stats[name] = L.crown.clamp(want, 0, 99) end
  end
end

L.counts = {crowned = 0, story = 0, drawn = 0, kings = 0, tinted = 0, exp = 0}
local logged = 0
local function note(text)
  if logged < 24 then logged = logged + 1; log(text) end
end

-- ---------------------------------------------------------------- EXP share
-- Full Party EXP Share divides EXP over every eligible member, a native party over its active three plus guests.
-- EXP x eligible / (min(members, 3) + guests) restores the native per-member reward; bounds catch a misread count.
local function wholeNumber(value, low, high)
  if type(value) ~= 'number' or value ~= value or value ~= math.floor(value) then return nil end
  if value < low or value > high then return nil end
  return value
end

-- Believed only: whole eligible 1..9, members >= 1, guests 0..3 (nil = none). Otherwise EXP is left alone.
function L.expFactor(eligible, members, guests)
  local E = L.EXP
  eligible, members = wholeNumber(eligible, 1, 9), wholeNumber(members, 1, 99)
  if not eligible or not members then return nil end
  if guests == nil then guests = 0 else guests = wholeNumber(guests, 0, 3) end
  if not guests then return nil end
  local factor = eligible / (math.min(members, E.native) + guests)
  if factor ~= factor then return nil end
  return L.crown.clamp(factor, E.low, E.high)
end

-- ---- party layout (Steam exe 1.0.4.0, base 0x120000)
-- Full Party EXP Share (FPES) divides a foe's EXP pool by the number of members its routine at 0x2F8BB0 counts. It
-- patches 0x2F8C96 to a jump (0xE9) and the loop bound at 0x2F8CE4 to 9, so both bytes tell it is live. The party block
-- is the u64 at 0x02EBF190; layout 0 is nine u16 slots at block + 0x5A48 (layout k at + 0x12 * k), 0xFFFF = empty, the low
-- byte = member id. A member record is block + 8 + id * 0x1C8 (id 0..0x27); its two status words at +0x3C and +0x64 are
-- tested with 0x80000003 (KO, stone and the like). Ids 7..0x19 are guests, ids 0x1A..0x27 never count.
L.FPES_LOOP_BYTE, L.FPES_JUMP_BYTE = 0x2F8CE4, 0x2F8C96
L.PARTY_BLOCK = 0x02EBF190
L.LAYOUT0, L.LAYOUT_SLOTS = 0x5A48, 9
L.MEMBER_FIRST, L.MEMBER_STRIDE, L.MEMBER_MAX_ID = 8, 0x1C8, 0x27
L.MEMBER_ID, L.MEMBER_KIND = 4, 5
L.MEMBER_STATUS_A, L.MEMBER_STATUS_B, L.STATUS_MASK = 0x3C, 0x64, 0x80000003
L.GUEST_FIRST, L.GUEST_LAST = 7, 0x19

function L.fpesActive()
  return memory.u8[L.FPES_LOOP_BYTE] == 9 and memory.u8[L.FPES_JUMP_BYTE] == 0xE9
end

-- (eligible, guests, members) from the party layout now, or nil. Guests are ids 7..0x19; members pass the same status
-- filter as the native divisor. A slot counts only if its record is real (+4 == id, +5 == 0), so a zeroed block cannot
-- invent members. Snapshot at spawn: FPES filters again at death, so the real share can differ slightly.
function L.readParty()
  if not L.fpesActive() then return nil end
  local block = memory.u64[L.PARTY_BLOCK]
  if type(block) ~= 'number' or block == 0 then return nil end
  local seen, eligible, guests = {}, 0, 0
  for slot = 0, L.LAYOUT_SLOTS - 1 do
    local raw = memory.u16[block + L.LAYOUT0 + 2 * slot]
    local id = raw ~= 0xFFFF and raw & 0xFF or nil
    if id and id <= L.GUEST_LAST and not seen[id] then
      local record = block + L.MEMBER_FIRST + id * L.MEMBER_STRIDE
      if memory.u8[record + L.MEMBER_ID] == id and memory.u8[record + L.MEMBER_KIND] == 0 then
        seen[id] = true
        local status = memory.u32[record + L.MEMBER_STATUS_A] | memory.u32[record + L.MEMBER_STATUS_B]
        if status & L.STATUS_MASK == 0 then
          eligible = eligible + 1
          if id >= L.GUEST_FIRST then guests = guests + 1 end
        end
      end
    end
  end
  local members = eligible - guests
  if eligible < 1 or members < 1 then return nil end
  return eligible, guests, members
end

-- One main member in the whole party, KO or not, no reserve and no guest. An unreadable or doubtful layout is not solo.
function L.isSolo()
  local block = memory.u64[L.PARTY_BLOCK]
  if type(block) ~= 'number' or block == 0 then return false end
  local only
  for slot = 0, L.LAYOUT_SLOTS - 1 do
    local raw = memory.u16[block + L.LAYOUT0 + 2 * slot]
    if type(raw) ~= 'number' then return false end
    if raw ~= 0xFFFF then
      local id = raw & 0xFF
      -- A zeroed block reads as member 0 in every slot.
      if only or id >= L.GUEST_FIRST then return false end
      local record = block + L.MEMBER_FIRST + id * L.MEMBER_STRIDE
      if memory.u8[record + L.MEMBER_ID] ~= id or memory.u8[record + L.MEMBER_KIND] ~= 0 then return false end
      only = id
    end
  end
  return only ~= nil
end

local function solo()
  local ok, one = pcall(L.isSolo)
  return ok and one
end

function L.readEligible() return (L.readParty()) end
function L.readGuests() local _, guests = L.readParty(); return guests or 0 end
function L.readMembers() local _, _, members = L.readParty(); return members end
L.eligibleReader, L.guestReader, L.memberReader = L.readEligible, L.readGuests, L.readMembers

-- members comes from the party layout; Instanced Foes' main-character count is the fallback. Any missing or unreadable
-- value returns nothing, so EXP is never scaled from a guess.
function L.expInputs()
  local reader = L.eligibleReader
  if type(reader) ~= 'function' then return nil end
  local ok, eligible = pcall(reader)
  if not ok or eligible == nil then return nil end
  local members
  if type(L.memberReader) == 'function' then
    local read, value = pcall(L.memberReader)
    if read and type(value) == 'number' then members = value end
  end
  if members == nil then
    local party = L.foes.party()
    if not party then return nil end
    members = party.count
  end
  local guests = 0
  if type(L.guestReader) == 'function' then
    local read, value = pcall(L.guestReader)
    if not read or type(value) ~= 'number' then return nil end
    guests = value
  end
  return eligible, members, guests
end

local EXP_CAP = 4294967295

function L.shareExp(foe)
  if L.settings.expShare ~= 1 then return false end
  local eligible, members, guests = L.expInputs()
  local factor = L.expFactor(eligible, members, guests)
  if not factor and type(guests) == 'number' and guests > 3 and not L.loggedGuests then
    L.loggedGuests = true
    log('EXP share is off: ' .. tostring(guests) .. ' guests are in the party (at most 3 are believed)')
  end
  if not factor or factor == 1 then return false end
  local stats, extra = foe.defaultStats, foe.additiveStats
  if type(stats.experience) ~= 'number' then return false end
  local function scaled(value)
    if value ~= value then return value end
    local made = L.crown.clamp(L.crown.round(value * factor), 0, EXP_CAP)
    if value > 0 and made < 1 then made = 1 end          -- a foe that gives EXP never gives none
    return made
  end
  stats.experience = scaled(stats.experience)
  if extra and type(extra.experience) == 'number' then extra.experience = scaled(extra.experience) end
  L.counts.exp = L.counts.exp + 1
  return true
end

-- A crowned common gives at least what an ordinary foe of its new level gives, times Dynamic Bosses' EXP option.
function L.raiseExp(foe, level)
  if type(foe.defaultStats.experience) ~= 'number' then return end
  local factor = L.settings.expShare == 1 and L.expFactor(L.expInputs()) or 1
  local times = L.dynamic and L.dynamic.superExp or 3
  local want = L.crown.round(L.crown.expAt(level) * times * factor)
  if want > foe.defaultStats.experience then foe.defaultStats.experience = want end
end

function L.process(foe, context)
  if not foe.keep or foe.keep.isFoe ~= 1 then return 'ally' end
  if context.town then return 'town' end
  -- Trial Mode, or an unreadable location, is left untouched.
  if context.trial ~= false then return 'trial' end
  -- EXP first, so the single refresh at the end of the foe's turn takes it.
  local ok, shared = pcall(L.shareExp, foe)
  if not ok then log('EXP share skipped for unit ' .. tostring(foe.unit and foe.unit.name) .. ': ' .. tostring(shared)) end
  local result = L.shape(foe, context)
  if ok and shared then result = result .. ' + EXP shared' end
  return result
end

function L.shape(foe, context)
  local nameId = foe.unit.name
  local kind = L.kinds and L.kinds[nameId]
  local settings = L.settings

  if L.dynamic and L.dynamic.ignoreBosses == 1 and settings.crownStoryBosses == 1 and L.story_bosses.is(foe, context) then
    local party = L.foes.party()
    if not party then return 'no party' end
    local made = L.crown.crownStoryBoss(foe, party, {health = settings.storyHp, random = L.rng.int,
                                                      uniform = L.rng.uniform, entry = L.crownTable[nameId]})
    pcall(foe.refresh)                 -- take the new maximum first, then fill it
    L.crown.fillHealth(foe)
    L.counts.story = L.counts.story + 1
    note(string.format('story boss crowned: unit %d, kind %s%s, spell %s, %d AI slot(s)', nameId,
      L.crown.KINDS[made.kind].name, made.authored and ' (authored)' or '', tostring(made.spell), made.slots))
    return 'story'
  end

  if kind == 'common' and L.crown.crownedByDynamic(foe) then
    local party = L.foes.party()
    if not party then return 'no party' end
    local made = L.crown.fixCrowned(foe, party, solo() and L.SOLO.crown or nil)
    L.raiseExp(foe, party.level)
    L.keepLevel(foe.lifeId)
    L.counts.crowned = L.counts.crowned + 1
    note(string.format('crowned common: unit %d, level %s, offence %.2f x party, spell %s, %d AI slot(s)', nameId,
      tostring(made.level), made.offence, tostring(made.spell), made.slots))
    return 'crowned'
  end

  if not kind or kind == 'ally' or L.dynamicRolls(kind) then return 'left to Dynamic Bosses or unlisted' end
  local did = {}
  local one = L.SOLO[kind] and solo()
  if one then
    fitOne(foe, L.SOLO[kind])
    did[#did + 1] = 'fitted to one'
  end
  if settings.foeVariation == 1 then
    if not one then draw(foe, kind) end
    resize(foe)
    L.counts.drawn = L.counts.drawn + 1
    did[#did + 1] = 'rolled'
    if kind == 'rare' and settings.kingThreat == 1 then
      local party = L.foes.party()
      if party then L.kingThreat(foe, party); L.counts.kings = L.counts.kings + 1; did[#did + 1] = 'king threat' end
    end
  end
  if kind == 'common' and settings.foeTint == 1 and L.tint.apply(foe, L.rng.uniform, L.rng.sign) then
    L.counts.tinted = L.counts.tinted + 1
    did[#did + 1] = 'tinted'
  end
  return #did > 0 and table.concat(did, ', ') or 'nothing'
end

L.pending, L.done, L.scheduled = {}, {}, false

function L.enqueue(lifeId)
  if L.done[lifeId] then return false end
  L.done[lifeId] = true
  L.pending[#L.pending + 1] = lifeId
  return true
end

function L.currentContext()
  local location = L.location()
  return {location = location, town = L.isTown(location), trial = L.isTrial(location), story = L.story()}
end

-- Dynamic Bosses crowns on the game thread while this pass runs on the script thread, so a crown may be half written.
-- Such a foe is put back once; the second time it is handled as it stands.
L.requeued = {}

local function foeMap(foes)
  local map = {}
  for _, foe in ipairs(foes.list()) do
    local ok, id = pcall(function() return foe.lifeId end)
    if ok and id ~= nil then map[id] = foe end
  end
  return map
end

-- One queued life id: nil when the foe is gone or was put back, else the result of L.process.
-- A half-written crown, or a common with no crown status yet, waits one pass, never more.
function L.mayStillBeCrowned(foe)
  local progress = L.crown.crownProgress(foe)
  if progress == 'partial' then return true end
  if progress == 'absent' then
    local kind = L.kinds and L.kinds[foe.unit.name]
    return kind == 'common'
  end
  return false
end

local function handle(lifeId, byLife, context)
  local foes = L.foes
  if not foes.isPresent(lifeId) then return nil end
  local foe = byLife[lifeId]
  if not foe then return nil end
  if not L.requeued[lifeId] and L.mayStillBeCrowned(foe) then
    L.requeued[lifeId] = true
    L.pending[#L.pending + 1] = lifeId
    return nil, true
  end
  if L.claimAt and not foe.claim(L.claimAt) then return nil end
  local ok, result = pcall(L.process, foe, context)
  if not ok then
    log('foe ' .. tostring(lifeId) .. ' left as it was: ' .. tostring(result))
    return nil
  end
  if result ~= 'ally' and result ~= 'town' and result ~= 'trial' and result:sub(1, 5) ~= 'story' then
    local fine, failure = pcall(foe.refresh)
    if not fine then log('refresh failed for ' .. tostring(lifeId) .. ': ' .. tostring(failure)) end
  end
  return result
end

-- The area's script gives a foe its level after it has entered, so the level is looked at again for a while.
L.LEVEL_CHECKS = {1, 100, 500, 2000}   -- ms

function L.checkLevel(lifeId)
  local context = L.currentContext()
  if context.town or context.trial ~= false or not L.foes.isPresent(lifeId) then return end
  local foe, party = foeMap(L.foes)[lifeId], L.foes.party()
  if foe and party and L.crown.crownedByDynamic(foe) then L.crown.raiseLevel(foe, party.level) end
end

function L.keepLevel(lifeId)
  for _, ms in ipairs(L.LEVEL_CHECKS) do
    event.executeAfterMs(ms, function()
      local ok, failure = pcall(L.checkLevel, lifeId)
      if not ok then log('level of foe ' .. tostring(lifeId) .. ' left as it was: ' .. tostring(failure)) end
    end)
  end
end

function L.settle()
  L.scheduled = false
  local queue = L.pending
  L.pending = {}
  if #queue == 0 then return end
  L.refreshDynamic()                 -- the player may have changed it
  local context = L.currentContext()
  if context.story and context.story < L.QUIET_BELOW_STORY then return end
  local foes = L.foes
  local refresh = foes.autoRefresh
  foes.autoRefresh = false
  local listed, byLife = pcall(foeMap, foes)
  if not listed then
    log('the foe list could not be read: ' .. tostring(byLife))
    byLife = {}
  end
  local again = false
  for _, lifeId in ipairs(queue) do
    local ok, result, requeued = pcall(handle, lifeId, byLife, context)
    if not ok then log('foe ' .. tostring(lifeId) .. ' skipped: ' .. tostring(result)) end
    if ok and requeued then again = true end
  end
  foes.autoRefresh = refresh
  if again then L.schedule() end
end

function L.schedule()
  if L.scheduled then return end
  L.scheduled = true
  event.executeAfterMs(1, L.settle)
end

function L.onSpawn(foe, reason)
  if L.world and L.world.away() then return end   -- the host's game decides what its foes are
  if reason == L.foes.RESPAWN then
    if L.kinds and L.kinds[foe.unit.name] == 'common' and L.crown.crownedByDynamic(foe) then
      L.keepLevel(foe.lifeId)
    end
    return
  end
  if reason ~= L.foes.SPAWN and reason ~= L.foes.RESPAWN_NEW_UNIT then return end
  if L.enqueue(foe.lifeId) then L.schedule() end
end

-- Rows of the co-op page, which runs in another Lua state: it asks on flags of its own and reads the state flags made here.
L.SWITCHES = {
  foeVariation = {ask = 'IvaliceLegacy.foes.variation', state = 'IvaliceLegacy.foes.state.variation'},
  expShare = {ask = 'IvaliceLegacy.foes.expShare', state = 'IvaliceLegacy.foes.state.expShare'},
}

-- Cause 2 is a deleted flag: the loader empties them all while the game closes.
local function followSwitch(key, switch)
  switch.watched = pcall(event.registerFlagCallback, switch.ask, function(cause, value)
    if cause == 2 or (value ~= 0 and value ~= 1) or value == L.settings[key] then return end
    L.settings[key] = math.tointeger(value)
    pcall(event.setFlag, switch.state, L.settings[key])
    L.saveOwnSettings()
  end)
end

function L.startSwitches(tries)
  if not (event and event.createFlag and event.getFlag and event.registerFlagCallback) then return end
  local waits = false
  for key, switch in pairs(L.SWITCHES) do
    pcall(event.createFlag, switch.state, L.settings[key])
    local ok, asked = pcall(event.getFlag, switch.ask)
    if not switch.watched and ok and asked ~= nil then followSwitch(key, switch) end
    waits = waits or not switch.watched
  end
  if waits and tries > 0 and event.executeAfterMs then
    event.executeAfterMs(1000, function() L.startSwitches(tries - 1) end)
  end
end

function L.loadKinds()
  local chunk = loadfile(L.DYNAMIC_KINDS, 't', {})
  if not chunk then return nil end
  local ok, data = pcall(chunk)
  return ok and type(data) == 'table' and data or nil
end

-- The generated table of authored story-boss crowns. A missing or damaged file leaves every boss on the default crown.
function L.loadCrownTable()
  local ok, data = pcall(L.moduleLoader, 'crown_table')
  if ok and type(data) == 'table' and type(data.entries) == 'table' then
    L.crownTable = data.entries
    local count = 0
    for _ in pairs(data.entries) do count = count + 1 end
    log('crown table: ' .. count .. ' authored boss crown(s)')
  else
    L.crownTable = {}
    log('crown table unavailable (' .. tostring(ok and 'not a table' or data) .. '): story bosses take the default crown')
  end
end

-- King spoils and boss first-defeat rewards: their own spawn listener, after this layer's.
function L.startSpoils(foes)
  local ok, module = pcall(L.moduleLoader, 'k3_spoils')
  if not ok or type(module) ~= 'table' then
    log('King spoils unavailable (' .. tostring(module) .. ')')
    return false
  end
  local fine, failure = pcall(module.begin, foes, L)
  if not fine then
    log('King spoils not started (' .. tostring(failure) .. ')')
    return false
  end
  L.spoils = module
  return true
end

-- Online, the foes of a host look the same in a friend's game.
function L.startLooks(foes)
  local world = L.moduleLoader('world_share')
  local looks = L.moduleLoader('foe_looks')
  L.looks = looks.new({memory = memory, world = world, foes = foes, after = event.executeAfterMs, log = log,
                       listed = function(name) return L.kinds ~= nil and L.kinds[name] ~= nil end})
  L.world = world
  world.start()
  L.looks.start()
end

function L.begin(foes)
  L.foes = foes
  L.crown = L.moduleLoader('foe_crown')
  L.story_bosses = L.moduleLoader('story_bosses')
  L.tint = L.moduleLoader('foe_tint')
  L.loadCrownTable()
  L.loadOwnSettings()
  L.kinds = L.loadKinds()
  if not L.kinds then log('the kind list of Dynamic Bosses is missing: foe rolls and the offence fix of crowned commons are off (the story crown still works)') end
  L.refreshDynamic()
  local at = foes.reserve(L.OWNER, 8)
  L.claimAt = (type(at) == 'number' and at >= 0) and at or nil
  if not L.claimAt then log('no user data block: foes are claimed by life id only') end
  foes.onSpawn(L.onSpawn)
  L.startSpoils(foes)
  local looks, why = pcall(L.startLooks, foes)
  if not looks then log('foes are not shared online (' .. tostring(why) .. ')') end
  if event.registerEventAsync then
    event.registerEventAsync('onMapJump', function(location)
      L.refreshDynamic()
    end)
  end
  L.startSwitches(60)
  local context = L.currentContext()
  log(string.format('ready (location %s%s%s, story %s, dynamic bosses %s)', tostring(context.location),
    context.town and ', town' or '', context.trial and ', trial' or '', tostring(context.story),
    L.dynamic and 'settings read' or 'settings unreadable'))
end

function L.register()
  local foes = require('scripts.InstancedFoes.Helper')
  local started = false
  event.registerFlagCallback(foes.READY_FLAG, function(_, ready)
    if ready and not started then
      started = true
      local ok, failure = pcall(L.begin, foes)
      if not ok then log('not started (' .. tostring(failure) .. ')') end
    end
  end)
  event.registerFlagCallback(L.DYNAMIC_FLAG, function(_, ready)
    if ready then log('Dynamic Bosses reports ready') end
  end)
end

return L
