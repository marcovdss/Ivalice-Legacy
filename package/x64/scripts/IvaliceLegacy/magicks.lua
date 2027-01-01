-- Spell power for the party's casts, set per spell to sit on the weapon damage curve.
-- Foes cast the same action rows, so this is a Forge function rather than an action-table edit.
local M = {version = '0.2.1'}

-- [action] = {name, native power, power here, why}
M.SPELLS = {
  [21] = {'Aqua', 37, 27, 'Single target and cheap at its stage: stays the best damage per MP there, not 3 weapon hits'},
  [22] = {'Aero', 51, 28, 'First area spell: its reach is the reward, so each foe takes about a strong swing'},
  [23] = {'Fira', 67, 40, 'Area, 16 MP: the middle tier the party lives on from Ozmone on; keeps the order of its siblings'},
  [24] = {'Thundara', 68, 41, 'Fira\'s sibling, 2 MP dearer, one point more as in the base game'},
  [25] = {'Blizzara', 70, 43, 'Fira\'s sibling, 4 MP dearer, and it arrives a stage later'},
  [26] = {'Bio', 87, 52, 'Area and adds its ailment, so it sits above the -ra tier but needs a fight long enough to pay off'},
  [27] = {'Aeroga', 103, 60, 'The first of the -ga tier: area, and wind is rarely resisted'},
  [28] = {'Firaga', 120, 68, 'Area for 38 MP: strong against many, and against one a full weapon round beats it'},
  [29] = {'Thundaga', 122, 70, 'Firaga\'s sibling, arriving a stage later'},
  [30] = {'Blizzaga', 125, 72, 'Firaga\'s sibling, dearest of the three'},
  [31] = {'Shock', 133, 92, 'Single target for only 34 MP: the efficient late nuke, at about twice a weapon hit'},
  [32] = {'Scourge', 142, 84, 'Late area spell for 48 MP'},
  [33] = {'Flare', 163, 98, 'Single-target capstone: nearly 3 weapon hits for 46 MP. Powerful, as the end of the game should be'},
  [34] = {'Ardor', 173, 84, 'Late Arcane area spell, 60 MP: below Scathe, which costs more'},
  [35] = {'Scathe', 190, 92, 'The biggest area spell at the highest cost, 70 MP: a full bar buys about five'},
  [17] = {'Holy', 157, 100, 'The White Mage\'s one attack: single target, 48 MP, kept close to Flare'},
  [76] = {'Dark', 46, 24, 'Area for 10 MP, and native it hits 3 times a weapon at its stage, far above its Black Magick peers'},
  [77] = {'Darkra', 91, 40, 'Same tier as Fira for 24 MP; dark is rarely resisted, so it does not need more'},
  [78] = {'Darkga', 130, 66, 'Same tier as Firaga, 38 MP'},
}
-- Fire, Thunder, Blizzard, Drain, Syphon, Gravity and cures stay native.

-- Expose and Shear take 30%, as Wither and Addle do. Foes' own uses stay native.
M.BREAK = 0.7

-- Decoy (action 70, Lure status 17) lasts 45 s for party casts. A status timer loses 300 a second at 30 fps and 600 at 60.
M.DECOY_ACTION, M.DECOY_STATUS = 70, 17
function M.decoyTicks() return 45 * 300 * memory.s32[0x01DFE0B4] end

function M.power(action)
  local s = M.SPELLS[action]
  return s and s[3] or nil
end

return M
