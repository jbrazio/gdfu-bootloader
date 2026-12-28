/*
 * The MIT License (MIT)
 *
 * Copyright (c) 2020 Yihui Xiong for Makerdiary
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

#ifndef _T1000_E_H
#define _T1000_E_H

#define _PINNUM(port, pin)    ((port)*32 + (pin))

/*------------------------------------------------------------------*/
/* LED
 *------------------------------------------------------------------*/
#define LEDS_NUMBER           1
#define LED_PRIMARY_PIN       _PINNUM(0, 24)  // Green
#define LED_STATE_ON          1

/*------------------------------------------------------------------*/
/* BUTTON
 *------------------------------------------------------------------*/
#define BUTTONS_NUMBER        2
#define BUTTON_1              _PINNUM(0, 6)  // Primary Button
#define BUTTON_2              _PINNUM(0, 18) // unusable: RESET
#define BUTTON_FRESET         BUTTON_1
#define BUTTON_DFU_HOLD_MS    3000 // also the power button: a short press starts the app
#define BUTTON_PULL           NRF_GPIO_PIN_PULLDOWN // active high

//--------------------------------------------------------------------+
// BLE OTA
//--------------------------------------------------------------------+
#define BLEDIS_MANUFACTURER   "Seeed Studio"
#define BLEDIS_MODEL          "T1000-E"

//--------------------------------------------------------------------+
// USB
//--------------------------------------------------------------------+
#define USB_DESC_VID            0x2886
#define USB_DESC_UF2_PID        0x0057
#define USB_DESC_CDC_ONLY_PID   0x0057

//--------------------------------------------------------------------+
// UF2
//--------------------------------------------------------------------+
#define UF2_PRODUCT_NAME        "Seeed T1000-E for Meshtastic"
#define UF2_VOLUME_LABEL        "T1000-E"
#define UF2_BOARD_ID            "nRF52840-T1000-E-v1"
#define UF2_INDEX_URL           "https://www.seeedstudio.com/SenseCAP-Card-Tracker-T1000-E-for-Meshtastic-p-5913.html"


//--------------------------------------------------------------------+
// Radio (LR1110) GFSK DFU configuration, pins from the MeshCore variant.
// The radio port uses the SX1262_* names for every radio.
//--------------------------------------------------------------------+
#define SX1262_SPI_INSTANCE   2
#define SX1262_CS_PIN         _PINNUM(0, 12)
#define SX1262_RESET_PIN      _PINNUM(1, 10)
#define SX1262_BUSY_PIN       _PINNUM(0, 7)
#define SX1262_DIO1_PIN       _PINNUM(1, 1)
#define SX1262_SCK_PIN        _PINNUM(0, 11)
#define SX1262_MOSI_PIN       _PINNUM(1, 9)
#define SX1262_MISO_PIN       _PINNUM(1, 8)

#endif /* _T1000_E_H */
