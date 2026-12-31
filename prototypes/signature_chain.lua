-- Signature chains: which party skills link on a foe, and the finisher they end in. Rules only; no game memory.
-- Elements are section 14 mask bits: fire 1, lightning 2, ice 4, earth 8, water 16, wind 32, holy 64, dark 128.
local M = {}
M.version = '0.1.0'

M.WINDOW = 8000000  -- microseconds of play to follow the last link
M.REST = 30000000   -- after a chain with a finisher ends, its foe carries no new one this long
M.BONUS = {[2] = 0.5, [3] = 0.75, [4] = 1.0}  -- finisher tier -> share of the chain's mean strike
M.COMBO_BONUS = 0.15
M.OWN_LINKS = 4  -- a member who may follow its own link adds no plain one past this
M.TOUGH_CAP = 0.05  -- of max HP, for one finisher on a boss, mark or rare game

local FIRE, LIGHTNING, ICE, EARTH, WATER, WIND, HOLY, DARK = 1, 2, 4, 8, 16, 32, 64, 128
local SINGLE = {}  -- element bit -> its screen code, 1-8
for i = 0, 7 do SINGLE[1 << i] = i + 1 end
function M.code(element) return SINGLE[element] end

-- code: the finisher's number on the screen channel (ilc_hud_chain).
M.FINISHERS = {
  inferno = {name = 'Inferno', code = 9, tier = 2, elements = FIRE | HOLY},
  windburst = {name = 'Windburst', code = 10, tier = 2, elements = WIND | LIGHTNING},
  cataclysm = {name = 'Cataclysm', code = 11, tier = 2, elements = EARTH | DARK},
  torrent = {name = 'Torrent', code = 12, tier = 2, elements = ICE | WATER},
  luminescence = {name = 'Luminescence', code = 13, tier = 3, elements = FIRE | HOLY | WIND | LIGHTNING},
  blackHole = {name = 'Black Hole', code = 14, tier = 3, elements = EARTH | DARK | ICE | WATER},
  arkBlast = {name = 'Ark Blast', code = 15, tier = 4},
}
local GREAT = {inferno = 'luminescence', windburst = 'luminescence', cataclysm = 'blackHole', torrent = 'blackHole'}

-- foe address -> {at, window, hp, level, links, members, human, strikes, finished, element | finisher, elements, spells}
local chains = {}
function M.reset() chains = {} end
function M.drop(foe) chains[foe] = nil end

local function live(foe, hp, level, now)
  local c = chains[foe]
  if not c then return nil end
  if c.hp ~= hp or c.level ~= level or now < c.at or now - c.at > c.window then return nil end
  return c
end

-- Whether this foe still rests from its last chain.
local function resting(foe, hp, level, now)
  local c = chains[foe]
  if not c or not c.finished or c.hp ~= hp or c.level ~= level or now < c.at then return false end
  local ended = c.finisher == 'arkBlast' and c.at or c.at + c.window
  return now - ended <= M.REST
end

local function pair(a, b)
  if a == b then return nil end
  for id, f in pairs(M.FINISHERS) do
    if f.tier == 2 and f.elements == a | b then return id end
  end
end

-- What a skill of this element does to chain c: 'hit' (no link) | 'open' | 'combo' | 'finisher', and the finisher's id.
-- how: also (mask of more elements it can finish with), twice (its member may follow its own link).
local function outcome(c, member, element, rests, how)
  if not c then return rests and 'hit' or 'open' end
  if c.finisher == 'arkBlast' then return 'hit' end
  local own, stale = c.members[member], c.finished and 'hit' or 'open'
  if own and not how.twice then return stale end
  local id
  local also = how.also or 0
  if not c.finisher then
    id = pair(c.element, element)
    for bit = 0, 7 do id = id or also >> bit & 1 == 1 and pair(c.element, 1 << bit) or nil end
  elseif M.FINISHERS[c.finisher].tier == 3 then
    id = 'arkBlast'
  else
    local great = GREAT[c.finisher]
    local other = M.FINISHERS[great].elements & ~M.FINISHERS[c.finisher].elements
    id = other & (element | also) ~= 0 and great or nil
  end
  if own and not id and (c.finished or c.links >= M.OWN_LINKS) then return stale end
  return id and 'finisher' or 'combo', id
end

local function valid(foe, member, element, now)
  return type(foe) == 'number' and foe > 0 and type(member) == 'number' and SINGLE[element] ~= nil
    and type(now) == 'number' and now > 0
end

-- A skill that landed. s: foe, hp and level (the foe's fingerprint), member, element, now, human (a player chose it),
-- strike (its damage before weakness), tough, wait (its own window), also and twice. Returns kind, finisher, step and bonus.
function M.land(s)
  if not valid(s.foe, s.member, s.element, s.now) then return nil end
  local c = live(s.foe, s.hp, s.level, s.now)
  local kind, id = outcome(c, s.member, s.element, resting(s.foe, s.hp, s.level, s.now), s)
  if kind == 'hit' then return {kind = kind, step = 0, bonus = 0} end
  if kind == 'open' then
    c = {hp = s.hp, level = s.level, links = 0, members = {}, human = s.human == true, strikes = 0}
    chains[s.foe] = c
  end
  c.at, c.window, c.links, c.members[s.member] = s.now, s.wait or M.WINDOW, c.links + 1, true
  c.strikes = c.strikes + math.max(0, s.strike or 0)
  c.finished = c.finished or id ~= nil
  local bonus = 0
  if kind ~= 'open' then
    bonus = c.strikes / c.links * (id and M.BONUS[M.FINISHERS[id].tier] or M.COMBO_BONUS)
    if s.tough then bonus = math.min(bonus, s.hp * M.TOUGH_CAP) end
  end
  if id then
    -- Ark Blast keeps the elements of the finisher it closed.
    c.elements = M.FINISHERS[id].elements or c.elements
    c.finisher, c.element, c.spells = id, nil, {}
  else
    c.finisher, c.elements, c.element = nil, nil, s.element
  end
  return {kind = kind, finisher = id, step = c.links, bonus = math.floor(bonus)}
end

-- What the same skill would do now, without landing it.
function M.preview(foe, hp, level, member, element, now, how)
  if not valid(foe, member, element, now) then return nil end
  local c = live(foe, hp, level, now)
  local kind, id = outcome(c, member, element, resting(foe, hp, level, now), how or {})
  return {kind = kind, finisher = id, step = kind == 'hit' and 0 or kind == 'open' and 1 or c.links + 1}
end

function M.state(foe, hp, level, now)
  local c = live(foe, hp, level, now)
  if not c then return nil end
  return {element = c.element, finisher = c.finisher, step = c.links, left = c.window - (now - c.at), human = c.human,
          at = c.at}
end

-- Every chain still open, for the screen.
function M.open(now)
  local out = {}
  for foe, c in pairs(chains) do
    if live(foe, c.hp, c.level, now) then
      out[#out + 1] = {foe = foe, hp = c.hp, level = c.level, at = c.at, left = c.window - (now - c.at),
                       code = c.finisher and M.FINISHERS[c.finisher].code or SINGLE[c.element]}
    end
  end
  return out
end

-- Whether a spell of this element lands inside a finisher that holds the element.
function M.spellFits(foe, hp, level, element, now)
  local c = live(foe, hp, level, now)
  return c ~= nil and c.finisher ~= nil and type(element) == 'number' and c.elements & element ~= 0
end

-- The same for a spell that lands: true once per member for each finisher.
function M.spell(foe, hp, level, member, element, now)
  if not M.spellFits(foe, hp, level, element, now) or chains[foe].spells[member] then return false end
  chains[foe].spells[member] = true
  return true
end

-- The slot an ally uses to answer a player's chain: the first ready skill that makes a finisher, else nil.
function M.answer(foe, hp, level, member, skills, now)
  local c = live(foe, hp, level, now)
  if not c or not c.human then return nil end
  for _, skill in ipairs(skills) do
    if skill.ready and SINGLE[skill.element] and outcome(c, member, skill.element, false, skill) == 'finisher' then return skill.slot end
  end
  return nil
end

return M
