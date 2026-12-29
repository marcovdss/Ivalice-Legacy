"""Class skill help: twelve new lines at the end of the battle menu's and the party menu's action help."""
import json
from pathlib import Path
import re
import struct

from .gambits import encode

BIN = 'ps2data/image/ff12/test_battle/us/binaryfile/'
BATTLE_HELP, MENU_HELP = BIN + 'help_action.bin', BIN + 'listhelp_action.bin'
BATTLE_LINE, MENU_LINE, CAROUSEL = 84, 64, 128
ICONS = {name: 0x8A + i for i, name in enumerate(('fire', 'lightning', 'ice', 'earth', 'water', 'wind', 'holy', 'dark'))}


def require(value, message):
    if not value:
        raise ValueError(message)


def icon(element):
    return bytes((0x0F, 0x3C, 0xC1, 0xFE, 0x0F, 0x3F, 0x81, ICONS[element], 0x0F, 0x3C, 0x81, 0x80))


def check(patch):
    skills = patch['skills']
    require(patch.get('schemaVersion') == 1 and len(skills) == 12, 'Expected one skill per job')
    for s in skills:
        require(s['battle'].count('{%s}' % s['element']) == 1 and s['battle'].count('{') == 1, f"One icon expected: {s['name']}")
        shown = re.sub(r'\{\w+\}', '*', s['battle'])
        require(len(shown) <= BATTLE_LINE and '\n' not in shown, f"Battle help does not fit: {s['name']}")
        lines = s['menu'].split('\n')
        require(len(lines) == 2 and all(0 < len(x) <= MENU_LINE for x in lines), f"Menu help does not fit: {s['name']}")
        require(len(s['menu']) <= CAROUSEL, f"Menu help does not fit the co-op menu: {s['name']}")
    return skills


def text(value):
    parts = re.split(r'\{(\w+)\}', value)
    return b''.join(icon(p) if i % 2 else encode(p) if p else b'' for i, p in enumerate(parts))


def append(raw, first, texts):
    """The help table with `texts` added after its last record, which must be number first - 1."""
    require(raw[:4] == b'st2e', 'Expected ST2E help')
    count, stride, start, _, body = struct.unpack_from('<5I', raw, 4)
    require((stride, start) == (4, 32) and body == start + 4 * count, 'Unexpected help layout')
    require(count == first, f'Expected {first} help records, found {count}')
    ids = struct.unpack_from(f'<{count}I', raw, start)
    require(struct.unpack_from('<II', raw, body) == (1, 12), 'Unexpected help layout')
    sub = body + 12
    offsets = struct.unpack_from(f'<{count + 1}I', raw, sub + 4)
    require(struct.unpack_from('<I', raw, sub)[0] == count and offsets[0] == 8 + 4 * count, 'Unexpected help records')
    grow = 4 * len(texts)
    strings = bytearray(raw[sub + offsets[0]:sub + offsets[-1]])
    at = [o + grow for o in offsets[:-1]]
    for t in texts:
        at.append(8 + 4 * count + grow + len(strings))
        strings += t + b'\0'
    end = 8 + 4 * count + grow + len(strings)
    total = count + len(texts)
    out = bytearray(raw[:start])
    struct.pack_into('<I', out, 4, total)
    struct.pack_into('<I', out, 20, body + grow)
    out += struct.pack(f'<{total}I', *ids, *range(ids[-1] + 1, ids[-1] + 1 + len(texts)))
    out += struct.pack('<3I', 1, 12, 12 + end) + struct.pack(f'<{total + 2}I', total, *at, end) + strings
    return bytes(out) + bytes(-len(out) % 4)


def build_files(battle, menu, patch):
    """{deploy path: bytes} of both help tables, from the kit's current ones."""
    skills = check(patch)
    return {
        'mods/deploy/ff12data/' + BATTLE_HELP: append(battle, patch['firstBattle'], [text(s['battle']) for s in skills]),
        'mods/deploy/ff12data/' + MENU_HELP: append(menu, patch['firstMenu'], [encode(s['menu']) for s in skills]),
    }


def recipe():
    return json.loads((Path(__file__).resolve().parents[1]/'patches/class_skill_text.json').read_text(encoding='utf-8'))
