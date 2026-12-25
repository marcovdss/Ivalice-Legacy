from __future__ import annotations

import json
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import test_coop_store_blank_seat as BS  # noqa: E402

SEAT = {'character': 'BASCH'}


@unittest.skipIf(BS.LuaRuntime is None, 'lupa is not installed')
class HandEditedSeatsTest(unittest.TestCase):
    store = BS.BlankSeatTest.store

    def session(self, root, **doc):
        file = root / BS.PATH
        file.parent.mkdir(parents=True, exist_ok=True)
        file.write_text(json.dumps(doc))
        lua, s = self.store(root)
        s.load()
        return file, s

    def test_a_seats_field_that_is_no_list_still_loads_and_saves(self):
        for schema in (1, 2):
            for seats in (4, 0, -1, 99, 2.5, True, 'four', {'a': 1}, [], [4, 4], [SEAT, 7, None]):
                with self.subTest(schema=schema, seats=seats), tempfile.TemporaryDirectory() as tmp:
                    file, s = self.session(Path(tmp), schema=schema, seats=seats, extra='kept')
                    ok = s.save()
                    self.assertTrue(ok if not isinstance(ok, tuple) else ok[0], ok)
                    saved = json.loads(file.read_text())
                    self.assertEqual(len(saved['seats']), 4)
                    self.assertTrue(all(isinstance(x, dict) and 'character' in x for x in saved['seats']))
                    self.assertEqual(saved['extra'], 'kept')

    def test_too_many_seats_load_as_four(self):
        with tempfile.TemporaryDirectory() as tmp:
            file, s = self.session(Path(tmp), schema=2, seats=[SEAT] * 9)
            self.assertEqual(len(BS.to_py(s.state.seats)), 4)
            ok = s.save()
            self.assertTrue(ok if not isinstance(ok, tuple) else ok[0], ok)
            _, again = self.store(Path(tmp))
            again.load()
            self.assertEqual(len(BS.to_py(again.state.seats)), 4)


if __name__ == '__main__':
    unittest.main()
