"""What each summoned Esper does on its own: default gambits (battle_pack section 8) and spell lists (section 16)."""
# Section 8: 64-byte rows, twelve u16 targets at +0 and twelve u16 actions at +0x20. Section 16: ten u16 contents at +0x58.
import struct

from .party_templates import parse, serialize

TARGETS, ACTIONS, LINES, EMPTY = 0, 0x20, 12, 0xFFFF
SPELLS, SPELL_SLOTS = 0x58, 10
FIRST, LAST = 27, 39
TARGET_BASE = 0x6000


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
        before, after = esper['gambits']
        if lines_of(row) != before:
            raise ValueError(f"{esper['name']}: unexpected gambits")
        if not 0 < len(after) <= LINES or any(not 0 <= t < 256 or not 0 <= a < 543 for t, a in after):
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
    """Return the Lua lines of prototypes/esper_gambits.lua: member, old lines, new lines."""
    def lines(pairs):
        return '{' + ', '.join('{%d, %d}' % (t, a) for t, a in pairs) + '}'
    return ['  [%d] = {%s, %s},' % (e['member'], *map(lines, e['gambits'])) for e in patch['espers']]
