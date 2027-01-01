-- Forge 301 (Damage Spikes): Thorned Bracers (4448) return a fifth of the damage a party wearer takes, not the native twentieth.
-- Every other Damage Spikes holder, foes included, keeps the Forge function, and so does a unit that cannot be read.
local N = 301
local original = assert(loadfile('scripts/TheInsurgentsForge/functions/' .. N .. '.lua', 't', _ENV))()
local REFLECT_BRACERS, SHARE = 4448, 5

-- Second Accessory's sa_saveMem: u16 per party member, stride 4, indexed by the keep's identifier byte.
local secondMem
local function secondAccessory(target)
  if secondMem == nil then
    local ok, mem = pcall(memory.getSymbol, 'sa_saveMem')
    secondMem = ok and type(mem) == 'number' and mem ~= 0 and mem or false
  end
  local index = target.identifier
  if not secondMem or type(index) ~= 'number' or index < 0 or index >= 40 then return nil end
  return memory.u16[secondMem + index * 4]
end

local function wearer(target)
  if target.type ~= 0 or type(target.address) ~= 'number' or target.address == 0 then return false end
  return target.accessory == REFLECT_BRACERS or secondAccessory(target) == REFLECT_BRACERS
end

return function(formula, caster, target, functions, classes, helpers)
  if formula.target.augments.damageSpikes == 0 or formula.target.removedHp == -1 then
    return original(formula, caster, target, functions, classes, helpers)
  end
  local ok, yes = pcall(wearer, target)
  if not (ok and yes) then
    return original(formula, caster, target, functions, classes, helpers)
  end
  local amount = formula.target.removedHp // SHARE
  if formula.caster.removedHp ~= -1 then
    amount = amount + formula.caster.removedHp
  end
  formula.caster.removedHp = math.min(amount, 9999)
end
