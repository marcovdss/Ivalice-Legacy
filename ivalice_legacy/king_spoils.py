"""King spoils: 80 loot items and the Bazaar recipes that turn a region's spoils into gear."""
# Loot is content ID 0x2000 + row (battle pack section 32); recipes are section 57. Names: section 61 sub-tables 11 and 9.
import hashlib
import json
from pathlib import Path
import struct

from .gambits import encode

BIN = 'ps2data/image/ff12/test_battle/us/binaryfile/'
PACK = BIN + 'battle_pack.bin'
LOOT_HELP, BAZAAR_HELP = BIN + 'listhelp_eventitem.bin', BIN + 'menu00.bin'
BAZAAR_NAMES, LOOT_NAMES = 9, 11
LOOT_BASE, FIRST_ROW, KINGS, RECIPES = 0x2000, 0x118, 80, 27
LOOT_ICON = 0x49
LINE = 84
RECIPE = struct.Struct('<HH6HIH6HH')
PLURAL_S = b'\x09' + encode('s')          # 0x09 repeats the singular
PLURALS = {'Tooth': 'Teeth'}


def require(value, message):
    if not value:
        raise ValueError(message)


def sha(raw):
    return hashlib.sha256(raw).hexdigest()


def check(patch):
    spoils, recipes = patch['spoils'], patch['recipes']
    require(patch.get('schemaVersion') == 1, 'Unsupported King spoils recipe')
    require([s['row'] for s in spoils] == list(range(FIRST_ROW, FIRST_ROW + KINGS)), 'Spoil rows must be consecutive')
    require(len({s['king'] for s in spoils}) == KINGS, 'Expected one spoil per King')
    require(len(recipes) == RECIPES and len({r['row'] for r in recipes}) == RECIPES, 'Expected 27 Bazaar recipes')
    require(sorted(k for r in recipes for k in r['kings']) == sorted(s['king'] for s in spoils),
            'Every spoil belongs to exactly one recipe')
    names = [x['name'].lower() for x in spoils + recipes]
    require(len(set(names)) == len(names), 'Repeated name')
    pieces = [p for r in recipes for p, _ in r['pieces']]
    require(len(set(pieces)) == len(pieces) and all(0x1000 <= p < 0x11A4 for p in pieces), 'Invalid or repeated piece')
    for s in spoils:
        require(0 < s['price'] < 0x10000, f"Invalid price: {s['name']}")
        lines = s['help'].split('\n')
        require(len(lines) == 2 and all(0 < len(x) <= LINE for x in lines), f"Help does not fit: {s['name']}")
    for r in recipes:
        require(1 <= len(r['pieces']) <= 3 and 1 <= len(r['kings']) <= 3, f"Invalid recipe: {r['name']}")
        require(len(description(r)) <= LINE, f"Description does not fit: {r['name']}")
    return spoils, recipes


def description(recipe):
    *rest, last = recipe['kings']
    return 'Made from the spoils of ' + (', '.join(rest) + ' and ' if rest else '') + last + '.'


def table(raw, size):
    require(raw[:4] == b'st2e', 'Expected ST2E table')
    count, stride, start = struct.unpack_from('<III', raw, 4)
    require(stride == size and start + count * stride <= len(raw), 'Unexpected ST2E layout')
    return count, start


def loot(raw, spoils):
    count, start = table(raw, 10)
    out = bytearray(raw)
    for s in spoils:
        row = s['row']
        at = start + 10 * row
        require(row < count and struct.unpack_from('<HBBHH', raw, at + 2) == (0x36B0 + row, 0, 0, 0x5800 + row, row),
                f'Loot row {row} is already in use')
        struct.pack_into('<HHB', out, at, s['price'], 0x36B0 + row, LOOT_ICON)
    return bytes(out)


def bazaar(raw, spoils, recipes):
    count, start = table(raw, RECIPE.size)
    rows = {s['king']: LOOT_BASE + s['row'] for s in spoils}
    out = bytearray(raw)

    def slots(pairs):
        return [v for pair in (pairs + [[0, 0]] * 3)[:3] for v in pair]
    for r in recipes:
        at = start + RECIPE.size * r['row']
        require(r['row'] < count, 'Invalid recipe row')
        old = RECIPE.unpack_from(raw, at)
        require(old[:2] == (0x4800 + r['row'], 22000 + r['row']), f"Unexpected text links in recipe {r['row']}")
        RECIPE.pack_into(out, at, *old[:2], *slots(r['pieces']), r['gil'], r['flags'],
                         *slots([[rows[k], 1] for k in r['kings']]), old[16])
    return bytes(out)


def subtable(section61, index):
    count = struct.unpack_from('<I', section61)[0]
    bounds = struct.unpack_from(f'<{count + 1}I', section61, 4)
    return section61[bounds[index]:bounds[index + 1]]


def entries(raw):
    count = struct.unpack_from('<I', raw)[0]
    slots = struct.unpack_from(f'<{count + 1}I', raw, 4)
    require(slots[0] == 8 + 4 * count and slots[-1] == len(raw), 'Unexpected word table')
    return [raw[a:b] for a, b in zip(slots, slots[1:])]


def rename(raw, names):
    """Rebuild a word sub-table; names is {index: (name, plural, article)} in game text."""
    rows = entries(raw)
    for i, parts in names.items():
        body = b'\0\0' + b''.join(p + b'\0' for p in parts)
        rows[i] = body + bytes(-len(body) % 4)
    at, slots = 8 + 4 * len(rows), []
    for row in rows:
        slots.append(at)
        at += len(row)
    return struct.pack(f'<{len(rows) + 2}I', len(rows), *slots, at) + b''.join(rows)


def plural(name):
    head, last = name[:len(name) - len(name.split()[-1])], name.split()[-1]
    if last in PLURALS:
        return encode(head + PLURALS[last])
    if last == 'Steel':
        return encode('pieces of ') + b'\x09'
    if last.endswith('y') and last[-2] not in 'aeiou':
        return encode(name[:-1] + 'ies')
    if last.endswith(('s', 'x', 'sh', 'ch')):
        return encode(name + 'es')
    return PLURAL_S


def article(name):
    return encode('an ' if name[0].lower() in 'aeiou' else 'a ')


def set_help(raw, texts):
    """Append the new strings and repoint only their records: unused records share one string."""
    require(raw[:4] == b'st2e', 'Expected ST2E help')
    count, stride, _, _, text = struct.unpack_from('<5I', raw, 4)
    require(stride == 4 and struct.unpack_from('<II', raw, text) == (1, 12), 'Unexpected help layout')
    sub = text + 12
    offsets = list(struct.unpack_from(f'<{count + 1}I', raw, sub + 4))
    require(struct.unpack_from('<I', raw, sub)[0] == count and not any(raw[sub + offsets[-1]:]), 'Unexpected help records')
    out = bytearray(raw[:sub + offsets[-1]])
    for i, value in texts.items():
        offsets[i] = len(out) - sub
        out += encode(value) + b'\0'
    offsets[-1] = len(out) - sub
    struct.pack_into(f'<{count + 1}I', out, sub + 4, *offsets)
    struct.pack_into('<I', out, text + 8, 12 + offsets[-1])
    return bytes(out) + bytes(-len(out) % 4)


def build_files(read, pack_section, patch):
    """{deploy path: bytes} for the six King reward resources, all read from the pinned archive."""
    spoils, recipes = check(patch)
    pack = read(PACK)
    source = {'loot': pack_section(pack, 32), 'bazaar': pack_section(pack, 57), 'wordTable': pack_section(pack, 61),
              'lootHelp': read(LOOT_HELP), 'bazaarHelp': read(BAZAAR_HELP)}
    for name, raw in source.items():
        require(sha(raw) == patch['sourceSha256'][name], f'{name} source hash mismatch')
    words = source['wordTable']
    result = {
        'loot': loot(source['loot'], spoils),
        'bazaar': bazaar(source['bazaar'], spoils, recipes),
        'bazaarNames': rename(subtable(words, BAZAAR_NAMES), {r['row']: (encode(r['name']), b'', b'') for r in recipes}),
        'lootNames': rename(subtable(words, LOOT_NAMES),
                            {s['row']: (encode(s['name']), plural(s['name']), article(s['name'])) for s in spoils}),
        'lootHelp': set_help(source['lootHelp'], {s['row']: s['help'] for s in spoils}),
        'bazaarHelp': set_help(source['bazaarHelp'], {r['row']: description(r) for r in sorted(recipes, key=lambda r: r['row'])}),
    }
    for name, raw in result.items():
        require(sha(raw) == patch['resultSha256'][name], f'{name} result hash mismatch')
    deploy = 'mods/deploy/ff12data/'
    paths = {'loot': PACK + '.dir/section_032.bin', 'bazaar': PACK + '.dir/section_057.bin',
             'bazaarNames': PACK + '.dir/section_061.bin.dir/section_009.bin',
             'lootNames': PACK + '.dir/section_061.bin.dir/section_011.bin',
             'lootHelp': LOOT_HELP, 'bazaarHelp': BAZAAR_HELP}
    return {deploy + paths[name]: raw for name, raw in result.items()}


def build(game):
    from .formats import battle_pack_section
    from .vbf import VBF
    patch = json.loads((Path(__file__).resolve().parents[1]/'patches/king_spoils.json').read_text(encoding='utf-8'))
    return build_files(VBF(Path(game)/'FFXII_TZA.vbf').read, battle_pack_section, patch)
