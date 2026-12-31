# GDFU authenticated transfer

**Status: implemented in gdfu-bootloader, in the repeater build and the Companion Bootloader. Host tests cover it. The update path ran on a Heltec T114 target through the ESP32 proxy, and through the Companion Bootloader to a scripted target. `set gdfu.key` does not exist in any firmware yet.** This is the contract for gdfu-bootloader, gdfu-proxy and gdfu. Do not change wire values without a change to [gdfu-bootloader#78](https://github.com/jbrazio/gdfu-bootloader/issues/78) first. It extends the [GDFU v1 RF protocol](PROTOCOL_DFU_GFSK.md) and the proxy's [BLE protocol](https://github.com/jbrazio/gdfu-proxy/blob/master/docs/PROTOCOL_BLE.md). Where this document is silent, those apply.

A target that holds a device key accepts updates only from an app that holds the same key. The app encrypts and tags the firmware, the target checks and decrypts it, and the proxy in between only relays. The owner sets the key over the mesh, so nobody has to touch the node. A target without a key behaves exactly as it does today.

```text
App (key) ──BLE──▶ proxy (no key) ──GFSK──▶ target bootloader (key)
    └────────────── sealed START and DATA ──────────────┘
```

## Goals and limits

| Attack by someone in radio range | Today | With a key |
|---|---|---|
| Erase the application with a forged `START` | works | refused before any erase |
| Install other firmware | works | refused |
| Change firmware on the way, also from a hostile proxy | works | refused |
| Replay a recorded update | works | refused after the challenge changes |
| Send a recorded `START` that the target did not receive | works | works until the challenge changes, 60 s at most. It can erase the application, but cannot install other firmware |
| Read the firmware over the air or over BLE | works | sees sizes and timing only |
| Interrupt a running update | works | **still works**, by jamming or by forging replies to the proxy |

Also not covered:

- **An interrupted update** still leaves a single-bank target without an application until a later update succeeds.
- **Physical access.** USB DFU stays open, and someone holding the node can probably read its key. Every node therefore gets its own key.
- **A lost or compromised phone.** It holds the keys of its targets. Replace them over the mesh, or over the cable on a cable-locked node.
- **Mesh admin access.** An admin can replace or clear the key, so this is only as strong as the node's admin password, unless the key was set over a cable (cable-locked node).
- **Rollback.** An app with the key may install any version.
- **False success.** Proxy status and replies are not authenticated. A fake target can acknowledge a full update and then stop its beacon, and the app reports success.
- **Key delivery over the mesh.** The mesh protects `set gdfu.key` with its own keys. Someone who recorded the command and later gets the node's or the admin's mesh private key can read the GDFU key.
- **Released apps.** An app without this feature shows "unknown error 16" and a wrong "firmware may be erased" warning for a protected target. Nothing is erased.

Firmware is not signed by a publisher. The key proves that the owner allows the update, which also covers custom builds.

## Scope

| Component | Work |
|---|---|
| [gdfu-bootloader](https://github.com/jbrazio/gdfu-bootloader), repeater build | key slots, sealed session |
| [gdfu](https://github.com/jbrazio/gdfu) app | key store, sealing, key setup screens |
| [gdfu-proxy](https://github.com/jbrazio/gdfu-proxy), ESP32 | pass the challenge to the app |
| gdfu-bootloader, Companion Bootloader | the same proxy change |
| MeshCore, ZephCore (nRF52840) | `set gdfu.key`, `get gdfu.key` |

ZephCore's ESP32 GDFU target is out of scope. Third-party senders can implement this contract; until they do, a target with a key refuses them.

### Why the app seals and not the proxy

The BLE link is open, and the Companion Bootloader rejects pairing. A proxy that held keys would need a secured link and a key store. Both proxies already forward the `START_DFU` payload and every `DATA_STREAM` chunk byte for byte, so the app can seal them without the proxy taking part. The proxy still owns the header session ID, sequence numbers, `MORE` flag, retries and TX power, so **the tags do not cover those fields**.

## Cryptography

AES-128 is the only primitive. The target uses the nRF52840 ECB and RNG peripherals directly, which is allowed because the repeater build never enables the SoftDevice. CryptoCell is not used: the SoftDevice does not expose it, and it needs a separate binary library. Proxies do no cryptography.

`CMAC(k, m)` is AES-CMAC (RFC 4493). `K` is the 16-byte device key. Multibyte fields are big-endian unless stated otherwise.

```text
fingerprint = first 4 bytes of CMAC(K, 0x03)
K_enc       = CMAC(K, 0x01 || challenge[16] || app_nonce[8] || target_id[4])
K_mac       = CMAC(K, 0x02 || challenge[16] || app_nonce[8] || target_id[4])
```

- `K` MUST come from a cryptographic random generator. Never derive it from a password: recorded traffic would allow offline guessing.
- The generator MUST retry if `K` is all `0x00` or all `0xFF`, or if its fingerprint is `00000000` or `FFFFFFFF`.
- The fingerprint is public.
- Tag comparison MUST take constant time.
- Session keys are wiped when the session ends.

## Sealed payloads

The GDFU frame does not change: same header, same 192-byte payload limit, same 226-byte maximum. Only payload contents change, so released proxies and codecs still parse the frames.

```text
tag(type, offset, body) = first 8 bytes of CMAC(K_mac, type[1] || offset[4] || body)
```

`type` is the GDFU packet type and `offset` is the header offset the frame will carry.

### `START`, 36 bytes, not encrypted

| Offset | Size | Field |
|---:|---:|---|
| 0 | 16 | Nordic `dfu_start_packet_t`, little-endian, with the sizes of the plain image |
| 16 | 1 | flags: bit 0 = activate a bootloader without the required markers; other bits zero |
| 17 | 3 | zero |
| 20 | 8 | app nonce, random, new for every `START_DFU` |
| 28 | 8 | `tag(2, 0, bytes 0–27)` |

### `DATA`, up to 192 bytes

| Offset | Size | Field |
|---:|---:|---|
| 0 | n | encrypted bytes, at most 184 |
| n | 8 | `tag(4, offset, encrypted bytes)` |

- Encryption is AES-128-CTR with `K_enc`. The counter block for block `i` (0–11) of a payload is `offset[4] || 00 × 11 || i[1]`.
- The first `DATA` seals the init packet at offset 0. Later ones seal image bytes. Their plain length is a multiple of 4, padded with `0xFF` as today.
- **Offsets count sealed bytes**, tags included, because the proxy advances them by chunk length. After a 14-byte init packet, the image starts at offset 22.
- The app MUST NOT seal two different plaintexts for the same offset with the same app nonce. Sealing the whole image once, before `START`, guarantees this and keeps the work off the streaming path.

### `BEACON`

A target with a key sends a 22-byte payload:

| Offset | Size | Field |
|---:|---:|---|
| 0 | 1 | board ID |
| 1 | 1 | capabilities, bit 1 (`0x02`) = `GDFU_CAP_AUTH`, authentication required; bit 2 (`0x04`) = `GDFU_CAP_AUTH_SUPPORTED` |
| 2 | 16 | challenge |
| 18 | 4 | fingerprint of the active key |

Released proxies ignore bytes after the ones they know. A target without a key sends the current 2-byte payload.

Every bootloader that supports keys sets `GDFU_CAP_AUTH_SUPPORTED`, with or without a key. With the fast link bit, the capabilities are `0x05` without a key and `0x07` with one. Bootloaders 2026.12.4-rc6 and older do not set the bit, so its absence does not prove that keys are unsupported. A beacon can be forged, so the bit is only information and MUST NOT change a security decision.

## Session

1. The target makes a random 16-byte challenge when it enters radio DFU, a new one on every return to advertising, and a new one after every 60 s of advertising (`GDFU_CHALLENGE_LIFETIME_MS`). It accepts only the current challenge. The challenge never changes while a session is open.
2. The app selects the target and reads its challenge and fingerprint from the proxy. If the fingerprint is all zeros, it stops and reports that the key storage on the node is damaged. If the fingerprint is another value that does not match the stored key, it stops and reports "wrong key".
3. The app picks a nonce, derives the session keys, seals the image and writes `START_DFU` with the 36-byte payload.
4. The target derives the same keys and checks the tag **before** it resets the DFU core, erases flash, changes session state or disables the 10-minute return to the application.
5. The proxy sets TX power and the fast link as today. The app then streams sealed chunks and sends `FINISH_DFU`.

### Target rules, key present

| Received | Action |
|---|---|
| `START`, advertising, valid tag | erase, open the session, `ACK` |
| `START`, advertising, valid tag, image metadata refused by the DFU core | `NACK` 8, as in GDFU v1 |
| `START`, advertising, anything else (also a valid tag with a wrong header profile or session ID 0) | `NACK` 16, no other effect |
| `START`, session open, same header session ID | repeat the `ACK` |
| `START`, session open, other session ID | `NACK` 14, no other effect |
| `DATA`, valid tag | decrypt, then process as in GDFU v1 |
| `DATA`, bad tag | drop silently |
| `SET_TX_POWER` before the first accepted `DATA` | as in GDFU v1 |
| `SET_TX_POWER` later | `NACK` 6, no effect |
| `FINISH`, all declared image bytes received | validate and activate; the frame's force bit is ignored, the `START` flag counts |
| `FINISH`, image incomplete | `NACK` 6, session continues |
| `ABORT` | `NACK` 16, session continues |

- The tag is checked before `gdfu_session_data()`, because that call advances the confirmed offset. The offset advances by the sealed length; flash receives the plain bytes.
- The 30-second idle clock restarts only on an accepted `START` and on `DATA` that advances the offset. Forged frames can then neither end a session nor hold it open. A repeated `START` and `SET_TX_POWER` do not restart it either, so the first `DATA` must arrive within 30 seconds of the `START` ACK.
- `ABORT` cannot be tagged, because the proxy also sends it on its own when the app disconnects. The `NACK` lets the proxy go idle at once, while the target drops the session through the idle clock.
- `FINISH` needs no tag. With every byte authenticated, a forged one can only activate the image the owner sent.

### App rules

- With a stored key for the target, the app MUST NOT send a plain update. If the target does not announce `GDFU_CAP_AUTH`, the app stops and says that no key is set on the node. Otherwise a forged beacon could make it send the firmware in clear.
- Without a stored key, it refuses a target that announces `GDFU_CAP_AUTH` and offers to import the key.
- After a cancelled or failed session that got past `START`, it waits for a **different challenge** before it retries, for 45 s at most. This usually takes up to about 35 seconds: 30 for the idle clock and 5 for the next beacon. The screen should say so. After 45 s it continues with the challenge it reads, because a `START` that did not reach the target does not change the challenge.
- The wait is a loop, because the proxy clears its selection after a failure and drops a silent target after 15 s: wait for the target in `TARGET_DISCOVERY`, select it, read `TARGET_AUTH`, repeat.
- `NACK` 16 to `START` with a matching fingerprint can mean a challenge that changed after the app read it. The app waits for the next beacon (6 s), reads `TARGET_AUTH` again, seals again and retries **once**.
- `NACK` 16 to `START` means that this `START` erased nothing. The app MUST NOT show the "firmware may be erased" warning because of it.
- The app has a "forget key" action for a target. Without it, a node whose key was cleared or whose UICR was erased can never get a plain update from this app.
- The app has a "remove protection" action: it shows the command `set gdfu.key none`, and after the target stops announcing `GDFU_CAP_AUTH` it offers to forget the key. The stored key is not removed before that, because a forged beacon without `GDFU_CAP_AUTH` must not make the app send plain firmware.
- Proxy status and replies are not authenticated. The existing check after `FINISH`, that the beacon stays gone, remains the test of success.

### Idle timeout

The target measures its 30-second idle clock with `board_millis()` in every session, with or without a key. Foreign frames cannot end a session early ([gdfu-bootloader#77](https://github.com/jbrazio/gdfu-bootloader/issues/77)).

### New codes

| Item | Value | Meaning |
|---|---|---|
| Beacon capability | `0x02` | `GDFU_CAP_AUTH` |
| Beacon capability | `0x04` | `GDFU_CAP_AUTH_SUPPORTED` |
| `NACK` code | 16 | authentication required or failed |
| Bootloader marker | `GDFU-AUTH1` | this build enforces keys |

A target with a key also requires `GDFU-AUTH1` in a received bootloader, unless the `START` flag allows otherwise. Without it, the new bootloader would ignore the key, so the target answers `NACK` 15.

## Proxy changes

Both proxies get the same BLE addition. Nothing else in their radio code changes.

| UUID | Name | Properties | Value |
|---|---|---|---|
| `...0020` | `TARGET_DISCOVERY` | as today | append `count × [caps:1]` after the board IDs, so the app can mark protected targets |
| `...0021` | `TARGET_AUTH` | Read | selected target's last beacon: `[target_id:4][caps:1][challenge:16][fingerprint:4]`, 25 bytes. Challenge and fingerprint are zero without `GDFU_CAP_AUTH`; everything is zero with no target selected, or when the selected target's discovery entry has expired. |

- The proxy stores challenge and fingerprint per discovered target, 20 bytes for each of 16 entries.
- The app checks `target_id` in the value it reads.
- If `...0021` is missing, the app asks the user to update the proxy.
- `confirmed_bytes` now includes tags, so the app converts it for its progress bar. The bar on a proxy's own screen runs about 4 % ahead.
- In the Companion Bootloader, raise `vs_uuid_count` in `main.c` from 9 to 10, since every characteristic registers its own UUID.
- The discovery value grows from `1 + 16 × 9` to `1 + 16 × 10` bytes (145 to 161). Both proxies must make their buffers larger.
- An app detects the trailer by length: `1 + count × 10` bytes or more. Released apps ignore the extra bytes.

## App requirements

- **Key store.** Keys are stored per target ID. The Android and iOS apps use the system keystore. A browser has no equivalent, so the web app must warn that anyone with access to the browser profile can read the keys.
- **Backup.** Export and import of keys as a file. The app MUST NOT show the mesh command until the backup is saved.
- **AES.** Plain TypeScript AES-128, checked against the vectors below. `crypto.subtle` has no CMAC and depends on a secure context, which is not confirmed for the iOS web view. Keys and nonces come from `crypto.getRandomValues`.
- **Target status.** The list shows `no key`, `protected`, `key missing`, `wrong key` or `key storage damaged`. The last one is for a fingerprint of all zeros: the node has no valid key slot and refuses each radio update until a key is set again or the slots are cleared.
- **Error text** for `NACK` 16 in `ERROR_TEXT` and the `dfuErr` translations.

## Key storage on the target

Keys live in the UICR customer registers, `0x10001080`–`0x100010FF`. Page erases do not touch them, so they survive application, SoftDevice and bootloader updates. There are six slots of five words:

| Word | Content |
|---:|---|
| 0–3 | key bytes, in memory order |
| 4 | commit word: the 4 fingerprint bytes, in memory order |

Slot `s` starts at `0x10001080 + 20 × s`. The last two registers are reserved.

- **Valid slot:** the commit word equals the fingerprint of the key in the slot.
- **Active key:** the valid slot with the highest index.
- **Cleared slot:** all five words are zero. A valid slot can never look like this, because a zero key and a zero fingerprint are forbidden.
- **Node with a key:** any slot has a commit word other than `0xFFFFFFFF` and is not a cleared slot. If no slot is valid, the target sends a zero fingerprint and refuses every radio update until a new key is set. It fails closed.
- **Mesh slots and cable slots:** slots 1 to 3 (index 0 to 2) take keys that arrive over a remote link. Slots 4 to 6 (index 3 to 5) take keys that arrive over a cable. The bootloader does not know the difference: it reads all six slots in the same way.
- **Cable-locked node:** any word in slots 4 to 6 is not `0xFFFFFFFF`. A cleared cable slot keeps the node cable-locked.

To set a key:

1. If it equals the active key, report success and write nothing. Exception: over a cable, if the active key is in a mesh slot, continue and write it into a cable slot.
2. Take the first slot above every used slot whose five words are all `0xFFFFFFFF`. A remote `set` can take only slots 1 to 3. A `set` over a cable can take only slots 4 to 6. If there is none, fail. A slot is used if any of its five words is not `0xFFFFFFFF`, also when it has no commit word.
3. Write the key words and read them back.
4. Write the commit word and read it back.
5. In older slots, write zero to each word that is not already zero. Never write a word that is already zero: that would be a third write.

Power loss before step 4 leaves the old key active and uses up that slot. No word is written more than twice, the nRF52840 limit between erases (`nWRITE` = 2, [product specification, NVMC](https://docs.nordicsemi.com/r/bundle/ps_nrf52840/page/nvmc.html)). Always write whole words, because partial writes count too. The same page says UICR changes take effect only after a reset. Not every `start ota` path resets the node: the stock MeshCore path jumps into the bootloader without a reset. Confirm on the bench that the read-back in steps 3 and 4 works without a reset, and that the bootloader reads a new key after a jump without a reset.

To clear the key (`set gdfu.key none`):

1. If the node has no key, report success and write nothing.
2. First clear the used slots that have no commit word (commit word `0xFFFFFFFF`). Then go through the other used slots from the lowest index to the highest, so that the active key goes last. In each slot, write zero to each word that is not already zero.
3. Read back that every used slot is a cleared slot.

Power loss during the clear leaves a damaged slot, so the node fails closed and never goes back to an older key. Send the command again to finish. Empty slots stay empty, so a new key can be set later. Each word is still written twice at most: once with the key and once with zero.

After a clear the node has no key and behaves exactly as a node that never had one: 2-byte `BEACON`, plain updates. A clear also recovers a node that is locked because of a damaged slot.

A node therefore takes at most **six keys** in its life without a UICR erase: three over a remote link and three over a cable. This is a maximum: slots are used in increasing order, so a node that gets its first key over a cable takes at most three. A clear does not use a slot and does not give one back.

## Setting the key over the mesh

| Command | Reply |
|---|---|
| `set gdfu.key <32 hex>` | `OK: fp 106F7ACF slot 1/6` |
| `set gdfu.key none` | `OK: none` |
| `get gdfu.key` | `> fp 106F7ACF slot 1/6`, or `> none` |

The firmware:

- accepts these from an admin only, over the mesh or serial, and never returns or logs the key;
- rejects malformed and forbidden keys;
- rejects `set` while the admin password is still the default `password`;
- adds `, not enforced` to the reply if the installed bootloader lacks the `GDFU-AUTH1` marker;
- writes UICR through the NVMC directly, and refuses if the SoftDevice is enabled. `sd_flash_write` only accepts the application flash area.

### Cable and remote origin

A key is only as strong as the admin password if the password can change it by radio. With a leaked password, a person could set their own key over the mesh and then install their own firmware, or use up all slots. The cable slots close this for a node that the owner has at hand.

- **Cable:** the node's own USB or UART serial console. **Remote:** all other origins: the mesh, BLE, and a TCP or Ethernet console. A firmware that cannot tell the origin must use the remote rules.
- On a cable-locked node, the firmware refuses a remote `set gdfu.key <32 hex>` and a remote `set gdfu.key none` with `ERR: cable only`. It writes nothing.
- `get gdfu.key` works from each origin. On a cable-locked node the reply ends with `, cable only`, for example `> none, cable only` after a clear. If `, not enforced` is also necessary, it comes first.
- The firmware checks the origin first, before step 1 of the set and clear sequences. Thus a remote command on a cable-locked node gets `ERR: cable only` also when it would write nothing.
- Over a cable, the cable lock does not apply: `set` works while a cable slot is free, and `set gdfu.key none` always works. All other checks stay the same.
- If the power fails during a `set` over a cable, after the first key word and before the commit word, the node is cable-locked but keeps the key it had, if any. This is safe. Send the command again over the cable.
- The firmware calculates the cable-locked state from the slots each time. It stores no flag.

A node on a mountain can still get its key over the mesh. A node on the desk gets its key over the cable one time, and after that a leaked admin password cannot change or clear it.

The mesh encrypts the command, but the phone app may keep it in its command history. The user guide must say to clear it.

### Owner steps

1. In the GDFU app, the owner creates a key for the target ID, saves the backup, and copies the command.
2. The owner logs in to the node as admin in the MeshCore app and sends the command.
3. The owner compares the fingerprint in the reply with the one in the GDFU app.

| Node today | Order |
|---|---|
| OTAFIX bootloader | firmware with `gdfu.key` → set key → new GDFU bootloader → firmware. Never open over GDFU. |
| GDFU bootloader | new bootloader → firmware → set key. These two transfers are unauthenticated; stay nearby and finish in one visit. |

Update the proxy before setting a key on the first node.

### Recovery

| Situation | Way back |
|---|---|
| Update failed, key known | update again with the same key |
| Key lost, application runs | set a new key over the mesh; on a cable-locked node, over the cable only |
| Key lost, no application | **physical access only** |
| Slots 1 to 3 used, node not cable-locked | the last key keeps working, and it can be cleared; a new key needs the cable |
| Admin password leaked, key set over a cable | the key cannot be changed or cleared by radio; change the password |
| Slot 6 used | the last key keeps working, and it can be cleared; a new key needs a UICR erase over SWD |
| Protection no longer wanted | `set gdfu.key none` over the mesh (over the cable on a cable-locked node), then "forget key" in the app |

## Compatibility

| App | Proxy | Target without a key | Target with a key |
|---|---|---|---|
| released | any | works as today | `NACK` 16, nothing erased |
| new | released | works as today | app asks for a proxy update |
| new, no stored key | new | works as today | app refuses, "key missing" |
| new, stored key | new | app refuses, "no key on node" | authenticated update |

## Cost

| Item | Value | Basis |
|---|---|---|
| Frames | 184 instead of 192 image bytes each, 4.3 % more frames | calculated |
| 424 KB application, fast link | about 61 s to 64 s | calculated, if BLE keeps up |
| 417,916-byte application, fast link, through the ESP32 proxy | 99.2 s, against 95.5 s without a key | measured from start to success in the app, one run each |
| AES work on the target | 24 blocks per full `DATA` frame | counted |
| Code on the target | 1,440 to 1,456 bytes | measured on every repeater image, Arm GCC 12.3, cryptography and protocol changes together |
| Code in the Companion Bootloader | 220 to 236 bytes | measured, Arm GCC 12.3 |
| Free flash, repeater | 6,112 to 8,724 bytes | all repeater boards, Arm GCC 12.3, profile 1; smallest is `heltec_t114` |
| Free flash, Companion | 4,828 to 5,864 bytes | `heltec_t114` and `wio_tracker_l1`, Arm GCC 12.3; smallest is `heltec_t114` |

## Test vectors

Two independent implementations (JavaScript and C) generated these values with identical output, and a third one in Python checks them. They are the `auth` section of `tests/test-vectors.json`. Tests read them from there.

Inputs: `K` = `00 01 … 0F`, challenge = `10 11 … 1F`, app nonce `0102030405060708`, target `0x01020304`, header session ID `0xA1A2A3A4A5A6A7A8`, profile 2.

```text
fingerprint  106F7ACF
K_enc        B39033EE817B4D902430930CA518D7B3
K_mac        F5E538254212DD2DCDFC5767DC6BB7E5
```

`BEACON` frame, board 5, capabilities `0x07`:

```text
4744465501010200010203040000000000000000000000000000000000160507101112131415161718191A1B1C1D1E1F106F7ACF78E64E2E
```

`START` payload, application of 4,096 bytes, flags 0:

```text
0400000000000000000000000010000000000000010203040506070871F17A9E2B3BC53C
```

`DATA` payload at offset 0, plaintext `A0 … AD` (14 bytes):

```text
1DFBC20F894E6D7617601A7AA452AAD59B53F2B956E0
```

`DATA` payload at offset 22, plaintext `C0 … D3` (20 bytes):

```text
0F51D1071BAACC4359AF50CE456B187B611D2BBFD5DC12AACEEB339C
```

The same `START` as a frame, sequence 0:

```text
474446550102020001020304A1A2A3A4A5A6A7A8000000000000000000240400000000000000000000000010000000000000010203040506070871F17A9E2B3BC53C00E0666A
```

The second `DATA` as a frame, sequence 3, `MORE` set:

```text
474446550104020101020304A1A2A3A4A5A6A7A80000000300000016001C0F51D1071BAACC4359AF50CE456B187B611D2BBFD5DC12AACEEB339CF2B79289
```

## Acceptance

Host tests:

- The vectors pass in the bootloader, app and Python code.
- A flipped bit in any byte of a sealed payload is rejected and leaves session state unchanged.
- Forged, replayed and plain `START` frames never reach the erase call.
- Fifty junk frames in one second do not end a session, and forged frames do not hold one open.
- Forged `ABORT` and early `FINISH` frames leave a session running.
- Slot selection is correct after power loss at every write.
- Both proxies forward a 36-byte `START` and sealed chunks unchanged.

Build: every repeater board fits with at least 1 KB of flash free, and every Companion board fits.

On a bench node, before any remote node gets a key:

- Authenticated update through the ESP32 proxy and the Companion Bootloader, with and without the fast link, from Android, iOS and a browser.
- Wrong key, missing key and a released app: the application still boots afterwards.
- Cancel mid-transfer, then a successful retry.
- Power loss during `set gdfu.key` and during an update, then recovery over radio.
- Clear the key: the target sends the 2-byte `BEACON` and takes a plain update from a released app. Then set a new key.
- SoftDevice and bootloader update: key still active.
- Each row of the owner steps table, start to finish.

## Decisions

1. **Keys in the web app.** Allowed, with the warning. This follows the proposal.
2. **Codes.** Capability `0x02`, `NACK` 16, characteristic `...0021`, the discovery trailer and the marker `GDFU-AUTH1` are fixed by this specification for the three GDFU repositories.
3. **Firmware support.** `set gdfu.key` and `get gdfu.key` belong to MeshCore and ZephCore and are not part of the three GDFU issues. Until they exist, bench nodes get their key over SWD.
