-- Forge 104: the hit of a Quickening row. A row that holds a class skill runs ours, any other the original.
local original = assert(loadfile('scripts/TheInsurgentsForge/functions/104.lua', 't', _ENV))()

local function runtime(global, file)
  local mod = rawget(_G, global)
  if mod then return mod end
  mod = assert(loadfile('scripts/IvaliceLegacy/' .. file .. '.lua', 't', _ENV))()
  assert(mod.register() == true, file .. ' did not start')
  rawset(_G, global, mod)
  return mod
end

local ok, S = pcall(function()
  local R = runtime('IvaliceLegacyProficiency', 'proficiency_runtime')
  local Family = runtime('IvaliceLegacyFamily', 'family_identities')
  local mod = assert(loadfile('scripts/IvaliceLegacy/signature_skills.lua', 't', _ENV))()
  assert(mod.attach(R, Family) == true, 'its events were refused')
  rawset(_G, 'IvaliceLegacySignature', mod)
  return mod
end)
if not ok then
  print('Legacy class skills: not loaded (' .. tostring(S) .. '); Quickenings unchanged')
  return original
end
print('Legacy class skills: ' .. S.version .. ' ready')

return function(formula, caster, target, functions, classes, helpers)
  local done, ours = pcall(S.hit, formula, caster, target, functions, classes, helpers)
  if done and ours then return end
  if not done then print('Legacy class skills: hit failed (' .. tostring(ours) .. ')') end
  return original(formula, caster, target, functions, classes, helpers)
end
