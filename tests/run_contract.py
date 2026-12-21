#!/usr/bin/env python3
"""Lanzador de las pruebas de Python (test de CMake tools_contract).

Muchas pruebas son oráculos que leen el th123.exe o los DAT del usuario (original/) o lo
extraído de ellos (artifacts/). Esos archivos nunca están en git ni en la CI. Una prueba
que falla solo porque no encuentra un archivo bajo original/ o artifacts/ se cuenta como
saltada, con el motivo; cualquier otro error o fallo sigue contando.

  python tests/run_contract.py            # todas
  python tests/run_contract.py -v
"""
import sys
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))  # como `python -m unittest` desde la raíz
USER_DATA = ("original", "artifacts")


def missing_user_data(err) -> str:
    kind, value, _ = err
    if not issubclass(kind, FileNotFoundError):
        return ""
    name = str(getattr(value, "filename", "") or value).replace("\\", "/")
    return next((d for d in USER_DATA if f"/{d}/" in name or name.startswith(f"{d}/")), "")


class Result(unittest.TextTestResult):
    def addError(self, test, err):
        folder = missing_user_data(err)
        if folder:
            self.addSkip(test, f"faltan los archivos del usuario en {folder}/")
        else:
            super().addError(test, err)

    def addSubTest(self, test, subtest, err):
        folder = err is not None and missing_user_data(err)
        if folder:
            self.addSkip(subtest, f"faltan los archivos del usuario en {folder}/")
        else:
            super().addSubTest(test, subtest, err)


def main() -> int:
    verbosity = 2 if "-v" in sys.argv else 1
    suite = unittest.defaultTestLoader.discover(str(ROOT / "tests"), pattern="test_*.py", top_level_dir=str(ROOT / "tests"))
    runner = unittest.TextTestRunner(resultclass=Result, verbosity=verbosity)
    return 0 if runner.run(suite).wasSuccessful() else 1


if __name__ == "__main__":
    sys.exit(main())
