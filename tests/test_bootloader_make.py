from pathlib import Path
import subprocess
import unittest


GFSK_BOARDS = (
    "heltec_t114",
    "promicro_nrf52840",
    "wiscore_rak4631_board",
    "wiscore_rak3401",
    "sensecap_solar_p1",
    "xiao_nrf52840_ble",
    "xiao_nrf52840_ble_sense",
    "thinknode_m6",
)
SX1262_PINS = ("SPI_INSTANCE", "CS_PIN", "RESET_PIN", "BUSY_PIN", "DIO1_PIN", "SCK_PIN", "MOSI_PIN", "MISO_PIN")


class BootloaderMakeTests(unittest.TestCase):
    def make_dry_run(self, *variables: str, board: str = "heltec_t114") -> str:
        bootloader = Path(__file__).parents[1]
        result = subprocess.run(
            ["make", "-Bn", f"BOARD={board}", *variables, "elf"],
            cwd=bootloader,
            text=True,
            capture_output=True,
            check=True,
        )
        return result.stdout

    def test_radio_profile_artifact_names(self) -> None:
        for profile, frequency in ((1, 433), (2, 868), (3, 915)):
            with self.subTest(profile=profile):
                output = self.make_dry_run("GFSK_DFU_REPEATER=1", f"GDFU_PROFILE={profile}", "BUILD_VERSION=gdfu-abcdef1")
                self.assertIn(f"heltec_t114_repeater-gdfu-abcdef1_{frequency}.out", output)
                merged = subprocess.check_output(
                    ["make", "-Bn", "BOARD=heltec_t114", "GFSK_DFU_REPEATER=1", f"GDFU_PROFILE={profile}",
                     "BUILD_VERSION=gdfu-abcdef1", "copy-artifact"],
                    cwd=Path(__file__).parents[1], text=True,
                )
                self.assertIn(f"heltec_t114_repeater-gdfu-abcdef1_{frequency}_s140_6.1.1.hex", merged)

    def test_repeater_and_companion_ship_nosd_and_s140_files(self) -> None:
        for flags, name in (
            (["GFSK_DFU_REPEATER=1", "GDFU_PROFILE=1"], "heltec_t114_repeater-gdfu-abcdef1_433"),
            (["GFSK_DFU_COMPANION=1"], "heltec_t114_companion-gdfu-abcdef1"),
        ):
            with self.subTest(name=name):
                output = subprocess.check_output(
                    ["make", "-Bn", "BOARD=heltec_t114", *flags, "BUILD_VERSION=gdfu-abcdef1", "copy-artifact"],
                    cwd=Path(__file__).parents[1], text=True,
                )
                for artifact in (f"update-{name}_nosd.uf2", f"{name}_nosd.zip",
                                 f"{name}_s140_6.1.1.hex", f"{name}_s140_6.1.1.zip"):
                    self.assertIn(f"/{artifact} ", output)

    def test_target_and_proxy_flags_are_exclusive(self) -> None:
        result = subprocess.run(
            ["make", "-Bn", "BOARD=heltec_t114", "GFSK_DFU_REPEATER=1", "GFSK_DFU_COMPANION=1", "elf"],
            cwd=Path(__file__).parents[1], text=True, capture_output=True,
        )
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("GFSK_DFU_REPEATER and GFSK_DFU_COMPANION are exclusive", result.stderr)

    def test_obsolete_flag_is_rejected(self) -> None:
        for flag in ("GFSK_DFU_ENABLED", "GFSK_DFU_TARGET", "GFSK_DFU_PROXY"):
            result = subprocess.run(
                ["make", "-Bn", "BOARD=heltec_t114", f"{flag}=1", "elf"],
                cwd=Path(__file__).parents[1], text=True, capture_output=True,
            )
            self.assertNotEqual(result.returncode, 0)
            self.assertIn("GFSK_DFU_PROXY were renamed", result.stderr)

    def test_proxy_artifact_name_has_no_frequency_suffix(self) -> None:
        for profile in (None, 1, 2, 3):
            with self.subTest(profile=profile):
                extra = [] if profile is None else [f"GDFU_PROFILE={profile}"]
                output = self.make_dry_run("GFSK_DFU_COMPANION=1", *extra, "BUILD_VERSION=2026.11.3")
                self.assertIn("heltec_t114_companion-2026.11.3.out", output)
                self.assertNotIn("_433", output)
                self.assertIn("-DGFSK_DFU_COMPANION=1", output)
                self.assertNotIn("-DGFSK_DFU_REPEATER", output)

    def test_proxy_build_links_proxy_sources_only(self) -> None:
        output = self.make_dry_run("GFSK_DFU_COMPANION=1")

        self.assertIn("gdfu_radio_hal.c", output)
        self.assertIn("nrfx_spim.c", output)
        self.assertIn("gdfu_frame.c", output)
        self.assertIn("src/proxy/gdfu_proxy.c", output)
        self.assertIn("src/proxy/ble_proxy.c", output)
        self.assertIn("dfu_transport_serial.c", output)
        self.assertNotIn("dfu_transport_ble.c", output)
        self.assertNotIn("ble_dfu.c", output)
        self.assertNotIn("dfu_transport_radio.c", output)
        self.assertNotIn("gdfu_state.c", output)
        self.assertNotIn("gdfu_auth", output)
        # No room for the UF2 drive in the proxy image; serial DFU keeps CDC.
        self.assertNotIn("msc_device.c", output)
        self.assertNotIn("ghostfat.c", output)
        self.assertIn("cdc_device.c", output)
        self.assertIn("-DUSB_MSC_UF2=0", output)

    def test_target_and_stock_keep_uf2_drive(self) -> None:
        for flags in ((), ("GFSK_DFU_REPEATER=1",)):
            with self.subTest(flags=flags):
                output = self.make_dry_run(*flags)
                self.assertIn("msc_device.c", output)
                self.assertIn("ghostfat.c", output)
                self.assertNotIn("USB_MSC_UF2", output)

    def test_stock_build_omits_proxy_sources(self) -> None:
        output = self.make_dry_run()
        self.assertNotIn("src/proxy/", output)
        self.assertNotIn("-DGFSK_DFU_COMPANION", output)

    def test_warning_exemptions_are_probed_not_hardcoded(self) -> None:
        root = Path(__file__).parents[1]
        makefile = (root / "Makefile").read_text()
        cmake = (root / "CMakeLists.txt").read_text()
        for flag in ("-Wno-error=array-bounds", "-Wno-error=unterminated-string-initialization"):
            self.assertIn(flag, makefile)
            self.assertIn(flag, cmake)
        self.assertIn("check_c_compiler_flag", cmake)
        self.assertIn("cc-option", makefile)

    def test_calendar_release_emits_numeric_version_macro(self) -> None:
        """Calendar release fields remain valid C integers."""
        output = self.make_dry_run("BUILD_VERSION=2026.11.1")

        self.assertRegex(output, r"-DMK_BOOTLOADER_VERSION='\(\d+ << 16\) \+ \(\d+ << 8\) \+ \d+'")
        self.assertIn("-DUF2_VERSION_BASE='\"20", output)

    def test_release_candidate_numeric_version_ignores_rc_suffix(self) -> None:
        output = self.make_dry_run("CALVER_VERSION=2026.11.1-rc2", "BUILD_VERSION=2026.11.1-rc2-abcdef1", "GFSK_DFU_REPEATER=1")

        self.assertIn("-DMK_BOOTLOADER_VERSION='(2026 << 16) + (11 << 8) + 1'", output)
        self.assertIn("-DUF2_VERSION_BASE='\"gdfu-2026.11.1-rc2-abcdef1\"'", output)

    def test_debug_diagnostics_require_explicit_debug_one(self) -> None:
        output = self.make_dry_run()
        debug_output = self.make_dry_run("DEBUG=1")
        headers = (Path(__file__).parents[1] / "src" / "boards" / "boards.h").read_text()

        self.assertNotIn("-DDEBUG=1", output)
        self.assertIn("-DDEBUG=1", debug_output)
        self.assertIn("#ifdef CFG_DEBUG", headers)

    def test_cmake_debug_linker_omits_nosys_write_stub(self) -> None:
        root = Path(__file__).parents[1]
        cmake = (root / "CMakeLists.txt").read_text()
        debug_linker = (root / "linker" / "nrf52840_debug.ld").read_text()

        main = (root / "src" / "main.c").read_text()

        self.assertIn("--specs=nano.specs", cmake)
        self.assertIn('if (NOT CMAKE_BUILD_TYPE STREQUAL "Debug")\n  target_link_options(bootloader PUBLIC --specs=nosys.specs)', cmake)
        self.assertNotIn("-lnosys", debug_linker)
        for syscall in ("_close", "_exit", "_fstat", "_isatty", "_lseek", "_read", "_sbrk"):
            self.assertIn(syscall, main)

    def test_t114_defaults_to_stock_ble_transport(self) -> None:
        output = self.make_dry_run()

        self.assertIn("dfu_transport_ble.c", output)
        self.assertNotIn("dfu_transport_radio.c", output)
        self.assertNotIn("gdfu_radio_hal.c", output)
        self.assertNotIn("nrfx_spim.c", output)
        self.assertNotIn("-DGFSK_DFU_REPEATER", output)

    def test_t114_gfsk_transport_requires_explicit_one(self) -> None:
        output = self.make_dry_run("GFSK_DFU_REPEATER=1")

        self.assertIn("dfu_transport_radio.c", output)
        self.assertIn("gdfu_radio_hal.c", output)
        self.assertIn("nrfx_spim.c", output)
        self.assertNotIn("dfu_transport_ble.c", output)
        self.assertIn("-DGFSK_DFU_REPEATER=1", output)

    def test_gfsk_bootloader_version_has_gdfu_prefix(self) -> None:
        output = self.make_dry_run("GFSK_DFU_REPEATER=1")

        self.assertIn("-DUF2_VERSION_BASE='\"gdfu-", output)
        self.assertIn("-DUF2_VERSION='\"gdfu-", output)
        self.assertIn("-DBLEDIS_FW_VERSION='\"gdfu-", output)

    def test_version_marker_has_fixed_address(self) -> None:
        # The linker ASSERT fails the build if applications cannot find the marker (MeshCore bootloader.ver).
        root = Path(__file__).parents[1]
        self.assertIn('section(".bootloaderVersion")', (root / "src/main.c").read_text())
        for script in ("nrf52840.ld", "nrf52840_debug.ld"):
            text = (root / "linker" / script).read_text()
            self.assertIn("KEEP(*(.bootloaderVersion))", text)
            self.assertIn("ASSERT(uf2_version_marker >= 0xFB000", text)

    def test_t114_zero_selects_stock_ble_transport(self) -> None:
        output = self.make_dry_run("GFSK_DFU_REPEATER=0")

        self.assertIn("dfu_transport_ble.c", output)
        self.assertNotIn("dfu_transport_radio.c", output)
        self.assertNotIn("gdfu_radio_hal.c", output)
        self.assertNotIn("nrfx_spim.c", output)
        self.assertNotIn("-DGFSK_DFU_REPEATER", output)

    def test_every_gfsk_board_selects_one_transport_by_exact_value(self) -> None:
        for board in GFSK_BOARDS:
            for value in (None, "0", "1"):
                with self.subTest(board=board, value=value):
                    output = self.make_dry_run(*([] if value is None else [f"GFSK_DFU_REPEATER={value}"]), board=board)
                    gfsk = value == "1"
                    self.assertEqual("dfu_transport_radio.c" in output, gfsk)
                    self.assertEqual("gdfu_radio_hal.c" in output, gfsk)
                    self.assertEqual("nrfx_spim.c" in output, gfsk)
                    self.assertEqual("dfu_transport_ble.c" in output, not gfsk)
                    self.assertEqual("-DGFSK_DFU_REPEATER=1" in output, gfsk)
                    self.assertNotIn("-DGFSK_DFU_REPEATER=0", output)

    def test_every_gfsk_board_defines_sx1262_pins(self) -> None:
        boards = Path(__file__).parents[1] / "src/boards"
        for board in GFSK_BOARDS:
            with self.subTest(board=board):
                header = (boards / board / "board.h").read_text()
                for pin in SX1262_PINS:
                    self.assertRegex(header, rf"#define\s+SX1262_{pin}\s")

    def test_t1000_e_builds_only_the_companion_with_lr1110_driver(self) -> None:
        output = self.make_dry_run("GFSK_DFU_COMPANION=1", board="t1000_e")
        self.assertIn("gdfu_radio_hal_lr1110.c", output)
        self.assertNotIn("gdfu_radio_hal.c", output)
        self.assertIn("-DGDFU_PROFILE_MIN=2", output)
        with self.assertRaises(subprocess.CalledProcessError):
            self.make_dry_run("GFSK_DFU_REPEATER=1", board="t1000_e")

    def test_t1000_e_power_button_needs_a_hold_to_enter_dfu(self) -> None:
        """Catches a normal power-on with the button starting the bootloader instead of the application."""
        src = Path(__file__).parents[1] / "src"
        self.assertRegex((src / "boards/t1000_e/board.h").read_text(), r"#define\s+BUTTON_DFU_HOLD_MS\s+3000\b")
        self.assertIn("dfu_start = dfu_start || dfu_button_requested();", (src / "main.c").read_text())

    def test_cmake_boards_with_gfsk_option_use_exact_value(self) -> None:
        boards = Path(__file__).parents[1] / "src/boards"
        for board in GFSK_BOARDS:
            cmake = boards / board / "board.cmake"
            if cmake.exists():
                with self.subTest(board=board):
                    text = cmake.read_text()
                    self.assertIn('if (GFSK_DFU_REPEATER STREQUAL "1")', text)

    def test_gfsk_guards_test_feature_value(self) -> None:
        root = Path(__file__).parents[1]
        guarded_files = (
            root / "src/main.c",
            root / "src/screen.c",
            root / "src/nrfx_config.h",
            root / "lib/sdk11/components/libraries/bootloader_dfu/bootloader.c",
            root / "lib/sdk11/components/libraries/bootloader_dfu/dfu_single_bank.c",
            root / "lib/sdk11/components/libraries/bootloader_dfu/dfu_transport.h",
        )

        for path in guarded_files:
            with self.subTest(path=path.relative_to(root)):
                source = path.read_text()
                self.assertNotIn("#ifdef GFSK_DFU_REPEATER", source)
                self.assertNotIn("#ifndef GFSK_DFU_REPEATER", source)


if __name__ == "__main__":
    unittest.main()
