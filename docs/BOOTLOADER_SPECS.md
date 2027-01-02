# Bootloader specification (Heltec T114, nRF52840)

Implementation boundary of the GFSK DFU bootloader on the target. Wire framing and session rules: [GDFU RF protocol](PROTOCOL_DFU_GFSK.md). Lifecycle overview: [Architecture](ARCHITECTURE.md).

## Target and scope

- Board: Heltec T114 (nRF52840 with SX1262), `BOARD=heltec_t114`. `GFSK_DFU_REPEATER=1` compiles GFSK/USB; unset or `GFSK_DFU_REPEATER=0` compiles stock OTAFIX BLE/USB DFU. `promicro_nrf52840`, `wiscore_rak4631_board`, `wiscore_rak3401`, `sensecap_solar_p1`, `xiao_nrf52840_ble`, `xiao_nrf52840_ble_sense`, `wio_tracker_l1` and `heltec_t096` also define `SX1262_*` pins (from MeshCore variants) and build GFSK. All these boards are hardware-tested with GFSK. Other OTAFIX boards build stock BLE/USB only. Board notes: root README's supported-boards table. Optional `SX1262_RXEN_PIN` (high for RX, low for TX/sleep), `SX1262_POWER_EN_PIN` (high before reset), `SX1262_PA_SUPPLY_EN_PIN` (external PA supply, high before reset), `SX1262_PA_CSD_PIN`/`SX1262_PA_CTX_PIN` (KCT8103L chip enable and TX path control, held high) and `SX1262_PA_TX_GAIN_DB` (external PA gain the HAL subtracts from the requested TX power, so the requested power is the output power) cover non-T114 front ends; T114 defines none of them. `t1000_e` has an LR1110: its `board.mk` selects `gdfu_radio_hal_lr1110.c` with `GDFU_RADIO_HAL` and sets `GDFU_PROFILE_MIN=2`, so it accepts the 868 and 915 MHz profiles only. It builds the Companion Bootloader, not a repeater. The port still reads its pins from the `SX1262_*` names. `heltec_t096` also sets `GDFU_PROFILE_MIN=2`: its KCT8103L front end is built for 863–928 MHz, so CI builds only its 868 and 915 MHz repeater images. It has no Companion Bootloader; the proxy screen layout does not fit its 80-row panel.
- Application images, or SoftDevice and/or bootloader images (never both kinds in one session). An application session never writes the SoftDevice, bootloader, bootloader config, MBR parameters, bootloader settings, or application-data pages. A SoftDevice/bootloader session stages the image in bank 0 (erasing the application) and the MBR installs it after reboot, as with stock serial DFU.
- A received bootloader must contain the marker `GDFU-RF:b<GDFU_BOARD_ID>:p<GDFU_PROFILE>` of the running build. Only GFSK builds link the transport that carries it, so a stock BLE bootloader, another board or the other RF profile is NACKed 15 at `FINISH` and nothing is activated, unless `FINISH` carries the force bit for a deliberate downgrade.
- Single bank: the new image overwrites the running application in place. An interrupted update leaves no valid application; there is no rollback. Recovery is a fresh update from byte zero.

## Companion Bootloader

`GFSK_DFU_COMPANION=1` replaces the target receive path with the proxy sender (`src/proxy/`). Entry rules are the DFU-mode ones below; the DFU button is the intended trigger, except on boards with `BOARD_NO_DFU_BUTTON`, where the installed firmware requests it through `GPREGRET`. The proxy runs from `main.c` (`proxy_run`), never through the DFU engine, so it cannot write the application region. BLE: S140 peripheral named `GDFU 0xCDDEEFF`, where `src/proxy/ble_name.c` writes the last 7 hex digits of advertised address `AA:BB:CC:DD:EE:FF` in uppercase, as the ESP32 proxy does. The status page title shows the same name. It exposes characteristics `0001`–`0032` of `gdfu-proxy/docs/PROTOCOL_BLE.md`, MTU 247, including `0021` (`TARGET_AUTH`) with the challenge and key fingerprint of the selected target ([authenticated transfer](PROTOCOL_AUTH.md#proxy-changes)); the file group `0040`–`0043` is absent. RF: profile and TX power come from `RADIO_CONFIG`/`TX_POWER` writes (boot: profile 1, 10 dBm, not persisted), rejected with `BUSY` during a session. Timings match the ESP32 proxy (1 s per attempt for START with 60 attempts, SET_TX_POWER with 25 and FINISH with 10, DATA 100 ms per attempt with 40 attempts, 8-chunk queue, 15 s discovery TTL, 1 s discovery republish). With a target that announces the fast link it offers it in `SET_TX_POWER` and, once agreed, sends `DATA` in bursts of 4 (`docs/PROTOCOL_DFU_GFSK.md`, Fast link). `FINISH_DFU` (opcode `5`) takes an optional flags byte. A nonzero byte goes out as the 1-byte `FINISH` payload, otherwise `FINISH` is empty. Exit is a reset, or the `REBOOT_TO_APP` command (opcode `6` on `0030`, a Companion Bootloader extension to `PROTOCOL_BLE.md`): accepted only when no command or session is running (otherwise status `BUSY`), it waits 100 ms for the write response, disconnects, puts the SX1262 to sleep, sets `GPREGRET` to `DFU_MAGIC_SKIP` and resets via the SoftDevice (at most 1 s after the write). The image drops the UF2 drive to fit 38 KB; CDC serial DFU remains for double reset and the `0x4E` magic. Host tests: `tests/test_gdfu_proxy.c`, `tests/test_gdfu_proxy_state.c`, `tests/test_gdfu_radio_hal.c`, `tests/test_screen_proxy.c`, `tests/test_ble_name.c`.

## Profile selection

The RF profile is compile-time: `GDFU_PROFILE=1` (433.175 MHz) `GDFU_PROFILE=2` (864.100 MHz) or `GDFU_PROFILE=3` (915.000 MHz). One profile per build; `gdfu_config.h` maps it to `GDFU_FREQUENCY_HZ` and rejects any other value at compile time. A `START` whose header profile differs from the compiled profile is refused, and in repeater builds the radio HAL itself refuses to tune to another profile (`gdfu_radio_configure`), so no frame and no code path retunes a repeater at runtime; only flashing a bootloader built for another band changes it. TX power has a 10 dBm floor and a 22 dBm ceiling enforced by `SET_TX_POWER` and again by the HAL; every radio (re)init returns to 10 dBm. Both are pinned by `_Static_assert` in `gdfu_config.h` and by `tests/test_gdfu_radio_fixed_profile.c`. Radio framing for all profiles: [GDFU RF protocol](PROTOCOL_DFU_GFSK.md).

## Entry into GFSK DFU

On reset the bootloader enters GFSK radio DFU when an update is requested — no valid application, DFU button (never read on boards with `BOARD_NO_DFU_BUTTON`, e.g. `wiscore_rak3401`), or `GPREGRET` magic `0xA8` (`DFU_MAGIC_OTA_RESET`) / `0xB1` — unless USB DFU was selected. USB DFU stays available in every GFSK build and takes precedence when chosen: double-reset, `0x4E` (serial-only), or `0x57` (UF2) select it. These magics are the recovery entry when RF operation is impossible.

While advertising, the target beacons every 5 s with its stable target ID (low 32 bits of the BLE MAC, FICR `DEVICEADDR[0]`; zero remapped to `0x01020304`). The ID survives reboots. The beacon also carries the board ID set in `board.mk`. [PROTOCOL_DFU_GFSK.md](PROTOCOL_DFU_GFSK.md#board-ids) lists the IDs. After a timeout, validation failure, or `ABORT` the target clears volatile session state and returns to advertising; on `FINISH` success it activates the image and reboots into the application.

If the target accepts no `START` within 10 minutes of entering GFSK DFU and the application is valid, the target writes `DFU_MAGIC_SKIP`, `0x6D`, to `GPREGRET` and reboots into the application. The first `START` that the target accepts disables this timeout until the next reset, because it erases the application slot. A refused `START` erases nothing and does not affect the timeout. A target without a valid application keeps advertising.

## Radio ownership

The bootloader owns the SX1262 over SPI (pins in each board's `board.h`, e.g. `src/boards/heltec_t114/board.h`). Default TX power is 10 dBm; a session-bound `SET_TX_POWER` (10–22 dBm) overrides it for one session, and every recovery reapplies the compiled 10 dBm default. Regulatory compliance for either frequency is the deployer's responsibility. The radio keeps its TCXO running outside sleep, and the target announces the fast link in its beacon; a proxy that agrees to it gets faster replies and may send `DATA` in bursts (`docs/PROTOCOL_DFU_GFSK.md`, Fast link).

## START acceptance and flash protection

Two checks bound every session:

1. Transport check (`dfu_transport_radio.c`): the update mode must be `0x04` (application), `0x01` (SoftDevice) or `0x03` (SoftDevice and bootloader). The transport refuses `0x02` alone (bootloader-only, the `_nosd` package), because USB stages that image after the application while the radio transport validates at bank 0. Each declared size must be non-zero exactly when its mode bit is set, the application size must be zero in SoftDevice/bootloader mode, and each size is bounded (`DFU_IMAGE_MAX_SIZE_FULL`, bootloader `DFU_BL_IMAGE_MAX_SIZE`).
2. DFU-core check (`dfu_single_bank.c`): image sizes must be word-aligned, and the total image size must not exceed `DFU_IMAGE_MAX_SIZE_FULL = (0xF4000 − 0x26000) − 0xA000 = 0xC4000` bytes (s140 6.1.1; the start follows the installed SoftDevice) (application region minus the 40 KiB application-data reserve).

Violations answer `NACK` 8 before anything is erased.

## Fresh-session erase

On every accepted `START`, before its ACK, the bootloader erases every 4 KiB page covering the declared image size, starting at `DFU_BANK_0_REGION_START` = `0x00026000`. It is not the whole application region — only the pages the declared image will occupy. At roughly 85 ms per page, the validated 444,052-byte image (109 pages) erases in about 9 s, within the 15 s that the proxy waits after its last `START`. The maximum allowed `0xC4000` image occupies `0xC4000 / 0x1000 = 196` pages and takes about 16.7 s at that estimate, longer than that wait, so this image needs one of the earlier `START` frames to arrive. The up-front erase guarantees a failed session can leave no programmed bits under the next one (nRF52 flash cannot flip a programmed zero back to one).

## Metadata and postvalidation

- The first `DATA` frame carries the Nordic init packet. The target requires `device_type` 82 (`0x52`) and a matching SoftDevice FWID (`0xFFFE` matches any).
- Subsequent `DATA` frames carry word-aligned image bytes, accepted only at the confirmed offset.
- SoftDevice/bootloader packages carry `device_revision` 52840, the Adafruit unlock value the DFU core requires for those modes.
- `FINISH` verifies the final Nordic CRC16 over the received image and the metadata (plus the bootloader marker when a bootloader is included), then activates the image in bootloader settings and reboots.

## Device key

A repeater build reads the key slots in UICR (`0x10001080`) once when it enters radio DFU and never writes them. The firmware writes them, or SWD on a bench node. With a key, the target accepts only updates sealed with it. The rules are in [authenticated transfer](PROTOCOL_AUTH.md), and `src/radio/gdfu_auth.c` holds the slot selection and cryptography. If a slot is damaged and none is valid, the target refuses every radio update until a new key is set or the slots are cleared. Without a key, nothing changes on the air. AES and random numbers come from the ECB and RNG peripherals, which are free because the repeater build never enables the SoftDevice. The Companion Bootloader has no key code. USB DFU ignores the key.

Repeater images carry the text `GDFU-AUTH1`. A target with a key refuses a bootloader without it (`NACK` 15) unless the sealed `START` allows it.

## Flash layout (nRF52840)

Application start is `CODE_REGION_1_START`, i.e. the installed SoftDevice end read at runtime; addresses below are for s140 6.1.1.

| Range | Content |
|---|---|
| `0x00000000–0x00001000` | MBR |
| `0x00001000–0x00026000` | SoftDevice (s140 6.1.1; 7.3.0 on XIAO, XIAO Sense, P1, Wio Tracker L1 and T1000-E ends at `0x00027000`) |
| `0x00026000–0x000EA000` | Application |
| `0x000EA000–0x000F4000` | Application data (reserved by DFU: `0xA000`) |
| `0x000F4000–0x000FD800` | Bootloader |
| `0x000FD800–0x000FE000` | Bootloader config |
| `0x000FE000–0x000FF000` | MBR parameters |
| `0x000FF000–0x00100000` | Bootloader settings |

Session timeouts mirror the RF contract: 30-second active-session timeout (measured from the last frame of the session), `DATA` receive window 2 s (the proxy resends a lost `DATA` after 100 ms), control frames 10 s, `START` repeated by the proxy each second for 60 s, then a 15 s wait for its ACK.

## Build commands and artifacts

```sh
# GFSK/USB DFU
make -C bootloader -B BOARD=heltec_t114 GFSK_DFU_REPEATER=1 GDFU_PROFILE=1 elf
make -C bootloader -B BOARD=heltec_t114 GFSK_DFU_REPEATER=1 GDFU_PROFILE=2 elf
make -C bootloader -B BOARD=heltec_t114 GFSK_DFU_REPEATER=1 GDFU_PROFILE=3 elf

# Companion Bootloader (one image, profile chosen by the app)
make -C bootloader -B BOARD=heltec_t114 GFSK_DFU_COMPANION=1 elf
# Stock OTAFIX BLE/USB DFU (default; explicit 0 is equivalent)
make -C bootloader -B BOARD=heltec_t114 elf
make -C bootloader -B BOARD=heltec_t114 GFSK_DFU_REPEATER=0 elf
```

Needs `gcc-arm-none-eabi`. Outputs under `_build/build-heltec_t114-profile<N>/`: `heltec_t114_repeater-<git>.out` and `.hex`, `..._nosd.hex`, `update-..._nosd.uf2`, the bootloader-only DFU package `..._nosd.zip`, and the merged SoftDevice image `..._s140_6.1.1.hex` / `.zip` (MBR 2.4.1; the ZIP is built with adafruit-nrfutil, `--dev-type 0x0052 --dev-revision 52840`). CI builds the three GFSK profiles and the Companion Bootloader image for `heltec_t114`; it never flashes hardware.

## Source and test ownership

- `src/radio/`: `dfu_transport_radio.c` (GDFU transport), `gdfu_frame.c` (codec), `gdfu_state.c` (session rules), `gdfu_radio_hal.c` (SX1262 SPI driver), `gdfu_radio_hal_lr1110.c` (LR1110 SPI driver), `gdfu_config.h` (profile and timing constants).
- `lib/sdk11/components/libraries/bootloader_dfu/`: SDK11 DFU core — `dfu_single_bank.c` (size checks, up-front erase), `dfu_types.h` (region constants).
- `src/dfu_init.c`: init-packet validation and CRC16 postvalidation.
- Host tests (`python3 -m unittest discover -s tests -p 'test_*.py'`): `test_protocol.py` and `test_fault_injection.py` (reference codec in `tests/protocol.py` against `tests/test-vectors.json`), `test_bootloader_state.py` (profile/session guards, C codec against the canonical vectors through the generated `tests/gdfu_test_vectors.h`), `test_bootloader_make.py`, `test_radio_source.py`, `test_protocol_coverage.py`. C unit tests: `tests/*.c`.
