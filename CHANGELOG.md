# Changelog

All notable changes to this project are documented in this file. Format inspired by [Keep a Changelog](https://keepachangelog.com/en/1.1.0/). Release versions use `YYYY.M.K` (candidates `YYYY.M.K-rcN`) and are maintained manually in `VERSION`.

## [Unreleased]

### Fixed

- A repeater that refuses an update before it erases anything now returns to its firmware after 10 idle minutes. Before, a wrong file such as `_nosd.zip`, or a wrong radio band, kept it in update mode and off the mesh until a reset or a valid update.

## [2026.12.4] - 2026-12-31

### Added

- Seeed SenseCAP T1000-E (`t1000_e`) now runs the Companion Bootloader, image `t1000_e_companion-<version>`. It is the first supported board with an LR1110 radio. It starts at 868 MHz, also supports 915 MHz, and refuses the 433 MHz profile. To enter it, turn the device off, then on, and hold the button for 3 seconds. Full radio updates at 868 and 915 MHz passed on hardware.
- RAKwireless RAK3401 1W (`wiscore_rak3401`) runs the Companion Bootloader, image `wiscore_rak3401_companion-<version>`. The board has no user button, so the Companion Bootloader starts when the installed firmware requests it (ZephCore `start ota`) or when no valid firmware is installed. A plain reset runs the installed firmware. Entry, return and full updates of a RAK4631 at 868 MHz tested on hardware.
- Authenticated and encrypted radio updates. A repeater that holds a 16-byte device key accepts an update only from an app with the same key, and refuses every other `START` with NACK 16 before it erases anything. The proxy only relays, so it never sees the key or the firmware. A repeater without a key works as before, with every released app and proxy. The Companion Bootloader passes the repeater's challenge to the app, which needs it for these updates, and marks protected repeaters in the target list. The beacon also announces that the repeater supports keys when none is set, so the app can tell it from an older bootloader. MeshCore and ZephCore cannot set the key yet. See [authenticated transfer](docs/PROTOCOL_AUTH.md).
- The USB product name now includes the bootloader version, for example `HT-n5262 gdfu-2026.12.4`. You can read the version with `lsusb` or in the browser's port list, also when the board shows no UF2 drive. On Linux, the bootloader's `/dev/serial/by-id/` path now changes with each version, so scripts should match the serial number instead.
- Seeed Wio Tracker L1 (`wio_tracker_l1`) now also builds the repeater bootloader for the 433, 868 and 915 MHz bands, image `wio_tracker_l1_repeater-<version>_<band>`.
- Fast link for GFSK updates. The repeater announces it in its beacon, and a proxy that supports it turns it on for the session. Both radios then keep their TCXO running, so a reply goes out 3 ms after a frame instead of about 8 ms, and the proxy sends data in bursts of 4 frames with one ACK. A 424 KB application streams in about 61 s instead of 100 s. The Companion Bootloader and the ESP32 proxy with an SX1262 support it. With an older proxy or bootloader on either end, the update uses the old link.
- The Companion Bootloader can return to the installed application over BLE. Write `6` (`REBOOT_TO_APP`) to the command characteristic while no update is running: the board closes the connection and boots the application, even if the DFU button is still held. During an update the command is refused with `BUSY`. With no valid application the board comes back up in the Companion Bootloader.
- Heltec Mesh Node T096 (`heltec_t096`) runs the GFSK repeater bootloader, image `heltec_t096_repeater-<version>_<band>` for the 868 and 915 MHz bands, board ID 10. The TX power you set is the output power at the antenna. Hardware-tested at 868 MHz.

### Changed

- Repeater builds refuse to retune the radio to another band at runtime; the band is fixed when the bootloader is built and only a new bootloader image changes it. The TX power floor of 10 dBm and the 10 dBm default are now asserted at compile time. The Companion Bootloader keeps following the app's profile and power.
- The target refuses bootloader-only packages (`_nosd.zip`) over radio with NACK 8, before it erases anything. Over radio, use the `_s140` package. It installs the SoftDevice and the bootloader and erases the firmware. `_nosd.zip` remains the USB serial path, and that path keeps the firmware. Bootloaders 2026.12.2 and 2026.12.3 accepted `_nosd.zip` over radio and then rejected it at the end with NACK 15 whenever DFU had installed the firmware.
- Updates through the Companion Bootloader start more reliably on a weak link. It now sends `START` every second, up to 60 times, instead of 5 times 15 s apart. The total stays at about 75 s, and the repeater still erases its flash only once per session. Works with every released repeater bootloader. Use app 2026.12.79 or later: older apps stop waiting after 25 s and give up sooner during the transfer. The error counter on the screen counts an unanswered `START` once, not once per try.
- Lost frames right after `START` and at the end of an update are repaired sooner. The Companion Bootloader now sends `SET_TX_POWER` every second, up to 25 times, instead of every 10 s, and `FINISH` every second, up to 10 times, instead of every 2 s. Works with every released repeater bootloader.
- The Companion Bootloader updates targets faster on a lossy link. When a data frame or its ACK is lost, it resends after 100 ms instead of 2 s, and tries up to 40 times (about 5 s) before reporting an error. Works with every released bootloader.

### Fixed

- All repeater and companion images now carry the GDFU copyright and site. The USB serial interface name shows them on every board, and so does `INFO_UF2.TXT` on repeaters. `INDEX.HTM` on the UF2 drive now opens meshcore.pt. The Wio Tracker L1 screen now shows `kasvoton . meshcore.pt`.
- BLE updates work again with the stock BLE/USB bootloader. Before, the bootloader crashed at the start of every BLE update and had already erased the first part of the firmware, so the board stayed in BLE update mode. Repeater and Companion Bootloader images are not affected.
- A fast BLE sender can no longer overrun the stock BLE/USB bootloader as easily. Up to 16 packets can wait for a flash write, and the bootloader writes them in the order they arrive. Before, new packets could overtake older ones after a page erase, and the update could stop with an error or a reset. Repeater and Companion Bootloader images are not affected.
- The repeater bootloader no longer hangs when USB DFU times out before a transfer starts. Before, the board stayed visible on USB but answered nothing until a hardware reset.
- RAK3401 1W: the repeater and companion bootloaders now switch on the 5 V supply of the external power amplifier before they use the radio. Before, nothing in the bootloader switched this supply on. They also no longer read the unconnected button pin at reset.
- Fast link updates could be very slow on some boards, because the repeater missed many frames that follow each other closely. On one Heltec T114 an update of a 445 KB image took more than 10 minutes and now takes less than 2. The repeater needs the new bootloader; a proxy update is not necessary.
- A repeater in update mode now recovers when its radio chip resets. Before, it stayed silent until someone reset the board, so a node without firmware could no longer be repaired over radio. It now configures the radio again within about 5 s, and an update in progress continues.
- Updates through ESP32 proxies up to 2026.12.3 could pause for 6 s, and the 2026.12.78 app then stopped with "RF transfer stalled" after the firmware was already erased. The repeater missed a resent frame that arrived just as it restarted its receiver, which it did every 2 s. It now keeps listening.
- A repeater no longer ends an update before the 30 s session timeout when it hears other radio traffic. Before, 15 frames in a row from other devices or reception errors ended the session, for example during a pause in the transfer, and the update had to start again after the firmware was already erased.
- Firmware can read the bootloader version again on the Pro Micro, SenseCAP Solar, RAK and XIAO boards. In 2026.12.4-rc4, `get bootloader.ver` returned `unknown` on these boards, and `start ota` treated GDFU as a stock BLE bootloader.
- A repeater waiting for an update now sends its beacon only every 5 s. Before, it also sent one after every radio frame it heard, which could block the replies of another repeater being updated nearby.
- The Companion Bootloader now passes on the "force" choice when you confirm an update to a bootloader for another board or band, or one without radio DFU. Before, the target erased its firmware, received the whole image and then rejected it with NACK 15.
- The Companion Bootloader now restarts its radio after 50 failed attempts in a row to start the receiver. Before, a blocked radio chip stopped target discovery until you reset the board or the radio. It also restarts the radio within about a second if the chip stops responding or resets itself while it listens for targets.
- The repeater bootloader now feeds a hardware watchdog that the application started. Before, firmware with a 30 s watchdog, such as current MeshCore development builds, reset the board after 30 s in radio DFU mode, which also stopped any update in progress.
- Cancelling an update from the app while the Companion Bootloader waits for a data ACK no longer reports IDLE when the target did not receive the ABORT. The ABORT is now retried up to 5 times within 4 s, and a late ACK to the cancelled data frame can no longer pass for the ABORT's ACK. Pressing "Try again" right after the cancel no longer stops these retries. Before, the target could keep its session open for 30 s and refuse a new update.
- On the fast link, a flash write failure in the middle of a 4-frame burst now reaches the app as error 11 (flash) instead of error 4 (session). The repeater holds the error until the end of the burst and writes nothing more from it.
- After the Companion Bootloader accepts `REBOOT_TO_APP`, it refuses further commands and radio settings with `BUSY` until it resets, so an update cannot start and then be cut off. The reset also keeps its 100 ms write-response delay when the millisecond clock reads zero.
- A USB bootloader-only update no longer writes the staged image over ZephCore's settings. The staging area ends at `0xD0000` instead of `0xD4000`. When the firmware leaves less than one bootloader of free flash below that address, the update erases the firmware, as before.
- SX1262 boards now calibrate image rejection for the band they use on the 433 and 868 MHz profiles. Before, 433 MHz used the 868 MHz calibration values, and the 868 MHz calibration range stopped just below the 864.1 MHz profile frequency. A bench test at 433 MHz showed no significant change in reception.
- The Companion Bootloader no longer freezes while a USB cable is connected. Before, a short drop of the USB power could stop it until a reset: it closed the connection and disappeared from Bluetooth. Seen on the T1000-E.

## [2026.12.3] - 2026-12-13

### Changed

- The Companion Bootloader now advertises over BLE as `GDFU 0x` followed by the last 7 hex digits of its BLE address, instead of a SHA-256 tag. For example, address `F0:0D:CA:FE:BE:EF` gives `GDFU 0xAFEBEEF`. The status screen title shows the same name instead of `GFSK DFU PROXY`. The ESP32 proxy uses the same scheme.

## [2026.12.2] - 2026-12-13

### Added

- Seeed Wio Tracker L1 (`wio_tracker_l1`) runs the Companion Bootloader, image `wio_tracker_l1_companion-<version>`. It has no repeater build. The OLED shows the Companion Bootloader status page and the USB DFU screen. Build-tested only, not yet run on hardware.

### Changed

- Bootloader updates over USB serial DFU can now keep the installed firmware. Flash the new `_nosd.zip` release file, which holds the bootloader only. If the application is valid and leaves room below `0xD4000`, the bootloader keeps it. The `_s140_6.1.1.zip` file and every radio update still erase the application. The board must already run this bootloader.
- The Companion Bootloader now advertises over BLE as `GDFU 0x<tag>` instead of `GFSK DFU PROXY`. `<tag>` is the first 7 hex digits of the SHA-256 of its advertised BLE address, e.g. `GDFU 0x6f90eba`. The ESP32 proxy uses the same scheme.
- Target images now use the name `<board>_repeater-<version>_<band>`, replacing `<board>_bootloader-<version>_<band>`. Companion Bootloader images now use `<board>_companion-<version>`, replacing `proxy-<board>-<version>`. The `update-*.uf2` files follow the same names.
- Build flags renamed: `GFSK_DFU_TARGET` is now `GFSK_DFU_REPEATER` and `GFSK_DFU_PROXY` is now `GFSK_DFU_COMPANION`. The old names stop the build with a message naming the replacement. The bootloader port of the proxy is now called the Companion Bootloader.
- The Companion Bootloader screen now puts spaces around the `*` in the status line, e.g. `IDLE * NONE`.

### Fixed

- The Companion Bootloader now shows up in BLE scans when the phone or computer is already paired with the MeshCore companion firmware. It now advertises on the factory BLE address + 1, as the Adafruit DFU bootloader does.
- `get bootloader.ver` in MeshCore reports the Companion Bootloader version again. It broke in 2026.12.1, when that image dropped the UF2 drive.

## [2026.12.2-rc1] - 2026-12-09

### Fixed

- Releases now include the GDFU Proxy image, renamed to `proxy-<board>-<version>` (was `proxy_<board>-<version>`).

## [2026.12.1] - 2026-12-09

### Added

- GDFU Proxy bootloader (`GFSK_DFU_PROXY=1`): the board advertises as `GFSK DFU PROXY` and updates nearby GFSK targets from the mobile app, with no ESP32 in between. Hold the DFU button at reset to enter it; a plain reset runs the installed application. One image per board, `proxy_<board>-<version>`; the app picks the 433, 868 or 915 MHz profile. Serial USB DFU still updates the board itself. The proxy has no file storage and no UF2 drive. Boards with a screen show the proxy state, selected target, frequency, queue depth and update progress.
- Bootloader downgrades over GFSK, for example back to OTAFIX. The proxy sets a force bit in `FINISH` after the user confirms. The target then has no radio DFU until you flash a GFSK bootloader over USB or SWD.

### Changed

- The companion (proxy) bootloader now advertises over BLE as `GDFU 0x<MAC>`, where `<MAC>` is its advertised BLE address, instead of `GFSK DFU PROXY`.
- The target now refuses a bootloader that is not a GFSK build for its board and band with code 15 at `FINISH`. It used the generic metadata code 8 before.
- The GFSK target build flag is now `GFSK_DFU_TARGET=1`. `GFSK_DFU_ENABLED` is rejected with a message naming the replacement. Artifacts and radio behaviour are unchanged.

## [2026.11.3] - 2026-11-29

### Added

- GFSK DFU now flashes the SoftDevice and bootloader package, the `_s140_6.1.1.zip` release file. The target refuses any bootloader that is not a GFSK build for its own board and band, so an update can't cut it off from radio DFU. The update erases the application, and the target waits in GFSK DFU until you flash one. Older bootloaders refuse these packages and erase nothing.
- GFSK beacons now carry a one-byte board ID, such as 1 for the Heltec T114. Older proxies and apps ignore it. `docs/PROTOCOL_DFU_GFSK.md` lists the IDs.
- New 915 MHz radio profile (`GDFU_PROFILE=3`). It uses the same GFSK settings as the 433 and 868 profiles. Only the frequency differs. Releases now ship `_915` artifacts.

## [2026.11.2] - 2026-11-28

### Changed

- The companion (proxy) bootloader now advertises over BLE as `GDFU 0x<MAC>`, where `<MAC>` is its advertised BLE address, instead of `GFSK DFU PROXY`.
- A target left in GFSK DFU with a valid application now reboots into it if no update starts within 10 minutes. After the first `START` it stays in the bootloader, so it never boots a partly written application.

### Fixed

- SX1262 gFSK RX bandwidth is now 187.2 kHz as documented. It was 117.3 kHz, narrower than the 80 kbps / 28 kHz signal.

## [2026.11.1]

### Added

- Each board's release includes separate 433 MHz and 868 MHz firmware files, identified by `_433` or `_868` in the filename.

- GFSK (GDFU v1) radio DFU transport in `src/radio/`: SX1262 SPI HAL, frame codec, session state machine, and `dfu_transport_radio.c` transport; enabled per board with `GFSK_DFU_ENABLED=1` and `SX1262_*` pins in `board.h`.

### Fixed

- Rejected START now NACKs with a specific code: 14 when a previous session is still open (was always 2, "profile mismatch"). Frames for another target (any type) are dropped silently instead of NACKed with code 4, so a nearby device in the bootloader no longer disrupts another device's transfer.
- A retried START for the already-open session is re-ACKed instead of NACKed as busy (lost ACK no longer aborts a started update).
- A `dfu_init()` failure on START NACKs with 11 (flash failure) instead of a raw `NRF_ERROR_*` value that collided with protocol codes.

### Changed

- The companion (proxy) bootloader now advertises over BLE as `GDFU 0x<MAC>`, where `<MAC>` is its advertised BLE address, instead of `GFSK DFU PROXY`.
- Releases are labelled `gdfu-YYYY.M.K`; `dev` pre-releases are `gdfu-YYYY.M.K-rcN-<short SHA>`. Local changes add `-dirty`.

- gFSK link is now 80 kbps / 28 kHz deviation / 187.2 kHz RX bandwidth on both profiles (was 100 kbps / 50 kHz, 234.3 kHz RX on 433 MHz); bootloader and proxy must match.
- Beacon target ID is now the low 32 bits of the BLE MAC (FICR `DEVICEADDR[0]`, shown as the last 4 MAC bytes), the same ID lusofw prints in its `start ota` reply (`OK: 0x…`), so the app shows exactly which repeater is being flashed. It is stable across reboots (was random per boot), so the app can also confirm the new application booted after FINISH.
