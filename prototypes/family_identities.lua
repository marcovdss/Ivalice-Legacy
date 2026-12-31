-- Family identities: each weapon family's own behaviour for any wielder, plus guard fatigue and the shared Broken state.
-- The original Forge function runs first (except Counterflow, which moves the roll's input); every decision is pcall-guarded.
-- Forge objects: caster/target are battle unit keeps; formula is the hit's work record; formula.target the hit's result
-- (removedHp, addedHp, removedMp, stat slots the engine applies after the hit; -1 = no change).
-- Forge's class objects raise on undefined fields, so a wrong object is a dead identity, never a crash.
local M = {}
M.version = '0.6.0'

M.ATTACK = 150
M.SUMMON_MIN = 27  -- identifiers 27-39 are the Espers; guests and party wield, summons do not

M.PIERCE_FACTOR = 0.7        -- Spear: 30% of Defence ignored per hit (Expose's relative weight)
M.MEND_FACTOR = 1.2          -- Rod: healing spells +20% (about half of Faith, always on)
M.COUNTERFLOW_FACTOR = 2     -- Pole: twice the counter chance the Counter licence grants
M.COUNTERFLOW_BASE = 2  -- Pole without Counter: Speed / 2, the chance the Counter augment itself grants
M.COUNTERFLOW_BOOSTED = 2  -- ...or Speed x 2 with Counter Boost (Forge 7's own pair)
M.COUNTER_BOOST = 'counterBoost'  -- Forge's name for the Counter Boost augment (classes/getAugments.lua bit 7)
M.COUNTERFLOW_STEP = 10      -- every blow taken without countering adds 10 to the next chance (flow)
M.COUNTERFLOW_CAP = 75       -- without the Counter augment the chance never passes 75; with it, 100
M.COUNTERFLOW_WINDOW = 20000000  -- microseconds of play
M.CHAIN_EXTRA = 1  -- Katana: one extra hit once a combo rolls
M.CHAIN_MAX = 11  -- the engine's own PC cap (function 10)
M.AFFLICT_FACTOR = 2         -- Crossbow: double the on-hit status chance
M.AFFLICT_CAP = 100
M.SPELLBREAK_SHARE = 0.1     -- Mace: burn 10% of the hit's damage as MP
M.SPELLBREAK_MIN = 3
M.SPELLBREAK_CAP = 0.1       -- never more than 10% of the target's max MP in one hit
M.SUNDER_STEP = 0.05         -- Axe: -5% of the fight's starting Defence per hit
M.SUNDER_FLOOR = 0.5  -- never below half of it; a hit there still Breaks
M.CADENCE_STEP = 0.06        -- Fists: +6% damage per consecutive Attack on the same target
M.CADENCE_HASTE = 0.05       -- and the next action charges 5% faster per step
M.CADENCE_CAP = 5            -- at most five steps (+30% damage, next charge 25% faster)
M.CADENCE_WINDOW = 10000000  -- 10 s without striking that target breaks the streak
M.COMBO_WINDOW = 350000  -- hits closer than this are one Attack's combo
M.FATIGUE_CUT = 0.25         -- Guard fatigue: each avoid in a row cuts shield, weapon and parry evasion by 25%
M.FATIGUE_MAX = 4            -- four in a row and the next attack meets no evasion at all
M.FATIGUE_WINDOW = 10000000  -- 10 s without being attacked and the guard is fresh again
M.BROKEN_WINDOW = 10000000   -- Broken: a party member cut a foe's Defence or Magick Resist in the last 10 s
M.REGEN_WINDOW = 5000000  -- Guard fatigue: a Regen holder's guard is fresh after 5 s without being attacked
M.TIRED_STEPS = 2  -- Unseen: a foe with this many fatigue steps loses its dodge to a ninja sword
M.SUNDER_STAGGER = 2  -- Sunder: on a Staggered foe each hit dents twice as deep; the floor is unchanged
M.INTERRUPT_PUSH = 0.10  -- True aim: a gun hit on a foe about to act pushes its charge back 10%
M.COUNTER_PARRY_EVADE = 30  -- weapon evade a rolled counter gets so the swing can happen (Forge 41: roll < evade)

-- Sunder dents keyed by target address with a maxHp/level fingerprint; all clear on save load, new game and map jump.
local dents = {}
local cadence = {}
local flows = {}
local fatigue = {}
-- Not cleared by M.reset: party keep addresses outlive a map jump or a load, and the loan must still be taken back.
local lent = {}
local pendingCharge = {}
-- Broken: foe keep address -> {at, hp, level, by, byAt, renew}; the fingerprint makes a recycled address a new foe.
local broken = {}
function M.reset()
  dents = {} cadence = {} flows = {} fatigue = {} pendingCharge = {} broken = {}
  if M.resetProcs then M.resetProcs() end
end

local function wallClock()
  return type(event) == 'table' and type(event.getClock) == 'function' and event.getClock() or 0
end
-- The Proficiency runtime's clock of play, shared so both modules date Broken alike; the event clock without it.
function M.playClock(resolving)
  local R = rawget(_G, 'IvaliceLegacyProficiency')
  if type(R) == 'table' and type(R.playClock) == 'function' then return R.playClock(resolving) end
  return wallClock()
end

-- `keepLive` (the axe) restarts the window but keeps a live entry's breaker while now - byAt <= BROKEN_WINDOW;
-- after that the axe user is credited. Without a clock (0) nothing is kept.
function M.noteBroken(target, now, by, keepLive)
  if type(target) ~= 'table' or type(now) ~= 'number' or now <= 0 then return false end
  local address = target.address
  if type(address) ~= 'number' or address <= 0 then return false end
  local who = type(by) == 'number' and by or nil
  local old = keepLive and broken[address]
  if old and type(old.by) == 'number' and old.by ~= who and type(old.byAt) == 'number'
     and old.hp == target.maxHp and old.level == target.level
     and now >= old.at and now - old.at <= M.BROKEN_WINDOW
     and now >= old.byAt and now - old.byAt <= M.BROKEN_WINDOW then
    broken[address] = {at = now, hp = target.maxHp, level = target.level, by = old.by, byAt = old.byAt, renew = who,
                       hold = old.hold}
    return true
  end
  local last = broken[address]
  broken[address] = {at = now, hp = target.maxHp, level = target.level, by = who, byAt = now,
                     hold = last and last.hp == target.maxHp and last.level == target.level and last.hold or nil}
  return true
end
-- Broken for `length` microseconds; a shorter Break landing meanwhile does not cut it.
function M.breakFor(target, now, by, length)
  if not M.noteBroken(target, now, by) then return false end
  local entry = broken[target.address]
  entry.hold = math.max(entry.hold or 0, now + length)
  return true
end
local function brokenLeft(entry, now) return math.max(entry.at + M.BROKEN_WINDOW, entry.hold or 0) - now end

-- The live entry for this foe: at most BROKEN_WINDOW old and the same foe (maxHp and level match). Anything else is dropped.
local function brokenEntry(target, now)
  if type(target) ~= 'table' or type(now) ~= 'number' or now <= 0 then return nil end
  local address = target.address
  local entry = broken[address]
  if not entry then return nil end
  if entry.hp ~= target.maxHp or entry.level ~= target.level or brokenLeft(entry, now) < 0 then
    broken[address] = nil
    return nil
  end
  return entry
end
function M.isBroken(target, now) return brokenEntry(target, now) ~= nil end
-- Who Broke the foe; nil when nobody is recorded or the foe is not Broken.
function M.brokenBy(target, now)
  local entry = brokenEntry(target, now)
  if not entry then return nil end
  if type(entry.byAt) == 'number' and now - entry.byAt > M.BROKEN_WINDOW then
    return entry.renew or (entry.hold and now <= entry.hold and entry.by) or nil
  end
  return entry.by
end

-- Staggered: the Proficiency runtime owns the push budget. False when the runtime is not loaded or the foe is unreadable.
function M.isStaggered(target, classes, helpers)
  local R = rawget(_G, 'IvaliceLegacyProficiency')
  if type(R) ~= 'table' or type(R.foeStaggered) ~= 'function' then return false end
  local ok, staggered = pcall(R.foeStaggered, target.address, classes, helpers)
  return ok and staggered == true
end

-- Regen held by a unit (temporary, or an Auto-Regen accessory's permanent one).
function M.holdsRegen(unit)
  local ok, held = pcall(function() return unit.temporaryStatusEffects.regen == 1 end)
  if ok and held then return true end
  local okAuto, auto = pcall(function() return unit.permanentStatusEffects.regen == 1 end)
  return okAuto and auto == true
end

-- At most REPORT_LIMIT lines per identity per load, so a frequent one (guns) cannot hide the rest.
local REPORT_LIMIT = 150
local reported = {}
-- Identities whose wrap already logged a failure this load: a broken reader prints one line, not one per hit.
local failed = {}
local boostLoggedReset
local function clearLog() reported = {} failed = {} if boostLoggedReset then boostLoggedReset() end end

-- One throttled error line per failed wrap pcall (per identity, per load), so "nothing applied" and "dead
-- identity" read differently in the log. Never raises.
function M.fail(deps, identity, err)
  if failed[identity] then return end
  failed[identity] = true
  local report = deps and deps.report
  if report then pcall(report, 'error', identity, (tostring(err):gsub('[%z\r\n]', ' '))) end
end

-- 'weapon=<id> offhand=<id>' for the family lines (dual wield, shields).
function M.who(unit)
  local ok, text = pcall(function() return 'weapon=' .. tostring(unit.weapon) .. ' offhand=' .. tostring(unit.offhand) end)
  return ok and text or 'weapon=? offhand=?'
end

-- Deps read at call time, so an adapter never has to thread them through.
local registered = nil

local function int(v) return type(v) == 'number' and v % 1 == 0 and v >= 0 end

-- A character-controlled wielder: the party and guests, never foes, never Esper summons.
function M.isWielder(unit)
  return type(unit) == 'table' and unit.type == 0 and int(unit.identifier) and unit.identifier < M.SUMMON_MIN
end

-- The common gate: a Legacy campaign in memory, a wielder, and (unless wantAttack is false) an
-- ordinary Attack with the named family's weapon.
function M.applies(formula, caster, category, deps, wantAttack)
  deps = deps or registered
  if deps.active() ~= true then return false end
  if not M.isWielder(caster) then return false end
  if wantAttack ~= false and formula.action ~= M.ATTACK then return false end
  return deps.category(caster) == category
end

-- ---------- Sunder: the axe grind ----------

-- Dent toward half the fight's starting Defence (`steps` = 2 on a Staggered foe). Returns before, after when it dented;
-- nil, nil, true at the floor. `result` is formula.target, whose defense slot the engine applies after the hit (as Expose, 138).
function M.dent(target, result, steps, now)
  if target.type ~= 1 then return nil end
  local before = target.defense
  if type(before) ~= 'number' or before <= 0 then return nil end
  local address = target.address
  if type(address) ~= 'number' or address <= 0 then return nil end
  local entry = dents[address]
  -- A defence above the baseline means the fight reset the unit: re-baseline. A lower value is our grind or Expose.
  if not entry or entry.hp ~= target.maxHp or entry.level ~= target.level or entry.baseline < before then
    entry = {baseline = before, hp = target.maxHp, level = target.level}
    dents[address] = entry
  end
  local floor = math.ceil(entry.baseline * M.SUNDER_FLOOR)
  if before <= floor then return nil, nil, true end  -- at the floor: no deeper dent; the caller renews Broken
  local after = math.max(math.floor(before - math.max(1, entry.baseline * M.SUNDER_STEP * (steps or 1))), floor)
  -- Another stage of this hit may already have queued a lower Defence (an Expose rider): keep the lower.
  local queued = result.defense
  if type(queued) == 'number' and queued >= 0 and queued <= after then return nil end
  result.defense = after
  entry.pct = math.floor((1 - after / entry.baseline) * 100 + 0.5)  -- the HUD's "Defense -N%"; read nowhere else
  entry.at = type(now) == 'number' and now > 0 and now or nil        -- when it was last deepened: the HUD hides a dent that old
  return before, after
end

-- Wraps: each Forge adapter composes one of these around its original.

-- formula.outcomeType (proc work +0x24): 1-4 parry or block, 5 body evade (Forge 41/42), 10 Safety (Forge 0).
-- Forge's onHitPre middleware 280 already stops the hit stage on all of these, so M.evaded is a defensive guard.
M.EVADED = {[1] = true, [2] = true, [3] = true, [4] = true, [5] = true, [10] = true}
function M.evaded(formula)
  local ok, outcome = pcall(function() return formula.outcomeType end)
  return ok and M.EVADED[outcome] == true
end

-- Axe, fam function 68 (shared with hand-bombs, excluded by the category gate). functions/280.lua sets skipState = 1
-- whenever outcomeType is not 0, so evaded, missed or Safety-stopped swings never reach 68; the
-- M.evaded test below is a defensive guard.
function M.wrap68(original, deps)
  assert(type(original) == 'function', 'original function required')
  return function(formula, caster, target, functions, classes, helpers)
    local deps = deps or registered
    local result = table.pack(original(formula, caster, target, functions, classes, helpers))
    local ok, before, after, twice, floored = pcall(function()
      if not M.applies(formula, caster, 'axe', deps) then return nil end
      -- defensive guard in case a later Forge runs 68 after an evade
      if M.evaded(formula) then return nil end
      -- a Staggered foe takes the dent twice as deep (the floor stays at half)
      local twice = M.isStaggered(target, classes, helpers)
      local before, after, floored = M.dent(target, formula.target, twice and M.SUNDER_STAGGER or 1, deps.clock and deps.clock() or 0)
      -- a fresh dent, or a hit at the floor, Breaks the foe; a live Broken keeps its breaker
      if before or floored then M.noteBroken(target, deps.clock and deps.clock() or 0, caster.address, true) end
      if before then M.noteProc('SUNDER', caster.address, wallClock()) end   -- the log tag only
      return before, after, twice, floored
    end)
    if ok and before and deps.report then
      pcall(deps.report, 'sunder', caster.identifier, target.identifier, before, after, M.who(caster))
      if twice then pcall(deps.report, 'sunder-staggered', caster.identifier, target.identifier, before, after) end
    elseif ok and floored and deps.report then
      pcall(deps.report, 'sunder-floor', caster.identifier, target.identifier, 'broken renewed', M.who(caster))
    elseif not ok then
      M.fail(deps, 'sunder', before)
    end
    return table.unpack(result, 1, result.n)
  end
end

-- Spear, combine 113: scale the Defence term, restore afterwards; outside the damage-floor wrapper, so the floor judges the pierced Defence.
function M.pierceWrap(inner, deps)
  assert(type(inner) == 'function', 'inner function required')
  return function(formula, caster, target, functions, classes, helpers)
    local deps = deps or registered
    local ok, pierced = pcall(function()
      return M.applies(formula, caster, 'spear', deps) and formula.outcomeType ~= 10
        and type(formula.modifier) == 'number' and formula.modifier > 0
    end)
    if not ok then M.fail(deps, 'pierce', pierced) end
    if not ok or not pierced then return inner(formula, caster, target, functions, classes, helpers) end
    local before = formula.modifier
    formula.modifier = before * M.PIERCE_FACTOR
    local result = table.pack(inner(formula, caster, target, functions, classes, helpers))
    formula.modifier = before
    -- Brave: while the wielder holds Bravery each landed hit Breaks the foe (no extra Defence loss)
    local okB, braveHit = pcall(function()
      if target.type ~= 1 or formula.caster.statusEffects.bravery ~= 1 then return false end
      local removed = formula.target.removedHp
      return type(removed) == 'number' and removed > 0
    end)
    if okB and braveHit then
      M.noteBroken(target, deps.clock and deps.clock() or 0, caster.address)
      if deps.report then pcall(deps.report, 'pierce-broken', caster.identifier, target.identifier, M.who(caster)) end
    end   -- an unreadable status table counts as not Brave
    if deps.report then
      local okD, damage = pcall(function() return formula.target.removedHp end)
      pcall(deps.report, 'pierce', caster.identifier, target.identifier, before, 'removed=' .. tostring(okD and damage or '?'),
            M.who(caster))
    end
    return table.unpack(result, 1, result.n)
  end
end

-- Ninja sword, accuracy setup 22: drops weapon and shield evasion after the original copies them; runs after the Proficiency adapter.
local ZERO = {'evadeWeapon', 'evadeShield'}
local ZERO_DODGE = {'evadeWeapon', 'evadeShield', 'evadeParry'}
local HELD = {'slow', 'immobilize', 'stop'}
-- Held = Slow, Immobilize or Stop; tired = TIRED_STEPS or more guard-fatigue steps.
function M.heldOrTired(target, deps)
  local okHeld, held = pcall(function()
    for _, name in ipairs(HELD) do if target.temporaryStatusEffects[name] == 1 then return name end end
  end)
  if okHeld and held then return held end
  local now = deps.clock and deps.clock() or 0
  if M.fatigueSteps(target, now) >= M.TIRED_STEPS then return 'tired' end
  return nil
end
function M.wrap22(original, deps)
  assert(type(original) == 'function', 'original function required')
  return function(formula, caster, target, functions, classes, helpers)
    local deps = deps or registered
    local result = table.pack(original(formula, caster, target, functions, classes, helpers))
    local ok, removed = pcall(function()
      if not M.applies(formula, caster, 'ninjaSword', deps) then return nil end
      local gone = {}
      local reason = target.type == 1 and M.heldOrTired(target, deps) or nil
      for _, field in ipairs(reason and ZERO_DODGE or ZERO) do
        local v = formula[field]
        if type(v) == 'number' and v > 0 then gone[#gone + 1] = field .. '=' .. v end
        formula[field] = 0
      end
      return #gone > 0 and (table.concat(gone, ' ') .. (reason and (' ' .. reason) or '')) or nil
    end)
    if ok and removed and deps.report then
      pcall(deps.report, 'unseen', caster.identifier, target.identifier, removed, M.who(caster))
    elseif not ok then
      M.fail(deps, 'unseen', removed)
    end
    return table.unpack(result, 1, result.n)
  end
end

-- Gun, accuracy roll 44 (formula 27's whole evade stage: `accuracyRate <= random(100)`, outcome 6; Blind halves accuracyRate
-- in Forge 33). The roll runs unchanged and a miss it produced is taken back.
function M.wrap44(original, deps)
  assert(type(original) == 'function', 'original function required')
  return function(formula, caster, target, functions, classes, helpers)
    local deps = deps or registered
    local okGate, before = pcall(function()
      if not M.applies(formula, caster, 'gun', deps) then return nil end
      return {skip = formula.skipState, outcome = formula.outcomeType, rate = formula.accuracyRate}
    end)
    if not okGate then M.fail(deps, 'true-aim', before) end
    local result = table.pack(original(formula, caster, target, functions, classes, helpers))
    if okGate and before then
      local ok, prevented = pcall(function()
        if formula.skipState == 1 and formula.outcomeType == 6 and before.skip ~= 1 then
          formula.skipState, formula.outcomeType = before.skip, before.outcome
          return true
        end
        return false
      end)
      if ok and prevented and deps.report then
        pcall(deps.report, 'true-aim', caster.identifier, target.identifier, 'rate=' .. tostring(before.rate), M.who(caster))
      elseif not ok then
        M.fail(deps, 'true-aim', prevented)
      end
    end
    return table.unpack(result, 1, result.n)
  end
end

-- Crossbow, rate copy 171: doubles the on-hit rate (cap 100) before function 175 rolls.
function M.wrap171(original, deps)
  assert(type(original) == 'function', 'original function required')
  return function(formula, caster, target, functions, classes, helpers)
    local deps = deps or registered
    local result = table.pack(original(formula, caster, target, functions, classes, helpers))
    local ok, before = pcall(function()
      if not M.applies(formula, caster, 'crossbow', deps, false) then return nil end
      local rate = formula.onHitRate
      if type(rate) ~= 'number' or rate <= 0 then return nil end
      return rate
    end)
    if ok and before then
      formula.onHitRate = math.min(M.AFFLICT_CAP, before * M.AFFLICT_FACTOR)
      if deps.report then pcall(deps.report, 'afflict', caster.identifier, before, formula.onHitRate, M.who(caster)) end
    elseif not ok then
      M.fail(deps, 'afflict', before)
    end
    return table.unpack(result, 1, result.n)
  end
end

-- Mace and fists, post-damage 165: Spellbreak stacks on any queued MP loss, capped by the foe's pool.
-- Foes are keyed by address with a maxHp fingerprint. Combo follow-ups are not a fresh Attack.
local function cadenceNext(caster, target, deps)
  local now = deps.clock and deps.clock() or 0
  if type(now) ~= 'number' then now = 0 end
  local struck = deps.wall and deps.wall() or now
  local m = cadence[caster.address]
  local same = m and m.target == target.address and m.hp == target.maxHp
    and (now == 0 or now - m.at <= M.CADENCE_WINDOW)
  local hits = same and m.hits or 0
  local fresh = hits == 0 or now == 0 or struck - m.struck >= M.COMBO_WINDOW
  return same and m or nil, fresh, hits + (fresh and 1 or 0), now, struck
end

local function plainHit(formula, caster, target, deps)
  local damage = formula.target.removedHp
  return M.isWielder(caster) and deps.active() == true and formula.action == M.ATTACK and target.type == 1
    and type(damage) == 'number' and damage > 0
end

-- The damage factor wrap165 gives this hit after the Proficiency hook, read without moving the streak.
function M.cadenceScale(formula, caster, target, deps)
  deps = deps or registered
  if not deps or not plainHit(formula, caster, target, deps) or deps.category(caster) ~= 'unarmed' then return 1 end
  local _, _, hits = cadenceNext(caster, target, deps)
  return 1 + math.min(hits - 1, M.CADENCE_CAP) * M.CADENCE_STEP
end

function M.cadenceStep(caster, target, deps)
  local m, fresh, hits, now, struck = cadenceNext(caster, target, deps)
  if not m then
    m = {target = target.address, hp = target.maxHp}
    cadence[caster.address] = m
  end
  m.hits, m.at, m.struck = hits, now, struck
  -- completed: the Attack that fills the streak (step CADENCE_CAP), once per streak
  local completed = fresh and m.hits - 1 >= M.CADENCE_CAP and not m.completed
  if completed then m.completed = true end
  return {steps = math.min(m.hits - 1, M.CADENCE_CAP), fresh = fresh, completed = completed}
end

function M.wrap165(original, deps)
  assert(type(original) == 'function', 'original function required')
  return function(formula, caster, target, functions, classes, helpers)
    local deps = deps or registered
    local result = table.pack(original(formula, caster, target, functions, classes, helpers))
    local ok, kind, value = pcall(function()
      if not plainHit(formula, caster, target, deps) then return nil end
      local damage = formula.target.removedHp
      local category = deps.category(caster)
      if category == 'mace' then
        local maxMp = target.maxMp
        if type(maxMp) ~= 'number' or maxMp <= 0 or target.currentMp <= 0 then return nil end
        local queued = (formula.target.mpUpdateState == 1) and (formula.target.removedMp or 0) or 0
        local room = target.currentMp - queued
        if room <= 0 then return nil end
        local wanted = math.max(M.SPELLBREAK_MIN, math.floor(damage * M.SPELLBREAK_SHARE))
        local cap = math.floor(maxMp * M.SPELLBREAK_CAP)
        -- the caller adds the burn to the queued loss, so a Green Mage's leech and the burn stack
        return 'spellbreak', math.min(wanted, cap, room)
      elseif category == 'unarmed' then
        return 'cadence', M.cadenceStep(caster, target, deps)
      elseif category == 'gun' then
        -- About to act: charge at least 3/4 full, or standing still before a big move.
        local w = formula.target.battleUnitWork
        if type(w) ~= 'table' or w.address == 0 then return nil end
        local Rt = rawget(_G, 'IvaliceLegacyProficiency')
        if type(Rt) == 'table' and type(Rt.isWinding) == 'function' and Rt.isWinding(w) then return 'interrupt', w end
        local cur, req = w.currentChargeTime, w.requiredChargeTime
        if type(cur) ~= 'number' or type(req) ~= 'number' or req <= 0 or not (cur < req and cur * 4 >= req * 3) then return nil end
        return 'interrupt', w
      end
      return nil
    end)
    if ok and kind == 'spellbreak' and (value or 0) > 0 then
      -- an MP gain queued on the foe by another stage stays (324 nets addedMp - removedMp)
      local queued = (formula.target.mpUpdateState == 1) and (formula.target.removedMp or 0) or 0
      formula.target.mpUpdateState = 1
      formula.target.removedMp = queued + value
      if deps.report then
        pcall(deps.report, 'spellbreak', caster.identifier, formula.target.identifier, value,
              'damage=' .. tostring(formula.target.removedHp), M.who(caster))
      end
    elseif ok and kind == 'cadence' and value and value.steps > 0 then
      -- scale the settled damage of this hit; a fresh Attack also hastens the fighter's next charge
      formula.target.removedHp = math.floor(formula.target.removedHp * (1 + value.steps * M.CADENCE_STEP))
      local haste = value.fresh and value.steps * M.CADENCE_HASTE or 0
      -- Via the Proficiency runtime when loaded, so a Cadence bonus and a Proficiency bonus for the same action never stack.
      local Rt = rawget(_G, 'IvaliceLegacyProficiency')
      local arm = (type(Rt) == 'table' and type(Rt.armCharge) == 'function') and Rt.armCharge or deps.armCharge
      if haste > 0 and arm then pcall(arm, caster.address, haste, classes, helpers) end
      if deps.report then
        pcall(deps.report, 'cadence', caster.identifier, target.identifier, value.steps,
              value.fresh and 'fresh' or 'combo', formula.target.removedHp, M.who(caster))
      end
      -- a completed streak is one counter for Ki Flow and the hybrid counter stages (Proficiency sets the callback)
      if value.completed and type(M.onFullCadence) == 'function' then
        local okCb, err = pcall(M.onFullCadence, caster, target)
        if not okCb then M.fail(deps, 'cadence-callback', err) end
        if deps.report then pcall(deps.report, 'cadence-full', caster.identifier, target.identifier, okCb and 'ok' or 'failed') end
      end
    elseif ok and kind == 'interrupt' and value then
      local Rt = rawget(_G, 'IvaliceLegacyProficiency')
      local okP, before, after = pcall(function()
        if type(Rt) ~= 'table' or type(Rt.pushFoe) ~= 'function' then return nil end
        return Rt.pushFoe(value, target.address, M.INTERRUPT_PUSH, caster.address, target)
      end)
      if okP and before and deps.report then
        pcall(deps.report, 'true-aim-push', caster.identifier, target.identifier, before, after, M.who(caster))
      elseif not okP then
        M.fail(deps, 'true-aim-push', before)
      end
    elseif not ok then
      M.fail(deps, 'wrap165', kind)
    end
    return table.unpack(result, 1, result.n)
  end
end

-- Channel (staff, Forge 170): while the caster holds Faith a landed damage spell Breaks the foe's Magick Resist.
function M.channel(formula, caster, target, deps)
  deps = deps or registered
  if not deps or not M.applies(formula, caster, 'staff', deps, false) then return false end
  if type(target) ~= 'table' or target.type ~= 1 then return false end
  local damage = formula.target.removedHp
  if type(damage) ~= 'number' or damage <= 0 then return false end
  local okF, faith = pcall(function() return formula.caster.statusEffects.faith == 1 end)
  if not (okF and faith) then
    local okT, held = pcall(function() return caster.temporaryStatusEffects.faith == 1 end)
    if not (okT and held) then return false end
  end
  return M.noteBroken(target, deps.clock and deps.clock() or 0, caster.address)
end

-- Rod, heal amount 110: items heal through 127, so potions stay native. 110 sends a heal to addedHp and a backfire to
-- removedHp, so a backfire is never amplified.
local function healBranch(result)
  local reversed = result.statusEffects.reverse == 1
  if result.classification == 13 then return reversed end
  return not reversed
end

function M.mendWrap(original, deps)
  assert(type(original) == 'function', 'original function required')
  return function(formula, caster, target, functions, classes, helpers)
    local deps = deps or registered
    local ok, gate = pcall(function()
      return M.applies(formula, caster, 'rod', deps, false) and target.type == 0
    end)
    if not ok or not gate then return original(formula, caster, target, functions, classes, helpers) end
    local result = table.pack(original(formula, caster, target, functions, classes, helpers))
    -- Scale what the original landed, not the input; a zero heal stays zero.
    local okAfter, heal = pcall(function()
      return healBranch(formula.target) and formula.target.addedHp or nil
    end)
    if okAfter and type(heal) == 'number' and heal > 0 then
      formula.target.addedHp = math.floor(heal * M.MEND_FACTOR)
      if deps.report then pcall(deps.report, 'mend', caster.identifier, heal, formula.target.addedHp, M.who(caster)) end
    elseif not okAfter then
      M.fail(deps, 'mend', heal)
    end
    return table.unpack(result, 1, result.n)
  end
end

-- Pole, counter roll 8: the one wrap that gates on the target's keep.
-- Flow builds per blow taken without countering; Forge 8 rolls only in battle stance. The engine performs a counter only
-- for a unit holding the Counter augment, so a pole wielder without it is lent the bit in its temporary augments.
-- A licence is the permanent Counter augment, or a temporary one this module did not lend.
local function realCounter(keep)
  if keep.permanentAugments.counter == 1 then return true end
  return keep.temporaryAugments.counter == 1 and not lent[keep.address]
end

-- Forge 7 reads formula.target.augments.counterBoost (effective view); permanent and temporary keep tables count too.
-- The licence test stays on the keep: only it can tell a licence from the loan.
local boostLogged = false
boostLoggedReset = function() boostLogged = false end
function M.hasCounterBoost(keep, deps, formula)
  local name = M.COUNTER_BOOST
  local sources = {
    {'permanent', function() return keep.permanentAugments[name] end},
    {'temporary', function() return keep.temporaryAugments[name] end},
    {'formula', function() return formula.target.augments[name] end},
  }
  local held, readable, source = false, 0, 'none'
  for _, s in ipairs(sources) do
    local ok, v = pcall(s[2])
    if ok and type(v) == 'number' then
      readable = readable + 1
      if v == 1 and not held then held, source = true, s[1] end
    end
  end
  deps = deps or registered
  if not boostLogged and deps and deps.report then
    boostLogged = true
    pcall(deps.report, 'counterboost-field', 'name=' .. name,
          readable > 0 and ('read=ok held=' .. tostring(held)) or 'read=FAILED', 'source=' .. source,
          'views=' .. readable .. 'of3')
  end
  return held
end

-- A save keeps a loan. After loading, a temporary Counter that no worn gear grants (section 13 augment 6) is one.
local COUNTER_AUGMENT = 6
local unsorted = {}
function M.afterLoad()
  lent = {}
  for id = 0, 5 do unsorted[id] = true end
end
local function sortLoan(keep)
  if not unsorted[keep.identifier] then return end
  unsorted[keep.identifier] = nil
  if keep.temporaryAugments.counter ~= 1 or keep.permanentAugments.counter == 1 then return end
  local R = rawget(_G, 'IvaliceLegacyProficiency')
  local second = type(R) == 'table' and R.secondAccessory and R.secondAccessory(keep) or 0
  for _, item in ipairs({keep.helm or 0, keep.armor or 0, keep.accessory or 0, second}) do
    local row = item >= 0x1000 and item < 0x2000 and bpack.section13[item - 0x1000]
    if row and row.augment == COUNTER_AUGMENT then return end
  end
  lent[keep.address] = true
end

local function takeBack(keep, formula)
  if not lent[keep.address] then return end
  if keep.permanentAugments.counter == 1 then lent[keep.address] = nil return end
  lent[keep.address] = nil
  keep.temporaryAugments.counter = 0
  -- Forge 7 already read the lent bit for this blow: a member who no longer holds a pole must not counter on it.
  if formula and formula.target.augments.counter == 1 then formula.counterChance = 0 end
end

function M.wrap8(original, deps)
  assert(type(original) == 'function', 'original function required')
  return function(formula, caster, target, functions, classes, helpers)
    local deps = deps or registered
    local ok, before, after, flow = pcall(function()
      local defender = target
      if not M.isWielder(defender) then return nil end
      sortLoan(defender)
      local pole = deps.active() == true and deps.category(defender) == 'pole'
      if not pole then takeBack(defender, formula) return nil end
      local chance = formula.counterChance
      if type(chance) ~= 'number' or chance < 0 then return nil end
      local status = formula.target.statusEffects
      if status.stop == 1 or status.sleep == 1 or status.disable == 1 then return nil end
      local own = defender.speed // M.COUNTERFLOW_BASE
      if type(own) ~= 'number' or own <= 0 then return nil end
      local base, cap
      if realCounter(defender) then
        base, cap = (chance > 0 and chance or own) * M.COUNTERFLOW_FACTOR, 100
      else
        -- Counter Boost without the licence: Speed x 2 instead of Speed / 2, as Forge 7 gives a licensed holder
        base, cap = own, M.COUNTERFLOW_CAP
        if M.hasCounterBoost(defender, deps, formula) then base = defender.speed * M.COUNTERFLOW_BOOSTED end
        if defender.temporaryAugments.counter ~= 1 then
          defender.temporaryAugments.counter = 1
          lent[defender.address] = true
        end
      end
      local now = deps.clock and deps.clock() or 0
      if type(now) ~= 'number' then now = 0 end
      local f = flows[defender.address]
      if not f or (now > 0 and now - f.at > M.COUNTERFLOW_WINDOW) then
        f = {stacks = 0, at = now}
        flows[defender.address] = f
      end
      f.at = now
      if f.peak and now > f.peak then f.peak, f.stacks = nil, 0 end
      return chance, f.peak and cap or math.min(cap, base + f.stacks * M.COUNTERFLOW_STEP), f
    end)
    if not ok then M.fail(deps, 'counterflow', before) end
    if ok and before and after then formula.counterChance = after end
    local result = table.pack(original(formula, caster, target, functions, classes, helpers))
    if ok and before and after then
      local okState, state = pcall(function() return formula.counterState end)
      local countered = okState and state == 1
      local stacks = flow.stacks
      if not flow.peak then flow.stacks = countered and 0 or math.min(flow.stacks + 1, 100) end
      if deps.report then
        local okStance, stance = pcall(function()
          return formula.target.battleUnitWork.battleFlags.isInBattleStance
        end)
        local okOut, outcome = pcall(function() return formula.outcomeType end)
        pcall(deps.report, countered and 'counter' or 'counterflow', target.identifier, before, after,
              okState and state or '?', 'flow=' .. stacks, 'stance=' .. tostring(okStance and stance or '?'),
              lent[target.address] and 'lent' or 'licence', 'outcome=' .. tostring(okOut and outcome or '?'),
              M.who(target))
      end
    end
    return table.unpack(result, 1, result.n)
  end
end

-- The member's counter chance sits at its cap for `length` microseconds, whatever it counters meanwhile.
function M.peakFlow(address, now, length)
  flows[address] = {stacks = M.COUNTERFLOW_CAP // M.COUNTERFLOW_STEP, at = now, peak = now + length}
end

function M.lentCounters() local n = 0 for _ in pairs(lent) do n = n + 1 end return n end

-- Guard fatigue, evade rolls 41 (melee), 42 (formula 25) and 43 (formula 26); guns have only Forge 44's accuracy check.
-- The rolls run one after another, so stacked evasion walls off most attacks. 1-5 are the evade outcomes (2 and 4 counter).
local EVADED = {[1] = true, [2] = true, [3] = true, [4] = true, [5] = true}

local FIELDS = {'evadeShield', 'evadeWeapon', 'evadeParry'}
-- Guard-fatigue steps a unit carries now (0 when fresh, expired, or another foe at a recycled address).
function M.fatigueSteps(target, now)
  local e = fatigue[target.address]
  if not e then return 0 end
  if target.type == 1 and (e.hp ~= target.maxHp or e.level ~= target.level) then return 0 end
  if type(now) == 'number' and now > 0 and (now - e.at > M.FATIGUE_WINDOW or (e.spent and now > e.spent)) then return 0 end
  return math.min(e.stacks, M.FATIGUE_MAX)
end
-- A foe worn out for `length` microseconds: no dodge, parry or block, and hits that land do not rest it.
function M.tireFoe(target, now, length)
  fatigue[target.address] = {stacks = M.FATIGUE_MAX, at = now, hp = target.maxHp, level = target.level, spent = now + length}
end
function M.freshGuard(address) fatigue[address] = nil end
function M.guardWrap(original, deps)
  assert(type(original) == 'function', 'original function required')
  return function(formula, caster, target, functions, classes, helpers)
    local deps = deps or registered
    local ok, entry, stacks, shown, category, stance, parried, mine = pcall(function()
      -- cheap eligibility checks first; the campaign test last
      local mine = M.isWielder(target)
      -- a foe a party member attacks tires too; its entry carries the foe's fingerprint
      if not mine and not (target.type == 1 and M.isWielder(caster)) then return nil end
      if deps.active() ~= true then return nil end
      local now = deps.clock and deps.clock() or 0
      if type(now) ~= 'number' then now = 0 end
      local window = (mine and M.holdsRegen(target)) and M.REGEN_WINDOW or M.FATIGUE_WINDOW
      local e = fatigue[target.address]
      if not e or (now > 0 and now - e.at > window) or (not mine and (e.hp ~= target.maxHp or e.level ~= target.level)) then
        e = {stacks = 0, at = now, hp = (not mine) and target.maxHp or nil, level = (not mine) and target.level or nil}
        fatigue[target.address] = e
      end
      e.at = now
      if e.spent and now > e.spent then e.spent, e.stacks = nil, 0 end
      local n = math.min(e.stacks, M.FATIGUE_MAX)
      local keep = math.max(0, 1 - n * M.FATIGUE_CUT)
      local parts = {}
      for _, field in ipairs(FIELDS) do
        local v = formula[field]
        if n > 0 and type(v) == 'number' and v > 0 then
          formula[field] = math.floor(v * keep)
          parts[#parts + 1] = field .. '=' .. v .. '>' .. formula[field]
        end
      end
      local category = mine and deps.category(target) or nil
      -- The attack's stance, for the log: Forge 41-43 roll evasion only while the target stands in battle stance.
      local okS, inStance = pcall(function() return formula.target.battleUnitWork.battleFlags.isInBattleStance end)
      local stance = okS and inStance or '?'
      -- Forge 41 rolls the weapon evade for a counter swing (outcome 2), so an evade-0 weapon could never counter.
      if formula.counterState == 1 and category and category ~= 'unarmed' then
        local evade = formula.evadeWeapon
        -- The roll is evadeWeapon against random(100): 30 is a 30% chance. Only ever raised.
        if type(evade) == 'number' and evade < M.COUNTER_PARRY_EVADE then
          formula.evadeWeapon = M.COUNTER_PARRY_EVADE
          parts[#parts + 1] = 'counter-parry'
          parts.parried = true
        end
      end
      return e, n, #parts > 0 and table.concat(parts, ' ') or nil, category, stance, parts.parried, mine
    end)
    if not ok then M.fail(deps, 'guard', entry) end
    local result = table.pack(original(formula, caster, target, functions, classes, helpers))
    if ok and entry then
      local okOut, outcome, skipped = pcall(function() return formula.outcomeType, formula.skipState end)
      if okOut then
        if skipped == 1 and EVADED[outcome] then
          -- An unreadable status counts as not Blinded.
          local okBl, blind = pcall(function() return formula.caster.statusEffects.blind == 1 end)
          if okBl and blind then
            if deps.report then
              pcall(deps.report, mine and 'fatigue-blind' or 'foe-fatigue-blind', target.identifier, outcome, M.who(target))
            end
          else
            entry.stacks = math.min(entry.stacks + 1, M.FATIGUE_MAX)
          end
        elseif outcome ~= 6 and not entry.spent then
          entry.stacks = 0
        end
      end
      if parried and deps.report then
        pcall(deps.report, 'counter-parry', target.identifier, M.who(target))
      end
      if shown and deps.report then
        pcall(deps.report, mine and 'fatigue' or 'foe-fatigue', target.identifier, stacks, shown, okOut and outcome or '?',
              'stance=' .. tostring(stance), M.who(target))
      end
      -- A swing that answers a blow (parry or block with a counter): the outcome the counter lines can't show.
      if okOut and mine and skipped == 1 and (outcome == 2 or outcome == 4) and deps.report then
        pcall(deps.report, 'counter-swing', target.identifier, 'outcome=' .. outcome, category or '?', M.who(target))
      end
    end
    return table.unpack(result, 1, result.n)
  end
end

-- Katana, combo engine 10 also runs for every follow-up hit (battleUnitWork.comboCount > 0), so the length is extended
-- once, on the hit that rolled it.
function M.wrap10(original, deps)
  assert(type(original) == 'function', 'original function required')
  return function(formula, caster, target, functions, classes, helpers)
    local deps = deps or registered
    local okFresh, fresh = pcall(function() return formula.caster.battleUnitWork.comboCount == 0 end)
    local result = table.pack(original(formula, caster, target, functions, classes, helpers))
    local ok, before = pcall(function()
      if not okFresh or not fresh or formula.comboState ~= 1 then return nil end
      if not M.applies(formula, caster, 'katana', deps) then return nil end
      local flags = formula.caster.keep.battleFlags
      local count = flags.comboCount
      if type(count) ~= 'number' or count <= 0 then return nil end
      return count
    end)
    if ok and before then
      local after = math.min(M.CHAIN_MAX, before + M.CHAIN_EXTRA)
      if after > before then
        formula.caster.keep.battleFlags.comboCount = after
        if deps.report then pcall(deps.report, 'chain', caster.identifier, before, after, M.who(caster)) end
      end
    end
    return table.unpack(result, 1, result.n)
  end
end

-- Shared runtime for the game adapters.

-- Byte-exact memory signature check (the Pursuit gate): true only while a Legacy campaign is loaded.
local function expected(address, text, wide)
  local count = #text * (wide and 2 or 1)
  local raw = memory.readArray(address, count)
  if type(raw) ~= 'table' and type(raw) ~= 'string' then return false end
  if #raw ~= count then return false end
  for i = 1, count do
    local byte = type(raw) == 'string' and raw:byte(i) or raw[i]
    local want = wide and (i % 2 == 0 and 0 or text:byte((i + 1) // 2)) or text:byte(i)
    if byte ~= want then return false end
  end
  return true
end

local function legacyMode()
  return expected(0x120000, 'MZ', false)
    and expected(0x120180, 'PE\0\0\x64\x86', false)
    and expected(0xD113D4, 'LEGCY_\0', false)
    and expected(0xD12200, '%sLEGCY_%03d\0', true)
end

-- When the Attack lands the timer is at or past its end and is reset afterwards, so the bonus waits for the next charge.
local CHARGE_POLL_MS, CHARGE_WAIT = 100, 10000000
local chargePolling = false
local function chargeTick()
  local now, any = M.playClock(), false
  for address, p in pairs(pendingCharge) do
    local waiting = now <= p.expires
    if waiting then
      -- a raise here would end the timer for the session: the entry waits for the next tick instead
      local ok, err = pcall(function()
        local w = p.classes.getBattleUnitWork(p.helpers.getBattleUnitWork(address))
        if w.address == 0 then waiting = false return end
        local cur, req = w.currentChargeTime, w.requiredChargeTime
        if cur > 0 and cur < req and (p.above or cur < p.last) then
          w.currentChargeTime = math.min(req - 1, cur + math.floor(req * p.fraction))
          waiting = false
          if registered and registered.report then
            pcall(registered.report, 'cadence-charge', math.floor(p.fraction * 100 + 0.5), cur, req)
          end
        else p.last = cur end
      end)
      if not ok then M.fail(registered, 'charge', err) end
    end
    if waiting then any = true else pendingCharge[address] = nil end
  end
  chargePolling = any
  if any then event.executeAfterMs(CHARGE_POLL_MS, chargeTick) end
end
function M.armCharge(address, fraction, classes, helpers)
  if type(event) ~= 'table' or type(event.executeAfterMs) ~= 'function' or type(event.getClock) ~= 'function' then
    return false
  end
  local w = classes.getBattleUnitWork(helpers.getBattleUnitWork(address))
  if w.address == 0 then return false end
  pendingCharge[address] = {fraction = fraction, expires = M.playClock(true) + CHARGE_WAIT, classes = classes,
                            helpers = helpers, above = w.currentChargeTime >= w.requiredChargeTime,
                            last = w.currentChargeTime}
  if not chargePolling then
    chargePolling = true
    event.executeAfterMs(CHARGE_POLL_MS, chargeTick)
  end
  return true
end

-- Section 13's category byte, and the name the module's decisions speak in.
M.CATEGORY_NAMES = {'unarmed', 'sword', 'greatsword', 'katana', 'ninjaSword', 'spear', 'pole', 'bow',
                    'crossbow', 'gun', 'axe', 'hammer', 'dagger', 'rod', 'staff', 'mace', 'measure', 'handBomb'}

-- Clan Primer tip lines (patches/families_tip.json, built by ivalice_legacy/clan_primer.py). English only.
M.FAMILY_LINES = {
  unarmed = {'Cadence', "Each Attack in a row on the same foe hits 6% harder, up to 30%, and makes your next action charge 5% faster per step. A full streak counts as a counter for Ki Flow. Switching foes restarts the ramp."},
  sword = {'Guard', "Most swords carry high evade, 17 to 38, so a sword wielder parries often. A sword has no answer to armor or to a foe's evasion."},
  greatsword = {'Sweep', "An Attack hits its target in full and every foe around it for half of that hit. The swing is slow, most greatswords can't reach flying foes, and an axe or a spear does more against a lone armored foe."},
  katana = {'Chain', "The highest combo rate of any family, and a combo runs one hit longer. Every combo hit meets the foe's full Defense, and a katana leaves no hand for a shield."},
  ninjaSword = {'Unseen', "Your hits cannot be parried or blocked, and a foe that is Slowed, Immobilized, Stopped or tired cannot dodge them. Every blade carries Blind at 10%, and five also carry a second status at 10%. Against a heavily armored foe your hits keep less of their force."},
  spear = {'Pierce', "Every hit ignores 30% of Defense, and while you are Brave each hit Breaks the foe. Spears reach far, but most have no parry of their own."},
  pole = {'Counterflow', "You counter even without the Counter augment (the Battle Harness and the Magepower Shishak carry it), and every blow you take builds the next counter. The pole strikes Magick Resist, and its evade lets counters swing."},
  bow = {'Volley', "Bows have the keenest critical chance among the ranged weapons."},
  crossbow = {'Afflict', "The bolt's status chance is doubled, up to 100%. Bolts take a little longer to load."},
  gun = {'True aim', "A gunner's shots never miss, Blind or not, and ignore Defense. Strength doesn't raise them, only the gun's own power, and a gun is the slowest weapon to charge. A shot at a foe about to act pushes it back 10%."},
  axe = {'Sunder', "Every hit Breaks the foe and dents its Defense by 5% of its starting value for the fight. The dent is twice as deep on a Staggered foe and stops at half, but the Breaks go on. Its swings land unevenly and it barely parries."},
  hammer = {'Concussion', "Every hit has a 15% chance to Disable the foe, 20% for the Scorpion Tail, and a 30% chance to knock it back. The swing is slow."},
  dagger = {'Swift', "The fastest charge, frequent combos and a little evade. Against a heavily armored foe your hits keep less of their force."},
  rod = {'Mend', "Healing spells heal 20% more while you hold a rod. A rod has the weakest attack and the least Magick of the caster weapons."},
  staff = {'Channel', "Staves raise element potency and give the most Magick of the caster weapons. While you hold Faith, each damage spell that lands Breaks the foe."},
  mace = {'Spellbreak', "Each hit burns MP from the foe equal to 10% of the damage, and never more than 10% of its pool."},
  measure = {'Tempo', "Each measure grants the ally it strikes one status, which is Protect, Shell, Bravery, Invisible, Haste or Bubble depending on the tier."},
  handBomb = {'Barrage', "The bombs you load decide the status, which lands with a 25% chance on hit. Chaos Bombs, which Confuse, and Stun Bombs, which Stop, set up a Time Mage's Detonate."},
}
function M.familyLine(name)
  if type(name) ~= 'string' then return nil end
  return M.FAMILY_LINES[name]
end

-- Build the shared deps and register the resets once; every adapter calls this on load.
function M.register()
  if registered then return true end
  if type(event) ~= 'table' or type(event.registerEventSync) ~= 'function' then return false end
  local saveLoad = event.registerEventSync('onSaveLoad', function() M.reset() M.afterLoad() clearLog() return true end)
  local newGame = event.registerEventSync('onNewGameStart', function() M.reset() M.afterLoad() clearLog() return true end)
  local jump = type(event.registerEventAsync) == 'function'
    and event.registerEventAsync('onMapJump', function() M.reset() return true end) or false
  if saveLoad ~= true or newGame ~= true or jump ~= true then
    -- A partially registered reset only clears module state; retry on the next load.
    return false
  end
  pcall(function()   -- a visit to another host's world is a change of area too
    assert(loadfile('scripts/IvaliceLegacy/world_share.lua', 't', _ENV))().watch(M.reset)
  end)
  registered = {
    active = function() return legacyMode() end,
    clock = function() return M.playClock(true) end,
    wall = wallClock,
    armCharge = M.armCharge,
    category = function(unit)
      local weapon = unit.weapon
      if type(weapon) ~= 'number' or weapon < 0x1000 or weapon >= 0xFFFF then return nil end
      local record = bpack.section13[weapon - 0x1000]
      local index = record and record.category
      if type(index) ~= 'number' then return nil end
      return M.CATEGORY_NAMES[index + 1]
    end,
    report = function(kind, ...)
      local n = reported[kind] or 0
      if n >= REPORT_LIMIT then return end
      reported[kind] = n + 1
      local parts = {}
      for i = 1, select('#', ...) do parts[i] = tostring((select(i, ...))) end
      print('Legacy Family: ' .. kind .. ' ' .. table.concat(parts, ' '))
    end,
  }
  pcall(print, 'Legacy Family: identities ' .. M.version .. ' ready (ten families, true aim; bonuses=on)')
  pcall(M.hudShareStart)   -- the co-op HUD's view of this state (a timer on this script thread; see the end of the file)
  return true
end

function M.deps() return registered end

-- HUD view: a ring of the last HUD_PROCS procs {tag, unit address, clock}; nothing here reads it back.
M.HUD_PROCS = 8
M.HUD_FOES = 8
M.HUD_WORDS = 4
M.DENT_HUD_WINDOW = 60000000   -- microseconds since the last Sunder hit that deepened the dent: shown on the HUD this long
local procs = {}
function M.resetProcs() procs = {} end
function M.noteProc(tag, address, now)
  if type(tag) ~= 'string' or type(address) ~= 'number' or address <= 0 or type(now) ~= 'number' or now <= 0 then
    return
  end
  procs[#procs + 1] = {tag = tag, address = address, at = now}
  if #procs > M.HUD_PROCS then table.remove(procs, 1) end
end

local function ceilSeconds(us) return math.max(0, math.ceil(us / 1000000)) end

-- HUD states at `now` (play microseconds) and `wall` (the proc tags' clock); party record = root + 8 + id * 0x1C8.
-- Pure: no memory read.
function M.hudStates(now, root, wall)
  local out = {foes = {}, words = {}, procs = {}}
  if type(now) ~= 'number' or now <= 0 then return out end
  local foes, order = {}, {}
  local function foe(address)
    local f = foes[address]
    if not f then
      f = {record = address, flags = 0, broken_s = 0, dent_pct = 0, tired = 0, chain = 0, chain_s = 0}
      foes[address] = f
      order[#order + 1] = address
    end
    return f
  end
  local function member(address)
    if type(root) ~= 'number' or root <= 0 then return nil end
    local off = address - root - 8
    if off < 0 or off % 0x1C8 ~= 0 then return nil end
    local id = off // 0x1C8
    if id > 39 then return nil end
    return id
  end
  for address, e in pairs(broken) do
    local left = brokenLeft(e, now)
    if now >= e.at and left >= 0 then
      local f = foe(address)
      f.flags = f.flags | 0x01
      f.broken_s = math.min(60, ceilSeconds(left))
    end
  end
  for address, e in pairs(dents) do
    -- A later foe at a reused address with the same fingerprint must not show the previous foe's dent.
    if type(e.pct) == 'number' and e.pct > 0 and type(e.at) == 'number' and now >= e.at
       and now - e.at <= M.DENT_HUD_WINDOW then
      foe(address).dent_pct = math.min(50, e.pct)
    end
  end
  local words = {}
  local signature = rawget(_G, 'IvaliceLegacySignature')
  local okChain, chain = pcall(function() return signature.hud(now) end)
  if okChain and type(chain) == 'table' then
    for _, c in ipairs(chain.foes) do
      local f = foe(c.foe)
      f.chain, f.chain_s = c.code, math.min(60, ceilSeconds(c.left))
    end
    for id, code in pairs(chain.members) do words[#words + 1] = {member = id, kind = 4, value = code} end
  end
  for address, e in pairs(fatigue) do
    if now - e.at <= M.FATIGUE_WINDOW and e.stacks > 0 and not (e.spent and now > e.spent) then
      local steps = math.min(e.stacks, M.FATIGUE_MAX)
      if e.hp then
        foe(address).tired = steps                         -- a foe's entry carries its fingerprint
      else
        local id = member(address)
        if id then words[#words + 1] = {member = id, kind = 1, value = steps} end
      end
    end
  end
  for address, m in pairs(cadence) do
    local id = member(address)
    if id and m.hits > 1 and now - m.at <= M.CADENCE_WINDOW then
      words[#words + 1] = {member = id, kind = 2, value = math.min(m.hits - 1, M.CADENCE_CAP)}
    end
  end
  for address, f in pairs(flows) do
    local id = member(address)
    if id and f.stacks > 0 and now - f.at <= M.COUNTERFLOW_WINDOW then
      words[#words + 1] = {member = id, kind = 3, value = math.min(255, f.stacks * M.COUNTERFLOW_STEP)}
    end
  end
  table.sort(order)
  for _, address in ipairs(order) do
    if #out.foes >= M.HUD_FOES then break end
    out.foes[#out.foes + 1] = foes[address]
  end
  -- One word per member: the first found (a chain answer, guard, Cadence, Flow).
  local seen = {}
  for _, w in ipairs(words) do
    if not seen[w.member] and #out.words < 4 then
      seen[w.member] = true
      out.words[#out.words + 1] = w
    end
  end
  for _, p in ipairs(procs) do
    local age = (wall or now) - p.at
    if age >= 0 and age <= 5000000 then
      out.procs[#out.procs + 1] = {record = p.address, tag = p.tag, age_ms = age // 1000}
    end
  end
  return out
end

-- Each scripts/*.lua has its own Lua state, so a timer packs hudStates into a block behind this symbol for
-- coop/hud_states.lua. The sequence is odd while it is written; unused entries are all zero.
M.HUD_SHARE_SYMBOL = 'ilc_hud_share'
M.HUD_SHARE_PERIOD_MS = 250
M.HUD_SHARE_ROOT = 0x02EBF190   -- the battle state pointer: party record = [ROOT] + 8 + id * 0x1C8
M.HUD_SHARE = {MAGIC = 0x31534C49, SEQ = 4, SUM = 8, SIZE_AT = 12, CLOCK = 16, COUNTS = 24, FOES = 28, WORDS = 156,
               PROCS = 172, SIZE = 300}
-- The wire tag codes (ilc_hud_tag in the co-op schema).
M.HUD_TAG_CODES = {SUNDER = 1, BREAK = 2, CADENCE = 3, COUNTERFLOW = 4, GUARD = 5, UNSEEN = 6, PIERCE = 7, MEND = 8,
                   PROFICIENCY = 9, SPOTTED = 10, KINDLE = 11, INFERNO = 12, WINDBURST = 13, CATACLYSM = 14,
                   TORRENT = 15, LUMINESCENCE = 16, BLACK_HOLE = 17, ARK_BLAST = 18}

function M.hudShareChecksum(bytes, first)
  local sum = 0
  for i = first + 1, #bytes do
    sum = (sum + bytes[i] * ((i - 1) % 251 + 1)) % 0x100000000
  end
  return sum
end

local function clamp(v, hi)
  if type(v) ~= 'number' or v ~= v then return 0 end
  return math.max(0, math.min(hi, math.floor(v)))
end

-- The block bytes (a table of SIZE byte values, sequence 0) for a hudStates view taken at clock `now`.
function M.hudSharePack(view, now)
  local S = M.HUD_SHARE
  local parts = {}
  local foes = {}
  for _, f in ipairs(view.foes or {}) do
    if #foes >= M.HUD_FOES then break end
    if type(f.record) == 'number' and f.record > 0 then foes[#foes + 1] = f end
  end
  local words = {}
  for _, w in ipairs(view.words or {}) do
    if #words >= M.HUD_WORDS then break end
    if type(w.member) == 'number' and w.member >= 0 and w.member < 40 and clamp(w.kind, 255) > 0 then
      words[#words + 1] = w
    end
  end
  local procList = {}
  for _, p in ipairs(view.procs or {}) do
    if #procList >= M.HUD_PROCS then break end
    if M.HUD_TAG_CODES[p.tag] and type(p.record) == 'number' and p.record > 0 then procList[#procList + 1] = p end
  end
  parts[#parts + 1] = string.pack('<I4I4I4I4i8', S.MAGIC, 0, 0, S.SIZE, math.floor(now))
  parts[#parts + 1] = string.pack('<BBBB', #foes, #words, #procList, 0)
  for i = 1, M.HUD_FOES do
    local f = foes[i]
    if f then
      parts[#parts + 1] = string.pack('<i8BBBBBBI2', math.floor(f.record), clamp(f.flags, 255), clamp(f.broken_s, 60),
                                      clamp(f.dent_pct, 50), clamp(f.tired, 4), clamp(f.chain, 15), clamp(f.chain_s, 60), 0)
    else
      parts[#parts + 1] = string.rep('\0', 16)
    end
  end
  for i = 1, M.HUD_WORDS do
    local w = words[i]
    if w then
      parts[#parts + 1] = string.pack('<BBBB', math.floor(w.member), clamp(w.kind, 255), clamp(w.value, 255), 0)
    else
      parts[#parts + 1] = string.rep('\0', 4)
    end
  end
  for i = 1, M.HUD_PROCS do
    local p = procList[i]
    if p then
      parts[#parts + 1] = string.pack('<i8BBBBI4', math.floor(p.record), M.HUD_TAG_CODES[p.tag], 0, 0, 0,
                                      clamp(p.age_ms, 5000))
    else
      parts[#parts + 1] = string.rep('\0', 16)
    end
  end
  local raw = table.concat(parts)
  assert(#raw == S.SIZE, 'hud share block size')
  local bytes = {}
  for i = 1, #raw, 100 do
    for _, b in ipairs({string.byte(raw, i, math.min(#raw, i + 99))}) do bytes[#bytes + 1] = b end
  end
  local sum = M.hudShareChecksum(bytes, S.CLOCK)
  for k = 0, 3 do bytes[S.SUM + k + 1] = (sum >> (8 * k)) & 0xFF end
  return bytes
end

local share = {base = nil, seq = 0, failed = false, armed = false, logged = false}
function M.hudShareState() return share end

local function shareLog(text)
  if share.logged then return end
  share.logged = true
  pcall(print, 'Legacy Family: HUD share ' .. text)
end

-- Allocates the block and registers its symbol on the first call. Returns true when a block was written.
function M.hudSharePublish()
  local S = M.HUD_SHARE
  if not share.base then
    local base
    if type(memory.allocData) == 'function' then base = memory.allocData(S.SIZE) end
    if not base or base == 0 then base = memory.alloc(S.SIZE) end
    if not base or base == 0 or memory.registerGlobalSymbol(M.HUD_SHARE_SYMBOL, base) ~= true then
      share.failed = true
      shareLog('not started (no block or symbol)')
      return false
    end
    share.base = base
    memory.writeU32(base, S.MAGIC)
  end
  local now = wallClock()
  if type(now) ~= 'number' or now <= 0 then return false end
  local ok, root = pcall(function() return memory.u64[M.HUD_SHARE_ROOT] end)
  local view = M.hudStates(M.playClock(), ok and root or nil, now)
  local bytes = M.hudSharePack(view, now)
  local base = share.base
  memory.writeU32(base + S.SEQ, (share.seq + 1) % 0x100000000)                    -- odd: being written
  local body = {}
  for i = 9, #bytes do body[#body + 1] = bytes[i] end
  memory.writeArray(base + 8, body)
  share.seq = (share.seq + 2) % 0x100000000
  memory.writeU32(base + S.SEQ, share.seq)                                        -- even: stable
  return true
end

-- Idempotent; the timer always re-arms.
function M.hudShareStart()
  if share.armed or share.failed then return false end
  if type(event) ~= 'table' or type(event.executeAfterMs) ~= 'function' or type(memory) ~= 'table' then return false end
  share.armed = true
  event.executeAfterMs(M.HUD_SHARE_PERIOD_MS, function()
    share.armed = false
    local ok, err = pcall(M.hudSharePublish)
    if not ok then shareLog('tick failed: ' .. tostring(err)) end
    M.hudShareStart()
  end)
  return true
end

return M
