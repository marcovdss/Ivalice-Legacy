-- Runs before the other mods read their settings: takes over the host's, or puts this player's own back, as chosen in the Mod Menu.
local DIR = 'scripts/IvaliceLegacy/coop/'

local function read(path)
  local file = io.open(path, 'rb')
  if not file then return nil end
  local text = file:read('a')
  file:close()
  return text
end

local function write(path, text)
  local file = io.open(path, 'wb')
  if not file then return false end
  local done = file:write(text)
  return file:close() and done ~= nil
end

function init()
  local ok, why = pcall(function()
    local function part(name) return assert(loadfile(DIR .. name .. '.lua', 't', _ENV))() end
    part('host_settings').create({config = config, read = read, write = write, text = part('page'),
                                  log = function(line) print('Ivalice Legacy: ' .. line) end}).start()
  end)
  if not ok then print('Ivalice Legacy: the settings of other mods were left as they are (' .. tostring(why) .. ')') end
  return true
end
