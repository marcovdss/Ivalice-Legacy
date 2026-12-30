-- King spoils and first-defeat rewards, in the spawned foe's own Instanced Foes unit copy.
-- A King's slots are forced until its spoil was ever owned or sold, a boss row's until the party's count of it rises.
local K = {version = '0.1.1'}

local function log(text) print('Legacy spoils: ' .. text) end
K.log = log

-- Party block [0x2EBF190]: u16 counters (owned = word & 0x3FF) for equipment rows at +0x47C8 and loot at +0x4B10,
-- u8 loot sold counters at +0x57C8 (the Bazaar unlock reads them; a vanilla purchase resets them to 0).
K.BATTLE_STATE = 0x02EBF190
K.EQUIP_COUNTS, K.LOOT_COUNTS, K.LOOT_SOLD = 0x47C8, 0x4B10, 0x57C8
K.OWNED_MASK = 0x3FF
K.EQUIP_FIRST, K.EQUIP_LAST = 0x1000, 0x11A3      -- ownable equipment rows 0-419
K.LOOT_FIRST, K.LOOT_LAST = 0x2000, 0x21FF
K.EMPTY = 0xFFFF
K.SAVE_ID = 'IvaliceLegacySpoils'
K.SCHEMA = 1
K.TITLE_LOCATIONS = {[12] = true, [13] = true}
K.LOG_LIMIT = 60

K.table = nil
K.received = {}          -- 's<id>' spoil ever owned or sold, 'b<key>' boss reward picked up; kept with the save
K.claims = {}            -- one carrier per King (Bestiary entry) or boss row: key -> life id
K.armed = {}             -- 'b<key>' -> the party's count of the reward when the row first carried it
K.counts = {first = 0, rare = 0, plain = 0, refused = 0, boss = 0, cleared = 0, skipped = 0}
local logged = 0
local function note(text)
  if logged < K.LOG_LIMIT then logged = logged + 1; log(text) end
end

-- Online co-op: another host's loot says nothing about this player's save. Missing module = never there.
local okWorld, World = pcall(function() return assert(loadfile('scripts/IvaliceLegacy/world_share.lua', 't', _ENV))() end)
if not okWorld or type(World) ~= 'table' then World = {away = function() return false end, watch = function() end} end

-- ---------------------------------------------------------------- counters
function K.base()
  local base = memory.u64[K.BATTLE_STATE]
  if type(base) ~= 'number' or base == 0 then return nil end
  return base
end

function K.owned(id)
  local base = K.base()
  if not base then return nil end
  if id >= K.LOOT_FIRST and id <= K.LOOT_LAST then
    return memory.u16[base + K.LOOT_COUNTS + 2 * (id - K.LOOT_FIRST)] & K.OWNED_MASK
  elseif id >= K.EQUIP_FIRST and id <= K.EQUIP_LAST then
    return memory.u16[base + K.EQUIP_COUNTS + 2 * (id - K.EQUIP_FIRST)] & K.OWNED_MASK
  end
  return nil
end

function K.sold(id)
  local base = K.base()
  if not base or id < K.LOOT_FIRST or id > K.LOOT_LAST then return nil end
  return memory.u8[base + K.LOOT_SOLD + (id - K.LOOT_FIRST)]
end

-- true: never owned or sold; false: owned or sold now or before; nil: the counters cannot be read.
function K.spoilOpen(spoil)
  local key = 's' .. spoil
  if K.received[key] then return false end
  local owned, sold = K.owned(spoil), K.sold(spoil)
  if owned == nil or sold == nil then return nil end
  if owned + sold > 0 then K.received[key] = true; return false end
  return true
end

-- A copy bought or found before the fight does not close the row: only a count above the one at the carrying spawn.
function K.bossOpen(row)
  local key = 'b' .. row.key
  if K.received[key] then return false end
  local owned = K.owned(row.reward)
  if owned == nil then return nil end
  local at = K.armed[key]
  if at and owned > at then
    K.received[key], K.armed[key] = true, nil
    return false
  end
  return true
end

-- Records every spoil and boss reward the party holds or has sold. Skipped on the title screen.
function K.observe(location)
  if World.away() or location and K.TITLE_LOCATIONS[location] then return false end
  if not K.table or not K.base() then return false end
  for _, king in pairs(K.table.kings) do K.spoilOpen(king.spoil) end
  for _, rows in pairs(K.table.bosses) do
    for _, row in ipairs(rows) do K.bossOpen(row) end
  end
  return true
end

-- ---------------------------------------------------------------- slots
local function force(foe, slot, on)
  local set = foe.abilities.alwaysDrops
  if on then set.add('drop' .. slot) else set.remove('drop' .. slot) end
end

-- Puts id in slot, forced or not. Only a slot that holds its native value or this id is touched.
local function put(foe, slot, id, native, forced)
  local drops = foe.unit.drops
  local now = drops[slot]
  if now ~= native and now ~= id then
    K.counts.skipped = K.counts.skipped + 1
    note(string.format('slot %d of unit %s holds %#06x, not its native %#06x: left alone', slot,
      tostring(foe.unit.name), now or -1, native))
    return false
  end
  if now ~= id then drops[slot] = id end
  force(foe, slot, forced)
  return true
end

-- Gives slot its native value back when it holds id (a reused block keeps the last life's edits).
local function clear(foe, slot, id, native)
  local drops = foe.unit.drops
  local now = drops[slot]
  if now == id then
    drops[slot] = native
    K.counts.cleared = K.counts.cleared + 1
  end
  if now == id or now == native then force(foe, slot, false) end
end

-- ---------------------------------------------------------------- one carrier per key
function K.claim(key, lifeId)
  local holder = K.claims[key]
  if holder and holder ~= lifeId then
    local ok, status = pcall(K.foes.lifeStatus, holder)
    if ok and status ~= K.foes.LIFE_GONE then return false end
  end
  K.claims[key] = lifeId
  return true
end

local function release(key, lifeId)
  if K.claims[key] == lifeId then K.claims[key] = nil end
end

-- ---------------------------------------------------------------- the rules
local function context()
  local L = K.layer
  local location = L.location()
  return location, L.isTown(location), L.isTrial(location)
end

local function hostile(foe)
  local keep = foe.keep
  return not keep or keep.isFoe == 1
end

local function clearKing(foe, king)
  if king.piece then clear(foe, king.pieceSlot, king.piece, king.native[king.pieceSlot]) end
  clear(foe, king.spoilSlot, king.spoil, king.native[king.spoilSlot])
end

function K.king(foe, entry, king, town, trial)
  local claimKey = 'k' .. entry
  if not king.ids[foe.unit.name] or not hostile(foe) or town or trial ~= false then
    clearKing(foe, king)
    release(claimKey, foe.lifeId)
    K.counts.refused = K.counts.refused + 1
    return 'refused'
  end
  local open = K.spoilOpen(king.spoil)
  if open == nil then
    clearKing(foe, king)
    return 'unknown'
  end
  if open then
    if not K.claim(claimKey, foe.lifeId) then
      clearKing(foe, king)
      K.counts.plain = K.counts.plain + 1
      return 'plain'
    end
    if king.piece then put(foe, king.pieceSlot, king.piece, king.native[king.pieceSlot], true) end
    put(foe, king.spoilSlot, king.spoil, king.native[king.spoilSlot], true)
    K.counts.first = K.counts.first + 1
    note(string.format('%s carries its spoil %#06x%s', king.name, king.spoil,
      king.piece and string.format(' and piece %#06x', king.piece) or ''))
    return 'first'
  end
  release(claimKey, foe.lifeId)
  if king.piece then clear(foe, king.pieceSlot, king.piece, king.native[king.pieceSlot]) end
  put(foe, king.spoilSlot, king.spoil, king.native[king.spoilSlot], false)
  K.counts.rare = K.counts.rare + 1
  return 'rare'
end

function K.boss(foe, rows, location, town, trial)
  local unit = foe.unit
  for _, row in ipairs(rows) do
    if row.locations[location] then
      local claimKey = 'b' .. row.key
      local flagged = unit.isBoss == 1 or unit.unitType7 == 1
      if not flagged or not hostile(foe) or town or trial ~= false then
        clear(foe, row.slot, row.reward, row.native)
        release(claimKey, foe.lifeId)
        K.counts.refused = K.counts.refused + 1
        return 'refused'
      end
      local open = K.bossOpen(row)
      if open and K.claim(claimKey, foe.lifeId) then
        put(foe, row.slot, row.reward, row.native, true)
        if K.armed[claimKey] == nil then K.armed[claimKey] = K.owned(row.reward) end
        K.counts.boss = K.counts.boss + 1
        note(string.format('%s carries its first-defeat reward %#06x', row.key, row.reward))
        return 'boss'
      end
      clear(foe, row.slot, row.reward, row.native)
      if open == false then release(claimKey, foe.lifeId) end
      return open == nil and 'unknown' or 'plain'
    end
  end
  for _, row in ipairs(rows) do clear(foe, row.slot, row.reward, row.native) end
  return 'elsewhere'
end

-- Every spawn reason: a reused block (RESPAWN) keeps the last life's slots, so each spawn sets or clears them.
function K.onSpawn(foe)
  if World.away() then return nil end
  local tbl = K.table
  local class = foe.class
  local entry = class and class.bestiaryIdentifier
  local king = entry and tbl.kings[entry + 1]
  local rows = tbl.bosses[foe.unit.name]
  if not king and not rows then return nil end
  local location, town, trial = context()
  if king then return K.king(foe, entry + 1, king, town, trial) end
  return K.boss(foe, rows, location, town, trial)
end

local function listener(foe, reason)
  local ok, result = pcall(K.onSpawn, foe, reason)
  if not ok then note('spawn of life ' .. tostring(foe.lifeId) .. ' left as it was: ' .. tostring(result)) end
end

-- ---------------------------------------------------------------- save data
function K.toSave()
  K.observe()
  local list = {}
  for key in pairs(K.received) do list[#list + 1] = key end
  table.sort(list)
  return {schema = K.SCHEMA, received = list}
end

function K.fromSave(data)
  K.received, K.claims, K.armed = {}, {}, {}
  if type(data) == 'table' and data.schema == K.SCHEMA and type(data.received) == 'table' then
    for _, key in ipairs(data.received) do
      if type(key) == 'string' then K.received[key] = true end
    end
  end
end

function K.reset()
  K.received, K.claims, K.armed = {}, {}, {}
end

function K.registerSave(ev)
  if type(ev.registerSaveHandler) ~= 'function' or type(ev.registerLoadHandler) ~= 'function' then
    log('this Lua loader has no save handlers: received spoils are known from the counters only')
    return false
  end
  local ok = ev.registerLoadHandler(K.SAVE_ID, function(_, data)
    local fine, why = pcall(K.fromSave, data)
    if not fine then note('load handler failed (' .. tostring(why) .. ')') end
  end) == true
  ok = ev.registerSaveHandler(K.SAVE_ID, function()
    local fine, out = pcall(K.toSave)
    if not fine then
      note('save handler failed (' .. tostring(out) .. ')')
      return nil
    end
    return out
  end) == true and ok
  return ok
end

function K.begin(foes, layer)
  K.foes, K.layer = foes, layer
  local data = layer.moduleLoader('k3_table')
  if type(data) ~= 'table' or type(data.kings) ~= 'table' or type(data.bosses) ~= 'table' then
    error('k3_table is not a spoil table')
  end
  K.table = data
  local kings, bosses = 0, 0
  for _ in pairs(data.kings) do kings = kings + 1 end
  for _, rows in pairs(data.bosses) do bosses = bosses + #rows end
  foes.onSpawn(listener)
  local saved = K.registerSave(event)
  local wiped = false
  if type(event.registerEventSync) == 'function' then
    event.registerEventSync('onSaveLoad', function() K.claims = {} return true end)
    event.registerEventSync('onNewGameStart', function() K.reset() return true end)
    -- Life ids are reused per map. The sync event runs before the new map's first spawn; the async one may not.
    event.registerEventSync('onMapJump', function() K.claims, wiped = {}, true return true end)
  end
  World.watch(function() K.claims = {} end)
  if type(event.registerEventAsync) == 'function' then
    event.registerEventAsync('onMapJump', function(to)
      if not wiped then K.claims = {} end   -- the sync call was skipped (state busy) or is not offered
      wiped = false
      if K.TITLE_LOCATIONS[to] then K.reset() else pcall(K.observe, to) end
    end)
  end
  log(string.format('%s ready: %d Kings, %d boss rows%s', K.version, kings, bosses,
    saved and '' or ', no save data'))
  return true
end

return K
