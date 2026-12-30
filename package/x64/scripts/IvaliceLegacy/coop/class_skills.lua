-- Class skills' side of the co-op module: says whether a skill may run, and sends the answers allies give to a chain.
local M = {}

M.PERIOD_MS = 250
M.STATUS_TICKS = 4             -- the module's status is read once a second, and again before each order
M.WAIT_MS = 2500               -- an ally leaves the chain to the players this long
M.WAIT_PLAYER_MS = 5000        -- and this long while a player could answer it too
M.RETRY_MS = 4000              -- an order that led to nothing passes to the next ally after this long
M.AGAIN_MS = 500               -- a busy ally is asked again after this long
M.AGAIN = {ACTING = true, NO_FIELD = true, EXPIRED = true}
M.LOG_LIMIT = 40
M.SITE = 'IvaliceLegacy.skills.site'
M.SHARE_SYMBOL = 'ilc_skill_share'
M.LOOK_EVERY = 5000000   -- microseconds: the loader logs a line for each name it does not know yet
-- The layout signature_skills.lua writes.
M.SHARE = {MAGIC = 0x31414C49, SEQ = 4, COUNT = 8, LIST = 16, ENTRY = 16, MAX = 4, ASKED = 80, ASKED_AT = 88}

-- opts: bridge, codec, memory, event, after(ms, fn), clock() (microseconds), log(text), away() (another host's world; optional).
function M.create(opts)
  local mem, L = opts.memory, M.SHARE
  local READY = opts.codec.enums.ready_bit.SKILLS or 0   -- a module without class skills has no such bit
  local P = {orders = 0, refused = 0}
  local looked
  local base, site, humans, ticks, armed, told, lines = nil, nil, 0, 0, false, false, 0
  -- The link being answered, in its own age, which stops with the battle: {key, age, moving, free = {[member] = when}, hold}
  local link
  local order   -- the order the module has not answered yet: {id, member, at, link}

  local function setSite(value)
    if site == value then return end
    local first = site == nil
    site = value
    if first then pcall(opts.event.createFlag, M.SITE, value) end
    pcall(opts.event.setFlag, M.SITE, value)
  end

  local function readStatus()
    local status = opts.bridge.is_ready() and opts.bridge.get_status() or nil
    setSite(status and status.ready_mask & READY ~= 0 and 1 or 0)
    humans = status and status.human_members or 0
    return site == 1
  end

  -- The answers on offer: {member, step, action, handle, age_ms}, or nil while there is nothing to read.
  function P.offers()
    if not base then
      local now = opts.clock()
      if looked and now - looked < M.LOOK_EVERY then return nil end
      looked = now
      local ok, at = pcall(mem.getSymbol, M.SHARE_SYMBOL)
      if not ok or type(at) ~= 'number' or at == 0 or mem.u32[at] ~= L.MAGIC then return nil end
      base = at
    end
    local seq = mem.u32[base + L.SEQ]
    local count = mem.u32[base + L.COUNT]
    if seq % 2 ~= 0 or count < 1 or count > L.MAX then return nil end
    local out = {}
    for i = 1, count do
      local at = base + L.LIST + (i - 1) * L.ENTRY
      local head = mem.u32[at]
      out[i] = {member = head & 0xFF, step = head >> 8 & 0xFF, action = head >> 16, handle = mem.u32[at + 4],
                age_ms = mem.u32[at + 8]}
    end
    return mem.u32[base + L.SEQ] == seq and out or nil
  end

  local function played(member) return humans >> member & 1 == 1 end

  local function follow(first)
    local key = first.handle .. ':' .. first.step
    if not link or link.key ~= key or first.age_ms < link.age then link = {key = key, free = {}, hold = 0} end
    link.moving = first.age_ms > (link.age or first.age_ms)
    link.age = first.age_ms
  end

  -- The ally to send now, if any. One order is out at a time, and none while the battle stands still.
  function P.pick(list)
    if not link.moving or order and order.link == link or link.age < link.hold then return nil end
    local wait = M.WAIT_MS
    for _, o in ipairs(list) do if played(o.member) then wait = M.WAIT_PLAYER_MS end end
    if link.age < wait then return nil end
    for _, o in ipairs(list) do
      if not played(o.member) and link.age >= (link.free[o.member] or 0) and o.handle ~= 0 then return o end
    end
  end

  local function note(member, text)
    lines = lines + 1
    if lines <= M.LOG_LIMIT then opts.log(string.format('Legacy class skills: ally %d %s', member, text)) end
  end

  -- Reads what became of the last order: a busy ally may be asked again, any other refusal passes on at once.
  local function settle(now)
    local result = opts.bridge.use_result(order.id)
    if not result and now - order.at < M.RETRY_MS * 1000 then return end
    note(order.member, result or 'gave no answer')
    if result and result ~= 'SENT' and result ~= 'UNKNOWN' then
      mem.u64[base + L.ASKED_AT] = 0
      P.refused = P.refused + 1
      order.link.hold = 0
      if M.AGAIN[result] then order.link.free[order.member] = order.link.age + M.AGAIN_MS end
    end
    order = nil
  end

  function P.send(o, now)
    link.free[o.member], link.hold = math.huge, link.age + M.RETRY_MS
    mem.u32[base + L.ASKED] = o.member | o.action << 16
    mem.u64[base + L.ASKED_AT] = now
    local id, why = opts.bridge.use_skill(o.member, o.action, o.handle)
    if id then
      P.orders = P.orders + 1
      order = {id = id, member = o.member, at = now, link = link}
      return
    end
    P.refused = P.refused + 1
    link.hold = 0
    mem.u64[base + L.ASKED_AT] = 0
    note(o.member, 'was refused (' .. tostring(why) .. ')')
  end

  local function work()
    if ticks % M.STATUS_TICKS == 0 then readStatus() end
    ticks = ticks + 1
    local now = opts.clock()
    if order then settle(now) end
    if site ~= 1 or opts.away and opts.away() then return end   -- the host's game sends its own allies
    local list = P.offers()
    if not list then return end
    follow(list[1])
    if not P.pick(list) or not readStatus() or humans == 0 then return end
    local o = P.pick(list)   -- again: who plays whom may have changed since the last status
    if o then P.send(o, now) end
  end

  function P.tick()
    armed = false
    local ok, why = pcall(work)
    if not ok and not told then
      told = true
      opts.log('Legacy class skills: ally answers failed (' .. tostring(why) .. ')')
    end
    P.start()
  end

  function P.start()
    if armed then return end
    armed = true
    opts.after(M.PERIOD_MS, P.tick)
  end

  return P
end

return M
