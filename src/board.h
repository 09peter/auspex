// Waveshare ESP32-S3-Touch-AMOLED-1.75 (SKU 31261): pin map and chip addresses.
// Cross-checked against two open-source firmwares for this board (Capsule Radar, MIT;
// TamaPoke) and Waveshare's pin_config.h.
#pragma once

#define BOARD_NAME "ESP32-S3-Touch-AMOLED-1.75"

// CO5300 466x466 AMOLED over QSPI
#define PIN_LCD_CS 12
#define PIN_LCD_RST 39
#define PIN_LCD_SCLK 38
#define PIN_LCD_D0 4
#define PIN_LCD_D1 5
#define PIN_LCD_D2 6
#define PIN_LCD_D3 7
#define LCD_COL_OFFSET 6
#define LCD_ROW_OFFSET 0
#define LCD_QSPI_HZ 40000000  // vendor clock; 80 MHz also reported to work
#define SCREEN_W 466
#define SCREEN_H 466

// Shared I2C: touch, PMIC, IMU, RTC, codec
#define PIN_I2C_SDA 15
#define PIN_I2C_SCL 14

// CST9217 touch
#define I2C_ADDR_TOUCH 0x5A
#define PIN_TP_INT 11      // low while touched: also the light-sleep wake source
#define PIN_TP_RST 40
#define TP_MIRROR_X true
#define TP_MIRROR_Y true

// AXP2101 PMIC (battery gauge, PWR key, power off)
#define I2C_ADDR_PMIC 0x34

// QMI8658 IMU: not used by Auspex, put into power-down at boot
#define I2C_ADDR_IMU 0x6B
