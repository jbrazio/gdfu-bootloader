# GDFU v1 RF protocol

Canonical contract for the GFSK radio link between the ESP32 proxy and the nRF52840 bootloader. BLE transport side: [BLE protocol](https://github.com/jbrazio/gdfu-proxy/blob/master/docs/PROTOCOL_BLE.md). Component behavior: [Bootloader](BOOTLOADER_SPECS.md) and [Proxy](https://github.com/jbrazio/gdfu-proxy/blob/master/docs/PROXY_SPECS.md).

## Scope and security

GDFU transfers **application images only**. The sender supplies application metadata in `START` and the init packet with the final image CRC16; the target rejects non-application modes, invalid metadata, unsafe flash ranges, and a wrong CRC before activation.

This document describes a target without a device key. A target with a key accepts only authenticated, encrypted updates, and [GDFU authenticated transfer](PROTOCOL_AUTH.md) lists what changes for it.

Without a key the link is unauthenticated: any device in range can observe beacons and send frames. The frame CRC32, the final image CRC16, and the target and random session IDs provide integrity and session isolation. They are **not sender authentication** and do not prove firmware origin. There is no encryption and no rollback protection.

## Profiles

| ID | Name | Frequency | Evidence |
|---:|---|---|---|
| 1 | `GDFU_PROFILE_ID_433` | 433.175 MHz | Live-validated end to end on hardware. |
| 2 | `GDFU_PROFILE_ID_868` | 864.100 MHz | Buildable and selectable at compile time. No end-to-end or regulatory evidence; parity with 433.175 MHz is not claimed. |
| 3 | `GDFU_PROFILE_ID_915` | 915.000 MHz | Buildable and selectable at compile time. No end-to-end or regulatory evidence. |

All profiles use the same modulation. A target accepts `START` only on its compiled profile (header byte 6 must equal it). Regional regulatory compliance for any frequency is the deployer's responsibility; no band-specific claim is made here.

| Parameter | Profile 1 | Profile 2 |
|---|---|---|
| Modulation | GFSK, 80,000 bit/s, ±28 kHz deviation, Gaussian BT 0.5 | GFSK, 80,000 bit/s, ±28 kHz deviation, Gaussian BT 0.5 |
| RX bandwidth | 187.2 kHz | 187.2 kHz |
| Preamble | 32 bits, 16-bit detector |
| Sync word | 16 bits, `0x13 0x37` |
| Packet mode | Variable length |
| PHY CRC | 2 bytes, non-inverted (SX126x register defaults: init `0x1D0F`, polynomial `0x1021`; not overridden in software) |
| Whitening | Enabled (`0x01`), SX126x default seed (not overridden) |
| Default TX power | 10 dBm (compiled into both ends) |
| PA | SX1262 `SetPaConfig 0x04 0x07 0x00 0x01`, power via `SetTxParams` |

Both ends apply the mandatory SX126x TX modulation errata workaround (register `0x0889` bit 2) and RX gain boost (`0x08AC = 0x96`). `CalibrateImage` uses the 430–440 MHz coefficients for profile 1 and the 863–870 MHz coefficients for profile 2.

TX power is session-bound: the proxy sends `SET_TX_POWER` with one unsigned byte, 10–22 inclusive, after the `START` ACK. A second byte, when present, offers the fast link (see Fast link). The target applies it only while a receiving session is active and reverts to the compiled 10 dBm default on every recovery. It changes TX power only, never profile or frequency.

## PHY packet versus GDFU frame

The SX1262 runs in variable-length packet mode. Before each transmit, both endpoint drivers configure the PHY payload length to the encoded GDFU frame length, then write that raw GDFU frame at FIFO offset zero. The SX1262 therefore carries the complete 34–226-byte GDFU frame; it does not consume the leading `G` (`0x47`) as a length byte.

On receive, both drivers obtain the received payload length from `GetRxBufferStatus`, read exactly that many FIFO bytes, then pass them to the GDFU decoder. The decoder requires the received byte count to equal the header-declared frame length and verifies its independent CRC32.

The PHY packet length and PHY CRC are radio machinery, not GDFU fields. The PHY CRC protects each RF packet; GDFU CRC32 protects the decoded GDFU frame.

## GDFU frame

30-byte header, 0–192 payload bytes, 4-byte CRC32: 34–226 bytes total. All multibyte fields are big-endian.

| Offset | Size | Field |
|---:|---:|---|
| 0 | 4 | magic `GDFU` |
| 4 | 1 | protocol version, `1` |
| 5 | 1 | packet type |
| 6 | 1 | profile ID |
| 7 | 1 | flags: bit 0 is `MORE` (see Fast link); every other bit must be zero |
| 8 | 4 | target ID |
| 12 | 8 | session ID |
| 20 | 4 | sequence |
| 24 | 4 | offset |
| 28 | 2 | payload length |
| 30 | 0–192 | payload |
| last 4 | 4 | CRC32 (IEEE 802.3 / zlib, big-endian, over all preceding bytes) |

The decoder rejects frames shorter than 34 bytes, wrong magic, wrong version, any flag bit other than `MORE`, a declared length above 192, a length that does not match the actual byte count, trailing data, and CRC32 mismatch.

ID rules:

- **Target ID**: stable unsigned 32-bit value: the low 32 bits of the BLE MAC (FICR `DEVICEADDR[0]`; zero is remapped to `0x01020304`). It survives reboots, so a target that falls back into the bootloader after `FINISH` reappears with the same ID. Zero is invalid. The beacon is therefore linkable to the BLE MAC (deliberate trade-off).
- **Session ID**: proxy-generated random unsigned 64-bit value, nonzero, unique per update.
- **Sequence**: unsigned 32-bit RF packet number, `0` for `START`, incremented by the proxy per transmitted frame. `ACK`/`NACK` echo it.
- **Offset**: image byte offset for `DATA`; confirmed image offset for `ACK`; error code for `NACK`.

## Packet types

| Value | Type | Payload / behavior |
|---:|---|---|
| 1 | `BEACON` | `[board ID][capabilities]`. The board ID is listed under Board IDs. Capability bit 0 (`0x01`) is `GDFU_CAP_FAST_LINK` (see Fast link). Bit 1 (`0x02`) is `GDFU_CAP_AUTH`: the target has a device key, and the payload is 22 bytes, `[board ID][capabilities][challenge:16][fingerprint:4]` ([authenticated transfer](PROTOCOL_AUTH.md#beacon)). Bit 2 (`0x04`) is `GDFU_CAP_AUTH_SUPPORTED`: the bootloader supports device keys, with or without one set. Older bootloaders send only the board ID, or an empty payload, which receivers read as board 0, unknown. Receivers ignore extra bytes. Sent every 5 s while the target is advertising. Carries the target ID and the compiled profile in the header. |
| 2 | `START` | 16-byte packed Nordic `dfu_start_packet_t` (little-endian struct; see Application metadata). Target validates target ID, profile, mode, and sizes, then erases before acknowledging. |
| 3 | `READY` | Reserved value. No current sender: `START` acceptance is the `ACK`. |
| 4 | `DATA` | Image byte range at exact `offset`. Offset zero carries the init packet. The receiver writes only fresh in-order data. |
| 5 | `ACK` | Echoed sequence; offset field is the confirmed image offset (init packet included). Empty payload, except the `SET_TX_POWER` ACK described under Fast link. |
| 6 | `NACK` | Echoed sequence; offset field is the error code. The sender retries only the permitted frame. |
| 7 | `STATUS` | Reserved value. Not currently sent. |
| 8 | `FINISH` | Empty payload, or one byte with bit 0 set to activate a bootloader without the GFSK marker (a deliberate downgrade, for example to OTAFIX). Requests postvalidation and activation. |
| 9 | `COMPLETE` | Reserved value. No current sender: `FINISH` success is an `ACK`, after which the target boots the application. |
| 10 | `ABORT` | Empty payload. Target acknowledges, clears volatile session state, and returns to advertising. |
| 11 | `ERROR` | Reserved value. Failures use `NACK`. |
| 12 | `SET_TX_POWER` | One unsigned dBm byte, 10–22 inclusive, session-bound, optionally followed by a capabilities byte (see Fast link). Proxy sends it after the `START` ACK; the target ACKs only after the SX1262 accepts the new power. Only after this ACK does the proxy report `STREAMING` on BLE. |

Decoders accept all twelve values (the reference codec in `tests/protocol.py` and both C implementations), but current firmware emits only `BEACON`, `START`, `DATA`, `FINISH`, `ABORT`, `SET_TX_POWER`, `ACK`, and `NACK`.

## Board IDs

The `BEACON` payload carries this ID. Each board sets `GDFU_BOARD_ID` in `src/boards/<board>/board.mk`. Never reuse an ID. New boards go at the end.

| ID | Board |
|---:|---|
| 0 | unknown: empty payload or unset |
| 1 | `heltec_t114` |
| 2 | `promicro_nrf52840` |
| 3 | `sensecap_solar_p1` |
| 4 | `wiscore_rak3401` |
| 5 | `wiscore_rak4631_board` |
| 6 | `xiao_nrf52840_ble` |
| 7 | `xiao_nrf52840_ble_sense` |
| 8 | `wio_tracker_l1` |
| 9 | `heltec_v3` |
| 10 | `heltec_t096` |
| 11 | `thinknode_m6` |

## Sessions, sequence, and offset rules

- `START` is accepted only while the target is advertising, only for the current target ID and the compiled profile, and only with a nonzero session ID. A wrong profile answers `NACK` 2; a `START` while another session is still open answers `NACK` 14 (a retried `START` for the already-open session is re-ACKed instead). Frames of any type for another target ID are dropped silently. A `START` received while advertising first resets the single-bank DFU core, so a stale half-written session cannot corrupt the fresh one.
- Every frame after `START` must carry the active session ID; mismatch answers `NACK` 4. Any frame carrying the active session ID restarts the target's idle clock.
- `DATA` is accepted only at `offset == confirmed_offset`. A duplicate of the most recent `DATA` (same sequence and offset) is re-ACKed without a flash write or progress advance. Other unexpected offsets or sequences answer `NACK` 6 and never alter flash state. On a fast link the target answers an unexpected offset with an `ACK` carrying its confirmed offset instead, so the proxy resends from there.
- The first `DATA` at offset zero carries the Nordic init packet. Later `DATA` carries application bytes and must have a payload length that is a multiple of 4; senders pad the final chunk with `0xFF`.
- `FINISH`: the target verifies the final image CRC16 and the metadata. Success answers `ACK`, activates the image, and reboots into the application. Failure answers `NACK` 9 and recovers.
- `ABORT`: the target answers `ACK` and recovers. Recovery clears volatile session state, invalidates image markers, reapplies the compiled 10 dBm default, and returns to advertising for a fresh offset-zero `START`.

## Timing and retries

| Stage | Value |
|---|---|
| Beacon interval | 5 s, advertising only |
| `DATA` ACK deadline | Proxy: 100 ms per stage (`GDFU_DATA_RETRY_TIMEOUT_MS`, transmit window and ACK window), up to `GDFU_DATA_MAX_TX = 40` transmissions without progress, about 5 s. See the airtime figures below. Target: 2 s receive window (`GDFU_DATA_ACK_TIMEOUT_MS`). |
| Reply turnaround | Old timing: the replying radio restarts its TCXO (5 ms) before it transmits, so a reply starts about 8 ms after the frame it answers. Fast link: 3 ms (`GDFU_FAST_TURNAROUND_US`). |
| `SET_TX_POWER` ACK deadline | 1 s per attempt (`GDFU_POWER_ACK_TIMEOUT_MS`), up to `GDFU_POWER_MAX_TX = 25` total transmissions, about 25 s. It shares the 30 s session timeout with the first `DATA`. The target re-applies the same power and re-ACKs a duplicate. Proxies up to `2026.12.4-rc4` (ESP32) and `2026.12.4-rc5` (Companion) wait 10 s per attempt. |
| `FINISH` ACK deadline | 1 s per attempt (`GDFU_FINISH_ACK_TIMEOUT_MS`), up to `GDFU_FINISH_MAX_TX = 10` total transmissions, about 10 s. The target re-ACKs a duplicate `FINISH` for 12 s after the first (`GDFU_FINISH_ACK_WINDOW_MS`). |
| `ABORT` ACK deadline | BLE-initiated and chain-failure `ABORT`: 800 ms per attempt (`GDFU_ABORT_ACK_TIMEOUT_MS`), up to `GDFU_MAX_RETRIES = 5` total transmissions, so about 4 s, inside the app's 5 s wait for IDLE. Disconnect-recovery `ABORT`: 10 s per attempt, up to `GDFU_MAX_RETRIES`. `ABORT` uses a sequence no earlier frame of the session used, so a late reply to a cancelled frame cannot complete it. A session `NACK` to a retry also ends it. |
| `START` ACK deadline | 1 s per attempt (`GDFU_START_ACK_TIMEOUT_MS`), up to `GDFU_START_MAX_TX = 60` total transmissions, then 15 s after the last one (`GDFU_START_LAST_ACK_TIMEOUT_MS`), about 75 s in total. The target ACKs only after the flash erase and does not hear a `START` sent during it. It ACKs a repeated `START` of the open session again without another erase. The estimated 16.7 s erase for a maximum `0xC4000` image is longer than the last wait, so it fits only if the target hears an earlier attempt. Proxies up to `2026.12.4-rc4` (ESP32) and `2026.12.4-rc5` (Companion) send `START` five times, 15 s apart. |
| Active-session timeout | 30-second active-session timeout without valid peer traffic, enforced on both proxy and target. The target measures the time since the last frame that carried the active session ID; other traffic on the channel does not change it. It checks this between receive windows, so it can end the session up to 2 s late. |
| Retry budget | `GDFU_MAX_RETRIES = 5` is the proxy's maximum-attempt limit for `ABORT`: five total transmissions, including the initial one. `START` uses `GDFU_START_MAX_TX = 60`, `SET_TX_POWER` uses `GDFU_POWER_MAX_TX = 25` and `FINISH` uses `GDFU_FINISH_MAX_TX = 10`. `DATA` uses `GDFU_DATA_MAX_TX = 40` total transmissions per frame. |

Airtime at 80 kbps, 8 bits per byte: a full `DATA` frame is 226 bytes (30-byte header, 192-byte payload, 4-byte CRC) plus 9 bytes of PHY framing (4-byte preamble, 2-byte sync word, 1 length byte, 2-byte CRC), so 235 bytes or 23.5 ms. An `ACK` without payload is 34 + 9 = 43 bytes, 4.3 ms. One full `DATA` plus `ACK` exchange takes about 36 ms on the old link and 31 ms on the fast link, and a 4-frame fast-link burst with its single `ACK` about 105 ms. These totals add the calculated airtime of the first frame to times measured on 2026-12-23 from the end of that frame to the received `ACK` (12.4, 7.7 and 81.4 ms; medians of 20, Heltec V3 sending to a Heltec T114 repeater, 433 MHz profile). The 100 ms per-stage deadline is well above one exchange and must stay so.

Without the fast link, the RF in-flight window is one frame: the proxy sends one `DATA` frame and waits for its `ACK` before the next. With it, the window is `GDFU_WINDOW_FRAMES = 4` frames. The 8-chunk proxy queue is BLE-side buffering, separate from this window ([BLE protocol](https://github.com/jbrazio/gdfu-proxy/blob/master/docs/PROTOCOL_BLE.md)).

## Fast link

The fast link makes two changes. Both ends must support it, and the proxy turns it on per session.

- **TCXO kept running.** The SX1262 normally stops its TCXO in standby, and restarting it takes 5 ms. A fast-link radio stays in `STDBY_XOSC` and sets `SetRxTxFallbackMode` to `STDBY_XOSC`, so a reply can start 3 ms after the frame it answers instead of about 8 ms.
- **Windowed `DATA`.** The proxy sends up to `GDFU_WINDOW_FRAMES` (4) `DATA` frames back to back, and the target answers the last one only.

### Agreement

1. A target that supports the fast link sets bit 0 (`GDFU_CAP_FAST_LINK`) in the second byte of its `BEACON` payload.
2. A proxy that saw the bit sends `SET_TX_POWER` as `[dBm][capabilities]` with bit 0 set. It never sends the second byte to a target that did not announce it, because older targets `NACK` a 2-byte `SET_TX_POWER` with 5.
3. The target applies the power and answers `ACK` with a 1-byte payload that holds the capabilities it takes on. It sends this `ACK` with the old timing, then switches.
4. The proxy switches when that `ACK` has bit 0 set. An `ACK` without a payload, or a lost one, leaves the session on the old link; a retried `SET_TX_POWER` gets its `ACK` with the old timing again.

Fast link lasts for one session. `ABORT`, `FINISH`, a timeout and every other recovery end it.

### Radio timing

Every radio that supports the fast link keeps its TCXO running in every state except sleep, so it is ready to receive about 0.1 ms after its own transmission. Older peers are not, and need about 6 ms. To keep them working, a new radio transmits with the old timing (`STDBY_RC` before `SetTx`, so the TCXO restarts first) unless the session runs on the fast link. On the fast link:

- The proxy sends every frame without the TCXO restart, no sooner than `GDFU_FAST_TURNAROUND_US` (3 ms) after the end of the frame it answers.
- The target sends its `DATA` replies the same way. Replies to control frames (`START`, `SET_TX_POWER`, `FINISH`, `ABORT`) keep the old timing.

### Windowed `DATA`

- The proxy sets header flag `MORE` on every `DATA` frame of a burst except the last. Sequence numbers rise by one per frame. A burst never crosses the end of the queued data, and the init packet (offset 0) always goes alone.
- The target restarts its receiver as soon as it has read a frame, because an SX1262 left in continuous reception often misses a frame that starts about 1 ms after the last one. It writes each in-order frame and stays silent while `MORE` is set. It answers the frame without `MORE` with an `ACK` that echoes that frame's sequence and carries its confirmed offset.
- The proxy must leave at least 1 ms between the end of a frame and the start of the next frame of a burst. A target that restarts its receiver misses the next frame when the gap is below 0.6 ms. The smallest gaps on air, measured with an SDR on 2026-12-28, were 1.31 ms for the Companion Bootloader (415 gaps) and 1.31 ms for the ESP32 proxy since jbrazio/gdfu-proxy#71 (1,334 gaps). ESP32 proxies up to 2026.12.4-rc4 go down to 1.03 ms.
- The target drops a frame that arrives out of order, because an earlier one was lost, and writes nothing. If that frame lacks `MORE`, the `ACK` reports the confirmed offset and the proxy goes back to it.
- If no `ACK` comes within 100 ms, the proxy resends the burst's last frame alone, with the same sequence and offset. The target `ACK`s it with its confirmed offset, whether it is a duplicate, the missing frame, or out of order.
- If a frame with `MORE` fails in flash, the target writes nothing more from that burst and keeps the error. It answers the frame without `MORE`, or the proxy's lone resend of it, with `NACK` 11 and then recovers. The proxy sees the flash error, not a later session error.
- The proxy drops every queued chunk the confirmed offset covers. An offset that does not fall on a chunk boundary of the burst ends the session with `ABORT`.
- `GDFU_DATA_MAX_TX` counts transmissions without progress, which are the first frame of each burst and every resend. Forty in a row report error 13, as on the old link.

The app keeps 8 chunks unconfirmed, so bursts of 4 let it refill half the queue over BLE while the other half is on air.

### Compatibility

| Proxy | Target | Link |
|---|---|---|
| fast link | fast link | fast link |
| fast link | older | old: 1-byte `SET_TX_POWER`, one frame per `ACK`, TCXO restart before every transmission |
| older | fast link | old: no capabilities byte, so the target keeps the old timing and answers every frame |

ESP32 proxies with an SX1276 radio never offer the fast link.

## Application metadata and init/data mapping

`START` payload: the Nordic `dfu_start_packet_t` packed little-endian, 16 bytes: `[update_mode:1][padding:3][sd_size:4 LE][bl_size:4 LE][app_size:4 LE]`. `update_mode` is `0x04` (application; SD and bootloader sizes zero) or `0x01` (SoftDevice) or `0x03` (SoftDevice and bootloader) with application size zero. `0x02` alone (bootloader-only, `_nosd`) is a USB-only package, and the target answers NACK 8 before erasing anything. Bootloaders before SoftDevice/bootloader support NACK every non-application mode with 8; bootloaders 2026.12.2 and 2026.12.3 accept `0x02` and then NACK 15 at `FINISH` when firmware installed by DFU is present. The proxy substitutes its own application-only probe payload when a client omits the field.

Init packet: the first `DATA` frame (offset zero) carries the Nordic init packet — device type, device revision, application version, SoftDevice FWID list, then extended data whose first two bytes are the final image CRC16 (Nordic CRC-16/CCITT-FALSE over the exact image). Shipped packages carry a 14-byte init packet. The target requires device type 82 (`0x52`) and a matching SoftDevice FWID (`0xFFFE` matches any); the CRC16 is verified at `FINISH`.

Application data: every `DATA` after the first carries word-aligned image bytes; the final chunk is padded with `0xFF`.

## Errors

Error codes travel in the `NACK` offset field on RF and in `STATUS.last_error` on BLE. `FILE_STATUS.last_error` is a separate file-management domain ([BLE protocol](https://github.com/jbrazio/gdfu-proxy/blob/master/docs/PROTOCOL_BLE.md)).

| Code | Meaning | Emitted by |
|---:|---|---|
| 1 | unsupported protocol version | contract value; bad versions are dropped by the frame decoder |
| 2 | profile mismatch | target: any `START` target/profile mismatch |
| 3 | wrong target | proxy: `SELECT_TARGET` for an unknown or expired target |
| 4 | wrong or expired session | target: wrong session ID; proxy: 30 s session expiry |
| 5 | malformed frame or CRC mismatch | target: malformed `SET_TX_POWER`; proxy: oversized `START_DFU` payload |
| 6 | sequence or offset mismatch | target: out-of-order `DATA` |
| 7 | retry budget exhausted or timeout | contract value |
| 8 | image metadata/board/range invalid | target: `START` payload or size checks |
| 9 | image hash/CRC invalid | target: `FINISH` validation failure |
| 10 | image metadata or board mismatch | contract value |
| 11 | flash failure | target: erase/init/data flash errors |
| 12 | reserved | scoped to file management (`PACKAGE`); never used by the RF/DFU status domain |
| 13 | radio/BLE transport failure | target: `SET_TX_POWER` radio failure; proxy: RF op failure |
| 14 | target busy (session still open) | target: `START` while another session is open; clears after the 30 s session timeout |
| 15 | bootloader image is not a GFSK build for this board and band | target: `FINISH` of a bootloader without this build's marker and without the force bit |
| 16 | authentication required or failed | target with a device key: `START` that is not sealed with its key and current challenge, or any `ABORT` ([authenticated transfer](PROTOCOL_AUTH.md)). The refused frame erases nothing |

## Test vectors

Canonical vectors: `tests/test-vectors.json`. gdfu-proxy keeps an identical copy in `tests/`; gdfu mirrors the frames in `lib/codec.test.ts`. Every valid vector lists its decoded fields, so a codec test can check decoding and re-encoding against the same bytes. Multi-byte fields are big-endian hex strings, because a JSON number cannot hold a 64-bit session ID exactly. Every invalid vector names the error a decoder must report.

All four valid vectors are v1 `DATA` packets with target `0x01020304`, session `0x0102030405060708`, sequence `0x0A0B0C0D`, offset `0x10111213` and payload `AABB`. The base frame (`data-round-trip`, profile 1, no flags):

```text
47444655 01 04 01 00 01020304 0102030405060708 0A0B0C0D 10111213 0002 AABB 67F3218B
```

| Vector | Change from the base frame | Expected result |
|---|---|---|
| `data-round-trip` | none | decodes, re-encodes to the same bytes |
| `data-more-flag` | flags `0x01` (`MORE`, fast link), CRC `C278B185` | decodes with `MORE` set |
| `data-profile-868` | profile 2, CRC `95A4CC73` | decodes as 868 MHz |
| `data-profile-915` | profile 3, CRC `72B96AE4` | decodes as 915 MHz |
| `data-crc-corrupt` | last CRC byte `8A` | rejected: `CRC` |
| `data-unknown-flag` | flags `0x02`, CRC recomputed | rejected: `flags` |
| `data-length-overrun` | length `0x0003` with a 2-byte payload | rejected: `length` |

The Python codec (`tests/test_protocol.py`), the bootloader C codec (`tests/test_gdfu_frame.c`, through the generated `tests/gdfu_test_vectors.h`), the proxy C codec and the app codec all check against these frames. Tests load wire bytes from the file and do not hard-code them.

The `auth` section of the same file holds the vectors of the [authenticated transfer](PROTOCOL_AUTH.md#test-vectors): key, session keys, fingerprint, and the sealed payloads and frames. `tests/protocol.py` and `src/radio/gdfu_auth.c` both check against it.

When `tests/test-vectors.json` changes, open an issue in [gdfu-proxy](https://github.com/jbrazio/gdfu-proxy/issues) and in [gdfu](https://github.com/jbrazio/gdfu/issues) that links the change, so both repositories can update their copies.
