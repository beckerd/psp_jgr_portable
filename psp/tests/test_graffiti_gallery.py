from pathlib import Path
import subprocess
import tempfile
import unittest

PSP = Path(__file__).resolve().parents[1]


class GraffitiGalleryTest(unittest.TestCase):
    def test_draw_and_controls(self):
        with tempfile.TemporaryDirectory() as tmp:
            binary = Path(tmp) / "gallery"
            subprocess.run(["cc", "-std=c11", "-Wall", "-Wextra", "-Werror",
                            "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
                            "-Isrc", "-Itests/stubs", "tests/graffiti_gallery.c",
                            "src/graffiti_gallery.c", "-o", str(binary)], cwd=PSP, check=True)
            subprocess.run([binary], cwd=tmp, check=True)


if __name__ == "__main__":
    unittest.main()
