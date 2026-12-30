-- Online co-op: Second Accessory keeps its slots in a block of its own beside the save, so a visit has to put them back.
local M = {}

M.SYMBOL = 'sa_saveMem'
M.BYTES = 40 * 4   -- 40 party members, two u16 each

-- opts: memory, world (world_share.lua), log(text).
function M.create(opts)
  local mem, kept = opts.memory, nil
  local V = {}

  local function block()
    local ok, at = pcall(mem.getSymbol, M.SYMBOL)
    return ok and type(at) == 'number' and at ~= 0 and at or nil
  end

  function V.follow(away)
    local at = block()
    if away and not kept then
      kept = {}
      if not at then return end
      for i = 0, M.BYTES // 4 - 1 do kept[i] = mem.u32[at + 4 * i] end
    elseif not away and kept then
      if at then for i, v in pairs(kept) do mem.u32[at + 4 * i] = v end end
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
