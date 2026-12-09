from pathlib import Path
import os
import subprocess
import tempfile
import unittest


class RadioHalTests(unittest.TestCase):
    def test_radio_wiring_and_failure_cleanup(self):
        root = Path(__file__).resolve().parents[1]
        compiler = os.environ.get("CC", "cc")
        for board in ("nicenano_dx_lr30", "heltec_t114", "promicro_nrf52840"):
            with self.subTest(board=board), tempfile.TemporaryDirectory() as output:
                binary = Path(output) / "radio-hal-test.exe"
                includes = [root / "tests/radio_mocks", root / "src/boards" / board,
                            root / "src/radio"]
                sources = [root / "tests/test_gdfu_radio_hal.c", root / "src/radio/gdfu_radio_hal.c"]
                if Path(compiler).stem.lower() == "cl":
                    args = [compiler, "/nologo", "/std:c11", "/W4", "/WX",
                            *[f"/I{p}" for p in includes], *map(str, sources), f"/Fe:{binary}"]
                else:
                    args = [compiler, "-std=c11", "-Wall", "-Wextra", "-Werror",
                            *[f"-I{p}" for p in includes], *map(str, sources), "-o", str(binary)]
                subprocess.run(args, cwd=output, check=True)
                subprocess.run([str(binary)], check=True)
