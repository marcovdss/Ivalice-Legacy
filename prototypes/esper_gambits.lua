-- Gives a saved game the Espers' new default gambits. A page the player changed keeps its lines.
local M = {}
local ROOT, RECORD, COPY = 0x02EBF190, 0x1C8, 0x88
local PAGES, PAGE, PAGES_EACH, LINES = 0x5B10, 0x34, 3, 12
local MASK, SLOTS, TARGET_BASE, EMPTY = 0x30, 0x32, 0x6000, 0xFFFF
local COMPILE_ALL = 0x00327F80

-- member = its sets, oldest first, the last one is written; each line {target, action}. GENERATED from patches/espers.json.
M.ROWS = {
  [27] = {{{255, 183}, {81, 182}, {1, 150}, {176, 4}}, {{255, 183}, {181, 4}, {163, 53}, {81, 182}, {1, 150}, {176, 4}}, {{255, 183}, {256, 183}, {181, 4}, {163, 53}, {81, 182}, {1, 150}, {176, 4}}},
  [28] = {{{255, 185}, {83, 184}, {1, 150}, {176, 4}}, {{255, 185}, {181, 4}, {99, 45}, {83, 184}, {1, 150}, {176, 4}}, {{255, 185}, {256, 185}, {181, 4}, {99, 45}, {83, 184}, {1, 150}, {176, 4}}},
  [29] = {{{255, 187}, {82, 186}, {1, 150}, {176, 4}}, {{255, 187}, {181, 4}, {163, 54}, {82, 186}, {1, 150}, {176, 4}}, {{255, 187}, {256, 187}, {181, 4}, {163, 54}, {82, 186}, {1, 150}, {176, 4}}},
  [30] = {{{255, 189}, {84, 188}, {1, 150}, {176, 11}}, {{255, 189}, {181, 11}, {163, 55}, {84, 188}, {1, 150}, {176, 11}}, {{255, 189}, {256, 189}, {181, 11}, {163, 55}, {84, 188}, {1, 150}, {176, 11}}},
  [31] = {{{255, 191}, {89, 150}, {1, 190}, {1, 150}, {176, 11}}, {{255, 191}, {119, 70}, {89, 150}, {1, 190}, {176, 11}}, {{255, 191}, {256, 191}, {119, 70}, {89, 150}, {1, 190}, {176, 11}}},
  [32] = {{{255, 193}, {85, 192}, {1, 150}, {176, 14}}, {{255, 193}, {181, 14}, {163, 10}, {163, 8}, {85, 192}, {1, 150}, {176, 14}}, {{255, 193}, {256, 193}, {181, 14}, {163, 10}, {163, 8}, {85, 192}, {1, 150}, {176, 14}}},
  [33] = {{{255, 195}, {1, 194}, {1, 150}, {176, 4}}, {{255, 195}, {181, 4}, {89, 150}, {35, 194}, {1, 150}, {176, 4}}, {{255, 195}, {256, 195}, {181, 4}, {89, 150}, {35, 194}, {1, 150}, {176, 4}}},
  [34] = {{{255, 197}, {1, 196}, {1, 150}, {176, 11}}, {{255, 197}, {181, 11}, {163, 56}, {99, 64}, {1, 196}, {176, 11}}, {{255, 197}, {256, 197}, {181, 11}, {163, 56}, {99, 64}, {1, 196}, {176, 11}}},
  [35] = {{{255, 199}, {86, 198}, {1, 150}, {176, 14}}, {{255, 199}, {78, 27}, {242, 27}, {1, 150}, {176, 14}}, {{255, 199}, {256, 199}, {78, 27}, {242, 27}, {86, 198}, {1, 150}, {176, 14}}},
  [36] = {{{255, 201}, {1, 200}, {1, 150}}, {{255, 201}, {110, 150}, {1, 200}}, {{255, 201}, {256, 201}, {110, 150}, {1, 200}}},
  [37] = {{{255, 203}, {1, 202}, {1, 150}, {176, 11}}, {{255, 203}, {181, 11}, {101, 13}, {1, 202}, {176, 11}}, {{255, 203}, {256, 203}, {181, 11}, {101, 13}, {1, 202}, {176, 11}}},
  [38] = {{{255, 205}, {87, 204}, {1, 150}, {176, 14}}, {{255, 205}, {163, 51}, {163, 52}, {87, 204}, {1, 150}, {176, 14}}, {{255, 205}, {256, 205}, {163, 51}, {163, 52}, {87, 204}, {1, 150}, {176, 14}}},
  [39] = {{{255, 207}, {88, 206}, {1, 150}, {176, 14}}, {{255, 207}, {181, 14}, {163, 38}, {88, 206}, {1, 150}, {176, 14}}, {{255, 207}, {256, 207}, {181, 14}, {163, 38}, {88, 206}, {1, 150}, {176, 14}}},
}

local function holds(at, lines)
  for i = 0, LINES - 1 do
    local line = lines[i + 1]
    local target, action = memory.u16[at + i * 4], memory.u16[at + i * 4 + 2]
    if line and (target ~= TARGET_BASE + line[1] or action ~= line[2]) or not line and (target ~= EMPTY or action ~= EMPTY) then return false end
  end
  return memory.u16[at + MASK] == (1 << #lines) - 1
end

local function write(at, lines)
  for i = 0, LINES - 1 do
    local line = lines[i + 1]
    memory.u16[at + i * 4] = line and TARGET_BASE + line[1] or EMPTY
    memory.u16[at + i * 4 + 2] = line and line[2] or EMPTY
  end
  memory.u16[at + MASK] = (1 << #lines) - 1
  memory.u8[at + SLOTS] = math.max(memory.u8[at + SLOTS], #lines)
end

-- Returns how many pages changed. The game builds its own rules from the pages, so it is asked to do that again.
function M.refresh()
  local root = memory.u64[ROOT]
  if type(root) ~= 'number' or root <= 0 then return 0 end
  local changed = 0
  for member, row in pairs(M.ROWS) do
    local places = {root + 8 + member * RECORD + COPY}
    for page = 0, PAGES_EACH - 1 do places[page + 2] = root + PAGES + (member * PAGES_EACH + page) * PAGE end
    for _, at in ipairs(places) do
      for set = 1, #row - 1 do
        if holds(at, row[set]) then write(at, row[#row]); changed = changed + 1; break end
      end
    end
  end
  if changed > 0 then memory.execute(COMPILE_ALL, memory.arg.void) end
  return changed
end

return M
