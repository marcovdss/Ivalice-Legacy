-- Online co-op: each game rolls its own crowns, sizes and colours, so a friend's game takes the host's for the same foes.
-- The co-op module carries them in the words of world_share.lua (native/coop/src/online/looks.h).
local M = {
  POLL_MS = 250,
  WANTED = 6 * 4, HERE = 7 * 4, TOLD = 8 * 4, TABLE = 10 * 4, ENTRY = 60, MOST = 64,
  TEXT_AT = 20, TEXT = 40,
  HANDLE = 0x8, NAME = 0x18,      -- of an actor: its number, and its name as the game writes it
  OWN_COLOUR = 0x80, EFFECT_LAST = 9999,
}
local AXES, CHANNELS = {'sizeX', 'sizeY', 'sizeZ'}, {'r', 'g', 'b', 'a'}

-- opts: memory, world, foes, listed(name id): a name of the game's own, after(ms, fn), log(text).
function M.new(opts)
  local memory, world, foes = opts.memory, opts.world, opts.foes
  local L = {plain = {}}   -- by actor: the name id that only says the game's own name again

  -- M.TEXT bytes, zeros behind the end; all zeros for a name of the game's own, which each player reads in their language.
  local function nameOf(foe)
    local at, out = memory.u64[foe.buw + M.NAME], {}
    local id = foe.unit.name
    if at ~= 0 and L.plain[foe.buw] ~= id and not opts.listed(id) then out = memory.readArray(at, M.TEXT - 1) end
    local ended = false
    for k = 1, M.TEXT do
      ended = ended or (out[k] or 0) == 0
      if ended then out[k] = 0 end
    end
    return string.char(table.unpack(out, 1, M.TEXT))
  end

  local function rename(foe, text)
    local before = memory.u64[foe.buw + M.NAME]
    if text:byte(1) == 0 then
      if foe.setName('{species}') then L.plain[foe.buw] = foe.unit.name end
    elseif foe.setName('-') then
      local at = memory.u64[foe.buw + M.NAME]
      if at ~= before then memory.writeArray(at, {text:byte(1, M.TEXT)}) end   -- only into a place of its own
    end
  end

  local function pack(color)
    local out = 0
    for index, name in ipairs(CHANNELS) do
      local byte = color and math.floor((color[name] or 1) * M.OWN_COLOUR + 0.5) or M.OWN_COLOUR
      out = out | math.max(0, math.min(255, byte)) << (index - 1) * 8
    end
    return out
  end

  local function unpack(bits)
    local color = {}
    for index, name in ipairs(CHANNELS) do color[name] = (bits >> (index - 1) * 8 & 0xFF) / M.OWN_COLOUR end
    return color
  end

  local function look(foe)
    local effect, tint, unit = foe.efx, foe.efxColor, foe.unit
    return {name = nameOf(foe), effect = effect + 1, tint = tint and pack(tint) or 0, colour = pack(foe.color),
            unit[AXES[1]], unit[AXES[2]], unit[AXES[3]]}
  end

  local function tell(words)
    local count = 0
    for _, foe in ipairs(foes.list()) do
      local ok, l = pcall(look, foe)
      if ok and count < M.MOST then
        local at = words + M.TABLE + count * M.ENTRY
        memory.u32[at] = memory.u32[foe.buw + M.HANDLE]
        memory.u32[at + 4] = l.effect | l[1] << 16
        memory.u32[at + 8] = l[2] | l[3] << 16
        memory.u32[at + 12], memory.u32[at + 16] = l.tint, l.colour
        memory.writeArray(at + M.TEXT_AT, {l.name:byte(1, M.TEXT)})
        count = count + 1
      end
    end
    memory.u32[words + M.HERE] = count
  end

  local function wear(foe, want)
    local have, changed = look(foe), false
    for index, axis in ipairs(AXES) do
      if have[index] ~= want[index] then foe.unit[axis], changed = want[index], true end
    end
    if have.colour ~= want.colour and foe.color then
      for name, value in pairs(unpack(want.colour)) do foe.color[name] = value end
      changed = true
    end
    if have.effect ~= want.effect then foe.efx = want.effect - 1 end
    if have.tint ~= want.tint then foe.efxColor = want.tint ~= 0 and unpack(want.tint) or nil end
    if have.name ~= want.name then rename(foe, want.name) end
    if changed then foe.refreshVisuals() end
  end

  local function take(words)
    local count = math.min(memory.u32[words + M.TOLD], M.MOST)
    if count == 0 then return end
    local told = {}
    for index = 0, count - 1 do
      local at = words + M.TABLE + (M.MOST + index) * M.ENTRY
      local first, second = memory.u32[at + 4], memory.u32[at + 8]
      told[memory.u32[at]] = {effect = first & 0xFFFF, tint = memory.u32[at + 12], colour = memory.u32[at + 16],
                              name = string.char(table.unpack(memory.readArray(at + M.TEXT_AT, M.TEXT))),
                              first >> 16, second & 0xFFFF, second >> 16}
    end
    for _, foe in ipairs(foes.list()) do
      local want = told[memory.u32[foe.buw + M.HANDLE]]
      if want and want.effect <= M.EFFECT_LAST + 1 then
        local ok, failure = pcall(wear, foe, want)
        if not ok and not L.said then
          L.said = true
          opts.log('the look of a foe of the host was not taken over: ' .. tostring(failure))
        end
      end
    end
  end

  function L.step()
    local words = world.words()
    if not words then return end
    if memory.u32[words + M.WANTED] ~= 0 then tell(words) end
    if world.away() then take(words) end
  end

  function L.start()
    opts.after(M.POLL_MS, function()
      pcall(L.step)
      L.start()
    end)
  end
  return L
end

return M
