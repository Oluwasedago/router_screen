// LVGL screen UI. Geometry is the simulator's (480x320, rail 60, top bar 36,
// padding 14; gauge viewBox 200x192 scaled to the card).
#include "ui.h"

#include <lvgl.h>

#include <cmath>
#include <cstdio>
#include <cstring>
#include <initializer_list>

namespace ui {
namespace {

// ---- Palette (day theme, docs/ui-spec.md) ----
const lv_color_t kBg = lv_color_hex(0xF2F5F9);
const lv_color_t kCard = lv_color_hex(0xFFFFFF);
const lv_color_t kInk = lv_color_hex(0x3C1E3B);
const lv_color_t kMuted = lv_color_hex(0x7D6C7C);
const lv_color_t kOrange = lv_color_hex(0xFC7F22);
const lv_color_t kPlum = lv_color_hex(0x542B53);
const lv_color_t kTrack = lv_color_hex(0xB8CEDD);
const lv_color_t kRailInk = lv_color_hex(0xE6D8E6);
const lv_color_t kOk = lv_color_hex(0x2E9E6B);
const lv_color_t kWarn = lv_color_hex(0xE8B31F);
const lv_color_t kBad = lv_color_hex(0xD6455D);
const lv_color_t kInfo = lv_color_hex(0x5B8DB8);

constexpr int kW = 480, kH = 320, kRail = 60, kTop = 36, kPad = 14;
constexpr int kBodyX = kRail + kPad, kBodyW = kW - kRail - 2 * kPad;  // 74, 392
constexpr int kGaugeH = 200, kStripH = 62, kGap = 8;
constexpr int kCardW = (kBodyW - 10) / 2;  // 191

lv_color_t moodColour(model::Mood m) {
  switch (m) {
    case model::Mood::Happy: return kOk;
    case model::Mood::Meh: return kWarn;
    case model::Mood::Worried: return kOrange;
    case model::Mood::Down: return kBad;
    default: return kInfo;
  }
}

const char* moodTitle(model::Mood m) {
  switch (m) {
    case model::Mood::Happy: return "All good";
    case model::Mood::Meh: return "A bit slow";
    case model::Mood::Worried: return "No internet";
    case model::Mood::Down: return "Router not answering";
    default: return "Rebooting...";
  }
}

lv_obj_t* plain(lv_obj_t* parent) {
  lv_obj_t* o = lv_obj_create(parent);
  lv_obj_remove_style_all(o);
  lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE);
  return o;
}

lv_obj_t* card(lv_obj_t* parent, int x, int y, int w, int h) {
  lv_obj_t* o = plain(parent);
  lv_obj_set_pos(o, x, y);
  lv_obj_set_size(o, w, h);
  lv_obj_set_style_bg_color(o, kCard, 0);
  lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
  lv_obj_set_style_radius(o, 14, 0);
  lv_obj_set_style_shadow_width(o, 12, 0);
  lv_obj_set_style_shadow_offset_y(o, 3, 0);
  lv_obj_set_style_shadow_color(o, kInk, 0);
  lv_obj_set_style_shadow_opa(o, 22, 0);
  return o;
}

lv_obj_t* label(lv_obj_t* parent, const lv_font_t* font, lv_color_t colour, const char* text = "") {
  lv_obj_t* l = lv_label_create(parent);
  lv_obj_set_style_text_font(l, font, 0);
  lv_obj_set_style_text_color(l, colour, 0);
  lv_label_set_text(l, text);
  return l;
}

// ---- Gauge ----
struct Gauge {
  lv_obj_t* arc;
  lv_obj_t* value;
  lv_obj_t* marks[5];
  lv_obj_t* capScale;
  int top = -1;
};

constexpr double kS = kCardW / 200.0;  // viewBox scale
constexpr int kArcW = 12;              // stroke 13 in the simulator
const int kR = static_cast<int>(68 * kS + 0.5);
constexpr int kCx = kCardW / 2;
constexpr int kCy = 98;

Gauge makeGauge(lv_obj_t* parent, int x, bool down) {
  Gauge g;
  lv_obj_t* c = card(parent, x, kTop, kCardW, kGaugeH);
  const lv_color_t col = down ? kOrange : kPlum;

  g.arc = lv_arc_create(c);
  const int d = 2 * kR + kArcW;
  lv_obj_set_size(g.arc, d, d);
  lv_obj_set_pos(g.arc, kCx - d / 2, kCy - d / 2);
  lv_arc_set_rotation(g.arc, 0);
  lv_arc_set_bg_angles(g.arc, 135, 45);  // 270 degrees, start lower-left, clockwise
  lv_arc_set_range(g.arc, 0, 1000);
  lv_arc_set_value(g.arc, 0);
  lv_obj_remove_flag(g.arc, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_set_style_arc_color(g.arc, kTrack, LV_PART_MAIN);
  lv_obj_set_style_arc_width(g.arc, kArcW, LV_PART_MAIN);
  lv_obj_set_style_arc_rounded(g.arc, true, LV_PART_MAIN);
  lv_obj_set_style_arc_color(g.arc, col, LV_PART_INDICATOR);
  lv_obj_set_style_arc_width(g.arc, kArcW, LV_PART_INDICATOR);
  lv_obj_set_style_arc_rounded(g.arc, true, LV_PART_INDICATOR);
  lv_obj_set_style_bg_color(g.arc, lv_color_white(), LV_PART_KNOB);
  lv_obj_set_style_border_color(g.arc, col, LV_PART_KNOB);
  lv_obj_set_style_border_width(g.arc, 4, LV_PART_KNOB);
  lv_obj_set_style_pad_all(g.arc, 1, LV_PART_KNOB);
  lv_obj_set_style_shadow_width(g.arc, 0, LV_PART_KNOB);

  g.value = label(c, &lv_font_montserrat_36, kInk, "0");
  lv_obj_align(g.value, LV_ALIGN_TOP_MID, 0, kCy - 24);
  lv_obj_t* unit = label(c, &lv_font_montserrat_12, kMuted, "Mbit/s");
  lv_obj_align(unit, LV_ALIGN_TOP_MID, 0, kCy + 16);

  for (int i = 0; i < 5; ++i) {
    g.marks[i] = label(c, &lv_font_montserrat_10, kMuted, "");
    lv_obj_set_style_text_align(g.marks[i], LV_TEXT_ALIGN_CENTER, 0);
  }

  lv_obj_t* cap = plain(c);
  lv_obj_set_size(cap, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
  lv_obj_set_flex_flow(cap, LV_FLEX_FLOW_ROW);
  lv_obj_set_style_pad_column(cap, 6, 0);
  lv_obj_align(cap, LV_ALIGN_BOTTOM_MID, 0, -8);
  lv_obj_t* name = label(cap, &lv_font_montserrat_12, kInk, down ? "DOWNLOAD" : "UPLOAD");
  lv_obj_set_style_text_letter_space(name, 1, 0);
  g.capScale = label(cap, &lv_font_montserrat_12, kMuted, "");
  return g;
}

void placeMarks(Gauge& g, const model::Scale& s) {
  const double r = (68 + 19) * kS;
  for (int i = 0; i < 5; ++i) {
    lv_label_set_text_fmt(g.marks[i], "%d", s.marks[i]);
    const double a = (135 + 270.0 * i / 4) * M_PI / 180.0;
    const int px = kCx + static_cast<int>(lround(r * cos(a)));
    const int py = kCy + static_cast<int>(lround(r * sin(a)));
    lv_obj_align(g.marks[i], LV_ALIGN_CENTER, px - kCardW / 2, py - kGaugeH / 2);
  }
}

void fmtRate(char* out, size_t n, double v, bool off) {
  if (off) snprintf(out, n, "-");
  else if (v < 0.05) snprintf(out, n, "0");
  else if (v < 10) snprintf(out, n, "%.1f", v);
  else snprintf(out, n, "%d", static_cast<int>(lround(v)));
}

void setGauge(Gauge& g, double mbps, double base, bool autoScale, bool off) {
  const model::Scale& s = model::scaleFor(base);
  if (s.top != g.top) {
    g.top = s.top;
    placeMarks(g, s);
    lv_label_set_text_fmt(g.capScale, "%s %d", autoScale ? "auto" : "plan", s.top);
  }
  const double f = off ? 0 : model::gaugeFraction(mbps, s);
  lv_arc_set_value(g.arc, static_cast<int32_t>(lround(f * 1000)));
  lv_obj_set_style_arc_opa(g.arc, f > 0.003 ? LV_OPA_COVER : LV_OPA_TRANSP, LV_PART_INDICATOR);
  char buf[12];
  fmtRate(buf, sizeof buf, mbps, off);
  lv_label_set_text(g.value, buf);
}

// ---- Face (simulator's 120-unit face scaled to the box) ----
void faceArc(lv_obj_t* p, double k, double cx, double cy, double r, int a0, int a1, lv_color_t col) {
  const int w = 2;
  const int d = static_cast<int>(lround(2 * r * k)) + w;
  lv_obj_t* a = lv_arc_create(p);
  lv_obj_set_size(a, d, d);
  lv_obj_set_pos(a, static_cast<int>(lround(cx * k)) - d / 2, static_cast<int>(lround(cy * k)) - d / 2);
  lv_arc_set_rotation(a, 0);
  lv_arc_set_bg_angles(a, a0, a1);
  lv_obj_remove_flag(a, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_set_style_arc_color(a, col, LV_PART_MAIN);
  lv_obj_set_style_arc_width(a, w, LV_PART_MAIN);
  lv_obj_set_style_arc_rounded(a, true, LV_PART_MAIN);
  lv_obj_set_style_arc_opa(a, LV_OPA_TRANSP, LV_PART_INDICATOR);
  lv_obj_set_style_opa(a, LV_OPA_TRANSP, LV_PART_KNOB);
}

lv_obj_t* faceDot(lv_obj_t* p, double k, double cx, double cy, double dia, lv_color_t col, bool ring) {
  lv_obj_t* o = plain(p);
  const int d = static_cast<int>(lround(dia * k));
  lv_obj_set_size(o, d, d);
  lv_obj_set_pos(o, static_cast<int>(lround(cx * k)) - d / 2, static_cast<int>(lround(cy * k)) - d / 2);
  lv_obj_set_style_radius(o, LV_RADIUS_CIRCLE, 0);
  if (ring) {
    lv_obj_set_style_border_color(o, col, 0);
    lv_obj_set_style_border_width(o, 2, 0);
  } else {
    lv_obj_set_style_bg_color(o, col, 0);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
  }
  return o;
}

void drawFace(lv_obj_t* box, model::Mood m) {
  lv_obj_clean(box);
  const int px = lv_obj_get_width(box);
  const double k = px / 120.0;
  const lv_color_t col = moodColour(m);
  lv_obj_t* head = faceDot(box, k, 60, 60, 100, col, false);
  lv_obj_set_style_bg_opa(head, 36, 0);  // ~14 %
  lv_obj_set_style_border_color(head, col, 0);
  lv_obj_set_style_border_width(head, 2, 0);
  switch (m) {
    case model::Mood::Happy:
      faceDot(box, k, 43, 50, 12, col, false);
      faceDot(box, k, 77, 50, 12, col, false);
      faceArc(box, k, 60, 58, 25, 29, 151, col);
      break;
    case model::Mood::Meh: {
      faceDot(box, k, 43, 50, 12, col, false);
      faceDot(box, k, 77, 50, 12, col, false);
      lv_obj_t* mouth = plain(box);
      lv_obj_set_size(mouth, static_cast<int>(lround(36 * k)), 2);
      lv_obj_set_pos(mouth, static_cast<int>(lround(42 * k)), static_cast<int>(lround(80 * k)) - 1);
      lv_obj_set_style_bg_color(mouth, col, 0);
      lv_obj_set_style_bg_opa(mouth, LV_OPA_COVER, 0);
      lv_obj_set_style_radius(mouth, 1, 0);
      break;
    }
    case model::Mood::Worried:
      faceDot(box, k, 43, 50, 12, col, false);
      faceDot(box, k, 77, 50, 12, col, false);
      faceArc(box, k, 60, 104, 25, 225, 315, col);
      break;
    case model::Mood::Down:
      for (int x : {43, 77}) {
        lv_obj_t* e = label(box, &lv_font_montserrat_10, col, LV_SYMBOL_CLOSE);
        lv_obj_align(e, LV_ALIGN_TOP_LEFT, static_cast<int>(lround(x * k)) - 4, static_cast<int>(lround(49 * k)) - 6);
      }
      faceArc(box, k, 60, 103, 23, 219, 321, col);
      break;
    default:  // rebooting
      faceDot(box, k, 43, 50, 18, col, true);
      faceDot(box, k, 77, 50, 18, col, true);
      faceDot(box, k, 60, 82, 13, col, true);
      break;
  }
}

// ---- Screen state ----
struct {
  lv_obj_t* railBtn[5];
  lv_obj_t* railBar[5];
  lv_obj_t* title;
  lv_obj_t* ssid;
  lv_obj_t* guest;
  lv_obj_t* clock;
  lv_obj_t* home;
  lv_obj_t* placeholder;
  Gauge dn, up;
  lv_obj_t* strip;
  lv_obj_t* face;
  lv_obj_t* moodT;
  lv_obj_t* moodSub;
  lv_obj_t* chipVal[3];
  int page = 0;
  bool haveMood = false;
  model::Mood mood = model::Mood::Happy;
  void (*moodTap)() = nullptr;
} S;

const char* const kPages[5] = {"Home", "Devices", "Diagnose", "Actions", "Settings"};
const char* const kIcons[5] = {LV_SYMBOL_HOME, LV_SYMBOL_LIST, LV_SYMBOL_EYE_OPEN, LV_SYMBOL_POWER, LV_SYMBOL_SETTINGS};

void selectPage(int p) {
  S.page = p;
  for (int i = 0; i < 5; ++i) {
    const bool on = i == p;
    lv_obj_set_style_text_color(S.railBtn[i], on ? kOrange : kRailInk, 0);
    lv_obj_set_style_opa(S.railBtn[i], on ? LV_OPA_COVER : 204, 0);
    if (on) lv_obj_remove_flag(S.railBar[i], LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(S.railBar[i], LV_OBJ_FLAG_HIDDEN);
  }
  lv_label_set_text(S.title, kPages[p]);
  if (p == 0) {
    lv_obj_remove_flag(S.home, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(S.placeholder, LV_OBJ_FLAG_HIDDEN);
    lv_obj_remove_flag(S.ssid, LV_OBJ_FLAG_HIDDEN);
    lv_obj_remove_flag(S.guest, LV_OBJ_FLAG_HIDDEN);
  } else {
    lv_obj_add_flag(S.home, LV_OBJ_FLAG_HIDDEN);
    lv_obj_remove_flag(S.placeholder, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(S.ssid, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(S.guest, LV_OBJ_FLAG_HIDDEN);
  }
}

void buildRail(lv_obj_t* scr) {
  lv_obj_t* rail = plain(scr);
  lv_obj_set_size(rail, kRail, kH);
  lv_obj_set_style_bg_color(rail, kPlum, 0);
  lv_obj_set_style_bg_opa(rail, LV_OPA_COVER, 0);
  const int top = 6, h = (kH - 12) / 5;
  for (int i = 0; i < 5; ++i) {
    lv_obj_t* b = plain(rail);
    lv_obj_set_pos(b, 0, top + i * h);
    lv_obj_set_size(b, kRail, h);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(
        b, [](lv_event_t* e) { selectPage(static_cast<int>(reinterpret_cast<intptr_t>(lv_event_get_user_data(e)))); },
        LV_EVENT_CLICKED, reinterpret_cast<void*>(static_cast<intptr_t>(i)));
    lv_obj_t* icon = label(b, &lv_font_montserrat_16, kRailInk, kIcons[i]);
    lv_obj_remove_local_style_prop(icon, LV_STYLE_TEXT_COLOR, 0);  // inherit from the button
    lv_obj_align(icon, LV_ALIGN_CENTER, 0, -8);
    lv_obj_t* name = label(b, &lv_font_montserrat_10, kRailInk, kPages[i]);
    lv_obj_remove_local_style_prop(name, LV_STYLE_TEXT_COLOR, 0);
    lv_obj_align(name, LV_ALIGN_CENTER, 0, 12);
    S.railBtn[i] = b;
    lv_obj_t* bar = plain(b);
    lv_obj_set_size(bar, 3, h - 24);
    lv_obj_set_pos(bar, 0, 12);
    lv_obj_set_style_bg_color(bar, kOrange, 0);
    lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(bar, 2, 0);
    S.railBar[i] = bar;
  }
}

void buildTop(lv_obj_t* scr) {
  lv_obj_t* top = plain(scr);
  lv_obj_set_pos(top, kRail, 0);
  lv_obj_set_size(top, kW - kRail, kTop);
  lv_obj_set_style_pad_hor(top, kPad, 0);
  lv_obj_set_flex_flow(top, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(top, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  S.title = label(top, &lv_font_montserrat_18, kInk, "Home");
  lv_obj_t* ss = plain(top);
  lv_obj_set_size(ss, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
  lv_obj_set_flex_flow(ss, LV_FLEX_FLOW_ROW);
  lv_obj_set_style_pad_column(ss, 10, 0);
  S.ssid = label(ss, &lv_font_montserrat_12, kMuted, "");
  S.guest = label(ss, &lv_font_montserrat_12, kMuted, "");
  S.clock = label(top, &lv_font_montserrat_14, kMuted, "--:--");
}

void buildHome(lv_obj_t* scr) {
  S.home = plain(scr);
  lv_obj_set_pos(S.home, kBodyX, 0);
  lv_obj_set_size(S.home, kBodyW, kH);
  lv_obj_set_style_pad_all(S.home, 0, 0);
  lv_obj_set_style_shadow_width(S.home, 0, 0);
  lv_obj_add_flag(S.home, LV_OBJ_FLAG_OVERFLOW_VISIBLE);  // card shadows

  S.dn = makeGauge(S.home, 0, true);
  S.up = makeGauge(S.home, kCardW + 10, false);

  const int y = kTop + kGaugeH + kGap;
  S.strip = card(S.home, 0, y, kBodyW, kStripH);
  lv_obj_set_style_border_side(S.strip, LV_BORDER_SIDE_LEFT, 0);
  lv_obj_set_style_border_width(S.strip, 5, 0);
  lv_obj_add_flag(S.strip, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_event_cb(
      S.strip, [](lv_event_t*) {
        if (S.moodTap) S.moodTap();
      },
      LV_EVENT_CLICKED, nullptr);

  S.face = plain(S.strip);
  lv_obj_set_size(S.face, 46, 46);
  lv_obj_set_pos(S.face, 8, (kStripH - 46) / 2);

  const int chipW = 54, chipGap = 6, chipX0 = kBodyW - 10 - 3 * chipW - 2 * chipGap;
  const int textX = 8 + 46 + 10;
  S.moodT = label(S.strip, &lv_font_montserrat_16, kInk, "");
  lv_obj_set_pos(S.moodT, textX, 9);
  lv_obj_set_width(S.moodT, chipX0 - textX - 8);
  lv_label_set_long_mode(S.moodT, LV_LABEL_LONG_DOT);
  S.moodSub = label(S.strip, &lv_font_montserrat_12, kMuted, "");
  lv_obj_set_pos(S.moodSub, textX, 29);
  lv_obj_set_size(S.moodSub, chipX0 - textX - 8, 28);
  lv_label_set_long_mode(S.moodSub, LV_LABEL_LONG_DOT);

  const char* const names[3] = {"DEVICES", "LATENCY", "RADIOS"};
  for (int i = 0; i < 3; ++i) {
    lv_obj_t* c = plain(S.strip);
    lv_obj_set_size(c, chipW, 44);
    lv_obj_set_pos(c, chipX0 + i * (chipW + chipGap), (kStripH - 44) / 2);
    lv_obj_set_style_bg_color(c, kBg, 0);
    lv_obj_set_style_bg_opa(c, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(c, 10, 0);
    S.chipVal[i] = label(c, &lv_font_montserrat_16, kInk, "-");
    lv_obj_align(S.chipVal[i], LV_ALIGN_TOP_MID, 0, 5);
    lv_obj_t* n = label(c, &lv_font_montserrat_10, kMuted, names[i]);
    lv_obj_align(n, LV_ALIGN_BOTTOM_MID, 0, -5);
  }
}

}  // namespace

void begin() {
  lv_obj_t* scr = lv_screen_active();
  lv_obj_remove_flag(scr, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_set_style_bg_color(scr, kBg, 0);
  lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
  buildHome(scr);
  buildRail(scr);
  buildTop(scr);
  S.placeholder = label(scr, &lv_font_montserrat_14, kMuted, "Not built yet.\nThis page comes after Home.");
  lv_obj_set_style_text_align(S.placeholder, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_align(S.placeholder, LV_ALIGN_CENTER, kRail / 2, kTop / 2);
  selectPage(0);
}

void onMoodTap(void (*cb)()) { S.moodTap = cb; }

void showHome(const HomeData& d) {
  const bool off = d.mood == model::Mood::Down || d.mood == model::Mood::Rebooting;
  setGauge(S.dn, d.downMbps, d.downBase, d.scaleAuto, off);
  setGauge(S.up, d.upMbps, d.upBase, d.scaleAuto, off);

  if (!S.haveMood || S.mood != d.mood) {
    S.haveMood = true;
    S.mood = d.mood;
    drawFace(S.face, d.mood);
    lv_obj_set_style_border_color(S.strip, moodColour(d.mood), 0);
    lv_label_set_text(S.moodT, moodTitle(d.mood));
  }
  if (strcmp(lv_label_get_text(S.moodSub), d.moodSub) != 0) lv_label_set_text(S.moodSub, d.moodSub);

  char b[16];
  if (d.devices >= 0) snprintf(b, sizeof b, "%d", d.devices);
  else snprintf(b, sizeof b, "-");
  lv_label_set_text(S.chipVal[0], b);
  if (d.latencyMs >= 0) snprintf(b, sizeof b, "%d ms", d.latencyMs);
  else snprintf(b, sizeof b, "-");
  lv_label_set_text(S.chipVal[1], b);
  if (d.radiosOn >= 0) snprintf(b, sizeof b, "%d/%d", d.radiosOn, d.radiosTotal);
  else snprintf(b, sizeof b, "-");
  lv_label_set_text(S.chipVal[2], b);

  lv_label_set_text_fmt(S.ssid, LV_SYMBOL_WIFI " %s", d.ssid);
  if (d.guestSsid) lv_label_set_text_fmt(S.guest, LV_SYMBOL_WIFI " %s", d.guestSsid);
  else lv_label_set_text(S.guest, LV_SYMBOL_WIFI " Guest off");
  lv_label_set_text(S.clock, d.clock);
}

}  // namespace ui
