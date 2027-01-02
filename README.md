# GDFU Bootloader

GDFU Bootloader lets a supported nRF52840 radio receive firmware updates over a radio link. A bootloader is a small program that starts before the radio firmware and can install updates. DFU means Device Firmware Update.

The radio that receives an update is the **target**. The GDFU app sends a firmware package through a nearby **proxy**, which sends it to the target bootloader.

```text
GDFU app → Bluetooth → Proxy → Radio link → Target bootloader
```

## Choose the correct bootloader role

- Install the **target bootloader** on each radio you want to update. Its packages use the `repeater` name.
- Install the **Companion Bootloader** on a supported personal radio only if you want that radio to act as the proxy. It sends updates to other targets. It is not the target receive bootloader.

There are two ways to provide the proxy:

- **A. Use a standalone proxy.** Install GDFU Proxy on a separate ESP32 radio board. Follow its [hardware list](https://github.com/jbrazio/gdfu-proxy/blob/dev/README.md#supported-hardware) and [installation instructions](https://github.com/jbrazio/gdfu-proxy/blob/dev/README.md#installation). It can store firmware packages.
- **B. Use your personal radio.** Install the special [Companion Bootloader](#companion-bootloader). Hold the DFU button while resetting the radio to start companion DFU mode. The RAK3401 1W has no DFU button; start it from firmware that has an OTA command, such as ZephCore (`start ota`). MeshCore companion firmware does not have this command. A normal reset runs its installed firmware. The app sends each package because this bootloader has no package storage.

Both options need a target with its own GDFU target bootloader. Preparing the proxy alone is not enough.

## Supported and tested firmware

GDFU supports firmware updates for [MeshCore LusoFW](https://github.com/Meshcore-Portugal/lusofw), [official MeshCore from meshcore.io](https://meshcore.io/), [ZephCore](https://github.com/liquidraver/ZephCore) and [Meshtastic](https://meshtastic.org/).

Choose a compatible package for the target's exact board and role. Testing these firmware families does not mean that every board or release has been tested. A successful software build does not confirm that radio updates work on a board.

## Before you start

Check the [hardware list](#supported-hardware) before downloading an image. You need a USB data cable, a computer, the correct image for the board and role, and antennas for the selected frequency band. A blank target also needs an SWD debugger.

Back up the radio's firmware and configuration. Some installation methods erase the installed firmware. Follow local radio regulations and keep both radios powered during an update.

<a id="installation"></a>

## Step 1. Install the target bootloader

1. Identify the target's exact board model and check its validation status in the [hardware list](#supported-hardware).
2. Connect it to the computer with a USB data cable and open the [meshcore.pt bootloader flasher](https://www.meshcore.pt/en/tools/bootloader).
3. Select the GDFU target bootloader for that board. Choose the `repeater` role, not `companion`.
4. Select a band that matches the radio hardware, antenna and local regulations. The installed target image fixes the GDFU band. Changing the proxy profile cannot change it.
5. Follow the flasher prompts to select the USB port and install the image. If no matching image or compatible USB update path is available, stop and use [Build and flash](#build-and-flash). Do not select another board's image. A blank target needs its first installation over SWD.
6. If installation erased the radio firmware, install compatible firmware before normal use. Use the separate [meshcore.pt firmware flasher](https://www.meshcore.pt/en/tools/flasher) where supported, or the firmware project's USB or SWD instructions.

For an already installed bootloader, first read [Updating an installed bootloader](#updating-an-installed-bootloader). The radio and USB packages are not interchangeable.

## Step 2. Prepare the proxy

For option A, open the [meshcore.pt firmware installer](https://www.meshcore.pt/en/tools/flasher), select your board, and choose **GDFU Proxy** if it is available. Follow the installation prompts. If your board has no GDFU Proxy option, use the manual instructions in [standalone proxy setup](https://github.com/jbrazio/gdfu-proxy/blob/dev/README.md#installation).

For option B, follow [Companion Bootloader](#companion-bootloader) below. Do not replace the target bootloader with the Companion Bootloader.

<a id="setup"></a>

## Step 3. Connect and update

1. Enable Bluetooth and open GDFU on Android or iOS. Allow the requested permissions.
2. Power the ESP32 proxy, or hold the personal radio's DFU button while resetting it to start companion DFU mode. On a RAK3401 1W, send `start ota` to its ZephCore firmware instead.
3. Scan and connect from within GDFU. Select the proxy name, which starts with `GDFU 0x`.
4. Set the proxy's radio profile to match the target bootloader's band.

> **Android with an ESP32 proxy:** If Android shows a Bluetooth pairing request while connecting in GDFU, cancel the pairing request. Then continue in GDFU. Accepting the request can leave GDFU connected without radio-profile controls or discovered targets.

This Android warning applies to the ESP32 proxy, not the Companion Bootloader.

5. On the target, hold the DFU button while resetting it to enter radio DFU mode. Double reset selects USB DFU instead. A RAK3401 1W has no DFU button; send `start ota` to its firmware. This needs ZephCore, or a MeshCore repeater, room server or sensor build that includes [meshcore-dev/MeshCore#3938](https://github.com/meshcore-dev/MeshCore/pull/3938) (in MeshCore `dev`, not yet in its default branch).
6. In GDFU, select **Discover targets** and choose the correct board.
7. Select compatible firmware from the app's library or import a compatible Nordic DFU ZIP package. Check the exact board and role before starting.
8. Start the update. Keep the app connected and both radios powered. Wait for the result, then check the target's firmware.

The app must stay within Bluetooth range of the proxy. The target must be within radio range of the proxy. GDFU uses its own GFSK link, not MeshCore or Meshtastic mesh routing. If discovery fails, check DFU mode, power, antennas and matching profiles, then try with the radios closer together.

For app controls and package requirements, see the [GDFU app guide](https://github.com/jbrazio/gdfu/blob/master/README.md#step-3-connect-the-app-to-the-proxy).

## Bootloader functions

GDFU Bootloader adds a GFSK radio transport for the SX1262 and LR1110 to an nRF52840 DFU bootloader. A target in DFU mode beacons over the radio and receives firmware from a GDFU proxy.

It is a fork of [OTAFIX](https://github.com/oltaco/Adafruit_nRF52_Bootloader_OTAFIX) by [Huw Duddy, oltaco](https://github.com/oltaco), based on the [Adafruit nRF52 Bootloader](https://github.com/adafruit/Adafruit_nRF52_Bootloader) by Adafruit Industries. Imported from OTAFIX commit `3a75482e17680169edd86760d122a154b1620c4d`; see [IMPORT.md](IMPORT.md).

- Target discovery beacons that carry the board ID, and GFSK firmware reception through a GDFU proxy.
- Framed radio protocol with CRC checks, acknowledgements, retries, and session validation.
- USB DFU with either GFSK or stock OTAFIX BLE. Each image includes one OTA transport.
- Companion Bootloader: the board itself bridges BLE to GFSK, so the mobile app can update other targets with no ESP32 in between.
- Bootloader HEX, UF2 update, and SoftDevice-merged HEX and DFU ZIP artifacts.

<a id="supported-hardware"></a>

## Supported hardware

- Hardware-tested with GFSK: `heltec_t114`, `heltec_t096`, `promicro_nrf52840`, `wiscore_rak4631_board`, `wiscore_rak3401`, `sensecap_solar_p1`, `xiao_nrf52840_ble`, `xiao_nrf52840_ble_sense`, `wio_tracker_l1`, `t1000_e`.
- Builds with GFSK, not yet tested on hardware: `thinknode_m6`.
- Other boards build stock BLE/USB DFU with `GFSK_DFU_REPEATER=0`; see [board definitions](src/boards/).

GFSK requires an SX1262 connected using the board's `SX1262_*` pin definitions. Optional `SX1262_RXEN_PIN`, `SX1262_POWER_EN_PIN`, `SX1262_PA_SUPPLY_EN_PIN`, `SX1262_PA_CSD_PIN` and `SX1262_PA_CTX_PIN` support board-specific radio front ends. `SX1262_PA_TX_GAIN_DB` states an external PA's gain; the HAL subtracts it from the requested TX power, so the power you request is the power at the antenna. The Seeed SenseCAP T1000-E has an LR1110 instead. It runs only the [Companion Bootloader](#companion-bootloader), on 868 and 915 MHz. The Heltec Mesh Node T096 front end is built for 863–928 MHz, so it builds repeater images for 868 and 915 MHz only, no 433 MHz. The Elecrow ThinkNode M6 is sold for 868 and 915 MHz, so it has no 433 MHz image either. `SX1262_TCXO_VOLTAGE` in `board.mk` sets the TCXO voltage code for boards that do not use 1.8 V. A successful build does not confirm that the board has a radio or that DFU works on the hardware.

### Radio profiles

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

<a id="updating-an-installed-bootloader"></a>

## Updating an installed bootloader

A bootloader update is different from a normal firmware update. Back up the target before you continue.

1. Check the target's board, installed bootloader and band.
2. Choose the package for the connection method in the table below. Do not send a USB-only package over radio.
3. Plan how to restore the radio firmware if the method erases it. Keep USB or SWD access available.
4. Install the matching package, wait for the result, and check the new bootloader before normal use.

Each release ships two target DFU packages per board and band. Which one to use depends on how you reach the board.

| Path | Package | Firmware afterwards |
| --- | --- | --- |
| Radio, through a GDFU proxy and the app | `<board>_repeater-<version>_<band>_s140_6.1.1.zip` | Erased. Reflash it over USB or SWD. |
| USB serial DFU (`adafruit-nrfutil dfu serial`, meshcore.pt flasher) | `<board>_repeater-<version>_<band>_nosd.zip` | Kept, with its settings, when it leaves room below `0xD0000`. |

The radio path accepts the SoftDevice package only. A `_nosd.zip` sent over radio is refused with NACK 8 before the target erases anything, because the radio transport validates at bank 0 while USB stages the bootloader after the firmware. Bootloaders 2026.12.2 and 2026.12.3 accepted it and failed at the end with NACK 15 instead.

The app reads the board and band marker from the package and warns before flashing one built for another board or band; you can force it. After a radio update the app listens for the new bootloader's beacon to confirm the reboot. A bootloader forced onto another band or board cannot be heard on the old one and is reported as unverified.

For USB, put the board in serial DFU mode (double-press reset, or let the firmware set the `GPREGRET` magic) and flash with `adafruit-nrfutil dfu serial -pkg <file>_nosd.zip -p /dev/ttyACM0 -b 115200 --singlebank`. The `update-<version>_nosd.uf2` file also works from the mounted drive but erases the firmware.

## Technical reference

- [GDFU RF protocol](docs/PROTOCOL_DFU_GFSK.md).
- [GDFU authenticated transfer](docs/PROTOCOL_AUTH.md).
- [Architecture](docs/ARCHITECTURE.md).
- [Bootloader specification](docs/BOOTLOADER_SPECS.md).

- [Frame definitions and NACK codes](src/radio/gdfu_frame.h) and [wire codec](src/radio/gdfu_frame.c).
- [Session rules](src/radio/gdfu_state.h) and [state implementation](src/radio/gdfu_state.c).
- [Radio profiles, limits, and timeouts](src/radio/gdfu_config.h).
- [Nordic DFU transport integration](src/radio/dfu_transport_radio.c) and [SX1262 HAL](src/radio/gdfu_radio_hal.c).
- [Upstream import details](IMPORT.md).

<a id="companion-bootloader"></a>

## Companion Bootloader

This bootloader is for option B, the personal radio that sends updates to other targets.

| Board | Radio | Image | Validation |
| --- | --- | --- | --- |
| Heltec T114 | SX1262 | `heltec_t114_companion-<version>` | Hardware-tested |
| Seeed Wio Tracker L1 | SX1262 | `wio_tracker_l1_companion-<version>` | Hardware-tested |
| RAKwireless RAK3401 1W | SX1262 | `wiscore_rak3401_companion-<version>` | Hardware-tested at 868 MHz; no DFU button |
| Seeed SenseCAP T1000-E | LR1110 | `t1000_e_companion-<version>` | Hardware-tested at 868 and 915 MHz; no 433 MHz |

1. Back up the personal radio's firmware and configuration.
2. Connect it by USB and open the [meshcore.pt bootloader flasher](https://www.meshcore.pt/en/tools/bootloader).
3. Select the exact board and its GDFU Companion Bootloader. If a matching image or USB installation method is not available, use [Build and flash](#build-and-flash). Do not use a target `repeater` image for this role.
4. Follow the installation prompts. Restore compatible radio firmware if installation erased it.
5. Hold the DFU button while resetting to start companion DFU mode. On a T1000-E, turn the device off, then press its button to turn it on and keep holding it for 3 seconds. A short press starts the installed firmware. On a RAK3401 1W, send `start ota` to its ZephCore firmware, over USB or from the app's command line. MeshCore companion firmware does not have this command. Connect from GDFU and choose the target's radio profile.
6. Reset normally to return to the installed radio firmware, or use the app's Return to firmware button (`REBOOT_TO_APP`, command `6`) while no update is running.

For source builds, `GFSK_DFU_COMPANION=1` selects the Companion Bootloader instead of the target bootloader. Do not combine it with `GFSK_DFU_REPEATER=1`.

The Bluetooth name is `GDFU 0x` followed by the last 7 hex digits of the BLE address. For example, `F0:0D:CA:FE:BE:EF` gives `GDFU 0xAFEBEEF`. It uses the same [core BLE service as the ESP32 proxy](https://github.com/jbrazio/gdfu-proxy/blob/dev/README.md#ble-interface), without file storage. Boards with a screen show the companion state, selected target, frequency, queue depth and update progress.

One `<board>_companion-<version>` image covers the 433, 868 and 915 MHz profiles. The app selects the profile and TX power. The radio hardware and antenna must support the band you choose. The T1000-E starts at 868 MHz and refuses the 433 MHz profile.

The TX power in the app is the radio chip output. On a board with an external power amplifier, such as the RAK3401 1W, the amplifier adds gain, so the power at the antenna is higher. Take this into account for local power limits. The T096 repeater is different. It subtracts the 13 dB gain of its amplifier, so the power you select is approximately the power at its antenna.

Boards without a user button (`BOARD_NO_DFU_BUTTON`, e.g. `wiscore_rak3401`) never read a pin at reset. Their Companion Bootloader starts only when the firmware asks for OTA DFU through `GPREGRET`, or when no valid firmware is installed.

The Companion Bootloader has no UF2 drive and cannot receive target firmware updates over GDFU radio. Use SWD or `adafruit-nrfutil` over USB serial to flash it. Double reset, or the serial `GPREGRET` magic set by firmware, still enters USB DFU. The app does not show a storage page for this proxy.

```bash
make BOARD=heltec_t114 GFSK_DFU_COMPANION=1 all
make BOARD=heltec_t114 GFSK_DFU_COMPANION=1 SERIAL=/dev/ttyACM0 flash-dfu
```

## Development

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

**Warning:** with `nrfjprog`, `make flash` erases the UICR, which holds the [device key](docs/PROTOCOL_AUTH.md#key-storage-on-the-target). The node then accepts updates without a key until you set the key again.

SWD also supports `FLASHER=pyocd`. A blank target needs an initial SWD installation; UF2 and serial DFU updates require a compatible bootloader already installed.

### Testing

Run host-side protocol and session tests without target hardware:

```bash
cc -Isrc/radio -Itests tests/test_gdfu_frame.c src/radio/gdfu_frame.c -o /tmp/gdfu-frame-test && /tmp/gdfu-frame-test
cc -Isrc/radio -Itests tests/test_gdfu_auth.c src/radio/gdfu_auth.c -o /tmp/gdfu-auth-test && /tmp/gdfu-auth-test
cc -Isrc/radio tests/test_gdfu_state.c src/radio/gdfu_state.c src/radio/gdfu_radio_profile.c -o /tmp/gdfu-state-test && /tmp/gdfu-state-test
python3 -m unittest discover -s tests -p 'test_*.py'
```

To test the complete update path, flash the bootloader and a matching proxy, then discover the target and transfer a compatible firmware package using GDFU Application. Host tests do not validate radio wiring or flash operations on hardware.

## Licensing

Copyright (c) 2026 João Brázio. Licensed under the MIT license. See [LICENSE](LICENSE). Vendored libraries keep their own licenses:

- `lib/nrfx/`, Nordic Semiconductor, BSD-3-Clause.
- `lib/tinyusb/`, MIT.
- `lib/uf2/`, Microsoft, MIT.
- `lib/SEGGER_RTT/`, SEGGER license.
- `lib/sdk*/`, Nordic Semiconductor SDK license.
