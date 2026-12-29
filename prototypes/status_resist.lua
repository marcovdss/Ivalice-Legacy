-- Status resistance on bosses, hunts and Kings. Each party landing of a control ailment lasts shorter than the last,
-- and once it leaves the foe that ailment is refused for a while. State lives here only: no immunity bit or foe record
-- is written, so any failure leaves statuses native.
local S = {version = '0.1.1'}

S.STEPS = {1, 0.75, 0.5, 0.25}
S.IMMUNE_US = 30000000
S.FADE_US = 60000000
S.POLL_MS = 250
S.RECENT_US = 1000000
S.CLOCK_LOG_US = 10000000
S.STEP_CAP_US = 1000000  -- most game time one clock step may add, so a missed pause leaks at most this much
S.SPAWN_TRIES = 8
S.CAP_US = 60000000
S.LIFT_TRIES = 3

-- Timed controls: shorter per landing and refused after they leave.
S.SHORTEN = {[3] = 'stop', [4] = 'sleep', [5] = 'confuse', [13] = 'disable', [14] = 'immobilize', [15] = 'slow',
             [27] = 'berserk'}
-- No native timer (section 15 duration 0xFF): refused after they leave, never shortened.
S.IMMUNE_ONLY = {[7] = 'blind', [9] = 'silence', [16] = 'disease'}
-- Lifted after CAP_US of battle time: a Silenced foe cannot cast the Esuna that would clear it.
S.CAP = {[9] = true}
S.SCOPE = {}
for id, name in pairs(S.SHORTEN) do S.SCOPE[id] = name end
for id, name in pairs(S.IMMUNE_ONLY) do S.SCOPE[id] = name end

S.TOUGH = {boss = true, mark = true, rare = true}
S.EXTRA_TOUGH = {[16399] = true, [16859] = true}  -- Vossler, King Bomb: absent from Dynamic Bosses' kind list
S.KING_FIRST, S.KING_LAST = nil, nil             -- Bestiary id range of the Kings, given by attach

-- Exe 1.0.4.0. Reason bit 0 = Wait-mode battle menu, bit 10 = everyone holds still for one action. Mode 2 = in play.
S.REASONS_HELD = 0x01FD46D4
S.WAIT_BIT = 0x1
S.FREEZE_BIT = 0x400
S.GAME_MODE = 0x02064AD3
S.PAUSE_A, S.PAUSE_B = 0x0209AD28, 0x0209AD30

S.SETTINGS_FILE = 'scripts/config/IvaliceLegacy/status_resist.json'
S.settings = {enabled = 1, observe = 0, clockLog = 0}

S.LOG_LIMIT, S.NOTE_LIMIT = 400, 40
local logged, noted = 0, 0
S.print = function(line) print(line) end
local function log(line)
  if logged < S.LOG_LIMIT then logged = logged + 1; S.print('Legacy status resistance: ' .. line) end
end
local function note(line)
  if noted < S.NOTE_LIMIT then noted = noted + 1; log(line) end
end
S.log = log

S.kinds = {}
S.broken = false
S.wall = function() return event.getClock and event.getClock() or 0 end

local foes, known, recent, snapshot, pending = {}, {}, {}, {}, {}
local counts = {landed = 0, refused = 0, shortened = 0}
local clock = {game = 0, wall = nil, fallback = false, logWall = nil, logGame = 0}
S.classes = nil

function S.fail(where, err)
  if S.broken then return end
  S.broken = true
  pcall(S.publish)
  foes, known, recent, snapshot, pending = {}, {}, {}, {}, {}
  pcall(S.print, 'Legacy status resistance: off after an error in ' .. tostring(where) .. ': '
    .. tostring(err):gsub('[%z\r\n]', ' '))
end

local function guard(where, fn, ...)
  if S.broken then return nil end
  local ok, a, b = pcall(fn, ...)
  if not ok then S.fail(where, a) return nil end
  return a, b
end

function S.mode()
  if S.broken then return 'off' end
  if S.settings.observe == 1 then return 'observe' end
  if S.settings.enabled == 1 then return 'live' end
  return 'off'
end

-- ---------------------------------------------------------------- flags
-- Scripts do not share Lua state, so the menu scripts talk to this module through flags. Each menu script owns its
-- request flag; this module owns the state flags and follows the requests.
S.REQUEST = {enabled = 'IvaliceLegacy.resist.enabled', observe = 'IvaliceLegacy.resist.observe',
             clockLog = 'IvaliceLegacy.resist.clockLog'}
S.STATE = {mode = 'IvaliceLegacy.resist.state.mode', enabled = 'IvaliceLegacy.resist.state.enabled',
           observe = 'IvaliceLegacy.resist.state.observe', clock = 'IvaliceLegacy.resist.state.clock'}
local created = {}

local function put(name, value)
  if not (event and event.createFlag and event.setFlag) then return end
  if not created[name] then
    local ok, made = pcall(event.createFlag, name, value)
    created[name] = ok and made ~= false
    if created[name] then return end
  end
  pcall(event.setFlag, name, value)
end

-- mode is 'broken' after an error; the switches then read Off whatever was asked.
function S.publish()
  local live = not S.broken
  put(S.STATE.mode, S.broken and 'broken' or S.mode())
  put(S.STATE.enabled, live and S.settings.enabled or 0)
  put(S.STATE.observe, live and S.settings.observe or 0)
  put(S.STATE.clock, live and S.settings.clockLog or 0)
end

S.listening = {}

function S.request(key, value)
  if S.broken then return end
  if math.type(value) == 'float' and value == math.floor(value) then value = math.tointeger(value) end
  if value ~= 0 and value ~= 1 then return end
  if S.settings[key] ~= value then S.set(key, value) end
end

-- A request flag exists once its menu script has run: retry on each poll until all are watched.
function S.listen()
  if not (event and event.registerFlagCallback) then return end
  for key, name in pairs(S.REQUEST) do
    if not S.listening[key] and event.getFlag then
      local okGet, present = pcall(event.getFlag, name)
      if okGet and present ~= nil then
        S.listening[key] = true
        pcall(event.registerFlagCallback, name, function(cause, value)
          if cause ~= 2 then pcall(S.request, key, value) end
        end)
      end
    end
  end
end

-- ---------------------------------------------------------------- game clock
local function pointer(v) return v == 0 or (v >= 0x10000 and v < 0x800000000000) end

local function running()
  local mode = memory.u8[S.GAME_MODE]
  local held = memory.u32[S.REASONS_HELD]
  local a, b = memory.u64[S.PAUSE_A], memory.u64[S.PAUSE_B]
  if math.type(mode) ~= 'integer' or math.type(held) ~= 'integer' or math.type(a) ~= 'integer'
      or math.type(b) ~= 'integer' or mode < 0 or mode > 15 or not pointer(a) or not pointer(b) then
    error('unreadable pause state')
  end
  return mode == 2 and held & (S.WAIT_BIT | S.FREEZE_BIT) == 0 and a == 0 and b == 0, held, mode, a, b
end

-- Game microseconds: wall time counted while the battle runs, or while a Forge formula resolves (`resolving`), which
-- only happens in play. One step adds at most STEP_CAP_US. A pause state that reads wrong counts wall time.
function S.now(resolving)
  local wall = S.wall()
  if clock.wall == nil then clock.wall = wall return clock.game end
  local dt = wall - clock.wall
  clock.wall = wall
  if dt <= 0 then return clock.game end
  local ok, on = pcall(running)
  if not ok then
    if not clock.fallback then clock.fallback = true; log('pause state unreadable: the 30 s window counts wall time') end
    on = true
  end
  if on or resolving then clock.game = clock.game + math.min(dt, S.STEP_CAP_US) end
  return clock.game
end

local function clockLog()
  if S.settings.clockLog ~= 1 then clock.logWall = nil return end
  local wall = clock.wall or S.wall()
  if clock.logWall == nil then clock.logWall, clock.logGame = wall, clock.game return end
  if wall - clock.logWall < S.CLOCK_LOG_US then return end
  local ok, on, held, mode, a, b = pcall(running)
  log(string.format('clock: wall +%.1f s game +%.1f s held=0x%X mode=%s pause=%s/%s fallback=%s',
    (wall - clock.logWall) / 1e6, (clock.game - clock.logGame) / 1e6, ok and held or 0, ok and tostring(mode) or '?',
    ok and (a ~= 0 and 1 or 0) or '?', ok and (b ~= 0 and 1 or 0) or '?', clock.fallback and 'yes' or 'no'))
  clock.logWall, clock.logGame = wall, clock.game
end

-- ---------------------------------------------------------------- foes
local function isObject(v) return type(v) == 'table' or type(v) == 'userdata' end

local function nameOf(address, classes, helpers)
  local w = classes.getBattleUnitWork(helpers.getBattleUnitWork(address))
  if not isObject(w) or w.address == 0 then return nil end
  return w.ardUnit.name, w
end

local function toughness(name, w)
  if S.TOUGH[S.kinds[name]] == true or S.EXTRA_TOUGH[name] == true then return true end
  if not S.KING_FIRST then return false end
  local okB, b = pcall(function() return w.ardClass.bestiaryIdentifier end)
  return okB and math.type(b) == 'integer' and b >= S.KING_FIRST and b <= S.KING_LAST
end

function S.forget(address)
  foes[address], known[address], recent[address], snapshot[address] = nil, nil, nil, nil
end

-- Foe record when `target` is a tough foe, else nil. A new name at a known keep is a new foe.
local function foeOf(unit, classes, helpers)
  if not isObject(unit) or unit.type ~= 1 then return nil end
  local address = unit.address
  if type(address) ~= 'number' or address == 0 then return nil end
  S.classes = classes
  local name, w = nameOf(address, classes, helpers)
  if name == nil then return nil end
  local k = known[address]
  if k and k.name ~= name then S.forget(address); k = nil end
  if not k then k = {name = name, tough = toughness(name, w)}; known[address] = k end
  if not k.tough then return nil end
  local f = foes[address]
  if not f then f = {address = address, name = name, st = {}}; foes[address] = f end
  return f
end

local function stateOf(f, id)
  local s = f.st[id]
  if not s then s = {n = 0, on = false}; f.st[id] = s end
  return s
end

-- Landings still counted: one step back per full minute since the ailment left.
local function count(s, now)
  if s.on or not s.leftAt or s.n == 0 then return s.n end
  local back = (now - s.leftAt) // S.FADE_US
  return math.max(0, s.n - back)
end

local function immune(s, now)
  return s ~= nil and not s.on and s.immuneUntil ~= nil and now < s.immuneUntil
end

local function left(f, id, s, now, how)
  s.n = count(s, now)
  s.on, s.leftAt, s.immuneUntil = false, now, now + S.IMMUNE_US
  note(string.format('%s left foe %s (%s): refused for 30 s, %d landing(s) counted', S.SCOPE[id], tostring(f.name),
    how, s.n))
end

function S.factor(n)
  return S.STEPS[math.min(n + 1, #S.STEPS)]
end

-- An ailment that left the foe before the poll saw it go: its window starts now.
local function sync(f, id, keep, now)
  local s = f.st[id]
  if s and s.on and keep.temporaryStatusEffects[id] ~= 1 then left(f, id, s, now, 'wore off') end
  return s
end

-- Duration a party add of `id` may run, the fresh landing's allowance, and for a refresh the budget left. A refresh
-- never runs past the end its landing was allowed.
local function clamp(s, id, wasOn, keep, queued, full, now)
  if wasOn then
    local remaining = keep.statusEffectDurations[id]
    local budget = remaining
    if s and s.on and s.allowance and s.landed then
      budget = math.max(remaining, s.allowance - math.max(0, s.landed - remaining))
    end
    return math.max(1, remaining, math.min(queued, budget)), nil, budget
  end
  local allowance = math.max(1, math.floor(full * S.factor(s and count(s, now) or 0)))
  return math.max(1, math.min(queued, allowance)), allowance, nil
end

-- After an add: a party ailment that came on is a landing, a refresh rebases the budget, one that went off starts
-- its window.
local function settle(f, id, keep, wasOn, party, actor, allowance, budget, now, how)
  local on = keep.temporaryStatusEffects[id] == 1
  local s = f.st[id]
  if on and not wasOn then
    local r = recent[f.address] or {}
    recent[f.address] = r
    r[id] = now
    if party then
      s = stateOf(f, id)
      s.n = math.min(count(s, now) + 1, #S.STEPS - 1)   -- past the floor nothing is counted
      s.on, s.leftAt, s.immuneUntil = true, nil, nil
      s.capAt, s.tries = S.CAP[id] and now + S.CAP_US or nil, 0
      s.landed = keep.statusEffectDurations[id]
      s.allowance = allowance or s.landed
      counts.landed = counts.landed + 1
    end
    if S.settings.observe == 1 then
      log(string.format('seen landing foe=%s id=%d (%s) src=%s%s', tostring(f.name), id, S.SCOPE[id],
        party and 'party' or 'foe', tostring(actor)))
    end
  elseif on and wasOn and budget and s and s.on then
    s.allowance, s.landed = budget, keep.statusEffectDurations[id]
  elseif not on and wasOn and s and s.on then
    left(f, id, s, now, how)
  end
end

-- ---------------------------------------------------------------- hooks
function S.see(unit, classes, helpers)
  if S.mode() == 'off' then return end
  guard('see', foeOf, unit, classes, helpers)
end

-- True while `id` is refused on the foe at `address` (Proficiency's R.mayAdd).
function S.refuses(address, id)
  if S.mode() ~= 'live' or not S.SCOPE[id] then return false end
  local f = foes[address]
  if not f then return false end
  return guard('refuses', function()
    local now = S.now(true)
    local okK, keep = pcall(S.classes.getBattleUnitKeep, address)
    if okK and isObject(keep) then sync(f, id, keep, now) end
    return immune(f.st[id], now)
  end) == true
end

local function partyHitsFoe(caster, target)
  return isObject(caster) and caster.type == 0 and isObject(target) and target.type == 1
end

local function newlyAdded(plus, before, id)
  return plus.addedStatusEffects[id] == 1 and not (before and before[id])
end

-- After Forge 181/182 and before Proficiency hears what landed: refused ailments are taken back. A status spell that
-- landed nothing else reads "Immune", as Forge 181's own immunity branch does.
function S.gate(n, formula, caster, target, classes, helpers, before)
  if S.mode() ~= 'live' or not partyHitsFoe(caster, target) then return end
  guard('gate', function()
    local f = foeOf(target, classes, helpers)
    if not f then return end
    local now, refused = S.now(true), 0
    for id in pairs(S.SCOPE) do
      if newlyAdded(formula.target, before, id) and immune(sync(f, id, target, now), now) then
        formula.target.addedStatusEffects[id] = 0
        refused = refused + 1
      end
    end
    if refused == 0 then return end
    counts.refused = counts.refused + refused
    if n ~= 181 or formula.skipState == 1 then return end
    for id = 0, 31 do if newlyAdded(formula.target, before, id) then return end end
    formula.skipState, formula.outcomeType = 1, 10
  end)
end

-- A lift rides Forge 324's own removal, which runs while the battle thread waits on the formula; the poll thread
-- never writes. After LIFT_TRIES commits that leave the ailment on, it stays.
local function capped(f, keep, plus, was, now)
  local lift = {}
  for id in pairs(S.CAP) do
    local s = f.st[id]
    if was[id] and s and s.on and s.capAt and now >= s.capAt and keep.permanentStatusEffects[id] ~= 1
        and plus.removedStatusEffects[id] ~= 1 then
      if s.tries >= S.LIFT_TRIES then
        s.capAt = nil
        note(string.format('%s on foe %s did not lift: it stays until cured', S.SCOPE[id], tostring(f.name)))
      else
        s.tries = s.tries + 1
        plus.addedStatusEffects[id] = 0
        plus.removedStatusEffects[id] = 1
        lift[id] = true
      end
    end
  end
  return lift
end

-- Forge 324, before the original commits. Returns what afterCommit needs, or nil.
function S.beforeCommit(formula, caster, target, classes, helpers)
  local mode = S.mode()
  if mode == 'off' then return nil end
  return guard('324 before', function()
    if not isObject(caster) or not isObject(target) or target.type ~= 1 or target.address == 0 then return nil end
    local f = foeOf(target, classes, helpers)
    if not f then return nil end
    local plus, keep, now = formula.target, target, S.now(true)
    local was, granted, budgets = {}, {}, {}
    for id in pairs(S.SCOPE) do
      sync(f, id, keep, now)
      was[id] = keep.temporaryStatusEffects[id] == 1
    end
    local lift = mode == 'live' and capped(f, keep, plus, was, now) or {}
    local party = caster.type == 0
    if party and mode == 'live' then
      for id in pairs(S.SCOPE) do
        if plus.addedStatusEffects[id] == 1 then
          local s = f.st[id]
          if not was[id] and immune(s, now) then
            plus.addedStatusEffects[id] = 0
            counts.refused = counts.refused + 1
          elseif S.SHORTEN[id] then
            local full = helpers.getStatusEffectDuration(caster.address, id)
            local queued = plus.statusEffectDurations[id]
            if queued == -1 then queued = full end
            local allowed
            allowed, granted[id], budgets[id] = clamp(s, id, was[id], keep, queued, full, now)
            if allowed < queued then counts.shortened = counts.shortened + 1 end
            plus.statusEffectDurations[id] = allowed
          end
        end
      end
    end
    return {f = f, was = was, granted = granted, budgets = budgets, party = party, actor = caster.identifier,
            lift = lift}
  end)
end

-- After the commit: a party ailment that came on is a landing; one that went off starts its window.
function S.afterCommit(pre, formula, caster, target, classes, helpers)
  if not pre then return end
  -- functions after 324 (the 331 combat log) must not read a lift as this caster's cure
  for id in pairs(pre.lift) do pcall(function() formula.target.removedStatusEffects[id] = 0 end) end
  if S.mode() == 'off' then return end
  guard('324 after', function()
    local now = S.now(true)
    local how = caster.type == 1 and 'cleansed' or 'removed'
    for id in pairs(S.SCOPE) do
      settle(pre.f, id, target, pre.was[id], pre.party, pre.actor, pre.granted[id], pre.budgets[id], now,
        pre.lift[id] and 'lifted after 60 s' or how)
    end
  end)
end

-- Proficiency's direct adds (R.apply op 'add') take the same refusal, clamp and landing as a commit. Returns the
-- duration to write (nil = write nothing) and a token for afterDirect.
function S.beforeDirect(source, keep, id, d, classes, helpers)
  if S.mode() == 'off' or not S.SCOPE[id] or not partyHitsFoe(source, keep) then return d end
  local out = guard('direct before', function()
    local f = foeOf(keep, classes, helpers)
    if not f then return nil end
    local now = S.now(true)
    local s = sync(f, id, keep, now)
    local t = {f = f, id = id, was = keep.temporaryStatusEffects[id] == 1, actor = source.identifier, d = d}
    if S.mode() ~= 'live' then return t end
    if not t.was and immune(s, now) then
      counts.refused = counts.refused + 1
      t.d = false
    elseif S.SHORTEN[id] then
      local full = helpers.getStatusEffectDuration(source.address, id)
      t.d, t.allowance, t.budget = clamp(s, id, t.was, keep, d, full, now)
      if t.d < d then counts.shortened = counts.shortened + 1 end
      if t.was and t.d <= keep.statusEffectDurations[id] then t.d = false end
    end
    return t
  end)
  if not out then return d end
  if out.d == false then return nil end
  return out.d, out
end

function S.afterDirect(t, keep)
  if not t or S.mode() == 'off' then return end
  guard('direct after', function()
    settle(t.f, t.id, keep, t.was, true, t.actor, t.allowance, t.budget, S.now(true), 'removed')
  end)
end

-- ---------------------------------------------------------------- poll
local function readBits(keep)
  local out = {}
  for id in pairs(S.SCOPE) do out[id] = keep.temporaryStatusEffects[id] == 1 end
  return out
end

local function gone(keep)
  return keep.temporaryStatusEffects[0] == 1 or keep.permanentStatusEffects[0] == 1 or keep.currentHp == 0
end

-- Instanced Foes' spawn hook names the work a new foe takes; its keep (u64 at work + 0x698) may be set a little later.
S.BUW_KEEP = 0x698
local function spawned(buw)
  local ok, keep = pcall(function() return memory.u64[buw + S.BUW_KEEP] end)
  if ok and math.type(keep) == 'integer' and keep ~= 0 then S.forget(keep) return true end
  return false
end

local function checkSpawns()
  for buw, tries in pairs(pending) do
    if spawned(buw) or tries <= 1 then pending[buw] = nil else pending[buw] = tries - 1 end
  end
end

function S.spawn(foe)
  local ok, buw = pcall(function() return foe.buw end)
  if not ok or math.type(buw) ~= 'integer' or buw == 0 then return end
  spawned(buw)
  pending[buw] = S.SPAWN_TRIES
end

function S.poll()
  if S.mode() == 'off' then return end
  guard('poll', function()
    local now = S.now()
    clockLog()
    checkSpawns()
    local classes = S.classes
    if not classes then return end
    for address, f in pairs(foes) do
      local okK, keep = pcall(classes.getBattleUnitKeep, address)
      if not okK or keep == nil or gone(keep) then
        S.forget(address)
      else
        local bits = readBits(keep)
        local before = snapshot[address]
        local r = recent[address] or {}
        for id, on in pairs(bits) do
          local s = f.st[id]
          if s and s.on and not on then left(f, id, s, now, 'wore off') end
          if on and before and not before[id] and not (r[id] and now - r[id] <= S.RECENT_US)
              and S.settings.observe == 1 then
            log(string.format('unseen landing foe=%s id=%d (%s)', tostring(f.name), id, S.SCOPE[id]))
          end
        end
        snapshot[address] = bits
      end
    end
  end)
end

-- ---------------------------------------------------------------- lifetime
function S.reset()
  if counts.landed + counts.refused > 0 then
    log(string.format('map summary: %d landing(s), %d refused, %d shortened', counts.landed, counts.refused,
      counts.shortened))
  end
  counts = {landed = 0, refused = 0, shortened = 0}
  foes, known, recent, snapshot, pending = {}, {}, {}, {}, {}
  noted = 0
end

function S.view(address)
  local f = foes[address]
  if not f then return nil end
  local now, out = S.now(), {}
  for id, s in pairs(f.st) do
    out[id] = {landings = count(s, now), on = s.on, refused = immune(s, now),
               refusedFor = immune(s, now) and (s.immuneUntil - now) or 0,
               liftsIn = s.on and s.capAt and math.max(0, s.capAt - now) or nil}
  end
  return out
end

-- ---------------------------------------------------------------- settings
-- The switch sits on the Foes page and the two diagnostics under Co-op > Advanced > Developer; they ask through flags.
local function bit(value, fallback)
  if math.type(value) == 'float' and value == math.floor(value) then value = math.tointeger(value) end
  if value == 0 or value == 1 then return value end
  return fallback
end

-- Only the switch is saved: the developer toggles start Off at every launch.
S.SAVED = {enabled = true}

function S.loadSettings()
  local data = config and config.loadJson and config.loadJson(S.SETTINGS_FILE)
  if type(data) ~= 'table' then return end
  for key in pairs(S.SAVED) do S.settings[key] = bit(data[key], S.settings[key]) end
end

function S.saveSettings()
  if not (config and config.saveJson) then return end
  local ok, failure = pcall(config.saveJson, S.SETTINGS_FILE, {enabled = S.settings.enabled})
  if not ok or failure == false then log('settings were not saved (' .. tostring(failure) .. ')') end
end

function S.set(key, value)
  if S.settings[key] == nil then return end
  local was = S.mode()
  S.settings[key] = bit(value, S.settings[key])
  if S.mode() ~= was then S.reset() end
  S.saveSettings()
  S.publish()
  log('mode ' .. S.mode())
end

local function tick()
  S.listen()
  S.poll()
  event.executeAfterMs(S.POLL_MS, tick)
end
S.tick = tick

function S.attach(kinds, kingFirst, kingLast)
  S.kinds = type(kinds) == 'table' and kinds or {}
  if math.type(kingFirst) == 'integer' and math.type(kingLast) == 'integer' then
    S.KING_FIRST, S.KING_LAST = kingFirst, kingLast
  end
  S.loadSettings()
  S.publish()
  S.listen()
  local okH, Helper = pcall(require, 'scripts.InstancedFoes.Helper')
  if okH and type(Helper) == 'table' and type(Helper.onSpawn) == 'function' then
    local okS = pcall(Helper.onSpawn, function(foe) if not S.broken then pcall(S.spawn, foe) end end)
    if not okS then log('spawn listener not set: a respawned foe is told apart by its name and its KO only') end
  else
    log('Instanced Foes helper not found: a respawned foe is told apart by its name and its KO only')
  end
  if type(event.executeAfterMs) == 'function' then event.executeAfterMs(S.POLL_MS, tick) end
  log(string.format('%s, mode %s', S.version, S.mode()))
  return true
end

return S
