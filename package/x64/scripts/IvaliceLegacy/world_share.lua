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
