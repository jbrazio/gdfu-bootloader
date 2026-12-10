from pathlib import Path
import unittest

class ProxyUuidTests(unittest.TestCase):
    def test_suffix_uses_vendor_base_not_softdevice_short_uuid(self):
        source = (Path(__file__).parents[1] / "src/proxy/ble_proxy.c").read_text()
        self.assertIn("base.uuid128[0] = (uint8_t) id;", source)
        self.assertIn("base.uuid128[1] = (uint8_t)(id >> 8);", source)
        self.assertIn(".uuid = 0x2a10", source)

    def test_address_differs_from_bonded_companion(self):
        source = (Path(__file__).parents[1] / "src/proxy/ble_proxy.c").read_text()
        init = source[source.index("uint32_t ble_proxy_init"):source.index("advertising_start();\n  return")]
        self.assertIn("addr.addr[0] += 1;", init)
        self.assertIn("sd_ble_gap_addr_set(&addr)", init)
