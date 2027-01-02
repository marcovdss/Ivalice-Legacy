-- Online co-op: the settings of other mods that change the game itself. A friend may take the host's over; their own values are
-- kept in a file of ours. The mods read their files once, so a change is made at the next start, before they do.
local H = {}

H.FILE = 'scripts/config/IvaliceLegacy/host_settings.json'
local BOUNTIFUL = {name = 'Bountiful Bundle', path = 'scripts/config/TheInsurgentsBountifulBundleConfig.json', kind = 'json',
                   options = 'scripts/TheInsurgentsBountifulBundle/Options/'}
local MANIFESTO = {name = 'Manifesto', path = 'scripts/config/TheInsurgentsManifestoConfig.lua', kind = 'lua'}
local COMPANIONS = {name = 'Companions', path = 'scripts/config/TheInsurgentsCompanionsConfig.lua', kind = 'lua'}
H.MODS = {BOUNTIFUL, MANIFESTO, COMPANIONS}

-- slot: where the host's value travels (world_share.lua). `of`: a number that counts only while that switch is on.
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
  {slot = 24, mod = BOUNTIFUL, key = 'expMultiplier', number = true, of = 23},
  {slot = 25, mod = BOUNTIFUL, key = 'lpMultiplier'},
  {slot = 26, mod = BOUNTIFUL, key = 'lpMultiplier', number = true, of = 25},
  {slot = 27, mod = BOUNTIFUL, key = 'partyMovementSpeedMultiplier'},
  {slot = 28, mod = BOUNTIFUL, key = 'partyMovementSpeedMultiplier', number = true, of = 27},
  {slot = 29, mod = MANIFESTO, key = 'smartStealingGambits'},
  {slot = 30, mod = MANIFESTO, key = 'trueInvisibility'},
  {slot = 31, mod = MANIFESTO, key = 'thirtySixGambitsAndOneSet'},
  {slot = 32, mod = MANIFESTO, key = 'noChainLootPickupPunishment'},
  {slot = 33, mod = COMPANIONS, key = 'partyInTowns'},
  {slot = 34, mod = COMPANIONS, key = 'partyInTowns', number = true, of = 33},
  {slot = 35, mod = COMPANIONS, key = 'esperWithFullParty'},
  {slot = 36, mod = COMPANIONS, key = 'collectGuestEquipment'},
}
H.MOST = 100   -- no number of the host's is larger

local function id(e) return e.key .. (e.number and ' value' or '') end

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
      if e.number then return memory.float[memory.getSymbol(o.parameter.symbol)] end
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
    local held = {}
    return function(e)
      local m = e.mod
      if held[m] == nil then
        local text = deps.read(m.path)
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

  -- What runs in this game: number per slot, switches as 0 and 1. A mod that is not here has none.
  function X.here()
    if not running then
      local get = reader()
      running = {}
      for _, e in ipairs(H.LIST) do running[e.slot] = get(e) end
    end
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
      if theirs and here[e.slot] and counts and theirs >= 0 and theirs <= H.MOST and not near(theirs, here[e.slot]) then
        if e.number then want[id(e)] = theirs else want[id(e)] = theirs ~= 0 end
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

  -- Whether this player's own values are kept.
  function X.keeps()
    if X.kept == nil then X.kept = next(kept().own or {}) ~= nil end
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
    local t = kept()
    if next(t.own or {}) == nil then return false end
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
          if e.number then t[e.key].parameter = v else t[e.key].state = v end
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
    return load(text, '=settings', 't', {}) ~= nil and deps.write(m.path, text) == true
  end

  -- At the start of the game, before the mods read their files. Returns what was done.
  function X.start()
    local t = kept()
    local plan = t.next
    if plan ~= 'host' and plan ~= 'own' then return nil end
    local want = plan == 'host' and t.host or t.own
    if type(want) ~= 'table' then want = {} end
    local get, own = reader(), type(t.own) == 'table' and t.own or {}
    local touched = {}
    for _, e in ipairs(H.LIST) do
      local now, v = get(e), want[id(e)]
      if now == nil or type(v) ~= type(now) then
        want[id(e)] = nil
      else
        if e.number then v = math.tointeger(v) or v; want[id(e)] = v end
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
        if not (ok and done) then failed[#failed + 1] = m.name end
      end
    end
    t.next, t.host = nil, nil
    if plan == 'own' and #failed == 0 then t.own = nil end
    save(t)
    log((plan == 'host' and "the host's settings are in place" or "this player's own settings are back") ..
        (#failed > 0 and ', but not for ' .. table.concat(failed, ', ') or ''))
    return plan, failed
  end

  return X
end

return H
