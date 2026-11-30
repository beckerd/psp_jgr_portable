"""Save recovery, JPEG erase levels, per-size sampling and persistent IDs."""
from pathlib import Path
import os
import shutil
import subprocess
import tempfile
import unittest
from PIL import Image

ROOT = Path(__file__).resolve().parents[2]


def stb_header():
    sdk = Path(os.environ.get("PSPDEV", Path.home() / "pspdev"))
    candidates = (sdk / "psp/include/stb_image.h", Path("/usr/include/stb/stb_image.h"),
                  Path("/usr/local/include/stb_image.h"))
    return next(path for path in candidates if path.is_file())


class SavedGraffiti(unittest.TestCase):
    def test_editor_pictures_and_restart(self):
        with tempfile.TemporaryDirectory() as tmp:
            work = Path(tmp)
            exe = work / "library-test"
            src = ROOT / "psp/src"
            shutil.copyfile(stb_header(), work / "stb_image.h")
            subprocess.run(["cc", "-std=gnu99", "-Wall", "-Werror", "-O1", "-g",
                            "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
                            "-I" + str(src), "-I" + str(ROOT / "psp/tests/stubs"), "-I" + str(work),
                            str(ROOT / "psp/tests/graffiti_library.c"), str(src / "graffiti_library.c"),
                            str(ROOT / "psp/tools/jpegprx/decoder.c"), "-o", str(exe)], check=True)
            drop = work / "GRAFFITI/IMPORT"
            drop.mkdir(parents=True)
            name = "Ryu's picture.jpg"
            photo = drop / name
            im = Image.new("L", (64, 16))
            levels = [0, 16, 17, 32, 33, 239, 240, 255]
            im.putdata([levels[x // 8] for y in range(16) for x in range(64)])
            im.save(photo, quality=100)
            (drop / "Broken.jpg").write_bytes(photo.read_bytes()[:-20])
            for restart in (0, 1):
                subprocess.run([str(exe), name, str(photo), str(restart)], cwd=work, check=True)

    def test_jpeg_sampling_matches_full_colour_decode(self):
        with tempfile.TemporaryDirectory() as tmp:
            work = Path(tmp)
            src = ROOT / "psp/src"
            shutil.copyfile(stb_header(), work / "stb_image.h")
            exe = work / "sample"
            subprocess.run(["cc", "-std=gnu99", "-O1", "-g", "-Wall", "-Werror",
                            "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
                            "-I" + str(src), "-I" + str(work), str(ROOT / "psp/tests/graffiti_jpeg.c"),
                            str(ROOT / "psp/tools/jpegprx/decoder.c"), "-o", str(exe)], check=True)
            image = Image.new("RGB", (167, 143))
            image.putdata([((i * 37) % 256, (i * 17) % 213, (i * 47) % 249)
                           for i in range(image.width * image.height)])
            for progressive in (False, True):
                for subsampling in (0, 1, 2):
                    with self.subTest(progressive=progressive, subsampling=subsampling):
                        path = work / "sample.jpg"
                        image.save(path, subsampling=subsampling, progressive=progressive)
                        subprocess.run([str(exe), str(path)], check=True)
            invalid = work / "invalid.jpg"
            invalid.write_bytes(b"abcd" * 10 + bytes((255, 217)))
            subprocess.run([str(exe), str(invalid), "invalid"], check=True)

            # A 7 MiB gallery gets under 5 MiB of scratch after reserving its
            # 2 MiB margin. The same image can fit or exceed that limit
            # depending on coefficient planes and native chroma sampling.
            image = Image.new("RGB", (1025, 769), (96, 13, 73))
            limit = 5 * 1024 * 1024 - 16384
            for progressive, sampling, budget, expected in (
                (False, 0, limit, 0), (True, 0, limit, -2), (True, 2, limit, 0),
                (False, 0, 2_400_000, -2),  # unpadded estimate would allow it
                (False, 2, 0, -2),
            ):
                with self.subTest(progressive=progressive, sampling=sampling, budget=budget):
                    image.save(path, subsampling=sampling, progressive=progressive)
                    subprocess.run([str(exe), str(path), str(budget), str(expected)], check=True)


if __name__ == "__main__":
    unittest.main()
