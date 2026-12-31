import os
import struct
import unittest
from pathlib import Path

from ivalice_legacy import actions, class_skill_text, earth_fang as G, items
from ivalice_legacy.formats import battle_pack_section, shop_table

PATCH = G.recipe()
ACTION, ITEM = PATCH['action'], PATCH['item']
FANG = '0510000000640600250000008c47008019003202' + '0a0000000020' + '0000040e030c0a081300ad000000000000002060' + '7b27000000006500100007' + '05ff00'


def st2e(rows, header=32):
    size = len(rows[0])
    return b'st2e' + struct.pack('<IHHI', len(rows), size, 0, header) + bytes(header - 16) + b''.join(rows)


def action_rows():
    """Two full item pages, a third that ends in a technick page with seven rows, and the unused row."""
    rows = [bytearray(60) for _ in range(actions.ACTION_COUNT)]
    for r in rows:
        r[G.PAGE], r[G.KIND] = G.NO_PAGE, 0
    rows[101][:] = bytes.fromhex(FANG)
    listed = [i for i in range(82, 111)] + [i for i in range(124, 146)]
    listed.remove(101)
    listed.insert(17 + 5, 101)
    for n, i in enumerate(listed):
        rows[i][G.PAGE], rows[i][G.ORDER], rows[i][G.KIND] = 6 + n // 17, n % 17, 3
    for n in range(7):
        rows[160 + n][G.PAGE], rows[160 + n][G.ORDER], rows[160 + n][G.KIND] = 10, n, 2
    rows[ACTION['id']][:] = bytes.fromhex(ACTION['unused'])
    return [bytes(r) for r in rows], listed


def order(rows):
    return [i for _, i in sorted(((r[G.PAGE], r[G.ORDER]), i) for i, r in enumerate(rows) if r[G.PAGE] != G.NO_PAGE)]


def rows_of(table, layout):
    count, size, entry = layout(table)
    return [table[entry + i * size:entry + (i + 1) * size] for i in range(count)]


class EarthFangTest(unittest.TestCase):
    def test_the_action_is_a_fang_with_earth_and_immobilize(self):
        rows, _ = action_rows()
        fang = rows_of(G.action_table(st2e(rows), PATCH), actions.layout)[ACTION['id']]
        self.assertEqual((fang[G.KIND], struct.unpack_from('<H', fang, 0x22)[0]), (3, ITEM['id']))
        self.assertEqual((fang[8], fang[16], fang[19], fang[20]), (37, 25, 8, 10))
        self.assertEqual(struct.unpack_from('<I', fang, 24)[0], actions.status_mask(['Immobilize']))
        self.assertEqual((fang[5], fang[6], fang[12:16]), (rows[101][5], rows[101][6], rows[101][12:16]))

    def test_it_stands_behind_the_lightning_fang_and_nobody_leaves_the_list(self):
        rows, listed = action_rows()
        new = rows_of(G.action_table(st2e(rows), PATCH), actions.layout)
        at = listed.index(101) + 1
        self.assertEqual(order(new), listed[:at] + [ACTION['id']] + listed[at:-1] + list(range(160, 167)) + [listed[-1]])
        self.assertEqual(len({(r[G.PAGE], r[G.ORDER]) for r in new if r[G.PAGE] != G.NO_PAGE}), len(order(new)))
        for i, (a, b) in enumerate(zip(rows, new)):
            if i != ACTION['id']:
                self.assertEqual(a[:G.PAGE] + a[G.ORDER + 1:], b[:G.PAGE] + b[G.ORDER + 1:])

    def test_a_row_in_use_is_refused(self):
        rows, _ = action_rows()
        rows[ACTION['id']] = rows[101]
        with self.assertRaises(ValueError):
            G.action_table(st2e(rows), PATCH)

    def test_the_item_sorts_with_the_fangs_and_costs_the_same(self):
        rows = [bytes(12)] * items.ITEM_COUNT
        rows[19], rows[ITEM['id']] = bytes.fromhex('16000000290000656500c800'), bytes.fromhex(ITEM['unused'])
        new = rows_of(G.item_table(st2e(rows), PATCH), items.layout)
        self.assertEqual(new[ITEM['id']].hex(), '160000002900006f6f00c800')
        self.assertEqual([i for i in range(64) if new[i] != rows[i]], [ITEM['id']])

    def test_name_help_and_rows_belong_together(self):
        text = next(i for i in class_skill_text.recipe()['items'] if i['name'] == PATCH['name'])
        fang = bytearray(bytes.fromhex(FANG))
        for offset, before, after in ACTION['bytes']:
            self.assertEqual(fang[offset], before)
            fang[offset] = after
        self.assertEqual(struct.unpack_from('<H', fang, 0)[0] - 4000, text['row'])
        self.assertEqual(struct.unpack_from('<H', fang, 0x2E)[0] - 10000, text['menuRow'])
        self.assertEqual(fang[0x34], text['row'])

    @unittest.skipUnless(os.environ.get('IVALICE_LEGACY_GAME'), 'set IVALICE_LEGACY_GAME')
    def test_the_game_s_own_rows_are_free(self):
        from ivalice_legacy.vbf import VBF
        pack = VBF(Path(os.environ['IVALICE_LEGACY_GAME'])/'FFXII_TZA.vbf').read(PATCH['file'])
        table = battle_pack_section(pack, 18)
        self.assertEqual(rows_of(table, items.layout)[ITEM['id']].hex(), ITEM['unused'])
        self.assertEqual(rows_of(battle_pack_section(pack, 14), actions.layout)[ACTION['id']].hex(), ACTION['unused'])
        self.assertFalse(any(ITEM['id'] in r['items'] for s in shop_table(battle_pack_section(pack, 39)) for r in s['rows']))


if __name__ == '__main__':
    unittest.main()
