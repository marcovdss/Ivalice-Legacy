-- Forge 94 (weather and terrain): Tempest Ring (4438). Forge 94 ignores weather and terrain for any Weatherproof
-- caster or target, so a wearer's bonuses (x1.2) are applied after it, without the penalties (x0.5).
local N = 94
local original = assert(loadfile('scripts/TheInsurgentsForge/functions/' .. N .. '.lua', 't', _ENV))()
local R = rawget(_G, 'IvaliceLegacyProficiency')
if not R then
  local chunk = loadfile('scripts/IvaliceLegacy/proficiency_runtime.lua', 't', _ENV)
  local ok, mod = pcall(chunk or error)
  if not ok or type(mod) ~= 'table' or mod.register() ~= true then
    print('Legacy Proficiency: runtime not loaded (' .. tostring(mod) .. '); Forge ' .. N .. ' unchanged')
    return original
  end
  R = mod
  rawset(_G, 'IvaliceLegacyProficiency', R)
  print('Legacy Proficiency: ' .. R.Proficiency.version .. ' ready')
end

if type(R.weather94) ~= 'function' then return original end
return function(formula, caster, target, functions, classes, helpers)
  original(formula, caster, target, functions, classes, helpers)
  R.run('weather94', function() R.weather94(formula, caster, target, classes, helpers) end)
end
