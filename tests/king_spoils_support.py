"""Offline replay support for k3_spoils.lua: Instanced Foes life states, save handlers and inventory counters."""
import itertools
from pathlib import Path

import foe_layer_support as S

LUA = Path(__file__).resolve().parents[1] / 'package/x64/scripts/IvaliceLegacy'
BATTLE_STATE, BASE_AT = 0x02EBF190, 0x34000000
EQUIP_COUNTS, LOOT_COUNTS, LOOT_SOLD = 0x47C8, 0x4B10, 0x57C8
SETTINGS = {'randomizeCommons': 0, 'ignoreBosses': 1, 'ignoreMarks': 1, 'ignoreRareGames': 1, 'ignoreAllies': 1}
PARTY = {'maxHp': 6000, 'maxMp': 300, 'strength': 30, 'magickPower': 28, 'vitality': 35, 'speed': 20,
         'attackPower': 40, 'defense': 30, 'magickResist': 25, 'level': 30, 'count': 4}
FIXED_CROWN_TABLE = "return {schema = 'crown-table/1', entries = {}}"
SEEDS = itertools.count(1)

EXTRA = r'''
foes.LIFE_GONE, foes.LIFE_AWAY, foes.LIFE_PRESENT = 0, 1, 2
lifeStates = {}
function foes.lifeStatus(id) return lifeStates[id] or 2 end
syncEvents, saveHandlers, loadHandlers = {}, {}, {}
event.registerEventSync = function(name, cb) syncEvents[name] = cb return true end
event.registerSaveHandler = function(id, fn) saveHandlers[id] = fn return true end
event.registerLoadHandler = function(id, fn) loadHandlers[id] = fn return true end
'''


def sources(foe_layer=True):
    files = {'crown_table': FIXED_CROWN_TABLE,
             'k3_spoils': (LUA / 'k3_spoils.lua').read_text(encoding='utf-8'),
             'k3_table': (LUA / 'k3_table.lua').read_text(encoding='utf-8')}
    if foe_layer:
        files['foe_layer'] = (LUA / 'foe_layer.lua').read_text(encoding='utf-8')
    return files


def runtime(location=229, towns=(), save_handlers=True, base=True):
    rt = S.lua(sources())
    rt.execute('math.randomseed(%d)' % next(SEEDS))
    if save_handlers:
        rt.execute(EXTRA)
    else:
        rt.execute(EXTRA.replace('event.registerSaveHandler', 'local _a').replace('event.registerLoadHandler', 'local _b'))
    g = rt.globals()
    g.files['scripts/config/DynamicFoes/modMenu.json'] = rt.table_from(SETTINGS)
    g.foes.partyStats = rt.table_from(PARTY)
    S.set_world(rt, location, towns)
    if base:
        g.memory.u64[BATTLE_STATE] = BASE_AT
    rt.execute("L = loadfile('scripts/IvaliceLegacy/foe_layer.lua', 't', _ENV)()")
    rt.execute('L.register()')
    return rt


def set_location(rt, location, towns=()):
    S.set_world(rt, location, towns)


def set_loot(rt, item, owned=None, sold=None):
    m = rt.globals().memory
    i = item - 0x2000
    if owned is not None:
        m.u16[BASE_AT + LOOT_COUNTS + 2 * i] = owned
    if sold is not None:
        m.u8[BASE_AT + LOOT_SOLD + i] = sold


def set_equip(rt, item, owned):
    rt.globals().memory.u16[BASE_AT + EQUIP_COUNTS + 2 * (item - 0x1000)] = owned


def new_foe(rt, entry=None, name=16447, drops=(0xFFFF,) * 5, life=1, is_foe=1, boss=0, hunt=0):
    o = {'name': name, 'drops': rt.table_from(list(drops)), 'lifeId': life, 'isFoe': is_foe, 'isBoss': boss, 'hunt': hunt}
    foe = rt.globals().makeFoe(rt.table_from(o))
    if entry is not None:
        foe['class'].bestiaryIdentifier = entry - 1
    return foe


def spawn(rt, foe, reason=1):
    rt.globals().spawn(foe, reason)
    for _ in range(4):
        if rt.eval('#timers') == 0:
            break
        rt.execute('runTimers()')


def drops(foe):
    d = foe.unit.drops
    return [d[i] for i in range(1, 6)]


def forced(foe):
    return sorted(int(x) + 1 for x in foe.abilities.alwaysDrops.list().values())


def printed(rt):
    return list(rt.globals().printed.values())
