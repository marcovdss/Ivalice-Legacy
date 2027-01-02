"""Online, a friend's game takes the size, colour, effect and name of the host's foes."""
from __future__ import annotations

import unittest
from pathlib import Path

from foe_layer_support import LuaRuntime

SCRIPT = Path(__file__).resolve().parents[1] / 'package/x64/scripts/IvaliceLegacy/foe_looks.lua'
WORDS, TEXTS = 0x1000, 0x9000
GAME = r'''
function(source, away, handle)
  local M = assert(load(source))()
  local bytes = {}
  local function word(size)
    return setmetatable({}, {
      __index = function(_, at) local v = 0; for k = size - 1, 0, -1 do v = v << 8 | (bytes[at + k] or 0) end; return v end,
      __newindex = function(_, at, v) for k = 0, size - 1 do bytes[at + k] = v >> 8 * k & 0xFF end end})
  end
  local memory = {u32 = word(4), u64 = word(8), readArray = function(at, n)
    local out = {}
    for k = 1, n do out[k] = bytes[at + k - 1] or 0 end
    return out
  end, writeArray = function(at, list) for k, v in ipairs(list) do bytes[at + k - 1] = v end end}
  local function write(at, text) for k = 1, #text do bytes[at + k - 1] = text:byte(k) end; bytes[at + #text] = 0 end
  local foe = {buw = 0x5000, efx = -1, unit = {name = 7, sizeX = 100, sizeY = 100, sizeZ = 104}, color = {r = 1, g = 1, b = 1, a = 1}}
  local G = {foe = foe, memory = memory, refreshed = 0, named = 0}
  function foe.setName(text) G.named = G.named + 1; foe.unit.name = 900 + G.named
    G.at = %d + 64 * (1 + G.named %% 2); memory.u64[foe.buw + 0x18] = G.at
    write(G.at, (text:gsub('{species}', 'Wolf'))); return true end
  function foe.refreshVisuals() G.refreshed = G.refreshed + 1 end
  memory.u32[foe.buw + 8] = handle
  memory.u64[foe.buw + 0x18] = %d
  write(%d, 'Wolf')
  G.looks = M.new({memory = memory, world = {words = function() return %d end, away = function() return away end},
                   foes = {list = function() return {foe} end}, listed = function(id) return id == 7 end, after = function() end, log = error})
  return G
end''' % (TEXTS, TEXTS, TEXTS, WORDS)


class LooksTest(unittest.TestCase):
    def setUp(self):
        lua = LuaRuntime(unpack_returned_tuples=True)
        make = lua.eval(GAME)
        source = SCRIPT.read_text(encoding='utf-8')
        self.host, self.friend = make(source, False, 0x10400001), make(source, True, 0x10400009)

    def exchange(self):
        """What the co-op module does between them."""
        h, f = self.host.memory.u32, self.friend.memory.u32
        self.host.looks.step()
        count = h[WORDS + 7 * 4]
        for k in range(15 * count):
            f[WORDS + 40 + 64 * 60 + 4 * k] = h[WORDS + 40 + 4 * k]
        f[WORDS + 40 + 64 * 60] = 0x10400009
        f[WORDS + 8 * 4] = count
        self.friend.looks.step()

    def shown(self, game) -> tuple:
        foe = game.foe
        name = bytes(game.memory.readArray(game.at, 40).values()).split(b'\0')[0].decode()
        tint = foe.efxColor and tuple(foe.efxColor[c] for c in 'rgba')
        return name, foe.efx, tint, tuple(foe.color[c] for c in 'rgba'), (foe.unit.sizeX, foe.unit.sizeY, foe.unit.sizeZ)

    def test_a_crown_is_the_hosts(self):
        self.exchange()
        self.assertEqual(self.host.memory.u32[WORDS + 7 * 4], 0, 'nobody asked for it')
        self.host.memory.u32[WORDS + 6 * 4] = 1
        foe, lua = self.host.foe, self.host.foe.unit
        foe.setName('Pyro {species}')
        foe.efx, lua.sizeX, lua.sizeY, lua.sizeZ, foe.color.r = 8, 130, 130, 135, 1.25
        self.friend.foe.setName('Volt {species}')
        self.friend.foe.efx = 90
        self.exchange()
        self.assertEqual(self.shown(self.friend), ('Pyro Wolf', 8, None, (1.25, 1, 1, 1), (130, 130, 135)))
        self.exchange()
        self.assertEqual((self.friend.refreshed, self.friend.named), (1, 2), 'nothing is done twice')
        self.host.foe.unit.name = 7
        foe.efx = -1
        self.exchange()
        self.exchange()
        self.assertEqual((self.shown(self.friend)[:2], self.friend.named), (('Wolf', -1), 3))


if __name__ == '__main__':
    unittest.main()
