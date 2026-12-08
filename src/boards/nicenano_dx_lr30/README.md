# nice!nano / TENSTAR nRF52840 + DX-LR30

Experimental support for the custom LusoFW repeater wiring below. This is not
the generic ProMicro radio wiring. A prototype completed an application-only
update with a custom ESP32-S3/DX-LR30 proxy, including the final FINISH ACK.
A second update was reported successful. Range, power-loss recovery and
filesystem retention remain unqualified.

| Signal | Nordic GPIO |
| --- | --- |
| SCK | P1.11 |
| MOSI | P1.15 |
| MISO | P0.02 |
| NSS | P1.13 |
| BUSY | P0.29 |
| DIO1 | P0.20 |
| RESET | P0.22 |
| TXEN | P0.24 |
| RXEN | P0.17 |
| ME6217 power enable | P0.13 |
| Status LED, active high | P0.15 |

TXEN/RXEN are active high and mutually exclusive. Both are off during idle,
initialization and after a completed or failed radio operation. Power is enabled
10 ms before radio reset. DIO2 RF switching and DIO3 TCXO control are disabled;
the radio uses its crystal. The bootloader already uses the internal LF RC clock.
No UICR REGOUT0 or DC/DC changes are requested by this board definition.

No GPIO DFU/factory-reset buttons are connected. P1.00 is application SDA and
must not inherit the ProMicro button configuration. Enter via application-requested
DFU or the existing double-reset mechanism (USB recovery).

## Build

Use the repository's GNU Make build and ARM GCC prerequisites:

```sh
make BOARD=nicenano_dx_lr30 GFSK_DFU_ENABLED=1 GDFU_PROFILE=2 all
```

Profile 2 means **864.100 MHz GFSK**, not the application's 869.618 MHz LoRa
channel. The proxy must use the same GDFU profile. Other profiles are compile-time
options; a successful build does not establish that the module/antenna supports
that band. BLE/USB can be built with `GFSK_DFU_ENABLED=0`.

Beacon board ID 8 is assigned in this fork; coordinate its allocation with
upstream and add the board mapping to the proxy/application before publishing
compatible packages. The bootloader marker includes the board and profile.

## Flash layout

S140 6.1.1 is selected. Application images start at `0x26000` and must end at or
before `0xD4000` (712704 bytes maximum). The Make target reserves 128 KiB between
`0xD4000` and the release bootloader at `0xF4000`, covering ExtraFS and the
application data region. This reservation is shared by radio/serial DFU and
application UF2 writes. Explicit factory reset and whole-chip erase are not
data-preserving operations.

The generic `DEBUG=1` layout is rejected because it drops the data reservation.
Use the release layout for this board. CMake support is not added by this port.

## Bring-up

Before installing, preserve the current bootloader and application/data backup
and confirm the device's actual UICR boot address. Generated bootloader UF2/ZIP
files are bootloader updates, not repeater application packages.

1. Check power enable, reset, BUSY, and SPI on the physical assembly.
2. Verify beacon reception with a matching proxy and mutually exclusive TXEN/RXEN.
3. Transfer an application-only package for S140 6.1.1; verify boot and ExtraFS.
4. Test abort, packet loss and power loss, then repeat from offset zero.

No hardware flashing or RF validation is implied by a successful build.

## Software validation

The initial port was compiled with ARM GCC 12.3.1 using GNU Make: GFSK profiles
1, 2 and 3, plus BLE/USB. T114 GFSK/BLE and ProMicro GFSK builds were also checked.
Host HAL tests exercise this board, T114 and ProMicro against simulated SPI/GPIO,
including oscillator commands, TX/RX exclusivity, timeouts and SPI errors.
These tests do not establish on-air compatibility or flash preservation on hardware.
