"""The Earth Fang: an unused item row and its action row, its place in the gambit list, and the shops that sell it."""
import json
from pathlib import Path
import struct

from . import actions, items
from .patches import story_stock

PAGE, ORDER, KIND = 0x38, 0x39, 0x1E
ITEM_KIND, PAGE_ROWS, NO_PAGE = 3, 17, 0xFF


def require(value, message):
    if not value:
        raise ValueError(message)


def recipe():
    return json.loads((Path(__file__).resolve().parents[1]/'patches/earth_fang.json').read_text(encoding='utf-8'))


def row(table, layout, index):
    _, size, entry = layout(table)
    return entry + index * size, size


def copy_row(table, layout, new, source, unused, fields):
    """`table` with row `new`, whose bytes must be `unused`, written as row `source` with [offset, before, after] bytes changed."""
    at, size = row(table, layout, new)
    start, _ = row(table, layout, source)
    require(table[at:at + size] == bytes.fromhex(unused), f'Row {new} is not the unused one')
    made = bytearray(table[start:start + size])
    for offset, before, after in fields:
        require(made[offset] == before, f'Row {source} byte {offset} is {made[offset]}, expected {before}')
        made[offset] = after
    return table[:at] + bytes(made) + table[at + size:]


def insert_in_gambit_list(table, new, after, last):
    """Row `new` follows row `after` among the items of the gambits' action list; the last item moves to `last` = [page, order]."""
    count, size, entry = actions.layout(table)
    at = {i: entry + i * size for i in range(count)}
    place = {i: (table[p + PAGE], table[p + ORDER]) for i, p in at.items() if table[p + PAGE] != NO_PAGE and i != new}
    require((last[0], last[1] - 1) in place.values() and tuple(last) not in place.values() and last[1] < PAGE_ROWS,
            'The last place is not the next free one of its page')
    listed = sorted((i for i in place if table[at[i] + KIND] == ITEM_KIND), key=place.get)
    places = [place[i] for i in listed] + [tuple(last)]
    listed.insert(listed.index(after) + 1, new)
    out = bytearray(table)
    for i, (page, order) in zip(listed, places):
        out[at[i] + PAGE], out[at[i] + ORDER] = page, order
    return bytes(out)


def action_table(table, patch):
    a = patch['action']
    table = copy_row(table, actions.layout, a['id'], a['copy'], a['unused'], a['bytes'])
    return insert_in_gambit_list(table, a['id'], a['gambitAfter'], a['gambitLast'])


def item_table(table, patch):
    i = patch['item']
    return copy_row(table, items.layout, i['id'], i['copy'], i['unused'], i['bytes'])


def shop_table(table, patch, digest):
    s = patch['stock']
    return story_stock(table, {'file': patch['file'], 'section': s['section'], 'shops': s['shops'],
                               'sourceSectionSha256': digest(table), 'resultSectionSha256': s['resultSectionSha256']})
