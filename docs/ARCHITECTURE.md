# Architecture

Cross-component behavior reference. Byte-level formats live in [BLE protocol](https://github.com/jbrazio/gdfu-proxy/blob/master/docs/PROTOCOL_BLE.md) and [GDFU RF protocol](PROTOCOL_DFU_GFSK.md). Component detail lives in [Bootloader](BOOTLOADER_SPECS.md), [Proxy](https://github.com/jbrazio/gdfu-proxy/blob/master/docs/PROXY_SPECS.md) and [App](https://github.com/jbrazio/gdfu/blob/master/docs/APP_SPECS.md) specifications.

```text
App ──BLE GATT──▶ ESP32 proxy ──SX1262 GFSK, GDFU v1──▶ nRF52840 bootloader
```

## Responsibilities

| Component | Owns |
|---|---|
| App ([gdfu](https://github.com/jbrazio/gdfu)) | Target selection, firmware source and package validation, transfer UI, cancel/recovery, offline storage. Speaks only BLE. |
| Proxy ([gdfu-proxy](https://github.com/jbrazio/gdfu-proxy)) | BLE GATT server, SX1262 radio, target discovery, bounded queue, RF forwarding with one ACK per frame or per burst of 4, retries and deadlines, LittleFS package cache. Generates session IDs. |
| Bootloader (this repository) | Target beaconing, GDFU receive state machine, flash erase/write, image validation, activation. Generates target IDs. Based on [OTAFIX](https://github.com/oltaco/Adafruit_nRF52_Bootloader_OTAFIX) (Adafruit nRF52 Bootloader lineage); `heltec_t114`, `heltec_t096` and the other GFSK boards listed in the root README's Supported hardware (hardware-tested) build GFSK/USB with `GFSK_DFU_REPEATER=1`, or stock BLE/USB when unset or `0`. `GFSK_DFU_COMPANION=1` (exclusive with the repeater flag) builds the Companion Bootloader: the same BLE contract as the ESP32 proxy without the file group, the sender state machine from `gdfu-proxy` ported to C on the SX1262 HAL, runtime profile selection, no UF2 drive. It never touches the local application; USB serial DFU reflashes the board. Credits and licenses: root [README](../README.md#license). |
| `tests/test-vectors.json` | Canonical codec vectors. The proxy keeps an identical copy and the app mirrors the frames in `lib/codec.test.ts`. A change here needs an issue in each of the other two repositories ([vector rules](PROTOCOL_DFU_GFSK.md#test-vectors)). |

Implementation and automated tests are authoritative where prose disagrees.

## Accepted versus confirmed progress

The proxy reports two byte counts. `acceptedBytes` counts bytes buffered by the proxy from BLE. `confirmedBytes` counts bytes the target has acknowledged over RF. Only `confirmedBytes` shows data the target has received. The app must not treat accepted bytes as delivered.

## Backpressure

The proxy queue holds 8 chunks (`MAX_QUEUE_CHUNKS`), 1,536 bytes at the 192-byte maximum payload. When full, the proxy rejects BLE writes with a busy response until space frees. On the RF side the proxy has one unacknowledged DATA frame in flight, or a burst of 4 when both ends support the fast link ([protocol](PROTOCOL_DFU_GFSK.md#fast-link)). Queue capacity and RF in-flight window are separate.

## Update lifecycle

1. A target without a valid application, or entered into GFSK DFU, beacons every 5 s with its stable target ID and board ID.
2. The proxy discovers beacons (TTL 15 s, 16 entries). The app lists targets with their board model and selects one.
3. The proxy sends `START` with the package's metadata: application only, or SoftDevice with or without bootloader, no application. The target rejects other modes, including a bootloader without SoftDevice (`_nosd`, a USB-only package), and images larger than their region, then erases the application pages covering the declared image size before acknowledging. This erase runs on every fresh session, so a prior failed session cannot leave programmed bits behind. The proxy repeats START each second and waits 15 s after the last one (erase takes about 9 s for 109 pages).
4. The proxy sends `SET_TX_POWER`. Only after its ACK does it report `STREAMING`.
5. First DATA at offset zero carries the Nordic init packet (device type, revision, SoftDevice list, final image CRC16). Later DATA carries image bytes.
6. The proxy sends `FINISH` (2 s ACK window per attempt, five total transmissions). The target verifies CRC16 and metadata, ACKs `FINISH`, then boots the application. For a SoftDevice/bootloader image it also requires the GFSK marker (below), then reboots, lets the MBR install the new SoftDevice and bootloader, and comes back beaconing with no application.

Timeouts: DATA ACK 100 ms per attempt on the proxy, up to 40 total transmissions (about 5 s), and a 2 s receive window on the target; START each second, up to 60 times, then 15 s for its ACK; SET_TX_POWER each second, up to 25 times; FINISH each second, up to 10 times; session expiry 30 s without valid peer traffic; the proxy's `GDFU_MAX_RETRIES = 5` allows five total transmissions for ABORT, including the initial one. Error codes and state machine: [GDFU RF protocol](PROTOCOL_DFU_GFSK.md).

## Flash layout (nRF52840 target)

| Range | Content |
|---|---|
| `0x00000000–0x00001000` | MBR |
| `0x00001000–0x00026000` | SoftDevice |
| `0x00026000–0x000EA000` | Application |
| `0x000EA000–0x000F4000` | Application data / filesystem |
| `0x000F4000–0x000FD800` | Bootloader code |
| `0x000FD800–0x000FE000` | Bootloader config |
| `0x000FE000–0x000FF000` | MBR parameters |
| `0x000FF000–0x00100000` | Bootloader settings |

Addresses are for s140 6.1.1 (T114). The application starts at the installed SoftDevice end, read at runtime (`CODE_REGION_1_START`); on s140 7.3.0 boards (XIAO, XIAO Sense, P1, Wio Tracker L1, T1000-E) it is `0x00027000`.

DFU writes the application starting at that address (`0x00026000` on T114). An application session never writes the SoftDevice or bootloader regions. A SoftDevice/bootloader session receives into the same bank 0 and erases the application. The MBR copies the new images into place after the reboot. A bootloader-only package (`_nosd.zip`) sent over USB serial DFU is the exception: with a valid application, the bootloader receives it in the free pages after the application, below `DFU_BL_STAGE_END` (`0xD0000` on nRF52840), and the MBR copies it into place. The application is kept. Radio DFU answers NACK 8 to a bootloader-only package before erasing, and erases the application for every package it accepts.

`DFU_BL_STAGE_END` sits below every firmware data partition we know of on nRF52840 boards, checked on 2026-12-17. ZephCore keeps NVS settings at `0xD0000` and LittleFS at `0xD4000` on every GDFU board, in both its SoftDevice v6 and v7 maps. MeshCore has EXTRAFS at `0xD4000` and the Adafruit InternalFS at `0xED000`. Meshtastic uses the Adafruit InternalFS at `0xED000`. Lower the define if a firmware stores data further down.

## Failure and recovery

- **Single bank.** The new image overwrites the running one. An interrupted or failed update, or power loss mid-transfer, leaves a partial or erased application. No rollback exists.
- **Target.** Without a valid application the bootloader re-enters GDFU advertising. Timeout, validation failure or abort clears volatile session state and returns to advertising. Recover by starting a fresh update from offset zero. With a valid application and no accepted `START` for 10 minutes, the target reboots into the application. After an accepted `START` it stays in the bootloader.
- **Proxy.** `ABORT` cancels an active transfer and returns the proxy to idle. A START chain in progress (up to about 75 s) makes the proxy answer busy until it ends. If the proxy stops receiving target ACKs while beacons still arrive, power-cycle the proxy.
- **Stale target session.** A fresh `START` clears a stale target session. If the target is unresponsive, re-enter GFSK DFU on it before judging the link dead.

## CI gates

Each repository runs its own CI. Here: `python3 -m unittest discover -s tests -p 'test_*.py'` (protocol codec, C codec and session rules on host, Make checks) plus GFSK builds for every board that defines `SX1262_*` pins. Proxy and app CI build their own firmware/app. No CI runs hardware, BLE, SWD, SDR or RF tests.

## Security boundary

Without a device key on the target, BLE and RF are unauthenticated. CRC32, CRC16, target IDs and session IDs provide integrity and isolation only. They are not sender authentication and do not establish firmware origin.

## Evidence and scope limits

- SoftDevice/bootloader updates over GFSK are validated on a T114 with s140 6.1.1. Application updates over GFSK have likewise passed on a T096 at 868 MHz. The target accepts a bootloader only if it contains `GDFU-RF:b<board>:p<profile>` for the running board and RF profile. It NACKs a stock BLE build or the other band at `FINISH` with code 15, before activation, unless `FINISH` sets the force bit. The marker checks compatibility. It is not a signature.
- After a SoftDevice/bootloader update the target has no application and stays in GFSK DFU until one is flashed.
- 433.175 MHz is live-validated. At 864.100 MHz, application updates have passed on a T096, but there is no regulatory evidence.
- Not externally validated: multiple nearby targets, Android handset, RF/regulatory measurement.
- No sender authentication or encryption unless the target has a device key ([authenticated transfer](PROTOCOL_AUTH.md)). No rollback protection in either case.
