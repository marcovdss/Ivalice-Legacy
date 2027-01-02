-- Online co-op: the settings of other mods that change the game itself. A friend may take the host's over; their own values are
-- kept in a file of ours. The mods read their files once, so a change is made at the next start, before they do.
local H = {}

H.FILE = 'scripts/config/IvaliceLegacy/host_settings.json'
local BOUNTIFUL = {name = 'Bountiful Bundle', script = 'scripts/TheInsurgentsBountifulBundle.lua',
                   path = 'scripts/config/TheInsurgentsBountifulBundleConfig.json', kind = 'json',
                   options = 'scripts/TheInsurgentsBountifulBundle/Options/'}
local MANIFESTO = {name = 'Manifesto', script = 'scripts/TheInsurgentsManifesto.lua',
                   path = 'scripts/config/TheInsurgentsManifestoConfig.lua', kind = 'lua'}
local COMPANIONS = {name = 'Companions', script = 'scripts/TheInsurgentsCompanions.lua',
                    path = 'scripts/config/TheInsurgentsCompanionsConfig.lua', kind = 'lua'}
H.MODS = {BOUNTIFUL, MANIFESTO, COMPANIONS}

-- slot: where the host's value travels (world_share.lua). `of`: a number that counts only while that switch is on.
-- low, high, whole: what the mod itself can take; anything else a host sends is passed over.
H.LIST = {
  {slot = 7, mod = BOUNTIFUL, key = 'alwaysChain'},
  {slot = 8, mod = BOUNTIFUL, key = 'alwaysSpawnRareGame'},
  {slot = 9, mod = BOUNTIFUL, key = 'alwaysStealEverything'},
  {slot = 10, mod = BOUNTIFUL, key = 'autoLoot'},
  {slot = 11, mod = BOUNTIFUL, key = 'foesDropAllItems'},
  {slot = 12, mod = BOUNTIFUL, key = 'foesRespawnOnSight'},
  {slot = 13, mod = BOUNTIFUL, key = 'godMode'},
  {slot = 14, mod = BOUNTIFUL, key = 'infiniteChocoboTime'},
  {slot = 15, mod = BOUNTIFUL, key = 'infiniteSummonTime'},
  {slot = 16, mod = BOUNTIFUL, key = 'noAntiLibra'},
  {slot = 17, mod = BOUNTIFUL, key = 'noMagickFields'},
  {slot = 18, mod = BOUNTIFUL, key = 'oneHitKill'},
  {slot = 19, mod = BOUNTIFUL, key = 'peacefulMode'},
  {slot = 20, mod = BOUNTIFUL, key = 'quickRespawn'},
  {slot = 21, mod = BOUNTIFUL, key = 'unlimitedQuickeningChains'},
  {slot = 22, mod = BOUNTIFUL, key = 'unlimitedStealableFoeItems'},
  {slot = 23, mod = BOUNTIFUL, key = 'expMultiplier'},
  {slot = 24, mod = BOUNTIFUL, key = 'expMultiplier', number = true, of = 23, low = 1, high = 10},
  {slot = 25, mod = BOUNTIFUL, key = 'lpMultiplier'},
  {slot = 26, mod = BOUNTIFUL, key = 'lpMultiplier', number = true, of = 25, low = 1, high = 10},
  {slot = 27, mod = BOUNTIFUL, key = 'partyMovementSpeedMultiplier'},
  {slot = 28, mod = BOUNTIFUL, key = 'partyMovementSpeedMultiplier', number = true, of = 27, low = 1, high = 10},
  {slot = 29, mod = MANIFESTO, key = 'smartStealingGambits'},
  {slot = 30, mod = MANIFESTO, key = 'trueInvisibility'},
  {slot = 31, mod = MANIFESTO, key = 'thirtySixGambitsAndOneSet'},
  {slot = 32, mod = MANIFESTO, key = 'noChainLootPickupPunishment'},
  {slot = 33, mod = COMPANIONS, key = 'partyInTowns'},
  {slot = 34, mod = COMPANIONS, key = 'partyInTowns', number = true, of = 33, low = 0, high = 1, whole = true},
  {slot = 35, mod = COMPANIONS, key = 'esperWithFullParty'},
  {slot = 36, mod = COMPANIONS, key = 'collectGuestEquipment'},
}

local function id(e) return e.key .. (e.number and ' value' or '') end

local function fits(e, v)
  if not e.number then return type(v) == 'boolean' end
  return type(v) == 'number' and v >= e.low and v <= e.high and (not e.whole or v % 1 == 0)
end

-- No script sees another one's symbols, so a multiplier is found through the jump to the code that loads it.
local function multiplier(memory, e, patches)
  local function s32(b, i) return string.unpack('<i4', string.char(b[i], b[i + 1], b[i + 2], b[i + 3])) end
  for _, p in ipairs(patches) do
    local jump = p.target and p.blockCode and memory.readArray(p.target, 5)
    if jump and jump[1] == 0xE9 then
      local code = p.target + 5 + s32(jump, 2)
      local b = memory.readArray(code, 64)
      for i = 1, 56 do
        if b[i] == 0xF3 and b[i + 1] == 0x0F and (b[i + 2] == 0x10 or b[i + 2] == 0x59) then   -- movss or mulss xmm0
          local at = b[i + 3] == 0x05 and code + i + 7 + s32(b, i + 4) or b[i + 3] == 0x04 and b[i + 4] == 0x25 and s32(b, i + 5)
          local v = at and memory.float[at]
          return fits(e, v) and v or nil
        end
      end
    end
  end
end

-- Bountiful Bundle writes its file when the game closes, so what runs now is read from the code it patches.
-- Returns live(entry) -> value or nil. The option files are tables only.
function H.live(loadfile, memory)
  local known = {}
  return function(e)
    if not e.mod.options then return nil end
    local o = known[e.key]
    if o == nil then
      local ok, made = pcall(function() return loadfile(e.mod.options .. e.key:gsub('^%l', string.upper) .. '.lua', 't', {})() end)
      o = ok and type(made) == 'table' and type(made.patches) == 'table' and made or false
      known[e.key] = o
    end
    if not o then return nil end
    local ok, v = pcall(function()
      if e.number then return multiplier(memory, e, o.patches) end
      for _, p in ipairs(o.patches) do
        if p.target and p.originalBytes then
          local now = memory.readArray(p.target, #p.originalBytes)
          for i, byte in ipairs(p.originalBytes) do if now[i] ~= byte then return true end end
          return false
        end
      end
    end)
    if ok then return v end
    return nil
  end
end

-- deps: config, read(path) -> text or nil, write(path, text) -> bool, text (page.lua's lua_get and lua_set), log(line);
-- only in the co-op script: live (H.live), rule(slot) -> the host's value or nil.
function H.create(deps)
  local X, T = {}, deps.text
  local log = deps.log or function() end
  local running            -- what the mods started with; Manifesto and Companions never change it

  -- One reading of every file: get(entry) -> value or nil.
  local function reader()
    local held = {}   -- a settings file can outlive its mod
    return function(e)
      local m = e.mod
      if held[m] == nil then
        local text = deps.read(m.script) ~= nil and deps.read(m.path) or nil
        held[m] = text or false
        if text and m.kind == 'json' then
          local ok, t = pcall(deps.config.loadJson, m.path)
          held[m] = ok and type(t) == 'table' and t or false
        end
      end
      if not held[m] then return nil end
      if m.kind == 'lua' then return T.lua_get(held[m], e.key, e.number and 'number' or 'boolean') end
      local o = held[m][e.key]
      if type(o) ~= 'table' then return nil end
      local v
      if e.number then v = o.parameter else v = o.state end
      if type(v) == (e.number and 'number' or 'boolean') then return v end
      return nil
    end
  end

  local function started()
    if not running then
      local get = reader()
      running = {}
      for _, e in ipairs(H.LIST) do running[e.slot] = get(e) end
    end
    return running
  end
  if deps.rule then started() end

  -- What runs in this game: number per slot, switches as 0 and 1. A mod that is not here has none.
  function X.here()
    started()
    local out = {}
    for _, e in ipairs(H.LIST) do
      local v = running[e.slot]
      if v ~= nil and deps.live and (not e.of or out[e.of] == 1) then
        local live = deps.live(e)
        if live ~= nil then v = live end
      end
      if type(v) == 'boolean' then v = v and 1 or 0 end
      out[e.slot] = v
    end
    return out
  end

  local function kept()
    if deps.read(H.FILE) == nil then return {} end
    local ok, t = pcall(deps.config.loadJson, H.FILE)
    return ok and type(t) == 'table' and t or {}
  end
  local function save(t)
    t.version = 1   -- saveJson refuses an empty table
    local ok, done = pcall(deps.config.saveJson, H.FILE, t)
    return ok and done ~= false
  end

  local function near(a, b) return math.abs(a - b) < 0.0006 end

  -- The mods whose settings are not the host's, and the host's values for them.
  function X.differ()
    local here, names, want, seen = X.here(), {}, {}, {}
    for _, e in ipairs(H.LIST) do
      local theirs = deps.rule(e.slot)
      local counts = not e.of or deps.rule(e.of) == 1
      if not e.number and (theirs == 0 or theirs == 1) then theirs = theirs == 1 end
      if here[e.slot] and counts and fits(e, theirs) and not near(e.number and theirs or theirs and 1 or 0, here[e.slot]) then
        want[id(e)] = theirs
        if not seen[e.mod] then seen[e.mod] = true; names[#names + 1] = e.mod.name end
      end
    end
    return names, want
  end

  -- 'host', 'own' or nil: what the next start of the game does.
  function X.planned()
    if X.plan == nil then X.plan = kept().next or false end
    return X.plan or nil
  end

  -- Whether own values are kept for a mod that is here.
  function X.keeps()
    if X.kept == nil then
      local own = kept().own
      X.kept = false
      for _, e in ipairs(H.LIST) do
        if type(own) == 'table' and own[id(e)] ~= nil and started()[e.slot] ~= nil then X.kept = true end
      end
    end
    return X.kept
  end

  function X.take()
    local _, want = X.differ()
    if next(want) == nil then return false end
    local t = kept()
    t.next, t.host = 'host', want
    if not save(t) then return false end
    X.plan = 'host'
    return true
  end

  function X.cancel()
    local t = kept()
    t.next, t.host = nil, nil
    if not save(t) then return false end
    X.plan = false
    return true
  end

  function X.giveBack()
    if not X.keeps() then return false end
    local t = kept()
    t.next, t.host = 'own', nil
    if not save(t) then return false end
    X.plan = 'own'
    return true
  end

  local function write(m, want)
    if m.kind == 'json' then
      local t = deps.config.loadJson(m.path)
      for _, e in ipairs(H.LIST) do
        local v = e.mod == m and want[id(e)]
        if e.mod == m and v ~= nil and type(t[e.key]) == 'table' then
          if e.number then t[e.key].parameter = v + 0.0 else t[e.key].state = v end
        end
      end
      return deps.config.saveJson(m.path, t) ~= false
    end
    local old = deps.read(m.path)
    local text = old
    for _, e in ipairs(H.LIST) do
      local v = want[id(e)]
      if e.mod == m and v ~= nil then text = T.lua_set(text, e.key, v) end
    end
    if text == old then return true end
    if load(text, '=settings', 't', {}) == nil then return false end
    if deps.write(m.path, text) == true then return true end
    deps.write(m.path, old)
    return false
  end

  -- At the start of the game, before the mods read their files. Returns what was done.
  function X.start()
    local t = kept()
    local plan = t.next
    if plan ~= 'host' and plan ~= 'own' then return nil end
    local from = plan == 'host' and t.host or t.own
    if type(from) ~= 'table' then from = {} end
    local get, own = reader(), type(t.own) == 'table' and t.own or {}
    local touched, want = {}, {}
    for _, e in ipairs(H.LIST) do
      local now, v = get(e), from[id(e)]
      if now ~= nil and type(v) == type(now) and (plan == 'own' or fits(e, v)) then
        want[id(e)] = e.number and math.tointeger(v) or v
        if plan == 'host' and own[id(e)] == nil then own[id(e)] = now end
        touched[e.mod] = true
      end
    end
    -- The own values are safe in our file before anything of another mod is written.
    t.own = own
    if plan == 'host' and not save(t) then
      log("the host's settings were not taken over: this player's own could not be kept")
      return nil
    end
    local failed = {}
    for _, m in ipairs(H.MODS) do
      if touched[m] then
        local ok, done = pcall(write, m, want)
        if not (ok and done) then
          failed[#failed + 1] = m.name
        elseif plan == 'own' then
          for _, e in ipairs(H.LIST) do if e.mod == m then own[id(e)] = nil end end
        end
      end
    end
    t.next, t.host = nil, nil
    if next(own) == nil then t.own = nil end
    if not save(t) then log('the choice about the settings of other mods stays and is carried out again at the next start') end
    log((plan == 'host' and "the host's settings are in place" or "this player's own settings are back") ..
        (#failed > 0 and ', but not for ' .. table.concat(failed, ', ') or ''))
    return plan, failed
  end

  return X
end

return H
