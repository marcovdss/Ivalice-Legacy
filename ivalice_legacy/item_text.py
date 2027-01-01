"""Item and action descriptions, written from the battle tables the mod ships."""
# Markup of a description, expanded by item_text.lua: <Label>value, [icon], '|' between parts, '\n' between lines.
import re
import struct

from . import actions as action_table, equipment as gear
from .gambits import GLYPHS

LINE, NOTE = 80, 90
TYPES = {20: 'Standard', 21: 'Fast', 22: 'Magick', 23: 'Striking', 24: 'Magick Resist', 25: 'Fast', 26: 'Standard',
         27: 'Piercing', 29: 'Hand', 64: 'Standard', 104: 'Magick'}  # by damage formula
WEAPONS = ['Unarmed', 'Sword', 'Greatsword', 'Katana', 'Ninja Sword', 'Spear', 'Pole', 'Bow', 'Crossbow', 'Gun', 'Axe',
           'Hammer', 'Dagger', 'Rod', 'Staff', 'Mace', 'Measure', 'Hand Bomb']
AMMO = {23: 'Arrow', 24: 'Bolt', 25: 'Shot', 26: 'Bomb'}
ARMOR = {19: 'Light', 20: 'Mystic', 21: 'Heavy', 22: 'Light', 23: 'Mystic', 24: 'Heavy'}  # by menu icon
WORN = {25: 'Ring', 26: 'Bracelet', 27: 'Glove', 28: 'Collar', 29: 'Pendant', 30: 'Belt', 31: 'Boot', 32: 'Crown'}
KINDS = {1: 'White Magick', 2: 'Black Magick', 3: 'Time Magick', 4: 'Green Magick', 5: 'Arcane Magick', 7: 'Technick',
         8: 'Item'}  # by the action row's charge aura
TAKES = {1, 6, 34, 36, 54}  # formulas that remove the row's statuses
GOOD = {'Protect', 'Shell', 'Haste', 'Bravery', 'Faith', 'Reflect', 'Invisible', 'Regen', 'Float', 'Bubble', 'Libra',
        'Reverse', 'Lure'}
NO_AUGMENT = 255
ORDER = ['Attack Power', 'Charge Time', 'Combo/Critical Chance%', 'Defense', 'Evade%', 'Knockback Chance%', 'Magick Evade%',
         'Magick Power', 'Magick Resist', 'Max HP', 'Max MP', 'Hit Rate%', 'Range', 'Speed', 'Strength', 'Vitality']
AUGMENTS = {0: 'Stability', 1: 'Safety', 4: 'Evasion Boost', 6: 'Counter', 7: 'Counter Boost', 12: 'Lobbying', 13: 'Combo Boost',
            14: 'Item Boost', 15: 'Medicine Reverse', 16: 'Weatherproof', 17: 'Thievery', 18: 'Saboteur', 25: 'Treasure Hunter',
            27: 'Double EXP', 28: 'Double LP', 29: 'Stagnation', 31: 'Piercing Magick', 32: 'Offering', 36: 'Parsimony',
            37: 'Tread Lightly', 39: 'Emptiness', 48: 'Stoneskin', 58: 'Damage Spikes'}


def require(value, message):
    if not value:
        raise ValueError(message)


def table(raw):
    require(raw[:4] == b'st2e', 'Expected an ST2E table')
    count, size, start = struct.unpack_from('<III', raw, 4)
    return [raw[start + size * i:start + size * (i + 1)] for i in range(count)]


def flags(mask, names):
    return [n for i, n in enumerate(names) if mask >> i & 1]


def width(text):
    """Visible characters of a description part; an icon counts as two."""
    return len(re.sub(r'\[\w[\w -]*\]', '##', re.sub(r'<([^>]*)>', r'\1: ', text)))


def icons(names):
    return [f'[{n}]{n}' for n in names]


def wrap(text, limit=NOTE):
    lines = ['']
    for word in text.split(' '):
        if lines[-1] and len(lines[-1]) + 1 + len(word) > limit:
            lines.append('')
        lines[-1] += (' ' if lines[-1] else '') + word
    return '\n'.join(lines)


def rows_of(parts, per_line):
    return [parts[i:i + per_line] for i in range(0, len(parts), per_line)]


def pack(lines, groups, limit=LINE):
    """Adds (label, values) groups to the last line while they fit; a group too wide for a line wraps between values."""
    used = sum(width(p) + 2 for p in lines[-1]) if lines else 0
    for label, values in groups:
        whole = width(f'<{label}>') + sum(width(v) + 1 for v in values) - 1
        if not lines or (used and used + whole > limit):
            lines.append([])
            used = 0
        text, used = f'<{label}>', used + width(f'<{label}>')
        for i, v in enumerate(values):
            if i and used + 1 + width(v) > limit:
                text, used = text + '\n' + v, width(v)
            else:
                text, used = text + (' ' if i else '') + v, used + width(v) + (1 if i else 0)
        lines[-1].append(text)
        used += 2
    return lines


def join(lines):
    return '\n'.join('|'.join(p for p in line) for line in lines if line)


def named(pairs):
    """<Label>value of every pair whose value is not zero; a label that ends in % puts the sign after the value."""
    return [f'<{k.rstrip("%")}>{v}{"%" if k.endswith("%") else ""}' for k, v in pairs if v]


def signed(row, at, fmt):
    return struct.unpack_from(fmt, row, at)[0]


def equipment_text(row, block, license_name, note):
    """One equipment row (section 13) and its attribute block."""
    category, icon, get = row[gear.CATEGORY_AT], row[gear.ICON_AT], row.__getitem__
    bonus = {k: signed(block, o, f) for k, (o, f) in
             {'Max HP': (0, '<h'), 'Max MP': (2, '<h'), 'Strength': (4, 'b'), 'Magick Power': (5, 'b'), 'Vitality': (6, 'b'),
              'Speed': (7, 'b')}.items()} if block else {}
    stats, element, hit = dict(bonus), [], []
    if category <= 17 or category in AMMO:
        stats.update({'Attack Power': get(26), 'Evade%': get(29), 'Hit Rate%': get(31)})
        element, hit = flags(get(30), gear.ELEMENTS), flags(signed(row, 32, '<I'), gear.STATUS)
    if category <= 17:
        kind, what = WEAPONS[category], TYPES.get(get(25))
        require(what, f'weapon formula {get(25)} has no name')
        stats.update({'Charge Time': get(39), 'Combo/Critical Chance%': get(28), 'Knockback Chance%': get(27), 'Range': get(24)})
    elif category in AMMO:
        kind, what = 'Ammunition', AMMO[category]
    elif category == 18:
        kind = what = 'Shield'
        stats.update({'Evade%': get(24), 'Magick Evade%': get(25)})
    else:
        kind = {19: 'Helm', 20: 'Armor'}.get(category, 'Accessory')
        what = (ARMOR if category < 21 else WORN).get(icon)
        require(what, f'icon {icon} has no name')
        stats.update({'Defense': get(24), 'Magick Resist': get(25)})
    head = (['[flying]'] if get(gear.FLAGS_AT) & gear.HITS_FLYING else []) + icons(element[:1])
    head += [f'<Category>{kind}', f'<Type>{what}'] + ([f'<License>{license_name}'] if license_name else [])
    parts = named((k, stats[k]) for k in ORDER if k in stats)
    if 19 <= category <= 22 and get(26) != NO_AUGMENT:
        parts.append(f'<Augment>{AUGMENTS[get(26)]}')
    groups = [('Hit', icons(hit))]
    if block:
        mask = lambda at: icons(flags(block[at], gear.ELEMENTS))
        groups += [('Equip', icons(flags(signed(block, 8, '<I'), gear.STATUS))),
                   ('Immune', icons(flags(signed(block, 12, '<I'), gear.STATUS))), ('Weak', mask(19)), ('Immune', mask(17)),
                   ('Half', mask(18)), ('Absorb', mask(16)), ('Amplify', mask(20))]
    rows = rows_of(parts, 4)
    if note and category <= 17 and sum(width(p) + 2 for p in rows[-1]) + len(note) <= LINE:
        rows[-1].append(note)
        note = None
    return join([head] + pack(rows, [g for g in groups if g[1]])) + ('\n' + wrap(note) if note else '')


def status_label(formula, names):
    if formula in TAKES:
        return 'Removes'
    return 'Applies' if all(n in GOOD for n in names) else 'Inflicts'


def action_text(row, license_name, note, power=None):
    """One action row (section 14). `power` is what the party casts with, where that is not the row's own."""
    get = row.__getitem__
    kind, far = KINDS[get(0x21)], get(0x36)
    head = (['[flying]'] if far & 0x10 else []) + (['[undead]'] if far & 0x20 else []) + icons(flags(get(0x13), gear.ELEMENTS)[:1])
    head += [f'<Category>{kind}'] + ([f'<License>{license_name}'] if license_name else [])
    parts = named([('Power', power or get(0x10) * max(get(0x11), 1)), ('Range', get(5)), ('MP Cost', get(0x0A)),
                   ('Accuracy Rate%', get(0x12)), ('Hit Rate%', get(0x14)), ('Charge Time', get(9)), ('AOE Range', get(6))])
    names = [n for n in flags(signed(row, 0x18, '<I'), gear.STATUS) if n != 'HP Critical']  # First Aid asks for it
    lines = [head, parts] + (pack([], [(status_label(get(8), names), icons(names))]) if names else [])
    return join(lines) + ('\n' + wrap(note) if note else '')


LETTERS = {v: k for k, v in {**GLYPHS, '!': 0x99, '?': 0x9A, '&': 0xA0, '"': 0xAD}.items()}
ICON = re.compile(rb'\x0f\x3c\xc1\xfe\x0f\x3f\x81[\x8a-\x91]\x0f\x3c\x81\x80', re.S)


def plain(raw):
    """A game string as plain text: without its element icons and on one line."""
    return re.sub(r'\s+', ' ', ''.join(LETTERS[b] for b in ICON.sub(b'', raw))).strip()


def word_names(raw):
    """Names of a word table: each entry is two zero bytes, then the name."""
    count = struct.unpack_from('<I', raw)[0]
    return [plain(raw[a + 2:raw.index(b'\0', a + 2)]) for a in struct.unpack_from(f'<{count}I', raw, 4)]


def help_lines(raw):
    """{number the action row holds at +0x2E: text} of listhelp_action.bin."""
    count, _, start, _, body = struct.unpack_from('<5I', raw, 4)
    at = struct.unpack_from(f'<{count}I', raw, body + 16)
    numbers = struct.unpack_from(f'<{count}I', raw, start)
    return {n - 90000: plain(raw[body + 12 + a:raw.index(b'\0', body + 12 + a)]) for n, a in zip(numbers, at)}


def owners(licenses, names, action_content):
    """content id -> name of the licence that opens it."""
    out = {}
    for i, row in enumerate(table(licenses)):
        kind = row[5]
        for v in struct.unpack_from('<8H', row, 8):
            if v == 0xFFFF or not (1 <= kind <= 14):
                continue
            content = v if kind <= 8 else action_content.get(v)
            if content is not None:
                out.setdefault(content, names[i])
    return out


def descriptions(equipment, acts, licenses, license_names, helps, notes, powers, last_item=486, last_action=182):
    """{content id: markup}. `notes` are our own texts; an action without one keeps the game's help line."""
    count, size, start, blocks = gear.layout(equipment)
    action_rows = [acts[o:o + s] for c, s, e in [action_table.layout(acts)] for o in range(e, e + c * s, s)]
    content = {i: struct.unpack_from('<H', r, 0x22)[0] for i, r in enumerate(action_rows)}
    who, out = owners(licenses, license_names, content), {}
    for i in range(last_item):
        row = equipment[start + i * size:start + (i + 1) * size]
        link = struct.unpack_from('<I', row, gear.LINK_AT)[0]
        at, key = blocks + link, gear.FIRST_ID + i
        block = equipment[at:at + 24] if at + 24 <= len(equipment) else b''
        free = row[gear.FLAGS_AT] & gear.LICENSE_FREE
        out[key] = equipment_text(row, block, None if free else who.get(key), notes.get(key))
    for i, row in enumerate(action_rows[:last_action]):
        key = content[i]
        if key == 0xFFFF or key in out or row[0x21] not in KINDS:
            continue
        out[key] = action_text(row, who.get(key), notes.get(key) or helps.get(struct.unpack_from('<H', row, 0x2E)[0]), powers.get(i))
    return out


def lua(texts):
    quote = lambda t: '"' + t.replace('\\', '\\\\').replace('"', '\\"').replace('\n', '\\n') + '"'
    return 'return {\n' + ''.join(f'[{k}]={quote(v)},\n' for k, v in sorted(texts.items())) + '}\n'


def party_powers(script):
    """{action: power} of the spells that magicks.lua changes for the party."""
    return {int(a): int(p) for a, p in re.findall(r"^  \[(\d+)\] = \{'[^']+', \d+, (\d+), ", script, re.M)}


def build(read, notes, powers):
    """Source of item_texts.lua. `read` gives a file below binaryfile/; `notes` are {content id as text: sentence}."""
    section = lambda number: read(f'battle_pack.bin.dir/section_{number:03d}.bin')
    names = word_names(read('battle_pack.bin.dir/section_061.bin.dir/section_003.bin'))
    return lua(descriptions(section(13), section(14), section(12), names, help_lines(read('listhelp_action.bin')),
                            {int(key): text for key, text in notes.items()}, powers))
