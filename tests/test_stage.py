"""The committed page has to be the one its parts make."""

import json
import runpy
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


class StageTests(unittest.TestCase):
    def test_the_committed_page_is_current(self):
        page = runpy.run_path(str(ROOT / "stage/build.py"))["page"]()
        committed = (ROOT / "stage/index.html").read_text(encoding="utf-8")
        self.assertEqual(page, committed)

    def test_every_piece_has_a_picture_and_a_place(self):
        show = json.loads((ROOT / "stage/show.json").read_text(encoding="utf-8"))
        used = {place["kind"] for place in show["street"]}
        self.assertEqual(used, set(range(len(show["kinds"]))))
        for kind in show["kinds"]:
            self.assertTrue((ROOT / "stage/props" / f"{kind['name']}.webp").is_file())


if __name__ == "__main__":
    unittest.main()
