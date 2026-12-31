-- Online co-op: Second Accessory keeps its slots in a block of its own beside the save, so a visit has to put them back.
local M = {}

M.SYMBOL = 'sa_saveMem'
M.BYTES = 40 * 4   -- 40 party members, two u16 each
M.WHERE, M.KEPT, M.OWN = 8, 16, 20   -- the module's words: u64 where the slots are, u32 1 while a copy of the player's own is kept,
                                     -- u32 1 when the last visit ended in the world the player left
M.TRIES = 30

-- opts: memory, world (world_share.lua), log(text), after(ms, fn).
function M.create(opts)
  local mem, kept = opts.memory, nil
  local V = {}

  local function block()
    local ok, at = pcall(mem.getSymbol, M.SYMBOL)
    return ok and type(at) == 'number' and at ~= 0 and at or nil
  end

  -- The module changes the slots of a visit only while the copy is said to be there.
  local function say(there)
    local words = opts.world.words()
    if words then mem.u32[words + M.KEPT] = there and 1 or 0 end
  end

  function V.share(tries)
    tries = tries or M.TRIES
    local words, at = opts.world.words(), block()
    if words and at then
      mem.u64[words + M.WHERE] = at
    elseif tries > 1 then
      opts.after(1000, function() pcall(V.share, tries - 1) end)
    end
  end

  function V.follow(away)
    local at = block()
    if away and not kept then
      local copy = {}
      if at then
        for i = 0, M.BYTES // 4 - 1 do copy[i] = mem.u32[at + 4 * i] end
      end
      kept = copy
      say(at ~= nil)
    elseif not away and kept then
      say(false)
      -- After the title or a loaded save the slots belong to that game already.
      local words = opts.world.words()
      if at and words and mem.u32[words + M.OWN] == 1 then for i, v in pairs(kept) do mem.u32[at + 4 * i] = v end end
      kept = nil
    end
  end

  opts.world.watch(function(away)
    local ok, why = pcall(V.follow, away)
    if not ok then opts.log('Legacy co-op: the second accessories were not kept (' .. tostring(why) .. ')') end
  end)
  return V
end

return M
