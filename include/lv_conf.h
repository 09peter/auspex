// LVGL 8.4 configuration for Auspex. Anything not set here uses LVGL's defaults (lv_conf_internal.h).
#if 1
#ifndef LV_CONF_H
#define LV_CONF_H
#include <stdint.h>

#define LV_COLOR_DEPTH 16
#define LV_COLOR_16_SWAP 0

#define LV_MEM_CUSTOM 0
#define LV_MEM_SIZE (96U * 1024U)

#define LV_DISP_DEF_REFR_PERIOD 20
#define LV_INDEV_DEF_READ_PERIOD 20

#if defined(ARDUINO) || defined(ESP_PLATFORM)
#define LV_TICK_CUSTOM 1
#define LV_TICK_CUSTOM_INCLUDE "Arduino.h"
#define LV_TICK_CUSTOM_SYS_TIME_EXPR (millis())
#else
#define LV_TICK_CUSTOM 0  // host renderer calls lv_tick_inc()
#endif

#define LV_DPI_DEF 270
#define LV_DRAW_COMPLEX 1
#define LV_CIRCLE_CACHE_SIZE 8

#define LV_USE_LOG 1
#define LV_LOG_LEVEL LV_LOG_LEVEL_WARN
#define LV_LOG_PRINTF 1

#define LV_FONT_MONTSERRAT_14 1
#define LV_FONT_DEFAULT &lv_font_montserrat_14
#define LV_TXT_ENC LV_TXT_ENC_UTF8

#define LV_USE_ARC 1
#define LV_USE_LABEL 1
#define LV_USE_FLEX 1
#define LV_USE_QRCODE 1
#define LV_USE_SNAPSHOT 1

#define LV_USE_THEME_DEFAULT 1
#define LV_THEME_DEFAULT_DARK 1

#endif
#endif
