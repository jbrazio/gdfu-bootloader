from pathlib import Path
import subprocess
import tempfile
import unittest


class BootloaderStateTests(unittest.TestCase):
    def test_profile_and_session_guards_compile_and_run_on_host(self) -> None:
        """Catches accepting bad profile/session transitions before radio or DFU use."""
        root = Path(__file__).parents[1]
        source = root / "tests" / "test_gdfu_state.c"
        state = root / "src" / "radio" / "gdfu_state.c"
        profile = root / "src" / "radio" / "gdfu_radio_profile.c"
        include = root / "src" / "radio"

        with tempfile.TemporaryDirectory() as output:
            binary = Path(output) / "gdfu-state-test"
            subprocess.run(
                ["cc", "-std=c11", "-Wall", "-Wextra", "-Werror", "-I", str(include), str(source), str(state), str(profile), "-o", str(binary)],
                check=True,
            )
            subprocess.run([str(binary)], check=True)

    def test_radio_profile_table_matches_compiled_values(self) -> None:
        """Catches the proxy's runtime profile table drifting from the target's compile-time settings."""
        root = Path(__file__).parents[1]
        source = root / "tests" / "test_gdfu_radio_profile.c"
        profile = root / "src" / "radio" / "gdfu_radio_profile.c"
        include = root / "src" / "radio"

        with tempfile.TemporaryDirectory() as output:
            binary = Path(output) / "gdfu-profile-test"
            subprocess.run(
                ["cc", "-std=c11", "-Wall", "-Wextra", "-Werror", "-I", str(include), str(source), str(profile), "-o", str(binary)],
                check=True,
            )
            subprocess.run([str(binary)], check=True)

    def test_radio_hal_start_poll_against_fake_port(self) -> None:
        """Catches the SX1262 driver mishandling pending/CRC/oversize paths without hardware."""
        root = Path(__file__).parents[1]
        radio = root / "src" / "radio"
        sources = [root / "tests" / "test_gdfu_radio_hal.c", radio / "gdfu_radio_hal.c", radio / "gdfu_radio_profile.c"]

        with tempfile.TemporaryDirectory() as output:
            binary = Path(output) / "gdfu-hal-test"
            subprocess.run(
                ["cc", "-std=c11", "-Wall", "-Wextra", "-Werror", "-I", str(radio), *map(str, sources), "-o", str(binary)],
                check=True,
            )
            subprocess.run([str(binary)], check=True)

    def test_c_frame_codec_parses_canonical_wire_format(self) -> None:
        """Catches C framing decoder diverging from shared protocol vectors."""
        root = Path(__file__).parents[1]
        source = root / "tests" / "test_gdfu_frame.c"
        frame_c = root / "src" / "radio" / "gdfu_frame.c"
        include = root / "src" / "radio"

        with tempfile.TemporaryDirectory() as output:
            binary = Path(output) / "gdfu-frame-test"
            subprocess.run(
                ["cc", "-std=c11", "-Wall", "-Wextra", "-Werror", "-I", str(include), str(source), str(frame_c), "-o", str(binary)],
                check=True,
            )
            subprocess.run([str(binary)], check=True)


if __name__ == "__main__":
    unittest.main()
