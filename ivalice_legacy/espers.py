"""What each summoned Esper does: default gambits (battle_pack section 8), spell lists (16) and Chaos's Whirlwind (14)."""
# Section 8: 64-byte rows, twelve u16 targets at +0 and twelve u16 actions at +0x20. Section 16: ten u16 contents at +0x58.
import struct

from .party_templates import parse, serialize

TARGETS, ACTIONS, LINES, EMPTY = 0, 0x20, 12, 0xFFFF
SPELLS, SPELL_SLOTS = 0x58, 10
FIRST, LAST = 27, 39
TARGET_BASE = 0x6000
TARGET_ROWS = 257
ACTION_ROWS, ACTION_SIZE, POWER, ACCURACY = 543, 60, 0x10, 0x12
RULE_GROUPS, RULE_SIZE = 32, 24


def lines_of(row):
    """Return the filled [target, action] lines of a default gambit row."""
    pairs = zip(struct.unpack_from('<12H', row, TARGETS), struct.unpack_from('<12H', row, ACTIONS))
    return [[t - TARGET_BASE, a] for t, a in pairs if t != EMPTY and a != EMPTY]


def _edit(section, patch, change):
    table = parse(section)
    if serialize(table) != section:
        raise AssertionError('table does not rebuild byte for byte')
    rows = list(table['rows'])
    members = [e['member'] for e in patch['espers']]
    if members != list(range(FIRST, LAST + 1)):
        raise ValueError('expected the thirteen Espers in member order')
    for esper in patch['espers']:
        rows[esper['member']] = bytes(change(bytearray(rows[esper['member']]), esper))
    result = serialize({**table, 'rows': rows})
    if len(result) != len(section):
        raise AssertionError('table changed size')
    return result


def default_gambits(section, patch):
    def change(row, esper):
        before, after = esper['gambits'][0], esper['gambits'][-1]
        if lines_of(row) != before:
            raise ValueError(f"{esper['name']}: unexpected gambits")
        if not 0 < len(after) <= LINES or any(not 0 <= t < TARGET_ROWS or not 0 <= a < 543 for t, a in after):
            raise ValueError(f"{esper['name']}: gambits do not fit")
        full = [[t + TARGET_BASE, a] for t, a in after] + [[EMPTY, EMPTY]] * (LINES - len(after))
        struct.pack_into('<12H', row, TARGETS, *[t for t, _ in full])
        struct.pack_into('<12H', row, ACTIONS, *[a for _, a in full])
        return row
    return _edit(section, patch, change)


def spell_lists(section, patch):
    def change(row, esper):
        before, after = esper['spells']
        now = struct.unpack_from('<10H', row, SPELLS)
        if [c for c in now if c != EMPTY] != before:
            raise ValueError(f"{esper['name']}: unexpected spell list")
        slots, free = list(now), [i for i, c in enumerate(now) if c == EMPTY]
        new = [c for c in after if c not in before]
        if after[:len(before)] != before or len(new) > len(free):
            raise ValueError(f"{esper['name']}: spells do not fit")
        for i, content in zip(free, new):
            slots[i] = content
        struct.pack_into('<10H', row, SPELLS, *slots)
        return row
    return _edit(section, patch, change)


def refresh_table(patch):
    """Return the Lua lines of prototypes/esper_gambits.lua: member, then its sets, oldest first."""
    def lines(pairs):
        return '{' + ', '.join('{%d, %d}' % (t, a) for t, a in pairs) + '}'
    return ['  [%d] = {%s},' % (e['member'], ', '.join(map(lines, e['gambits']))) for e in patch['espers']]


def whirlwind(section, patch):
    """Raise Whirlwind for the Esper and put the original row in an unused one for the foes."""
    recipe, start = patch['whirlwind'], struct.unpack_from('<I', section, 12)[0]
    if struct.unpack_from('<IH', section, 4) != (ACTION_ROWS, ACTION_SIZE):
        raise ValueError('unexpected action table')
    own, foe = (start + recipe[k] * ACTION_SIZE for k in ('row', 'foeRow'))
    out = bytearray(section)
    if out[foe + 0x1E] != 0xFF or [out[own + POWER], out[own + ACCURACY]] != [recipe['power'][0], recipe['accuracy'][0]]:
        raise ValueError('Whirlwind or its spare row is not the reviewed one')
    out[foe:foe + ACTION_SIZE] = out[own:own + ACTION_SIZE]
    out[own + POWER], out[own + ACCURACY] = recipe['power'][1], recipe['accuracy'][1]
    return bytes(out)


def foe_rules(section, patch, area):
    """Point the foe rules of an area (.ard section 3) that use Whirlwind at the foes' row."""
    recipe, out, changed = patch['whirlwind'], bytearray(section), 0
    count = struct.unpack_from('<H', section)[0]
    for script in struct.unpack_from(f'<{count}I', section, 4):
        rules = sum(section[script:script + RULE_GROUPS])
        for i in range(rules):
            at = script + RULE_GROUPS + i * RULE_SIZE
            if struct.unpack_from('<H', out, at)[0] == recipe['row']:
                struct.pack_into('<H', out, at, recipe['foeRow'])
                changed += 1
    if changed != recipe['foes'][area]:
        raise ValueError(f'{area}: {changed} rules use Whirlwind')
    return bytes(out)
