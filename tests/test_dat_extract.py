import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
import dat_extract  # noqa: E402


class DecryptCvTest(unittest.TestCase):
    def test_roundtrip(self):
        text = "Label:Start\nSleep:60;\n".encode("cp932")
        self.assertEqual(dat_extract.decrypt_cv(dat_extract.decrypt_cv(text)), text)

    def test_first_bytes_use_documented_key(self):
        # clave 0x8b, luego +0x71, y la suma crece 0x95 por byte
        self.assertEqual(dat_extract.decrypt_cv(b"\x00\x00\x00"), bytes([0x8B, 0xFC, 0x02]))


@unittest.skipUnless((ROOT / "original/th123b.dat").exists(), "falta original/th123b.dat")
class ExtractTest(unittest.TestCase):
    def test_small_dat(self):
        with tempfile.TemporaryDirectory() as tmp:
            rows = dat_extract.extract(ROOT / "original/th123b.dat", Path(tmp))
            self.assertTrue(rows)
            self.assertTrue(all((Path(tmp) / "th123b" / r["path"].replace("\\", "/")).exists() for r in rows))


if __name__ == "__main__":
    unittest.main()
