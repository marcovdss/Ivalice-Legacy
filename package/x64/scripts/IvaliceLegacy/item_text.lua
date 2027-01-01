-- Item and action descriptions: expands the markup of item_texts.lua and keeps the texts where the help hook finds them.
local M = {}

M.SPAN, M.GROUPS = 0x200, 8     -- a content id is its group (id >> 12) and a number below SPAN
-- Menu layout pack 8, loaded with the menus: box positions on a screen 1920 wide.
M.PACKS, M.PACK = 0x0209AC60, 8
M.BOXES = {[1] = 64, [6] = 184} -- layout group -> x: the text line, and the box in the Inventory

local LABEL, PLAIN = '{rgb:90,90,90}', '{rgb:255,255,255}'
local SIZE, GAP, WIDE = '{scale:82}', '{lowspace}', '{widespace}'
local FIRST_ICON, FIRST_STATUS = 10, 21
local NAMES = {
  'Fire', 'Lightning', 'Ice', 'Earth', 'Water', 'Wind', 'Holy', 'Dark', false, false, false, 'KO', 'Stone', 'Petrify', 'Stop',
  'Sleep', 'Confuse', 'Doom', 'Blind', 'Poison', 'Silence', 'Sap', 'Oil', 'Reverse', 'Disable', 'Immobilize', 'Slow', 'Disease',
  'Lure', 'Protect', 'Shell', 'Haste', 'Bravery', 'Faith', 'Reflect', 'Invisible', 'Regen', 'Float', 'Berserk', 'Bubble',
  'HP Critical', 'Libra', 'X-Zone'}
local COLOURS = {Fire = '255,70,70', Lightning = '250,170,60', Ice = '90,185,225', Earth = '150,100,50', Water = '70,120,250',
                 Wind = '110,240,20', Holy = '150,220,225', Dark = '130,100,190'}

-- The game's texts reach icons 0 to 20. This adds 21 to 52, group 3 of the party list's picture sheet, as sheet number 4.
M.ICON_CODE = [[
legacy_icon_sheet:
  cmp ecx,0x04
  je 0x0035D470
  cmp ecx,0x01
  je 0x002441D0
  jmp 0x0039BB09

legacy_icon_message:
  mov r9d,0x00000002
  cmp al,0x15
  jb 0x002AE129
  cmp al,0x34
  ja 0x002AE129
  sub al,0x15
  mov [rsp+0x40],al
  mov ecx,0x00000300
  mov r8d,0x0000000A
  mov r9d,0x00000004
  jmp 0x002AE164

legacy_icon_line:
  mov r9d,0x00000002
  cmp al,0x15
  jb 0x002B181B
  cmp al,0x34
  ja 0x002B181B
  sub al,0x15
  mov [rsp+0x30],al
  mov ecx,0x00000300
  mov r8d,0x0000000A
  mov r9d,0x00000004
  jmp 0x002B1856
]]
-- The sheet comes first: the other two places ask for it.
M.ICON_SITES = {
  {at = 0x0039BB00, was = {0x83, 0xF9, 0x01, 0x0F, 0x84, 0xC7, 0x86, 0xEA, 0xFF}, to = 'legacy_icon_sheet'},
  {at = 0x002AE123, was = {0x41, 0xB9, 0x02, 0x00, 0x00, 0x00}, to = 'legacy_icon_message'},
  {at = 0x002B1815, was = {0x41, 0xB9, 0x02, 0x00, 0x00, 0x00}, to = 'legacy_icon_line'}}

-- Code the loader refuses raises or comes back as 0.
local function assembled(code, where)
  local ok, at = pcall(memory.assemble, code, where)
  return ok and at ~= 0
end

local function byteAt(raw, i) return type(raw) == 'string' and raw:byte(i) or type(raw) == 'table' and raw[i] or nil end

function M.installIcons()
  local names = {}
  for i, site in ipairs(M.ICON_SITES) do
    local raw = memory.readArray(site.at, #site.was)
    for k, byte in ipairs(site.was) do
      if byteAt(raw, k) ~= byte then return false, ('unexpected code at 0x%X'):format(site.at) end
    end
    names[i] = site.to
  end
  local ok = assembled(M.ICON_CODE, names)
  for _, site in ipairs(M.ICON_SITES) do
    ok = ok and assembled(('jmp %%%s%%\nnop %d'):format(site.to, #site.was - 5), site.at)
  end
  return ok, not ok and 'code refused' or nil
end

-- Without `statuses` a status keeps its name and has no picture.
function M.icons(statuses)
  local icons = {flying = '{scale:82}{vpos:3}{icon:20}{vpos:0}' .. SIZE,
                 undead = statuses and '{scale:62}{vpos:-11}{icon:21}{vpos:0}' .. SIZE or ''}
  for i, name in ipairs(NAMES) do
    local number = i + FIRST_ICON - 1
    if name then
      icons[name] = (statuses or number < FIRST_STATUS)
        and ('{scale:59}{vpos:%d}{icon:%d}{vpos:0}'):format(number < FIRST_STATUS and -14 or -9, number) .. SIZE or ''
    end
  end
  return icons
end

function M.expand(text, icons)
  text = text:gsub('%[([%w -]+)%](%a*)', function(name, word)
    local colour = word == name and COLOURS[name]
    return assert(icons[name], name) .. (colour and '{rgb:' .. colour .. '}' .. word .. PLAIN or word)
  end)
  text = text:gsub('<([^>]+)>', function(label) return LABEL .. label .. ':' .. GAP .. PLAIN end)
  text = text:gsub(' (%{scale:59%})', GAP .. '%1'):gsub('|', WIDE)
  return SIZE .. PLAIN .. text:gsub('\n', '\n' .. SIZE .. PLAIN)
end

local function write(at, bytes)
  for from = 1, #bytes, 0x1000 do memory.writeArray(at + from - 1, {bytes:byte(from, from + 0xFFF)}) end
end

-- Returns the table of text pointers the help hook reads, and how many texts it holds.
function M.load(texts, icons)
  local at, blob, size, count = {}, {}, 0, 0
  for id, text in pairs(texts) do
    local group, number = id >> 12, id & 0xFFF
    assert(group < M.GROUPS and number < M.SPAN, 'description of an unknown kind')
    local bytes = message.convert(M.expand(text, icons))
    assert(type(bytes) == 'string' and #bytes < 0x600, 'description too long: ' .. id)
    at[group * M.SPAN + number] = size
    blob[#blob + 1] = bytes .. '\0'
    size, count = size + #bytes + 1, count + 1
  end
  local base, rows = memory.alloc(size), memory.alloc(M.GROUPS * M.SPAN * 8)
  write(base, table.concat(blob))
  local pointers = {}
  for slot = 0, M.GROUPS * M.SPAN - 1 do pointers[slot + 1] = ('<I8'):pack(at[slot] and base + at[slot] or 0) end
  write(rows, table.concat(pointers))
  return rows, count
end

-- The descriptions are wider than the game's own: their box starts further left.
function M.place()
  local pack = memory.u64[M.PACKS + M.PACK * 8]
  if type(pack) ~= 'number' or pack == 0 then return false end
  local groups, list = memory.u32[pack + 0x1C], memory.u32[pack + 0x20]
  for group, x in pairs(M.BOXES) do
    if group >= groups or list == 0 then return false end
    memory.u16[list + group * 0x14 + 4] = x
  end
  return true
end

-- `slot` is where the hook reads its table. Returns the number of texts.
function M.start(slot, texts, log)
  local drawn, why = M.installIcons()
  if not drawn then log('descriptions: no status pictures (' .. tostring(why) .. ')') end
  local rows, count = M.load(texts, M.icons(drawn))
  memory.u64[slot] = rows
  if not M.place() then log('descriptions: the menu layout is not loaded, the box stays where it was') end
  return count
end

return M
