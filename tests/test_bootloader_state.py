from pathlib import Path
import re
import subprocess
import tempfile
import unittest

from vectors import c_header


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

    def test_radio_hal_subtracts_external_pa_gain(self) -> None:
        """Catches a board with an external PA sending the requested power to the chip, so the antenna sees the PA gain on top."""
        root = Path(__file__).parents[1]
        radio = root / "src" / "radio"
        sources = [root / "tests" / "test_gdfu_radio_hal.c", radio / "gdfu_radio_hal.c", radio / "gdfu_radio_profile.c"]
        self._run_c(sources, "-DSX1262_PA_TX_GAIN_DB=13")

    def test_radio_hal_uses_board_tcxo_voltage(self) -> None:
        """Catches a board with a 3.3 V TCXO powered at the 1.8 V default, whose radio would not start."""
        root = Path(__file__).parents[1]
        radio = root / "src" / "radio"
        sources = [root / "tests" / "test_gdfu_radio_hal.c", radio / "gdfu_radio_hal.c", radio / "gdfu_radio_profile.c"]
        self._run_c(sources, "-DSX1262_TCXO_VOLTAGE=0x07")

    def test_repeater_build_rejects_unsupported_band(self) -> None:
        """Catches a repeater image for a band the board cannot use, whose radio would never start."""
        config = Path(__file__).parents[1] / "src" / "radio" / "gdfu_config.h"
        for profile, ok in ((1, False), (2, True), (3, True)):
            with self.subTest(profile=profile):
                result = subprocess.run(
                    ["cc", "-std=c11", "-fsyntax-only", "-x", "c", "-DGFSK_DFU_REPEATER=1", "-DGDFU_PROFILE_MIN=2",
                     f"-DGDFU_PROFILE={profile}", str(config)], capture_output=True, text=True)
                self.assertEqual(result.returncode == 0, ok, result.stderr)

    def test_lr1110_radio_hal_against_fake_port(self) -> None:
        """Catches the LR1110 driver drifting from the on-air format or recovery rules of the SX1262 driver."""
        root = Path(__file__).parents[1]
        radio = root / "src" / "radio"
        self._run_c([root / "tests" / "test_gdfu_radio_hal_lr1110.c", radio / "gdfu_radio_hal_lr1110.c",
                     radio / "gdfu_radio_profile.c"], "-DGDFU_PROFILE_MIN=2")

    def test_repeater_radio_hal_fixes_band_and_power_floor(self) -> None:
        """Catches a repeater build accepting another band or a TX power below 10 dBm at runtime."""
        root = Path(__file__).parents[1]
        radio = root / "src" / "radio"
        sources = [root / "tests" / "test_gdfu_radio_fixed_profile.c", radio / "gdfu_radio_hal.c", radio / "gdfu_radio_profile.c"]

        with tempfile.TemporaryDirectory() as output:
            binary = Path(output) / "gdfu-hal-repeater-test"
            subprocess.run(
                ["cc", "-std=c11", "-Wall", "-Wextra", "-Werror", "-DGFSK_DFU_REPEATER=1", "-DGDFU_PROFILE=2",
                 "-I", str(radio), *map(str, sources), "-o", str(binary)],
                check=True,
            )
            subprocess.run([str(binary)], check=True)

    def test_proxy_state_engine_ported_from_esp32(self) -> None:
        """Catches the shared discovery/session engine drifting from the ESP32 proxy."""
        root = Path(__file__).parents[1]
        sources = [root / "tests" / "test_gdfu_proxy_state.c", root / "src" / "proxy" / "gdfu_proxy_state.c"]
        self._run_c(sources)

    def test_proxy_core_ble_contract_and_rf_chain(self) -> None:
        """Catches the proxy accepting bad input, advancing on stale ACKs or skipping the RF ABORT."""
        root = Path(__file__).parents[1]
        radio, proxy = root / "src" / "radio", root / "src" / "proxy"
        sources = [root / "tests" / "test_gdfu_proxy.c", proxy / "gdfu_proxy.c", proxy / "gdfu_proxy_state.c",
                   radio / "gdfu_frame.c", radio / "gdfu_radio_profile.c"]
        self._run_c(sources)
        self._run_c(sources, "-DGDFU_PROFILE_MIN=2", "-Wno-unused-function")

    def test_target_transport_fast_link_and_recovery(self) -> None:
        """Catches the target answering mid-burst, losing the confirmed offset on a dropped frame, or hiding a flash error behind a session NACK."""
        root = Path(__file__).parents[1]
        radio = root / "src" / "radio"
        sources = [root / "tests" / "test_dfu_transport_radio.c", radio / "dfu_transport_radio.c", radio / "gdfu_auth.c", radio / "gdfu_state.c",
                   radio / "gdfu_frame.c", radio / "gdfu_radio_profile.c"]
        with tempfile.TemporaryDirectory() as output:
            binary = Path(output) / "transport-test"
            subprocess.run(
                ["cc", "-std=c11", "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined", "-DGDFU_BOARD_ID=1", "-I", str(radio), "-I", str(root / "tests"),
                 "-I", str(root / "tests" / "target_stubs"), *map(str, sources), "-o", str(binary)],
                check=True,
            )
            subprocess.run([str(binary)], check=True)

    def test_companion_ble_name_uses_the_address_tail(self) -> None:
        """Catches the Companion Bootloader name drifting from the ESP32 proxy and the app."""
        proxy = Path(__file__).parents[1] / "src" / "proxy"
        self._run_c([Path(__file__).parent / "test_ble_name.c", proxy / "ble_name.c"])

    def test_receive_pool_accepts_out_of_order_release(self) -> None:
        """Catches the BLE receive pool reusing a buffer whose flash write is still pending."""
        root = Path(__file__).parents[1]
        hci = root / "lib" / "sdk" / "components" / "libraries" / "hci"
        self._run_c([root / "tests" / "test_hci_mem_pool.c", hci / "hci_mem_pool.c"],
                    "-I", str(root / "tests" / "target_stubs"), "-I", str(hci))

    def test_ble_burst_reaches_flash_in_order(self) -> None:
        """Catches a full receive pool overflowing the flash queues, losing a page erase or overtaking older packets."""
        root = Path(__file__).parents[1]
        pstorage = root / "lib" / "sdk11" / "components" / "drivers_nrf" / "pstorage"
        platform = (root / "src" / "pstorage_platform.h").read_text(encoding="utf-8")
        queue = re.search(r"#define PSTORAGE_CMD_QUEUE_SIZE +([0-9]+)", platform).group(1)
        with tempfile.TemporaryDirectory() as output:
            for name in ("nordic_common.h", "nrf_assert.h", "nrf.h", "nrf_soc.h", "app_util.h"):
                (Path(output) / name).touch()
            self._run_c([root / "tests" / "test_pstorage_burst.c", pstorage / "pstorage_raw.c"],
                        f"-DPSTORAGE_CMD_QUEUE_SIZE={queue}", "-Wno-unused-parameter", "-Wno-int-to-pointer-cast",
                        "-I", output, "-I", str(root / "tests" / "target_stubs"), "-I", str(pstorage))

    def _run_c(self, sources, *flags: str) -> None:
        root = Path(__file__).parents[1]
        with tempfile.TemporaryDirectory() as output:
            binary = Path(output) / "host-test"
            subprocess.run(
                ["cc", "-std=c11", "-Wall", "-Wextra", "-Werror", *flags, "-I", str(root / "src" / "radio"),
                 "-I", str(root / "src" / "proxy"), *map(str, sources), "-o", str(binary)],
                check=True,
            )
            subprocess.run([str(binary)], check=True)

    def test_screen_proxy_progress_and_throttle(self) -> None:
        """Catches the proxy status page overflowing the progress bar or redrawing too often."""
        root = Path(__file__).parents[1]
        with tempfile.TemporaryDirectory() as output:
            binary = Path(output) / "screen-test"
            subprocess.run(
                ["cc", "-std=c11", "-Wall", "-Wextra", "-Werror", "-I", str(root / "src"),
                 str(root / "tests" / "test_screen_proxy.c"), "-o", str(binary)],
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
                ["cc", "-std=c11", "-Wall", "-Wextra", "-Werror", "-I", str(include), "-I", str(root / "tests"), str(source), str(frame_c), "-o", str(binary)],
                check=True,
            )
            subprocess.run([str(binary)], check=True)

    def test_auth_cryptography_matches_shared_vectors(self) -> None:
        """Catches CMAC, CTR or key derivation diverging from RFC 4493 and the app's vectors."""
        root = Path(__file__).parents[1]
        with tempfile.TemporaryDirectory() as output:
            binary = Path(output) / "gdfu-auth-test"
            subprocess.run(
                ["cc", "-std=c11", "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined", "-I", str(root / "src" / "radio"),
                 "-I", str(root / "tests"), str(root / "tests" / "test_gdfu_auth.c"), str(root / "src" / "radio" / "gdfu_auth.c"), "-o", str(binary)],
                check=True,
            )
            subprocess.run([str(binary)], check=True)

    def test_c_vector_header_matches_json_vectors(self) -> None:
        """Catches tests/gdfu_test_vectors.h going stale after tests/test-vectors.json changes."""
        header = Path(__file__).with_name("gdfu_test_vectors.h").read_text(encoding="utf-8")
        self.assertEqual(header, c_header(), "regenerate: python3 tests/vectors.py > tests/gdfu_test_vectors.h")


if __name__ == "__main__":
    unittest.main()
