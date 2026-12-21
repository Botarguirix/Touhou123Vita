"""Pruebas del análisis del parche inglés th123e (se saltan si faltan los archivos del usuario)."""
import sys
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
DAT = ROOT / "artifacts/th123e/th123e.dat"
DLL = ROOT / "artifacts/th123e/th123e.dll"
EXE = ROOT / "original/th123.exe"
DEPS = ROOT / "local/python-deps"


@unittest.skipUnless(DAT.exists(), "falta artifacts/th123e/th123e.dat")
class Th123eDat(unittest.TestCase):
    def test_index(self):
        import th123e_dat
        entries = th123e_dat.read_index(DAT)
        s = th123e_dat.summary(entries)
        self.assertEqual(s["entries"], 429)
        self.assertEqual(s["game_resources"], 426)   # lo que sirve recomp/host/th123e.c
        self.assertEqual(s["by_kind"]["ttf"]["count"], 3)
        self.assertEqual([e["name"] for e in entries], sorted(e["name"] for e in entries))


@unittest.skipUnless(DLL.exists() and EXE.exists() and DEPS.exists(),
                     "faltan th123e.dll, original/th123.exe o local/python-deps")
class Th123ePatches(unittest.TestCase):
    def test_patches(self):
        import th123e_patches as tp
        capstone, pefile = tp.load_deps(DEPS)
        dll, exe = tp.Image(pefile, DLL), tp.Image(pefile, EXE)
        rows = tp.patches(capstone, dll, exe)
        self.assertEqual(len(rows), 137)
        self.assertEqual(sum(r["phase"] == "install" for r in rows), 105)
        hook = next(r for r in rows if r["addr"] == 0x40D228)   # apertura de recursos
        self.assertEqual((hook["kind"], hook["value"]), ("rel32", "0x657825dc"))
        self.assertIn("call 0x41c080", hook["insn"])
        strs = tp.strings(dll, exe)
        self.assertEqual(len(strs), 80)
        self.assertEqual(len({s["old_ptr"] for s in strs}), 61)


if __name__ == "__main__":
    unittest.main()
