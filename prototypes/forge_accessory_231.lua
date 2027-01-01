-- Forge 231 (Reflect): Echo Ring (4437) arms its Spellcatcher when a foe's spell bounces off a party wearer (outcome 8).
-- Forge 231 has no caster check, so an ally's heal bouncing off also sets outcome 8; the runtime arms nothing for it.
local N = 231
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

if type(R.reflect231) ~= 'function' then return original end
return function(formula, caster, target, functions, classes, helpers)
  original(formula, caster, target, functions, classes, helpers)
  R.run('reflect231', function() R.reflect231(formula, caster, target, classes, helpers) end)
end
