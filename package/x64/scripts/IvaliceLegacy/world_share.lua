-- Online co-op: whether this game shows another host's world, where nothing may count towards this player's own save.
-- The co-op module shares a few u32: the first is 1 while such a world runs here, the second counts the worlds it started for that.
local KEY = 'IvaliceLegacyWorldShare'
local loaded = rawget(_G, KEY)
if loaded then return loaded end   -- one timer per Lua state

local W = {SYMBOL = 'ilc_world_share', POLL_MS = 100, SEARCH_MS = 1000, OFFER_MS = 1000}
local at, away, count, watchers, armed = nil, false, 0, {}, false

local function find()
  if at then return true end
  local ok, found = pcall(memory.getSymbol, W.SYMBOL)
  if not ok or type(found) ~= 'number' or found == 0 then return false end
  at = found
  away, count = memory.u32[at] ~= 0, memory.u32[at + 4]
  return true
end

-- Where the module's words are, nil until the co-op script gave them a name.
function W.words() return at end

function W.away() return at ~= nil and memory.u32[at] ~= 0 end

-- The host's game settings (native/coop/src/online/rules.h): a word is 0 without a value, else 1 + 1000 times the value.
W.RULE = {jobGrowth = 1, foeVariation = 2, expShare = 3, statusResist = 4, classSkills = 5, allies = 6}
W.RULES, W.RULES_WANTED, W.RULES_HERE, W.RULES_TOLD, W.RULES_AT = 64, 1930, 1931, 1932, 1934

-- The host's value while this game shows their world, else nil.
function W.rule(slot)
  if not W.away() or memory.u32[at + 4 * W.RULES_TOLD] ~= 1 then return nil end
  local v = memory.u32[at + 4 * (W.RULES_AT + W.RULES + slot - 1)]
  if v == 0 then return nil end
  v = (v - 1) / 1000
  return math.tointeger(v) or v
end

-- The host's side: values[slot] = number, for the friends' games. False while nobody needs them.
function W.tellRules(values)
  if at == nil or memory.u32[at + 4 * W.RULES_WANTED] ~= 1 then return false end
  for slot = 1, W.RULES do
    local v = values[slot]
    memory.u32[at + 4 * (W.RULES_AT + slot - 1)] = v and math.floor(v * 1000 + 0.5) + 1 or 0
  end
  memory.u32[at + 4 * W.RULES_HERE] = 1
  return true
end

function W.rulesWanted() return at ~= nil and memory.u32[at + 4 * W.RULES_WANTED] == 1 end

local function tick()
  armed = false
  local known = at ~= nil
  if find() then
    local nowAway, nowCount = memory.u32[at] ~= 0, memory.u32[at + 4]
    if nowAway ~= away or nowCount ~= count or (not known and nowAway) then
      away, count = nowAway, nowCount
      for _, fn in ipairs(watchers) do pcall(fn, nowAway) end
    end
  end
  W.start()
end

function W.start()
  if armed or type(event) ~= 'table' or type(event.executeAfterMs) ~= 'function' then return end
  armed = true
  event.executeAfterMs(at and W.POLL_MS or W.SEARCH_MS, tick)
end

-- fn(away) runs after every world started for a visit, and when this player's own world is back.
function W.watch(fn)
  watchers[#watchers + 1] = fn
  W.start()
end

-- The co-op script's part: gives the module's words a name every Lua state can look up.
function W.offer(bridge)
  local function try()
    local online = bridge.is_ready() and bridge.get_online() or nil
    local address = online and online.world_words or 0
    if address ~= 0 then
      local ok, found = pcall(memory.getSymbol, W.SYMBOL)
      if ok and found == address or memory.registerGlobalSymbol(W.SYMBOL, address) == true then return end
    end
    event.executeAfterMs(W.OFFER_MS, function() pcall(try) end)
  end
  try()
end

rawset(_G, KEY, W)
return W
