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

#ifndef _HELTEC_T096_H
#define _HELTEC_T096_H

#define _PINNUM(port, pin)    ((port)*32 + (pin))

/*------------------------------------------------------------------*/
/* LED
 *------------------------------------------------------------------*/
#define LEDS_NUMBER           1
#define LED_PRIMARY_PIN       _PINNUM(0, 28) // White
#define LED_STATE_ON          0

// #define LED_NEOPIXEL          _PINNUM(0, 14)
// #define NEOPIXEL_POWER_PIN    _PINNUM(0, 21)
// #define NEOPIXELS_NUMBER      2
#define BOARD_RGB_BRIGHTNESS  0x040404

/*------------------------------------------------------------------*/
/* BUTTON
 *------------------------------------------------------------------*/
#define BUTTONS_NUMBER        2
#define BUTTON_1              _PINNUM(1, 10)
#define BUTTON_2              _PINNUM(1, 2) // stock bootloader has this set to 34
#define BUTTON_PULL           NRF_GPIO_PIN_PULLUP

//--------------------------------------------------------------------+
// Display
//--------------------------------------------------------------------+

// VSensor required to power the display
#define DISPLAY_VSENSOR_PIN   _PINNUM(0,  26)
#define DISPLAY_VSENSOR_ON    1 

// #define DISPLAY_CONTROLLER_ST7789
#define DISPLAY_CONTROLLER_ST7735

#define DISPLAY_PIN_SCK       _PINNUM(0, 20)
#define DISPLAY_PIN_MOSI      _PINNUM(0, 17)

#define DISPLAY_PIN_CS        _PINNUM(0, 22)
#define DISPLAY_PIN_DC        _PINNUM(0, 15)
#define DISPLAY_PIN_RST       _PINNUM(0, 13)
#define DISPLAY_PIN_BL        _PINNUM(1, 12)
#define DISPLAY_BL_ON         0  // GPIO state to enable back light

#define DISPLAY_WIDTH         160
#define DISPLAY_HEIGHT        80

// USB FACING LEFT
#define DISPLAY_COL_OFFSET    24
#define DISPLAY_ROW_OFFSET    0
#define DISPLAY_MADCTL        (ST77XX_MADCTL_MY | ST7735_MADCTL_BGR)

// USB FACING RIGHT
//#define DISPLAY_COL_OFFSET 52
//#define DISPLAY_ROW_OFFSET 40
//#define DISPLAY_MADCTL   (ST77XX_MADCTL_MX | ST7735_MADCTL_BGR)

#define DISPLAY_VSCSAD        0

#define DISPLAY_TITLE         "T096"
#if defined(GFSK_DFU) && (GFSK_DFU == 1)
#define BANNER_TEXT           "kasvoton . meshcore.pt"
#else
#define BANNER_TEXT           "https://github.com/oltaco"
#endif
#define FONT_SIZE_LARGE       3
#define NOLABELS

// The three bars end at row 72, leaving an 8-row black strip (rows 72-79)
// for the GFSK profile label (src/screen.c). Bar 2 is exactly as high as the
// 32-row USB drive icon drawn at DRAG.
#define SCREEN_BAR1_Y         0
#define SCREEN_BAR1_H         32
#define SCREEN_BAR2_Y         32
#define SCREEN_BAR2_H         32
#define SCREEN_BAR3_Y         64
#define SCREEN_BAR3_H         8
#define BANNER_TEXT_X         0
#define BANNER_TEXT_Y         64
#define DISPLAY_TITLE_Y       1
#define UF2_VERSION_BASE_Y    24
#define BLE_OTA_Y             36
#define DRAG 32
#define DRAGX 4

//--------------------------------------------------------------------+
// Radio (SX1262) GFSK DFU configuration, pins from the Heltec Mesh Node
// T096 datasheet and the MeshCore heltec_t096 variant.
// KCT8103L front end: PA_CSD/PA_CTX are held high, so DIO2 (PA_CPS) selects
// TX (DIO2 high) or RX bypass (DIO2 low); DIO2 drives the RF switch and
// DIO3 powers the 1.8 V TCXO.
//--------------------------------------------------------------------+
#define SX1262_SPI_INSTANCE   2
#define SX1262_CS_PIN         _PINNUM(0, 5)
#define SX1262_RESET_PIN      _PINNUM(0, 16)
#define SX1262_BUSY_PIN       _PINNUM(0, 19)
#define SX1262_DIO1_PIN       _PINNUM(0, 21)
#define SX1262_SCK_PIN        _PINNUM(1, 8)
#define SX1262_MOSI_PIN       _PINNUM(0, 11)
#define SX1262_MISO_PIN       _PINNUM(0, 14)
#define SX1262_POWER_EN_PIN   _PINNUM(0, 30) // VFEM_Ctrl, FEM LDO enable
#define SX1262_PA_CSD_PIN     _PINNUM(0, 12) // KCT8103L chip enable (10k pulldown)
#define SX1262_PA_CTX_PIN     _PINNUM(1, 9)  // KCT8103L TX path control (10k pulldown)

//--------------------------------------------------------------------+
// BLE OTA
//--------------------------------------------------------------------+
#define BLEDIS_MANUFACTURER   "Heltec AutoMation"
#define BLEDIS_MODEL          "Tracker"

//--------------------------------------------------------------------+
// USB
//--------------------------------------------------------------------+
#define USB_DESC_VID           0x239A
#define USB_DESC_UF2_PID       0x0071
#define USB_DESC_CDC_ONLY_PID  0x0071

//------------- UF2 -------------//
#define UF2_PRODUCT_NAME      "Heltec-T096"
#define UF2_VOLUME_LABEL      "HeltecT096"
#define UF2_BOARD_ID          "Heltec-T096-v1"
#define UF2_INDEX_URL         "http://heltec.org/"

#endif
