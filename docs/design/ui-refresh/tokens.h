// PROPOSAL ONLY. Not included by any firmware file. Mirrors tokens.json in this folder.
// RGB888 values for lv_color_hex(). Alpha tints are listed as {hex, opacity 0-255} for lv_obj_set_style_bg_opa.
#pragma once
#include <stdint.h>

struct UiPalette {
  uint32_t bg, card, rail, line, edge, ink, muted, chip, track;
  uint32_t ok, bad, accent, info, button, button_ink, saver_bg;
  uint8_t ok_bg_opa, ok_line_opa, bad_bg_opa, bad_line_opa, accent_bg_opa;  // tint of ok/bad/accent colour over bg
};

// opacity: 0.11 -> 28, 0.12 -> 31, 0.35 -> 89, 0.45 -> 115, 0.16 -> 41, 0.10 -> 26, 0.08 -> 20, 0.40 -> 102
static const UiPalette kDark = {
  0x0D0E12, 0x16181F, 0x111318, 0x262A34, 0x2A2E3A, 0xF4F5F8, 0xA3A9B8, 0x20232C, 0x262A34,
  0x5FD08F, 0xFF7B7B, 0xFF9A4D, 0x7FB2FF, 0xF4F5F8, 0x0D0E12, 0x000000,
  28, 89, 31, 115, 41};

static const UiPalette kLight = {
  0xF1F3F7, 0xFFFFFF, 0xFFFFFF, 0xDADFE8, 0xC9D0DC, 0x12141A, 0x545B6A, 0xEDF0F5, 0xDCE1EA,
  0x0F6E42, 0xC0283C, 0xC24E00, 0x2A62A8, 0x12141A, 0xFFFFFF, 0xF7F8FB,
  26, 89, 20, 102, 31};

// Type scale in px. Inter is NOT in the firmware yet: each size/weight needs an lv_font_conv build (see README).
enum UiFontPx { kFontClock = 140, kFontMoodTitle = 34, kFontMoodTitleLong = 26, kFontNumber = 22,
                kFontCardTitle = 18, kFontButton = 14, kFontLabel = 13, kFontCaption = 12 };
