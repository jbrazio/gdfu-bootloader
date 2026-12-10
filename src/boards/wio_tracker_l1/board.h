/*
 * The MIT License (MIT)
 *
 * Copyright (c) 2018 Ha Thach for Adafruit Industries
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy
 * of this software and associated documentation files (the "Software"), to deal
 * in the Software without restriction, including without limitation the rights
 * to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
 * copies of the Software, and to permit persons to whom the Software is
 * furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in
 * all copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 * AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
 * OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN
 * THE SOFTWARE.
 */

#ifndef _TRACKER_L1
#define _TRACKER_L1

#define _PINNUM(port, pin)    ((port)*32 + (pin))

/*------------------------------------------------------------------*/
/* LED
 *------------------------------------------------------------------*/
#define LEDS_NUMBER           1
#define LED_PRIMARY_PIN       _PINNUM(1, 1)
#define LED_STATE_ON          1

#define NEOPIXELS_NUMBER      0

/*------------------------------------------------------------------*/
/* BUTTON
 *------------------------------------------------------------------*/
#define BUTTONS_NUMBER        2
#define BUTTON_1              _PINNUM(0, 8) // user button
#define BUTTON_2              _PINNUM(0, 8)
#define BUTTON_PULL           NRF_GPIO_PIN_PULLUP

//--------------------------------------------------------------------+
// Display: SH1106 128x64 OLED on I2C (pins and address from the MeshCore variant)
//--------------------------------------------------------------------+
#define DISPLAY_PIN_SDA       _PINNUM(0, 6)
#define DISPLAY_PIN_SCL       _PINNUM(0, 5)
#define DISPLAY_I2C_ADDR      0x3D
#define DISPLAY_WIDTH         128
#define DISPLAY_HEIGHT        64

#define DISPLAY_TITLE         "TRACKER L1"
#define FONT_SIZE_LARGE       2
#define DISPLAY_TITLE_Y       0
#define UF2_VERSION_BASE_Y    20
#define BLE_OTA_Y             32
#define BANNER_TEXT_Y         54
#if defined(GFSK_DFU) && (GFSK_DFU == 1)
#define BANNER_TEXT           "meshcore.pt"
#else
#define BANNER_TEXT           "github.com/oltaco"
#endif

//--------------------------------------------------------------------+
// BLE OTA
//--------------------------------------------------------------------+
#define BLEDIS_MANUFACTURER   "Seeed"
#define BLEDIS_MODEL          "Wio Tracker L1"

//--------------------------------------------------------------------+
// USB
//--------------------------------------------------------------------+
#define USB_DESC_VID           0x2886
#define USB_DESC_UF2_PID       0x1667
#define USB_DESC_CDC_ONLY_PID  0x1667

//------------- UF2 -------------//
#define UF2_PRODUCT_NAME   "Seeed TRACKER L1"
#define UF2_VOLUME_LABEL   "TRACKER L1"
#define UF2_BOARD_ID       "TRACKER L1"
#define UF2_INDEX_URL      "https://www.seeedstudio.com/"

//--------------------------------------------------------------------+
// Radio (SX1262) GFSK DFU configuration, pins from the MeshCore variant, not hardware-validated
// Seeed Wio-SX1262 module: RXEN only (no TXEN), DIO2 RF switch, DIO3 TCXO 1.8 V
//--------------------------------------------------------------------+
#define SX1262_SPI_INSTANCE   2
#define SX1262_CS_PIN         _PINNUM(1, 14)
#define SX1262_RESET_PIN      _PINNUM(1, 7)
#define SX1262_BUSY_PIN       _PINNUM(1, 10)
#define SX1262_DIO1_PIN       _PINNUM(0, 7)
#define SX1262_SCK_PIN        _PINNUM(0, 30)
#define SX1262_MOSI_PIN       _PINNUM(0, 28)
#define SX1262_MISO_PIN       _PINNUM(0, 3)
#define SX1262_RXEN_PIN       _PINNUM(1, 8)

#endif // _TRACKER_L1
