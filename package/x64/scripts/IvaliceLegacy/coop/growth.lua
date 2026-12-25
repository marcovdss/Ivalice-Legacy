-- Job growth history per save, stored by the loader as <save>.dir/IvaliceLegacyGrowth.json.
local M = {}

M.SAVE_ID = 'IvaliceLegacyGrowth'
M.SCHEMA = 1
M.RETRY_MS = 250
M.RETRIES = 40
M.NAMES = {'Vaan', 'Ashe', 'Fran', 'Balthier', 'Basch', 'Penelo'}
M.TITLE_LOCATIONS = {[12] = true, [13] = true}   -- the title menu and the credits
local NO_JOB, JOBS, LEVEL_MAX, LEVELS = 255, 12, 99, 100

local function whole(v, lo, hi)   -- an integer in [lo, hi], or nil
  if type(v) ~= 'number' or v ~= v or v % 1 ~= 0 or v < lo or v > hi then return nil end
  return math.tointeger(v)
end

local function job(v) return v == NO_JOB or (whole(v, 0, JOBS - 1) ~= nil) end

local function pairOk(a, b) return job(a) and job(b) and (a == NO_JOB or a ~= b) end

-- A decoded ilc_growth_member -> the table the save handler writes, or nil when the member has no history.
function M.to_json(m)
  if type(m) ~= 'table' or m.valid ~= 1 or type(m.jobs) ~= 'string' then return nil end
  local runs, last = {}, nil
  for t = m.tracked_from + 1, m.max_level do
    local a, b = m.jobs:byte(2 * t + 1), m.jobs:byte(2 * t + 2)
    if a * 256 + b ~= last then
      runs[#runs + 1] = {t, a, b, (a == NO_JOB and b == NO_JOB) and 0 or 1}
      last = a * 256 + b
    end
  end
  return {fp = {level = m.fp_level, hp = m.fp_hp, mp = m.fp_mp, stat = {m.fp_stat[1], m.fp_stat[2], m.fp_stat[3],
                                                                        m.fp_stat[4]}},
          tracked_from = m.tracked_from, max = m.max_level, carry = {hp = m.carry_hp, mp = m.carry_mp}, runs = runs}
end

-- A saved member table -> an ilc_growth_member table, or nil (and why) when it is not a well-formed history.
function M.from_json(j)
  if type(j) ~= 'table' or type(j.fp) ~= 'table' or type(j.carry) ~= 'table' then return nil, 'shape' end
  local maxLevel = whole(j.max, 1, LEVEL_MAX)
  local from = whole(j.tracked_from, 0, LEVEL_MAX)
  -- An empty runs list may come back from JSON as null, an object or nothing.
  local runs = j.runs
  if type(runs) ~= 'table' then
    if from == nil or from ~= maxLevel then return nil, 'shape' end
    runs = {}
  end
  local fp, carry = j.fp, j.carry
  local stat = type(fp.stat) == 'table' and fp.stat or {}
  local rec = {valid = 1, tracked_from = from, max_level = maxLevel, fp_level = whole(fp.level, 1, LEVEL_MAX),
               carry_hp = whole(carry.hp, 0, 999), carry_mp = whole(carry.mp, 0, 999),
               fp_hp = whole(fp.hp, 0, 0xFFFFFFFF), fp_mp = whole(fp.mp, 0, 0xFFFF),
               fp_stat = {whole(stat[1], 0, 0xFFFFFFFF), whole(stat[2], 0, 0xFFFFFFFF), whole(stat[3], 0, 0xFFFFFFFF),
                          whole(stat[4], 0, 0xFFFFFFFF)}}
  for _, k in ipairs({'tracked_from', 'max_level', 'fp_level', 'carry_hp', 'carry_mp', 'fp_hp', 'fp_mp'}) do
    if rec[k] == nil then return nil, k end
  end
  for s = 1, 4 do if rec.fp_stat[s] == nil then return nil, 'fp_stat' end end
  if from > maxLevel or rec.fp_level ~= maxLevel then return nil, 'levels' end
  local bytes = {}
  for i = 1, 2 * LEVELS do bytes[i] = NO_JOB end
  local nextLevel = from + 1
  for k = 1, #runs do
    local r = runs[k]
    if type(r) ~= 'table' then return nil, 'run' end
    local first, a, b, on = whole(r[1], 1, LEVEL_MAX), r[2], r[3], whole(r[4], 0, 1)
    if first ~= nextLevel or first > maxLevel or on == nil or not pairOk(a, b) then return nil, 'run' end
    local after = runs[k + 1]
    local last = type(after) == 'table' and whole(after[1], 1, LEVEL_MAX) or maxLevel + 1
    if last == nil or last <= first then return nil, 'run order' end
    for t = first, last - 1 do
      bytes[2 * t + 1] = on == 1 and math.tointeger(a) or NO_JOB
      bytes[2 * t + 2] = on == 1 and math.tointeger(b) or NO_JOB
    end
    nextLevel = last
  end
  if nextLevel ~= maxLevel + 1 then return nil, 'runs short' end
  local chunks = {}
  for i = 1, #bytes, 100 do chunks[#chunks + 1] = string.char(table.unpack(bytes, i, i + 99)) end
  rec.jobs = table.concat(chunks)
  return rec
end

-- opts: bridge, codec, after(ms, fn), log(text).
function M.create(opts)
  local C = opts.codec
  local F = C.enums.growth_flag
  local E = C.enums.error
  -- Errors that judge the record itself. Any other error may pass, so the call is tried again.
  local REJECTS = {[E.UNKNOWN_OP] = true, [E.NOT_IMPLEMENTED] = true, [E.BAD_ARGS] = true, [E.BAD_HEADER] = true,
                   [E.ABI_MISMATCH] = true, [E.TOO_LARGE] = true, [E.BAD_LENGTH] = true, [E.BAD_TYPE] = true,
                   [E.BAD_FIELD] = true, [E.CONFLICT] = true}
  local held = {}   -- loaded entries by name; a save writes them back until the module reports that member itself
  local G = {saves = 0, loads = 0, resets = 0, refused = 0, sent = 0}
  local pending, tries, armed = nil, 0, false

  local function note(text) opts.log('Legacy job growth: ' .. text) end

  local function record(flags, members)
    return {header = C.header('GROWTH', C.size('ilc_growth'), 0), flags = flags, members = members or {}}
  end

  local function pump()
    armed = false
    if not pending then return end
    local bridge = opts.bridge
    if bridge and bridge.is_ready() then
      local ok, reply, err, code = pcall(bridge.set_growth, record(pending.flags, pending.members))
      if ok and reply and not err then
        pending, tries = nil, 0
        G.sent = G.sent + 1
        return
      end
      if ok and code ~= nil and REJECTS[code] then
        G.refused = G.refused + 1
        if pending.flags == F.LOAD and next(pending.members) then
          note('the saved history was refused (' .. tostring(err) .. '); members grow from their level on')
          pending.members, held = {}, {}
        else
          note('the history was refused (' .. tostring(err) .. ')')
          pending = nil
          return
        end
      end
    end
    tries = tries + 1
    if tries >= M.RETRIES then
      note('the co-op module did not take the history; members grow from their level on')
      pending, tries = nil, 0
      return
    end
    if opts.after and not armed then
      armed = true
      opts.after(M.RETRY_MS, pump)
    end
  end

  local function request(flags, members)
    pending, tries = {flags = flags, members = members or {}}, 0
    pump()
  end

  -- Save handler: the table the loader writes beside the save, or nil when the module cannot answer.
  function G.on_save()
    local bridge = opts.bridge
    if not (bridge and bridge.is_ready()) then return nil end
    local r, err = bridge.get_growth()
    if not r and err == 'BUSY' then r = bridge.get_growth() end
    if not r or (r.flags & F.ATTACHED) == 0 then return nil end   -- not hooked: keep the sidecar on disk
    local out = {schema = M.SCHEMA, members = {}}
    for i, name in ipairs(M.NAMES) do
      local own = M.to_json(r.members[i])
      if own then held[name] = nil end
      out.members[name] = own or held[name]
    end
    G.saves = G.saves + 1
    return out
  end

  -- Load handler: data is the table the save handler wrote, or nil when the save has none.
  function G.on_load(_, data)
    local members = {}
    held = {}
    if type(data) == 'table' and data.schema == M.SCHEMA and type(data.members) == 'table' then
      for i, name in ipairs(M.NAMES) do
        local m, why = M.from_json(data.members[name])
        if m then
          members[i] = m
          held[name] = data.members[name]
        elseif data.members[name] ~= nil then
          note(name .. "'s saved history is not readable (" .. tostring(why) .. '); grows from the current level on')
        end
      end
    end
    G.loads = G.loads + 1
    request(F.LOAD, members)
  end

  function G.reset()
    G.resets = G.resets + 1
    held = {}
    request(F.RESET, nil)
  end

  -- ev: the loader's event table. Returns false when this loader cannot keep per-save data.
  function G.register(ev)
    if type(ev) ~= 'table' or type(ev.registerSaveHandler) ~= 'function' or
        type(ev.registerLoadHandler) ~= 'function' then
      note('this Lua loader has no save handlers; the history is not kept with saves')
      return false
    end
    local ok = ev.registerLoadHandler(M.SAVE_ID, function(path, data)
      local fine, why = pcall(G.on_load, path, data)
      if not fine then note('load handler failed (' .. tostring(why) .. ')') end
    end) == true
    ok = ev.registerSaveHandler(M.SAVE_ID, function()
      local fine, out = pcall(G.on_save)
      if not fine then
        note('save handler failed (' .. tostring(out) .. ')')
        return nil
      end
      return out
    end) == true and ok
    if type(ev.registerEventSync) == 'function' then
      ok = ev.registerEventSync('onNewGameStart', function() pcall(G.reset) return true end) == true and ok
    end
    if type(ev.registerEventAsync) == 'function' then
      ok = ev.registerEventAsync('onMapJump', function(to)
        if M.TITLE_LOCATIONS[to] then pcall(G.reset) end
      end) == true and ok
    end
    if not ok then note('a handler did not register') end
    return ok
  end

  function G.pending() return pending ~= nil end

  return G
end

return M
