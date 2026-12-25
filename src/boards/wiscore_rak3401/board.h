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

#ifndef _WISCORE_RAK3401_BOARD_H
#define _WISCORE_RAK3401_BOARD_H

// change default 1.8v to 3.3v, add by taylor
#define UICR_REGOUT0_VALUE UICR_REGOUT0_VOUT_3V3

#define _PINNUM(port, pin)    ((port)*32 + (pin))

/*------------------------------------------------------------------*/
/* LED
 *------------------------------------------------------------------*/
#define LEDS_NUMBER           2
#define LED_PRIMARY_PIN       _PINNUM(1, 3)
#define LED_SECONDARY_PIN     _PINNUM(1, 4)
#define LED_STATE_ON          1

/*------------------------------------------------------------------*/
/* BUTTON
 *------------------------------------------------------------------*/
#define BUTTONS_NUMBER        2
#define BUTTON_1              _PINNUM(0, 8)	// change default 0.0 to 0.8, add by Michael. This pin is not connected on 4631. 
#define BUTTON_2              _PINNUM(0, 8)	// change default 0.0 to 0.8, add by Michael. This pin is not connected on 4631. 
#define BUTTON_PULL           NRF_GPIO_PIN_PULLUP
// The RAK3401 1W has no user button: never read P0.08 as a DFU request. DFU starts
// only on a request from the installed firmware (GPREGRET magic), double reset or no valid app.
#define BOARD_NO_DFU_BUTTON   1

//--------------------------------------------------------------------+
// BLE OTA
//--------------------------------------------------------------------+
#define BLEDIS_MANUFACTURER   "RAKWireless"
#define BLEDIS_MODEL          "WisBlock RAK3401"

//--------------------------------------------------------------------+
// USB
//--------------------------------------------------------------------+
#define USB_DESC_VID           0x239A
#define USB_DESC_UF2_PID       0x0029
#define USB_DESC_CDC_ONLY_PID  0x002A

//------------- UF2 -------------//
#define UF2_PRODUCT_NAME      "WisBlock RAK3401 Board"
#define UF2_VOLUME_LABEL      "RAK3401"
#define UF2_BOARD_ID          "WisBlock-RAK3401-Board"
#define UF2_INDEX_URL         "https://store.rakwireless.com/collections/wisblock-core"

//--------------------------------------------------------------------+
// Radio (SX1262) GFSK DFU configuration (not hardware-validated)
// SKY66122 FEM enable; P0.09/P0.10 are NFC pins, UICR NFCPINS must already be cleared
//--------------------------------------------------------------------+
#define SX1262_SPI_INSTANCE   2
#define SX1262_CS_PIN         _PINNUM(0, 26)
#define SX1262_RESET_PIN      _PINNUM(0, 4)
#define SX1262_BUSY_PIN       _PINNUM(0, 9)
#define SX1262_DIO1_PIN       _PINNUM(0, 10)
#define SX1262_SCK_PIN        _PINNUM(0, 3)
#define SX1262_MOSI_PIN       _PINNUM(0, 30)
#define SX1262_MISO_PIN       _PINNUM(0, 29)
#define SX1262_POWER_EN_PIN   _PINNUM(0, 21)
// WB_IO2: 3V3_S rail and the RAK13302 5 V boost that supplies the SKY66122 PA.
#define SX1262_PA_SUPPLY_EN_PIN _PINNUM(1, 2)

#endif // _WISCORE_RAK3401_BOARD_H
