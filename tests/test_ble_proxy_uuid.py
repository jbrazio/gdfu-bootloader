from pathlib import Path
import unittest

class ProxyUuidTests(unittest.TestCase):
    def test_suffix_uses_vendor_base_not_softdevice_short_uuid(self):
        source = (Path(__file__).parents[1] / "src/proxy/ble_proxy.c").read_text()
        self.assertIn("base.uuid128[0] = (uint8_t) id;", source)
        self.assertIn("base.uuid128[1] = (uint8_t)(id >> 8);", source)
        self.assertIn(".uuid = 0x2a10", source)

    def test_target_auth_characteristic(self):
        """Catches the 0021 characteristic missing, or a UUID slot count that stops the SoftDevice setup."""
        root = Path(__file__).parents[1] / "src"
        source = (root / "proxy/ble_proxy.c").read_text()
        self.assertIn("#define GDFU_CHAR_TARGET_AUTH     0x0021u", (root / "proxy/gdfu_proxy.h").read_text())
        table = source[source.index("static char_def_t s_chars[]"):source.index("#define CHAR_COUNT")]
        self.assertIn("{ GDFU_CHAR_TARGET_AUTH, 1, 0, 0, 0, GDFU_TARGET_AUTH_SIZE, 0, 0, false }", table)
        # One vendor UUID for the service and one for each characteristic.
        count = table.count("{ GDFU_CHAR_") + 1
        self.assertEqual(count, 10)
        self.assertIn(f"vs_uuid_cfg.vs_uuid_count = {count};", (root / "main.c").read_text())

    def test_long_read_keeps_one_value(self):
        """Catches a long read that rebuilds the value for each part and mixes two challenges."""
        source = (Path(__file__).parents[1] / "src/proxy/ble_proxy.c").read_text()
        read = source[source.index("request->type == BLE_GATTS_AUTHORIZE_TYPE_READ"):source.index("request->type != BLE_GATTS_AUTHORIZE_TYPE_WRITE")]
        self.assertLess(read.index("request->request.read.offset == 0"), read.index("gdfu_proxy_read("))

    def test_address_differs_from_bonded_companion(self):
        source = (Path(__file__).parents[1] / "src/proxy/ble_proxy.c").read_text()
        init = source[source.index("uint32_t ble_proxy_init"):source.index("advertising_start();\n  return")]
        self.assertIn("addr.addr[0] += 1;", init)
        self.assertIn("sd_ble_gap_addr_set(&addr)", init)
