import io
import os
import sys
import tempfile
import unittest

sys.path.insert(0, os.path.dirname(__file__))
import trace_diff  # noqa: E402

HEAD = "# th123-trace 1\nframe\tp1.x\tp1.action\n"


class TraceDiffTest(unittest.TestCase):
    def write(self, text):
        f = tempfile.NamedTemporaryFile("w", suffix=".tsv", delete=False, encoding="utf-8")
        f.write(text)
        f.close()
        self.addCleanup(os.unlink, f.name)
        return f.name

    def test_equal(self):
        a = self.write(HEAD + "0\t480\t0\n1\t480\t0\n")
        out = io.StringIO()
        self.assertEqual(trace_diff.compare(a, a, 0, out), 0)

    def test_first_difference(self):
        a = self.write(HEAD + "0\t480\t0\n1\t484\t1\n2\t488\t1\n")
        b = self.write(HEAD + "0\t480\t0\n1\t484\t1\n2\t490\t1\n")
        out = io.StringIO()
        self.assertEqual(trace_diff.compare(a, b, 1, out), 1)
        self.assertIn("primer fotograma distinto: 2", out.getvalue())
        self.assertIn("p1.x: 488 != 490", out.getvalue())


if __name__ == "__main__":
    unittest.main()
