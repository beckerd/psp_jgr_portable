"""Exercise the editor's original letter banks and its failure paths."""
import os
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path


PSP = Path(__file__).resolve().parents[1]
HARNESS = r"""
#include "graffiti_glyph.h"
#include <stdio.h>
#include <string.h>

int main(int argc, char **argv)
{
    unsigned char mask[4096];
    if (graffiti_glyph_mask(0, -1, 0, mask) == 0 ||
        graffiti_glyph_mask(1, 72, 0, mask) == 0 ||
        graffiti_glyph_mask(0, 0, 5, mask) == 0) return 1;
    if (argc == 2 && strcmp(argv[1], "invalid") == 0)
        return graffiti_glyph_mask(0, 0, 0, mask) == 0;
    for (int bank = 0; bank < 2; ++bank) {
        for (int member = 0; member < (bank ? 72 : 61); ++member) {
            for (unsigned shape = 0; shape < 5; ++shape) {
                if (graffiti_glyph_mask(bank, member, shape, mask)) return 2;
                unsigned covered = 0;
                for (unsigned i = 0; i < sizeof mask; ++i) covered += mask[i] != 0;
                if (covered < 300 || covered > 3500) {
                    fprintf(stderr, "bank %d member %d shape %u covers %u pixels\n",
                            bank, member, shape, covered);
                    return 3;
                }
            }
        }
    }
    return 0;
}
"""


class GraffitiGlyphTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.temp = tempfile.TemporaryDirectory()
        cls.addClassCleanup(cls.temp.cleanup)
        cls.work = Path(cls.temp.name)
        cls.binary = cls.work / "glyph-test"
        source = cls.work / "probe.c"
        source.write_text(HARNESS)
        subprocess.run(["cc", "-O1", "-g", "-fsanitize=address,undefined",
                        "-fno-sanitize-recover=all", "-I", str(PSP / "src"),
                        source, PSP / "src/graffiti_glyph.c", "-lm", "-o", cls.binary],
                       check=True)

    def test_all_665_original_shapes(self):
        assets = os.environ.get("JGR_TEST_ASSETS")
        if not assets:
            self.skipTest("Set JGR_TEST_ASSETS to the prepared game assets")
        subprocess.run([self.binary], cwd=assets, check=True)

    def test_missing_and_truncated_archives(self):
        bank = self.work / "grf"
        bank.mkdir()
        self.addCleanup(shutil.rmtree, bank)
        subprocess.run([self.binary, "invalid"], cwd=self.work, check=True)
        (bank / "font-e.afs").write_bytes(b"AFS\0\1\0\0\0" + (16).to_bytes(4, "little")
                                          + (1000).to_bytes(4, "little"))
        subprocess.run([self.binary, "invalid"], cwd=self.work, check=True)


if __name__ == "__main__":
    unittest.main()
