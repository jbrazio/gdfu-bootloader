/*
 * The MIT License (MIT)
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

#ifndef _THINKNODE_M6_H
#define _THINKNODE_M6_H

#define _PINNUM(port, pin)    ((port)*32 + (pin))

/*------------------------------------------------------------------*/
/* LED
 *------------------------------------------------------------------*/
#define LEDS_NUMBER       1
#define LED_PRIMARY_PIN   _PINNUM(0, 7) // Blue
#define LED_STATE_ON      1

/*------------------------------------------------------------------*/
/* BUTTON
 *------------------------------------------------------------------*/
#define BUTTONS_NUMBER    2  // hold down user button on boot to enter OTA DFU mode.
#define BUTTON_1          _PINNUM(0, 17)  // user button
#define BUTTON_2          _PINNUM(0, 17)
#define BUTTON_PULL       NRF_GPIO_PIN_PULLUP

//--------------------------------------------------------------------+
// BLE OTA
//--------------------------------------------------------------------+
#define BLEDIS_MANUFACTURER  "ELECROW"
#define BLEDIS_MODEL         "ThinkNodeM6"

//--------------------------------------------------------------------+
// USB
//--------------------------------------------------------------------+
#define USB_DESC_VID           0x239A
#define USB_DESC_UF2_PID       0x00DA
#define USB_DESC_CDC_ONLY_PID  0x00DA

#define UF2_PRODUCT_NAME  "ELECROW ThinkNodeM6"
#define UF2_VOLUME_LABEL  "ThinkNodeM6"
#define UF2_BOARD_ID      "nRF52840-ThinkNodeM6-v1"
#define UF2_INDEX_URL     "https://www.elecrow.com"

//--------------------------------------------------------------------+
// Radio (SX1262) GFSK DFU configuration
// DIO2 RF switch, DIO3 TCXO 3.3 V (SX1262_TCXO_VOLTAGE in board.mk).
// P0.27 enables the board's peripheral supply (PIN_PWR_EN in MeshCore).
//--------------------------------------------------------------------+
#define SX1262_SPI_INSTANCE   2
#define SX1262_CS_PIN         _PINNUM(1, 12)
#define SX1262_RESET_PIN      _PINNUM(1, 10)
#define SX1262_BUSY_PIN       _PINNUM(1, 11)
#define SX1262_DIO1_PIN       _PINNUM(1, 6)
#define SX1262_SCK_PIN        _PINNUM(1, 13)
#define SX1262_MOSI_PIN       _PINNUM(1, 14)
#define SX1262_MISO_PIN       _PINNUM(1, 15)
#define SX1262_POWER_EN_PIN   _PINNUM(0, 27)

#endif // _THINKNODE_M6_H