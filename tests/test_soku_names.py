import sys
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
import soku_names  # noqa: E402

SOKU = ROOT / "artifacts/ref/SokuLib/src"


@unittest.skipUnless(SOKU.is_dir(), "falta artifacts/ref/SokuLib (git clone de SokuDev/SokuLib)")
class SokuNamesTest(unittest.TestCase):
    def test_known_player_functions(self):
        names = soku_names.scan(SOKU)
        self.assertEqual(names[0x4877C0][0], "Player::updateAirMovement")
        self.assertEqual(names[0x489610][0], "Player::getMoveLock")
        self.assertTrue(all(0x401000 <= a < 0x8A0000 for a in names))


if __name__ == "__main__":
    unittest.main()
