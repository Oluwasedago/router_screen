// LVGL 9 configuration for router_screen (only what differs from the defaults).
#ifndef LV_CONF_H
#define LV_CONF_H  // LVGL checks this name to confirm the file was found

#define LV_COLOR_DEPTH 16

// Use the C library heap (internal RAM, then PSRAM via the ESP32 allocator).
// On the board, LVGL's many small objects go to PSRAM (app/lv_mem_psram.c).
// With the C library they landed in internal RAM (the framework keeps every
// allocation under 4 KB there) and starved Wi-Fi of buffers: "could not send
// data: 12" and 0 KB internal free were seen on 2026-12-13. The PC renderer
// keeps the C library.
#if defined(ESP_PLATFORM)
#define LV_USE_STDLIB_MALLOC LV_STDLIB_CUSTOM
#else
#define LV_USE_STDLIB_MALLOC LV_STDLIB_CLIB
#endif
#define LV_USE_STDLIB_STRING LV_STDLIB_CLIB
#define LV_USE_STDLIB_SPRINTF LV_STDLIB_CLIB

#define LV_DEF_REFR_PERIOD 20  // ms
#define LV_DPI_DEF 165         // 3.5" 480x320

#define LV_USE_LOG 0
#define LV_USE_ASSERT_NULL 1
#define LV_USE_ASSERT_MALLOC 1

// Fonts used by the UI (Montserrat stands in for the simulator's fonts).
#define LV_FONT_MONTSERRAT_10 1
#define LV_FONT_MONTSERRAT_12 1
#define LV_FONT_MONTSERRAT_14 1
#define LV_FONT_MONTSERRAT_16 1
#define LV_FONT_MONTSERRAT_18 1
#define LV_FONT_MONTSERRAT_20 1
#define LV_FONT_MONTSERRAT_28 1
#define LV_FONT_MONTSERRAT_36 1
#define LV_FONT_MONTSERRAT_48 1
#define LV_FONT_DEFAULT &lv_font_montserrat_14

// Widgets in use; the rest stay at their defaults.
#define LV_USE_ARC 1
#define LV_USE_LABEL 1
#define LV_USE_BUTTON 1
#define LV_USE_SLIDER 1
#define LV_USE_SWITCH 1
#define LV_USE_QRCODE 1  // guest Wi-Fi join code
#define LV_USE_CHART 1   // Diagnose > History
#define LV_USE_TINY_TTF 1  // big screensaver clock from an embedded TrueType font
#define LV_TINY_TTF_FILE_SUPPORT 0

#endif  // LV_CONF_H
