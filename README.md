# GDFU Bootloader

## GDFU ecosystem

### About GDFU

GDFU updates firmware on nRF52840 targets over a GFSK radio link. The application connects to a proxy over BLE. The proxy sends the firmware to the target bootloader, so the phone or computer stays near the proxy rather than the target.

### Projects

| Project | Role |
| --- | --- |
| [GDFU Application](https://github.com/jbrazio/gdfu) | Web and mobile client for discovering targets and managing firmware updates |
| [GDFU Proxy](https://github.com/jbrazio/gdfu-proxy) | ESP32 firmware bridging BLE to the GFSK radio link |
| [GDFU Bootloader](https://github.com/jbrazio/gdfu-bootloader) | nRF52840 bootloader receiving and installing target firmware, and the Companion Bootloader |

### How it works

```text
Application ── BLE ── Proxy ── GFSK radio ── Target bootloader
```

1. Install the GDFU bootloader on a supported target, and set up one of the two [proxy options](#proxy-options).
2. Set the proxy and target to the same radio profile. Use hardware suited to that frequency and follow local radio regulations.
3. Put the target into DFU mode, open the application, and connect to the proxy.
4. Select the discovered target and a compatible firmware package, then start the update and monitor its progress.

### Proxy options

The proxy can run on either of two kinds of device.

- **Standalone proxy.** A dedicated ESP32 board running the [GDFU Proxy](https://github.com/jbrazio/gdfu-proxy) firmware. It can store firmware packages on the board. See its [supported hardware](https://github.com/jbrazio/gdfu-proxy#supported-hardware).
- **Companion Bootloader.** Your own nRF52840 companion radio running the [Companion Bootloader](https://github.com/jbrazio/gdfu-bootloader#companion-bootloader) from GDFU Bootloader. Hold the DFU button at reset to start it. On boards without a DFU button (RAK3401 1W), only the application can start it, e.g. MeshCore `start ota`. A plain reset runs your companion firmware as before. The board stores no packages, so the application sends each one from the phone or computer.

Boards that run the Companion Bootloader:

| Board | Radio | Image | Validation |
| --- | --- | --- | --- |
| Heltec T114 | SX1262 | `heltec_t114_companion-<version>` | Hardware-validated |
| Seeed Wio Tracker L1 | SX1262 | `wio_tracker_l1_companion-<version>` | Build-tested |
| RAKwireless RAK3401 1W | SX1262 | `wiscore_rak3401_companion-<version>` | Build-tested; no DFU button, start it from the application |

One image covers the 433, 868 and 915 MHz profiles, but the board's antenna and RF front end decide which bands actually work.

## About this module

GDFU Bootloader adds an SX1262 GFSK radio transport to an nRF52840 DFU bootloader. A target in DFU mode beacons over the radio and receives firmware from a GDFU proxy.

It is a fork of [OTAFIX](https://github.com/oltaco/Adafruit_nRF52_Bootloader_OTAFIX) by [Huw Duddy, oltaco](https://github.com/oltaco), based on the [Adafruit nRF52 Bootloader](https://github.com/adafruit/Adafruit_nRF52_Bootloader) by Adafruit Industries. Imported from OTAFIX commit `3a75482e17680169edd86760d122a154b1620c4d`; see [IMPORT.md](IMPORT.md).

### Key features

- Target discovery beacons that carry the board ID, and GFSK firmware reception through a GDFU proxy.
- Framed radio protocol with CRC checks, acknowledgements, retries, and session validation.
- USB DFU with either GFSK or stock OTAFIX BLE. Each image includes one OTA transport.
- Companion Bootloader: the board itself bridges BLE to GFSK, so the mobile app can update other targets with no ESP32 in between.
- Bootloader HEX, UF2 update, and SoftDevice-merged HEX and DFU ZIP artifacts.

### Supported hardware

- Hardware-tested with GFSK: `heltec_t114`.
- Build-tested with GFSK: `promicro_nrf52840`, `wiscore_rak4631_board`, `wiscore_rak3401`, `sensecap_solar_p1`, `xiao_nrf52840_ble`, `xiao_nrf52840_ble_sense`.
- Other boards build stock BLE/USB DFU with `GFSK_DFU_REPEATER=0`; see [board definitions](src/boards/).

GFSK requires an SX1262 connected using the board's `SX1262_*` pin definitions. Optional `SX1262_RXEN_PIN` and `SX1262_POWER_EN_PIN` support board-specific radio front ends. A successful build does not confirm that the board has a radio or that DFU works on the hardware.

#### Radio profiles

| `GDFU_PROFILE` | Frequency | Default |
| --- | --- | --- |
| `1` | 433.175 MHz | Yes |
| `2` | 864.1 MHz | No |
| `3` | 915 MHz | No |

All profiles use GFSK at 80 kbps, 28 kHz deviation, 187.2 kHz RX bandwidth, and a 32-bit preamble. The proxy and bootloader must use matching settings. Select the bootloader profile at build time, for example:

```bash
make BOARD=heltec_t114 GFSK_DFU_REPEATER=1 GDFU_PROFILE=2 all
```

A repeater keeps that band for life. The radio code refuses any other profile at runtime, so nothing a proxy sends can retune it; only a new bootloader image changes the band. The same code keeps TX power between 10 and 22 dBm, and a session that asks for less is refused. The Companion Bootloader is the exception: it follows the profile and power the app selects.

### Updating an installed bootloader

Each release ships two DFU packages per board and band. Which one to use depends on how you reach the board.

| Path | Package | Firmware afterwards |
| --- | --- | --- |
| Radio, through a GDFU proxy and the app | `<board>_repeater-<version>_<band>_s140_6.1.1.zip` | Erased. Reflash it over USB or SWD. |
| USB serial DFU (`adafruit-nrfutil dfu serial`, meshcore.pt flasher) | `<board>_repeater-<version>_<band>_nosd.zip` | Kept, with its settings, when it leaves room below `0xD0000`. |

The radio path accepts the SoftDevice package only. A `_nosd.zip` sent over radio is refused with NACK 8 before the target erases anything, because the radio transport validates at bank 0 while USB stages the bootloader after the firmware. Bootloaders 2026.12.2 and 2026.12.3 accepted it and failed at the end with NACK 15 instead.

The app reads the board and band marker from the package and warns before flashing one built for another board or band; you can force it. After a radio update the app listens for the new bootloader's beacon to confirm the reboot. A bootloader forced onto another band or board cannot be heard on the old one and is reported as unverified.

For USB, put the board in serial DFU mode (double-press reset, or let the firmware set the `GPREGRET` magic) and flash with `adafruit-nrfutil dfu serial -pkg <file>_nosd.zip -p /dev/ttyACM0 -b 115200 --singlebank`. The `update-<version>_nosd.uf2` file also works from the mounted drive but erases the firmware.

### Documentation

- [GDFU RF protocol](docs/PROTOCOL_DFU_GFSK.md).
- [Architecture](docs/ARCHITECTURE.md).
- [Bootloader specification](docs/BOOTLOADER_SPECS.md).

- [Frame definitions and NACK codes](src/radio/gdfu_frame.h) and [wire codec](src/radio/gdfu_frame.c).
- [Session rules](src/radio/gdfu_state.h) and [state implementation](src/radio/gdfu_state.c).
- [Radio profiles, limits, and timeouts](src/radio/gdfu_config.h).
- [Nordic DFU transport integration](src/radio/dfu_transport_radio.c) and [SX1262 HAL](src/radio/gdfu_radio_hal.c).
- [Upstream import details](IMPORT.md).

### Companion Bootloader

`GFSK_DFU_COMPANION=1` builds the Companion Bootloader instead of the repeater (target) one. The two flags are exclusive. Hold the DFU button while resetting and the board advertises as `GDFU 0x` and the last 7 hex digits of its BLE address, e.g. `GDFU 0xAFEBEEF` for `F0:0D:CA:FE:BE:EF`, with the same BLE service as the ESP32 proxy; connect from the GDFU app and pick the target and radio profile there. Boards without a user button (`BOARD_NO_DFU_BUTTON`, e.g. `wiscore_rak3401`) never read a pin at reset; there the Companion Bootloader starts only when the application asks for OTA DFU through `GPREGRET` (MeshCore `start ota`) or when no valid application is installed. The profile is not compiled in: one `<board>_companion-<version>` image covers 433, 868 and 915 MHz, but the board's antenna and RF front end still decide which bands work. A plain reset runs the installed application as usual.

What the Companion Bootloader image does not have: file storage (the app shows no storage page), the UF2 drive (flash the board over SWD or with `adafruit-nrfutil` over USB serial), and the target receive path. Double reset or the serial `GPREGRET` magic still enters USB DFU to reflash the board. Boards with a screen show the companion state, selected target, frequency, queue depth and update progress.

```bash
make BOARD=heltec_t114 GFSK_DFU_COMPANION=1 all
make BOARD=heltec_t114 GFSK_DFU_COMPANION=1 SERIAL=/dev/ttyACM0 flash-dfu
```

### Build and flash

Initialise submodules after cloning:

```bash
git submodule update --init --recursive
```

Requires `arm-none-eabi-gcc`, Python 3 with `intelhex`, and `adafruit-nrfutil` for DFU packages. CI uses GCC 12.3.Rel1.

```bash
pip3 install adafruit-nrfutil intelhex
make BOARD=heltec_t114 GFSK_DFU_REPEATER=1 all   # GFSK target + USB DFU
make BOARD=heltec_t114 GFSK_DFU_COMPANION=1 all  # Companion Bootloader + USB serial DFU
make BOARD=heltec_t114 GFSK_DFU_REPEATER=0 all   # stock OTAFIX BLE + USB DFU
```

Build output goes in `_build/build-<board>[-gfsk|-proxy][-profile<N>]-<version>/`. `make ... copy-artifact` copies them to `_bin/<board>/`.

Choose the flashing method supported by your device:

```bash
make BOARD=heltec_t114 GFSK_DFU_REPEATER=1 flash-uf2                     # mounted bootloader drive
make BOARD=heltec_t114 GFSK_DFU_REPEATER=1 SERIAL=/dev/ttyACM0 flash-dfu # USB CDC serial DFU
make BOARD=heltec_t114 GFSK_DFU_REPEATER=1 flash                         # SWD via nrfjprog
```

SWD also supports `FLASHER=pyocd`. A blank target needs an initial SWD installation; UF2 and serial DFU updates require a compatible bootloader already installed.

### Testing

Run host-side protocol and session tests without target hardware:

```bash
cc -Isrc/radio -Itests tests/test_gdfu_frame.c src/radio/gdfu_frame.c -o /tmp/gdfu-frame-test && /tmp/gdfu-frame-test
cc -Isrc/radio tests/test_gdfu_state.c src/radio/gdfu_state.c src/radio/gdfu_radio_profile.c -o /tmp/gdfu-state-test && /tmp/gdfu-state-test
python3 -m unittest discover -s tests -p 'test_*.py'
```

To test the complete update path, flash the bootloader and a matching proxy, then discover the target and transfer a compatible firmware package using GDFU Application. Host tests do not validate radio wiring or flash operations on hardware.

## Versioning

The root `VERSION` file holds the release version, in the form `YYYY.M.K` or `YYYY.M.K-rcN`. Nothing increments it; edit it by hand.

| Push to | `VERSION` | Result |
|---|---|---|
| `dev` | `2026.11.1-rc2` | Pre-release `v2026.11.1-rc2-<short SHA>`, if no tag starts with `v2026.11.1-rc2` yet |
| `dev` | `2026.11.1` | Skipped |
| `master` | `2026.11.1` | Release `v2026.11.1`, if that exact tag does not exist yet. Earlier RC tags do not block it |
| `master` | `2026.11.1-rc2` | Skipped |

A skipped push still runs the host tests, but builds and publishes nothing. To publish another candidate, change `rc2` to `rc3`. To publish the final release, remove the `-rcN` suffix and merge to `master`.

**Run workflow** (`workflow_dispatch`) skips these checks. It deletes any existing release with the computed tag, force-moves the tag to the current commit and publishes again. On `master` this replaces a published production release.

The firmware label adds the `gdfu-` prefix, for example `gdfu-2026.11.1` or `gdfu-2026.11.1-rc2-a1b2c3d`. MeshCore firmware uses this prefix to recognise the bootloader. A dirty working tree adds `-dirty`; staged, unstaged and untracked files count, ignored build output does not. The numeric version stored for applications (`MK_BOOTLOADER_VERSION`) ignores the RC suffix.

For detached local checkouts, set `GDFU_BUILD_BRANCH=dev` to select the development format. Record changes in [CHANGELOG.md](CHANGELOG.md): pre-releases use the `[Unreleased]` section, releases the section named after the version.

## Licensing

Copyright (c) 2026 João Brázio. Licensed under the MIT license. See [LICENSE](LICENSE). Vendored libraries keep their own licenses:

- `lib/nrfx/`, Nordic Semiconductor, BSD-3-Clause.
- `lib/tinyusb/`, MIT.
- `lib/uf2/`, Microsoft, MIT.
- `lib/SEGGER_RTT/`, SEGGER license.
- `lib/sdk*/`, Nordic Semiconductor SDK license.
