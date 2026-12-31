"""A party hit of the element a foe fears, while the foe winds up a big move."""
from pathlib import Path

import pytest

from runtime_world import world

lupa = pytest.importorskip('lupa.lua54')
PROTOTYPES = Path(__file__).resolve().parents[1] / 'prototypes'

CASE = r'''
AT = 5000 + 1 + 0xB90
local function hit(n, o)
  memory.u32[AT] = o.flags
  local none = setmetatable({}, {__index = function() return 0 end})
  local fear = setmetatable({fire = 1}, {__index = function() return 0 end})
  bpack.section13[3] = {category = 1, chargeTime = 30, offhandCategory = 0, elements = o.weapon and {[o.weapon] = 1} or none}
  bpack.section14[26] = {elements = o.spell and {[o.spell] = 1} or none, mpOrMistCost = 8}
  local foe = unit({type = 1, id = 9, address = 5000, maxHp = 9000})
  foe.permanentElementalAffinities = {weak = fear}
  local member = o.byFoe and unit({type = 1, id = 8, address = 7000}) or party(0, {weapon = 0x1003})
  BROKEN = nil
  rawset(_G, 'IvaliceLegacyFamily', {isBroken = function() return o.already == true end, noteBroken = function(t, now, by) BROKEN = by; return true end})
  local f = F({action = n == 170 and 26 or 150, target = {removedHp = o.damage or 40, identifier = 9, work = works[5000]}})
  R.windup(n, f, member, foe)
  return memory.u32[AT], BROKEN ~= nil
end
local WIND, STEADY = 1 << 10, 1 << 15
OUT = {}
local function case(name, n, o) local a, b = hit(n, o); OUT[name] = {a, b} end
case('weapon', 165, {flags = WIND, weapon = 'fire'})
case('spell', 170, {flags = WIND, spell = 'fire'})
case('wrong weapon', 165, {flags = WIND, weapon = 'ice'})
case('wrong spell', 170, {flags = WIND, spell = 'ice'})
case('no big move', 165, {flags = 1 << 9, weapon = 'fire'})
case('steady', 165, {flags = WIND | STEADY, weapon = 'fire'})
case('missed', 165, {flags = WIND, weapon = 'fire', damage = 0})
case('opened by a Technick', 165, {flags = 1 << 12})
case('open and Broken', 165, {flags = 1 << 12, already = true})
case('by a foe', 165, {flags = WIND, weapon = 'fire', byFoe = true})
'''


DISPEL = r'''
AT = 5000 + 1 + 0xB90
OUT = {}
local function case(name, o)
  memory.u32[AT] = o.flags
  local foe = unit({type = 1, id = 9, address = 5000, maxHp = 9000})
  foe.permanentElementalAffinities = {weak = setmetatable(o.fears and {fire = 1} or {}, {__index = function() return 0 end})}
  BROKEN = nil
  rawset(_G, 'IvaliceLegacyFamily', {isBroken = function() return false end, noteBroken = function(t, now, by) BROKEN = by; return true end})
  local f = F({action = o.action or 12, target = {identifier = 9, work = works[5000]}})
  R.wrapDispel(function(formula) formula.skipState, formula.outcomeType = 1, 6 end)(f, party(0, {}), foe)
  OUT[name] = {memory.u32[AT] & (1 << 13) ~= 0, f.outcomeType, BROKEN ~= nil}
end
local WIND, STEADY = 1 << 10, 1 << 15
case('spell', {flags = WIND})
case('mote', {flags = WIND, action = 135})
case('steady', {flags = WIND | STEADY})
case('no big move', {flags = 0})
case('fears fire', {flags = WIND, fears = true})
case('Esuna', {flags = WIND, action = 10})
'''


def test_dispel_breaks_a_foe_that_fears_no_element():
    lua = lupa.LuaRuntime(unpack_returned_tuples=True)
    world(lua, loader=lambda name: (PROTOTYPES / f'{name}.lua').read_text(encoding='utf-8'))
    lua.execute(DISPEL)
    out = {k: (v[1], v[2], v[3]) for k, v in lua.globals().OUT.items()}
    broken, missed = (True, 0, True), (False, 6, False)
    assert out == {'spell': broken, 'mote': broken, 'steady': missed, 'no big move': missed, 'fears fire': missed, 'Esuna': missed}


def test_only_the_feared_element_breaks_a_big_move():
    lua = lupa.LuaRuntime(unpack_returned_tuples=True)
    world(lua, loader=lambda name: (PROTOTYPES / f'{name}.lua').read_text(encoding='utf-8'))
    lua.execute(CASE)
    out = {k: (v[1], v[2]) for k, v in lua.globals().OUT.items()}
    wind, steady = 1 << 10, 1 << 15
    assert out == {
        'weapon': (wind | 1, True), 'spell': (wind, True),
        'wrong weapon': (wind, False), 'wrong spell': (wind, False), 'no big move': (1 << 9, False),
        'steady': (wind | steady, False), 'missed': (wind, False), 'by a foe': (wind, False),
        'opened by a Technick': (1 << 12, True), 'open and Broken': (1 << 12, False)}
