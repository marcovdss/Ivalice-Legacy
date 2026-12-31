"""Class skill names, their help in the battle and party menus, the licence wording, and the texts of new items."""
import json
from pathlib import Path
import re
import struct

from .formats import battle_pack_section
from .gambits import encode

DEPLOY = 'mods/deploy/ff12data/'
BIN = 'ps2data/image/ff12/test_battle/us/binaryfile/'
BATTLE_HELP, MENU_HELP = BIN + 'help_action.bin', BIN + 'listhelp_action.bin'
WORDS = BIN + 'battle_pack.bin.dir/section_061.bin.dir/section_%03d.bin'
ACTION_NAMES, LICENSE_NAMES, LICENSE_GROUPS = WORDS % 0, WORDS % 3, WORDS % 4
LICENSE_HELP, MENU_TITLES, MENU_MESSAGES = BIN + 'listhelp_license.bin', BIN + 'menu_expansion.bin', BIN + 'menu_message.bin'
BATTLE_LINE, MENU_LINE, CAROUSEL, NAME = 84, 64, 128, 20
ICONS = {name: 0x8A + i for i, name in enumerate(('fire', 'lightning', 'ice', 'earth', 'water', 'wind', 'holy', 'dark'))}


def require(value, message):
    if not value:
        raise ValueError(message)


def icon(element):
    return bytes((0x0F, 0x3C, 0xC1, 0xFE, 0x0F, 0x3F, 0x81, ICONS[element], 0x0F, 0x3C, 0x81, 0x80))


def check(patch):
    require(patch.get('schemaVersion') == 2 and len(patch['skills']) == 12, 'Expected one skill per job')
    require(len(patch['pairs']) == 66, 'Expected one skill per pair of jobs')
    skills = patch['skills'] + patch['pairs']
    require(len({s['name'] for s in skills}) == len(skills), 'Two skills share a name')
    for s in skills:
        require(len(s['name']) <= NAME, f"Name does not fit: {s['name']}")
        require(s['battle'].count('{%s}' % s['element']) == 1 and s['battle'].count('{') == 1, f"One icon expected: {s['name']}")
        shown = re.sub(r'\{\w+\}', '*', s['battle'])
        require(len(shown) <= BATTLE_LINE and '\n' not in shown, f"Battle help does not fit: {s['name']}")
        lines = s['menu'].split('\n')
        require(len(lines) == 2 and all(0 < len(x) <= MENU_LINE for x in lines), f"Menu help does not fit: {s['name']}")
        require(len(s['menu']) <= CAROUSEL, f"Menu help does not fit the co-op menu: {s['name']}")
    for line in patch['espers']['lines']:
        require(len(re.sub(r'\{\w+\}', '*', line)) <= BATTLE_LINE and '\n' not in line, f"Battle help does not fit: {line}")
    for i in patch['items']:
        require(len(i['name']) == len(i['like']), f"Name must be as long as that of the row it copies: {i['name']}")
        require(len(re.sub(r'\{\w+\}', '*', i['battle'])) <= BATTLE_LINE and '\n' not in i['battle'], f"Battle help does not fit: {i['name']}")
        require(0 < len(i['menu']) <= MENU_LINE and '\n' not in i['menu'], f"Menu help does not fit: {i['name']}")
    return skills


def text(value):
    parts = re.split(r'\{(\w+)\}', value)
    return b''.join(icon(p) if i % 2 else encode(p) if p else b'' for i, p in enumerate(parts))


def append(raw, first, texts, rows=None):
    """The help table with `texts` added after its last record, which must be number first - 1.
    `rows` = {row: (help number, new text)} of lines that change."""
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
    for row, (number, t) in (rows or {}).items():
        require(ids[row] == number, f'Help row {row} is not the expected one')
        require(offsets[:-1].count(offsets[row]) == 1 or not raw[sub + offsets[row]], f'Help row {row} shares its line')
        at[row] = 8 + 4 * count + grow + len(strings)
        strings += t + b'\0'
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


def word_entries(table):
    """The entries of a word table: a count, one offset each, the end offset, then the entries."""
    count = struct.unpack_from('<I', table)[0]
    slots = struct.unpack_from(f'<{count + 1}I', table, 4)
    require(slots[0] == 4 + 4 * (count + 1) and slots[-1] == len(table) and list(slots) == sorted(slots), 'Unexpected word table')
    return [table[a:b] for a, b in zip(slots, slots[1:])]


def word_table(entries):
    at = [4 + 4 * (len(entries) + 1)]
    for e in entries:
        at.append(at[-1] + len(e))
    return struct.pack(f'<{len(at) + 1}I', len(entries), *at) + b''.join(entries)


def word(name):
    raw = b'\0\0' + encode(name) + bytes(4)
    return raw + bytes(-len(raw) % 4)


def reword(raw, words):
    for old, new in words:
        raw = raw.replace(encode(old), encode(new))
    return raw


def reword_names(table, words):
    """A word table where an entry that is exactly an old word becomes the new one."""
    names = {word(old): word(new) for old, new in words}
    entries = word_entries(table)
    require(any(e in names for e in entries), 'No entry carries the old word')
    return word_table([names.get(e, e) for e in entries])


def add_names(table, first, names):
    entries = word_entries(table)
    require(len(entries) == first, f'Expected {first} action names, found {len(entries)}')
    return word_table(entries + [word(n) for n in names])


def name_items(table, items):
    """Unused rows get the name of an item, with the plural and article of the row it copies."""
    entries = word_entries(table)
    for i in items:
        require(encode('Reserve') in entries[i['row']] and encode(i['like']) in entries[i['copy']], f"Name rows of {i['name']} differ")
        entries[i['row']] = entries[i['copy']].replace(encode(i['like']), encode(i['name']))
    return word_table(entries)


def reword_lines(raw, words, whole=None):
    """An ST2E text table with the words changed in every line; `whole` replaces the one line of several rows."""
    require(raw[:4] == b'st2e', 'Expected ST2E text')
    count, stride, start, _, body = struct.unpack_from('<5I', raw, 4)
    require((stride, start) == (4, 32) and body == start + 4 * count, 'Unexpected text layout')
    require(struct.unpack_from('<II', raw, body) == (1, 12), 'Unexpected text layout')
    sub = body + 12
    offsets = struct.unpack_from(f'<{count + 1}I', raw, sub + 4)
    require(struct.unpack_from('<I', raw, sub)[0] == count and offsets[0] == 8 + 4 * count, 'Unexpected text records')
    lines, at, changed = bytearray(), {}, 0
    bounds = sorted(set(offsets))
    require(bounds[-1] == offsets[-1], 'Unexpected text records')
    for o, following in zip(bounds, bounds[1:]):
        # A record can be "ex00" plus UTF-16 text, which has zero bytes inside.
        record = raw[sub + o:sub + following]
        require(not any(old.encode('utf-16-le') in record for old, _ in words), 'The old word is in a wide text')
        new = reword(record, words)
        if new != record:
            changed += 1
            require(record.index(b'\0') == len(record) - 1, 'A line with the old word has bytes after its end')
            new = encode(whole) + b'\0' if whole and record.count(b'\x02') else new
        at[o] = 8 + 4 * count + len(lines)
        lines += new
    require(changed, 'No line carries the old word')
    end = 8 + 4 * count + len(lines)
    out = raw[:body] + struct.pack('<3I', 1, 12, 12 + end) + struct.pack(f'<{count + 2}I', count, *(at[o] for o in offsets[:-1]), end)
    out += lines
    return bytes(out) + bytes(-len(out) % 4)


def build_files(files, patch):
    """{deploy path: bytes} of the changed tables. `files` maps the same archive paths to the current ones."""
    skills, words, own = check(patch), patch['words'], patch['espers']
    lines = {own['firstRow'] + i: (own['firstId'] + i, text(line)) for i, line in enumerate(own['lines'])}
    lines.update({i['row']: (i['battleId'], text(i['battle'])) for i in patch['items']})
    menu = {i['menuRow']: (i['menuId'], encode(i['menu'])) for i in patch['items']}
    out = {
        BATTLE_HELP: append(files[BATTLE_HELP], patch['firstBattle'], [text(s['battle']) for s in skills], lines),
        MENU_HELP: append(files[MENU_HELP], patch['firstMenu'], [encode(s['menu']) for s in skills], menu),
        ACTION_NAMES: add_names(name_items(reword_names(files[ACTION_NAMES], words), patch['items']), patch['firstName'], [s['name'] for s in skills]),
        LICENSE_NAMES: reword_names(files[LICENSE_NAMES], words),
        LICENSE_GROUPS: reword_names(files[LICENSE_GROUPS], words),
        LICENSE_HELP: reword_lines(files[LICENSE_HELP], words, patch['license']),
        MENU_TITLES: reword_lines(files[MENU_TITLES], words),
        MENU_MESSAGES: reword_lines(files[MENU_MESSAGES], words),
    }
    return {DEPLOY + path: raw for path, raw in out.items()}


def sources(vbf, deployed=None):
    """The tables build_files needs: the kit's own where it ships them, else the game's. `deployed`: {deploy path: bytes}."""
    deployed, out = deployed or {}, {}
    section = None
    for path in (BATTLE_HELP, MENU_HELP, ACTION_NAMES, LICENSE_NAMES, LICENSE_GROUPS, LICENSE_HELP, MENU_TITLES, MENU_MESSAGES):
        if DEPLOY + path in deployed:
            out[path] = deployed[DEPLOY + path]
        elif '.dir/' in path:
            if section is None:
                section = battle_pack_section(vbf.read(BIN + 'battle_pack.bin'), 61)
            index = int(path[-7:-4])
            bounds = [*struct.unpack_from(f'<{struct.unpack_from("<I", section)[0]}I', section, 4), len(section)]
            out[path] = section[bounds[index]:bounds[index + 1]]
        else:
            out[path] = vbf.read(path)
    return out


def recipe():
    return json.loads((Path(__file__).resolve().parents[1]/'patches/class_skill_text.json').read_text(encoding='utf-8'))
