// SPDX-License-Identifier: MIT
// nice!nano / TENSTAR nRF52840 with an externally wired DX-LR30 (SX1262).
#ifndef _NICENANO_DX_LR30_H
#define _NICENANO_DX_LR30_H

#define _PINNUM(port, pin) ((port)*32 + (pin))

#define LEDS_NUMBER 1
#define LED_PRIMARY_PIN _PINNUM(0, 15)
#define LED_STATE_ON 1

// No GPIO buttons: use double reset / application-requested DFU.
// P1.00 is application SDA, not the generic ProMicro DFU button.
#define BUTTONS_NUMBER 2
#define BUTTON_1 UINT32_MAX
#define BUTTON_2 UINT32_MAX
#define BUTTON_PULL NRF_GPIO_PIN_PULLUP

#define BLEDIS_MANUFACTURER "TENSTAR"
#define BLEDIS_MODEL "nice!nano DX-LR30"

// Retain the ProMicro USB identity used by the existing OTAFIX bootloader.
#define USB_DESC_VID 0x239A
#define USB_DESC_UF2_PID 0x00B3
#define USB_DESC_CDC_ONLY_PID 0x00B3
#define UF2_PRODUCT_NAME "nice!nano DX-LR30"
#define UF2_VOLUME_LABEL "DXLR30"
#define UF2_BOARD_ID "nRF52840-nicenano-dx-lr30"
#define UF2_INDEX_URL "https://github.com/jbrazio/gdfu-bootloader"

#define SX1262_SPI_INSTANCE 2
#define SX1262_CS_PIN _PINNUM(1, 13)
#define SX1262_RESET_PIN _PINNUM(0, 22)
#define SX1262_BUSY_PIN _PINNUM(0, 29)
#define SX1262_DIO1_PIN _PINNUM(0, 20)
#define SX1262_SCK_PIN _PINNUM(1, 11)
#define SX1262_MOSI_PIN _PINNUM(1, 15)
#define SX1262_MISO_PIN _PINNUM(0, 2)
#define SX1262_POWER_EN_PIN _PINNUM(0, 13)
#define SX1262_TXEN_PIN _PINNUM(0, 24)
#define SX1262_RXEN_PIN _PINNUM(0, 17)
#define SX1262_DIO2_AS_RF_SWITCH 0
#define SX1262_DIO3_AS_TCXO 0

#endif
