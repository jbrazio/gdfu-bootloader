from pathlib import Path
import unittest


class RadioSourceTests(unittest.TestCase):
    def test_bootloader_hal_matches_proxy_air_framing(self) -> None:
        """Catches bootloader HAL regressing from original air format."""
        source = (Path(__file__).parents[1] / "src" / "radio" / "gdfu_radio_hal.c").read_text(encoding="utf-8")
        # Air format the ESP32 proxy expects: variable length, CRC 2B non-inverted, whitening off.
        self.assertIn("0x01,       // variable length", source)
        self.assertIn("0x02,       // CRC 2 bytes, non-inverted", source)
        self.assertIn("0x01,       // whitening off", source)
        # TX writes raw frame at FIFO[0] without a length prefix.
        self.assertIn("tx_buf[1] = 0x00;\n  memcpy(&tx_buf[2], data, length);", source)
        self.assertIn("gdfu_port_cmd_write(tx_buf, length + 2)", source)
        # All profiles use 187.2 kHz.
        self.assertIn("0x12,  // rxBw = 187.2 kHz DSB", source)

    def test_target_applies_session_bound_tx_power_only(self) -> None:
        """Target must authenticate and validate power control before changing RF power."""
        root = Path(__file__).parents[1] / "src" / "radio"
        transport = (root / "dfu_transport_radio.c").read_text(encoding="utf-8")
        hal = (root / "gdfu_radio_hal.c").read_text(encoding="utf-8")
        for token in (
            "GDFU_PKT_SET_TX_POWER",
            "gdfu_session_active(&m_session, frame.session_id)",
            "frame.length < 1u || frame.length > 2u",
            "gdfu_tx_power_valid(frame.payload[0])",
            "gdfu_radio_set_tx_power(frame.payload[0])",
            "gdfu_radio_set_tx_power(GDFU_DEFAULT_TX_POWER_DBM)",
            "last_session_ms",
        ):
            self.assertIn(token, transport)
        self.assertIn("int gdfu_radio_set_tx_power(uint8_t dbm)", hal)
        self.assertIn("SX1262_SET_TX_PARAMS, (uint8_t) chip_dbm, 0x04", hal)
        self.assertIn("(int8_t) dbm - (int8_t) SX1262_PA_TX_GAIN_DB", hal)

    def test_session_keys_are_wiped(self) -> None:
        """Catches session keys staying in RAM after a session ends or the image is activated."""
        source = (Path(__file__).parents[1] / "src" / "radio" / "dfu_transport_radio.c").read_text(encoding="utf-8")
        recover = source[source.index("static void recover_session(void)"):source.index("static void send_beacon(")]
        self.assertIn("gdfu_auth_wipe(&m_keys);", recover)
        activated = source[source.index("else if (dfu_image_activate() == NRF_SUCCESS)"):]
        self.assertLess(activated.index("gdfu_auth_wipe(&m_keys);"), activated.index("finish_ack_window("))

    def test_first_data_frame_carries_init_packet(self) -> None:
        """Catches the target expecting image bytes before the init packet."""
        source = (Path(__file__).parents[1] / "src" / "radio" / "dfu_transport_radio.c").read_text(encoding="utf-8")
        self.assertIn("confirmed_offset == 0u && frame.offset == 0u", source)
        self.assertIn("process_init_payload", source)

    def test_target_nacks_flash_or_init_failures(self) -> None:
        """Catches acknowledging a DATA frame after its DFU handler failed."""
        source = (Path(__file__).parents[1] / "src" / "radio" / "dfu_transport_radio.c").read_text(encoding="utf-8")
        self.assertIn("uint32_t dfu_err", source)
        self.assertIn("if (dfu_err != NRF_SUCCESS)", source)
        self.assertIn("send_nack(&frame, GDFU_NACK_FLASH);", source)
        self.assertIn("gdfu_session_recover(&m_session)", source)

    def test_target_reinitializes_dfu_engine_before_fresh_start(self) -> None:
        """A proxy reset cannot leave the single-bank DFU core stuck in RX_DATA."""
        source = (Path(__file__).parents[1] / "src" / "radio" / "dfu_transport_radio.c").read_text(encoding="utf-8")
        start = source.index("if (frame.type == GDFU_PKT_START)")
        finish = source.index("if (frame.session_id != m_session.session_id", start)
        flow = source[start:finish]
        self.assertIn("dfu_init()", flow)
        self.assertLess(flow.index("dfu_init()"), flow.index("process_start_payload"))

    def test_target_rejects_unsupported_start_before_erase(self) -> None:
        """Mode and size checks run before the shared prepare/erase path."""
        source = (Path(__file__).parents[1] / "src" / "radio" / "dfu_transport_radio.c").read_text(encoding="utf-8")
        start = source.index("static uint32_t process_start_payload")
        finish = source.index("static uint32_t process_init_payload", start)
        flow = source[start:finish]
        self.assertIn("NRF_ERROR_NOT_SUPPORTED", flow)
        self.assertIn("DFU_BL_IMAGE_MAX_SIZE", flow)
        engine = flow.rindex("dfu_start_pkt_handle")
        self.assertLess(flow.index("dfu_update_mode"), engine)
        self.assertLess(flow.index("NRF_ERROR_DATA_SIZE"), engine)

    def test_bootloader_image_must_keep_gfsk_before_activation(self) -> None:
        """A received bootloader without this build's GFSK marker is never activated."""
        source = (Path(__file__).parents[1] / "src" / "radio" / "dfu_transport_radio.c").read_text(encoding="utf-8")
        self.assertIn('"GDFU-RF:b" GDFU_STR(GDFU_BOARD_ID) ":p" GDFU_STR(GDFU_PROFILE)', source)
        flow = source[source.index("if (frame.type == GDFU_PKT_FINISH)"):]
        self.assertLess(flow.index("bootloader_image_compatible()"), flow.index("dfu_image_activate()"))
        self.assertIn("send_nack(&frame, GDFU_NACK_BL_INCOMPATIBLE);", flow)
        # Only an explicit 1-byte FINISH payload may skip the marker check.
        self.assertIn("frame.length == 1u && (frame.payload[0] & GDFU_FINISH_FORCE_BL)", flow)
        # Force must never skip CRC validation, which also arms the SDK for activation.
        self.assertIn("bool const valid = dfu_image_validate() == NRF_SUCCESS;", flow)
        self.assertIn("if (valid && !force_bl && !bootloader_image_compatible())", flow)

    def test_gfsk_status_led_repeats_a_a_b_c_pattern(self) -> None:
        """GFSK mode signals two fast pulses, one long pulse, then 3× off."""
        source = (Path(__file__).parents[1] / "src" / "boards" / "boards.c").read_text(encoding="utf-8")
        self.assertIn("#define GFSK_LED_UNIT_MS 100u", source)
        self.assertIn("#define GFSK_LED_CYCLE_MS (16u * GFSK_LED_UNIT_MS)", source)
        self.assertIn("millis % GFSK_LED_CYCLE_MS", source)
        self.assertIn("cycle < GFSK_LED_UNIT_MS", source)
        self.assertIn("cycle >= (2u * GFSK_LED_UNIT_MS) && cycle < (3u * GFSK_LED_UNIT_MS)", source)
        self.assertIn("cycle >= (4u * GFSK_LED_UNIT_MS) && cycle < (8u * GFSK_LED_UNIT_MS)", source)
        self.assertIn("GFSK_DFU == 1", source)

    def test_target_beacons_every_five_seconds_while_advertising(self) -> None:
        """Advertising receive windows last until the next beacon is due."""
        root = Path(__file__).parents[1] / "src" / "radio"
        config = (root / "gdfu_config.h").read_text(encoding="utf-8")
        transport = (root / "dfu_transport_radio.c").read_text(encoding="utf-8")
        self.assertIn("#define GDFU_BEACON_INTERVAL_MS 5000u", config)
        self.assertIn("timeout_ms = GDFU_BEACON_INTERVAL_MS - (now_ms - m_last_beacon_ms);", transport)

    def test_gfsk_led_pattern_only_while_advertising(self) -> None:
        root = Path(__file__).parents[1] / "src"
        boards = (root / "boards" / "boards.c").read_text(encoding="utf-8")
        transport = (root / "radio" / "dfu_transport_radio.c").read_text(encoding="utf-8")
        self.assertIn("gfsk_led_pattern = (state == STATE_GFSK_ADVERTISING);", boards)
        self.assertIn("led_state(advertising ? STATE_GFSK_ADVERTISING : STATE_BLE_DISCONNECTED);", transport)

    def test_target_finish_ack_window_ignores_stray_frames(self) -> None:
        """A beacon/noise frame must not consume target's terminal FINISH retry window."""
        source = (Path(__file__).parents[1] / "src" / "radio" / "dfu_transport_radio.c").read_text(encoding="utf-8")
        start = source.index("static void finish_ack_window")
        window = source[start:source.index("static void recover_session", start)]
        self.assertIn("uint32_t remaining_ms = GDFU_FINISH_ACK_WINDOW_MS;", window)
        self.assertIn("while (remaining_ms > 0u)", window)
        self.assertIn("remaining_ms -= elapsed_ms;", window)
        self.assertIn("continue;", window)
        self.assertNotIn("send_ack(&retry, confirmed_offset);\n        return;", window)

    def test_dfu_init_registers_pstorage_only_once_per_boot(self) -> None:
        """Every fresh radio START resets DFU state but must not exhaust pstorage slots."""
        source = (Path(__file__).parents[1] / "lib" / "sdk11" / "components" /
                  "libraries" / "bootloader_dfu" / "dfu_single_bank.c").read_text(encoding="utf-8")
        init = source[source.index("uint32_t dfu_init(void)") : source.index("void dfu_register_callback", source.index("uint32_t dfu_init(void)"))]
        self.assertIn("m_storage_registered;", source)
        self.assertIn("if (!m_storage_registered)", init)
        self.assertIn("m_storage_registered = true;", init)

    def test_ble_dfu_erases_flash_through_the_softdevice(self) -> None:
        """A direct NVMC erase while the SoftDevice is enabled trips a SoftDevice assert."""
        source = (Path(__file__).parents[1] / "lib" / "sdk11" / "components" /
                  "libraries" / "bootloader_dfu" / "dfu_single_bank.c").read_text(encoding="utf-8")
        start = source.index("static void dfu_prepare_func_app_erase")
        erase = source[start : source.index("\n}\n", start)]
        ble = erase[erase.index("if ( is_ota() )") : erase.index("return;")]
        self.assertIn("memset(dfu_page_erased, 0, sizeof(dfu_page_erased_static));", ble)
        self.assertIn("pstorage_clear(", ble)
        self.assertLess(erase.index("return;"), erase.index("nrfx_nvmc_page_erase("))

    def test_target_start_reports_dfu_init_error_code(self) -> None:
        """A target dfu_init failure maps to flash NACK 11, never a raw NRF_ERROR_* value."""
        source = (Path(__file__).parents[1] / "src" / "radio" / "dfu_transport_radio.c").read_text(encoding="utf-8")
        start = source.index("if (frame.type == GDFU_PKT_START)")
        accept = source.index("gdfu_session_accept(", start)
        failure = source[source.index("if (reset_err != NRF_SUCCESS)", start) : accept]
        self.assertIn("send_nack(&frame, GDFU_NACK_FLASH);", failure)

    def test_beacon_interval_is_five_seconds(self) -> None:
        """The proxy discovery TTL (15 s) assumes this 5 s beacon period."""
        cfg = (Path(__file__).parents[1] / "src" / "radio" / "gdfu_config.h").read_text(encoding="utf-8")
        self.assertIn("#define GDFU_BEACON_INTERVAL_MS 5000u", cfg)

    def test_target_replies_to_retried_finish_before_reset(self) -> None:
        """A lost terminal ACK must be recoverable before booting the new app."""
        root = Path(__file__).parents[1]
        source = (root / "src" / "radio" / "dfu_transport_radio.c").read_text(encoding="utf-8")
        self.assertIn("static void finish_ack_window", source)
        self.assertIn("gdfu_radio_recv(rx_raw, sizeof(rx_raw), &rx_len, remaining_ms)", source)
        self.assertIn("GDFU_FINISH_ACK_WINDOW_MS 12000u", (root / "src" / "radio" / "gdfu_config.h").read_text(encoding="utf-8"))
        success = source.index("else if (dfu_image_activate() == NRF_SUCCESS)")
        flow = source[success:source.index("else\n", success + 4)]
        ack = flow.index("send_ack(&frame, m_session.confirmed_offset);")
        self.assertLess(ack, flow.index("finish_ack_window(&frame, m_session.confirmed_offset);"))


    def test_gfsk_boards_have_unique_documented_board_ids(self) -> None:
        """Beacon board IDs are wire values: unique per board and listed in the protocol doc."""
        import re

        root = Path(__file__).parents[1]
        ids = {}
        for mk in sorted((root / "src" / "boards").glob("*/board.mk")):
            text = mk.read_text(encoding="utf-8")
            m = re.search(r"-DGDFU_BOARD_ID=(\d+)", text)
            if "-DGFSK_DFU_REPEATER=1" in text:
                self.assertIsNotNone(m, mk.parent.name)
            if m:
                ids[mk.parent.name] = int(m.group(1))
        self.assertEqual(len(set(ids.values())), len(ids))
        doc = (root / "docs" / "PROTOCOL_DFU_GFSK.md").read_text(encoding="utf-8")
        for board, board_id in ids.items():
            self.assertIn(f"| {board_id} | `{board}` |", doc)
        src = (root / "src" / "radio" / "dfu_transport_radio.c").read_text(encoding="utf-8")
        self.assertIn("tx.payload[0] = GDFU_BOARD_ID;", src)


    def test_usb_bootloader_only_update_keeps_application(self) -> None:
        """Only a USB bootloader-only update over a valid app is staged; radio DFU keeps the erase."""
        source = (Path(__file__).parents[1] / "lib/sdk11/components/libraries/bootloader_dfu/dfu_single_bank.c").read_text(encoding="utf-8")
        guard = source[source.index("static uint32_t dfu_receive_addr"):]
        self.assertIn("m_start_packet.dfu_update_mode != DFU_UPDATE_BL || is_ota() || !bootloader_app_is_valid()", guard)
        self.assertIn("settings.bank_0_size == 0", guard)
        self.assertIn("DFU_BL_STAGE_END", guard)
        start = source[source.index("uint32_t dfu_start_pkt_handle"):]
        self.assertLess(start.index("NRF_ERROR_INVALID_STATE"), start.index("dfu_receive_addr()"))
        self.assertIn("dfu_cleared_func_app : dfu_cleared_func_none", start)
        activate = source[source.index("static uint32_t dfu_activate_bl"):]
        self.assertLess(activate.index("SD_MBR_COMMAND_COPY_BL"), activate.index("DFU_UPDATE_BOOT_COMPLETE"))

    def test_radio_rejects_bootloader_only_packages(self) -> None:
        """A _nosd package is a USB path: over radio it is refused before the erase, never staged."""
        source = (Path(__file__).parents[1] / "src" / "radio" / "dfu_transport_radio.c").read_text(encoding="utf-8")
        body = source[source.index("static uint32_t process_start_payload"):source.index("static uint32_t process_init_payload")]
        self.assertIn("bool const bl_only = (mode == DFU_UPDATE_BL);", body)
        self.assertIn("if (!app_only && !sd_bl)", body)
        self.assertLess(body.index("bl_only"), body.index("return dfu_start_pkt_handle(&pkt);"))
        self.assertIn("if (bl_only)", body)
        self.assertIn("return NRF_ERROR_NOT_SUPPORTED;", body[body.index("if (bl_only)"):])

    def test_usb_staging_area_ends_below_zephcore_settings(self) -> None:
        """ZephCore keeps NVS settings at 0xD0000-0xD4000 on every nRF52840 board; a staged bootloader must not reach them."""
        source = (Path(__file__).parents[1] / "lib/sdk11/components/libraries/bootloader_dfu/dfu_types.h").read_text(encoding="utf-8")
        self.assertIn("#define DFU_BL_STAGE_END            0x000D0000", source)
        self.assertNotIn("0x000D4000", source)

if __name__ == "__main__":
    unittest.main()
