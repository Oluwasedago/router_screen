// LVGL screen UI. Geometry follows the simulator: 480x320, rail 60, top bar
// 36, padding 14; the gauge uses the simulator's 200x192 viewBox scaled to
// the card. The whole screen is rebuilt from State on page or theme changes
// (cheap at this size); only live values are updated in place.
#include "ui.h"
#include "version.h"

#include <lvgl.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <initializer_list>

extern const uint8_t kLatoRegularTtf[];
extern const size_t kLatoRegularTtfSize;

namespace ui {
namespace {

// ---- Palette (docs/ui-spec.md, simulator CSS) ----
struct Pal {
  lv_color_t bg, s1, s2, ink, mut, line, acc, pur, onpur, track, ok, warn, bad, info, rail, railink;
  bool dark;
};
Pal dayPal() {
  return {lv_color_hex(0xF2F5F9), lv_color_hex(0xFFFFFF), lv_color_hex(0xE7EDF3), lv_color_hex(0x3C1E3B),
          lv_color_hex(0x7D6C7C), lv_color_hex(0xDDE5EC), lv_color_hex(0xFC7F22), lv_color_hex(0x542B53),
          lv_color_hex(0xFFFFFF), lv_color_hex(0xB8CEDD), lv_color_hex(0x2E9E6B), lv_color_hex(0xE8B31F),
          lv_color_hex(0xD6455D), lv_color_hex(0x5B8DB8), lv_color_hex(0x542B53), lv_color_hex(0xE6D8E6),
          false};
}
Pal nightPal() {
  return {lv_color_hex(0x1A0D1C), lv_color_hex(0x2A1A2C), lv_color_hex(0x3A2539), lv_color_hex(0xF6EFF6),
          lv_color_hex(0xB9A8BA), lv_color_hex(0x44304A), lv_color_hex(0xFF8F3D), lv_color_hex(0xCDAACB),
          lv_color_hex(0x2A1A2C), lv_color_hex(0x41294A), lv_color_hex(0x4CD697), lv_color_hex(0xF2C63F),
          lv_color_hex(0xFF7A8F), lv_color_hex(0x7FB0DA), lv_color_hex(0x12081A), lv_color_hex(0xCBB9CC),
          true};
}
Pal P = dayPal();

constexpr int kW = 480, kH = 320, kRail = 60, kTop = 36, kPad = 14;
constexpr int kBodyX = kRail + kPad, kBodyW = kW - kRail - 2 * kPad;  // 74, 392
constexpr int kBodyBottom = kH - kPad;                                // 306
constexpr int kGaugeH = 200, kStripH = 62, kGap = 8;
constexpr int kCardW = (kBodyW - 10) / 2;  // 191

enum class Page { Home, Devices, Diagnose, Actions, Settings };
enum class Sub { None, Guest, Speed, AboutRouter, AboutScreen, Pin, Log, Device, History };

constexpr int kMinBrightness = 10;  // percent; lower and the screen can't be read to fix it

// ---- Small builders ----
lv_obj_t* plain(lv_obj_t* parent) {
  lv_obj_t* o = lv_obj_create(parent);
  lv_obj_remove_style_all(o);
  lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE);
  // lv_obj is clickable by default: an inner layout box would swallow taps
  // meant for its card (bug seen on Actions). onClick() turns it back on.
  lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE);
  return o;
}

// A small monitor drawn from boxes (LVGL's symbol font has no screen icon).
// w = width in px; centred in its parent.
lv_obj_t* screenIcon(lv_obj_t* parent, int w, lv_color_t col) {
  const int h = w * 3 / 4, t = w >= 20 ? 2 : 1;
  lv_obj_t* g = plain(parent);
  lv_obj_set_size(g, w, h);
  lv_obj_center(g);
  lv_obj_t* f = plain(g);  // display frame
  lv_obj_set_size(f, w, h * 3 / 4);
  lv_obj_set_style_border_color(f, col, 0);
  lv_obj_set_style_border_width(f, t, 0);
  lv_obj_set_style_radius(f, t + 1, 0);
  lv_obj_t* st = plain(g);  // neck
  lv_obj_set_size(st, t + 1, h / 6);
  lv_obj_set_style_bg_color(st, col, 0);
  lv_obj_set_style_bg_opa(st, LV_OPA_COVER, 0);
  lv_obj_align(st, LV_ALIGN_BOTTOM_MID, 0, -t);
  lv_obj_t* b = plain(g);  // foot
  lv_obj_set_size(b, w / 2, t);
  lv_obj_set_style_bg_color(b, col, 0);
  lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
  lv_obj_align(b, LV_ALIGN_BOTTOM_MID, 0, 0);
  return g;
}

lv_obj_t* box(lv_obj_t* parent, int x, int y, int w, int h) {
  lv_obj_t* o = plain(parent);
  lv_obj_set_pos(o, x, y);
  lv_obj_set_size(o, w, h);
  return o;
}

void fill(lv_obj_t* o, lv_color_t c, lv_opa_t opa = LV_OPA_COVER) {
  lv_obj_set_style_bg_color(o, c, 0);
  lv_obj_set_style_bg_opa(o, opa, 0);
}

lv_obj_t* card(lv_obj_t* parent, int x, int y, int w, int h, int radius = 14) {
  lv_obj_t* o = box(parent, x, y, w, h);
  fill(o, P.s1);
  lv_obj_set_style_radius(o, radius, 0);
  if (P.dark) {
    lv_obj_set_style_border_color(o, P.line, 0);
    lv_obj_set_style_border_width(o, 1, 0);
  } else {
    lv_obj_set_style_shadow_width(o, 12, 0);
    lv_obj_set_style_shadow_offset_y(o, 3, 0);
    lv_obj_set_style_shadow_color(o, P.ink, 0);
    lv_obj_set_style_shadow_opa(o, 22, 0);
  }
  return o;
}

lv_obj_t* label(lv_obj_t* parent, const lv_font_t* font, lv_color_t colour, const char* text = "") {
  lv_obj_t* l = lv_label_create(parent);
  lv_obj_set_style_text_font(l, font, 0);
  lv_obj_set_style_text_color(l, colour, 0);
  lv_label_set_text(l, text);
  return l;
}

lv_obj_t* labelAt(lv_obj_t* parent, const lv_font_t* font, lv_color_t colour, const char* text, int x, int y,
                  int w = 0) {
  lv_obj_t* l = label(parent, font, colour, text);
  lv_obj_set_pos(l, x, y);
  if (w > 0) {
    lv_obj_set_width(l, w);
    lv_label_set_long_mode(l, LV_LABEL_LONG_DOT);
  }
  return l;
}

// Content-width label that is cut with "..." only if wider than maxW. (LONG_DOT
// on a content-width label collapses it to the dots: the "dashes" bug.)
void fitLabel(lv_obj_t* l, int maxW) {
  lv_point_t sz;
  lv_text_get_size(&sz, lv_label_get_text(l), lv_obj_get_style_text_font(l, LV_PART_MAIN),
                   lv_obj_get_style_text_letter_space(l, LV_PART_MAIN), 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
  if (sz.x > maxW) {
    lv_obj_set_width(l, maxW);
    lv_label_set_long_mode(l, LV_LABEL_LONG_DOT);
  }
}

lv_obj_t* pill(lv_obj_t* parent, int w, int h, lv_color_t bg, lv_color_t fg, const char* text,
               const lv_font_t* font = &lv_font_montserrat_14) {
  lv_obj_t* b = plain(parent);
  lv_obj_set_size(b, w, h);
  fill(b, bg);
  lv_obj_set_style_radius(b, LV_RADIUS_CIRCLE, 0);
  lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_t* l = label(b, font, fg, text);
  lv_obj_center(l);
  return b;
}

void onClick(lv_obj_t* o, lv_event_cb_t cb, void* user = nullptr) {
  lv_obj_add_flag(o, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_event_cb(o, cb, LV_EVENT_CLICKED, user);
}

void* asUser(int v) { return reinterpret_cast<void*>(static_cast<intptr_t>(v)); }
int fromUser(lv_event_t* e) { return static_cast<int>(reinterpret_cast<intptr_t>(lv_event_get_user_data(e))); }

lv_color_t moodColour(model::Mood m) {
  switch (m) {
    case model::Mood::Happy: return P.ok;
    case model::Mood::Meh: return P.warn;
    case model::Mood::Worried: return P.acc;
    case model::Mood::Down: return P.bad;
    default: return P.info;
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

// ---- State ----
struct HoldState {
  uint32_t start = 0;
  bool fired = false;
  lv_obj_t* bar = nullptr;
  void (*cb)() = nullptr;
};

struct SpeedRow {
  lv_obj_t* fill = nullptr;   // bar fill (width = log position)
  lv_obj_t* value = nullptr;  // "3.2 Mbit/s"
  int barW = 0;
};

struct Gauge {
  lv_obj_t* arc = nullptr;
  lv_obj_t* value = nullptr;
  lv_obj_t* marks[5] = {};
  lv_obj_t* capScale = nullptr;  // contracted line rate ("line 140 Mbit/s")
  lv_obj_t* lineDot = nullptr;   // marker on the arc at the line rate
  int top = -1, line = -2;
};

struct {
  State* st = nullptr;
  Callbacks cb;
  Page page = Page::Home;
  Sub sub = Sub::None;
  int devPage = 0;
  bool needRebuild = true;

  Power power = Power::Active;
  bool forcedSaver = false;
  bool swallow = false;  // finger down that woke the screen
  uint32_t lastTouch = 0, now = 0;
  int backlight = -1;
  bool darkBuilt = false;

  // PIN pad (reboot the router, or block/allow one device)
  enum class PinFor { Reboot, Block } pinFor = PinFor::Reboot;
  bool pinBlock = true;   // PinFor::Block: block (true) or allow again (false)
  std::string selName, selIp;  // device chosen on the Devices page
  std::string pinEntry;
  int pinWrong = 0;
  uint32_t pinLockUntil = 0;

  // Live objects (valid until the next rebuild)
  lv_obj_t* pinDots = nullptr;
  lv_obj_t* pinMsg = nullptr;
  lv_obj_t* clock = nullptr;
  SpeedRow sdn, sup;
  lv_obj_t* lineLbl = nullptr;
  int shownLineDn = -2, shownLineUp = -2;
  lv_obj_t* face = nullptr;
  lv_obj_t* strip = nullptr;
  lv_obj_t* moodT = nullptr;
  lv_obj_t* moodSub = nullptr;
  lv_obj_t* chipVal[3] = {};
  lv_obj_t* saverStatus = nullptr;
  lv_obj_t* saverPill = nullptr;
  lv_obj_t* saverDot = nullptr;
  lv_obj_t* brVal = nullptr;
  model::Mood shownMood = model::Mood::Happy;
  bool haveMood = false;
  std::string shownTitle;
  lv_obj_t* startDot[4] = {};
  lv_obj_t* startVal[4] = {};
  bool startBuilt = false;
} S;

void resetLive() {
  S.clock = S.face = S.strip = S.moodT = S.moodSub = S.saverStatus = S.saverPill = S.saverDot = S.brVal = S.pinDots = S.pinMsg = nullptr;
  S.sdn = SpeedRow();
  S.sup = SpeedRow();
  S.lineLbl = nullptr;
  S.shownLineDn = S.shownLineUp = -2;
  for (auto& c : S.chipVal) c = nullptr;
  for (auto& c : S.startDot) c = nullptr;
  for (auto& c : S.startVal) c = nullptr;
  S.haveMood = false;
}

lv_color_t levelColour(int level) {
  switch (level) {
    case 0: return P.ok;
    case 1: return P.warn;
    case 2: return P.bad;
    default: return P.info;
  }
}

// ---- Hold-to-confirm (1.5 s) ----
constexpr uint32_t kHoldMs = 1500;

void holdEvent(lv_event_t* e) {
  auto* h = static_cast<HoldState*>(lv_event_get_user_data(e));
  lv_obj_t* btn = static_cast<lv_obj_t*>(lv_event_get_current_target(e));
  switch (lv_event_get_code(e)) {
    case LV_EVENT_PRESSED: {
      h->start = lv_tick_get();
      h->fired = false;
      lv_anim_t a;
      lv_anim_init(&a);
      lv_anim_set_var(&a, h->bar);
      lv_anim_set_values(&a, 0, lv_obj_get_width(btn));
      lv_anim_set_duration(&a, kHoldMs);
      lv_anim_set_exec_cb(&a, [](void* o, int32_t v) { lv_obj_set_width(static_cast<lv_obj_t*>(o), v); });
      lv_anim_start(&a);
      break;
    }
    case LV_EVENT_PRESSING:
      if (!h->fired && lv_tick_elaps(h->start) >= kHoldMs) {
        h->fired = true;
        if (h->cb) h->cb();
      }
      break;
    case LV_EVENT_SHORT_CLICKED:  // a quick tap does nothing: say why
      if (!h->fired) toast("Hold the button to confirm");
      break;
    case LV_EVENT_RELEASED:
    case LV_EVENT_PRESS_LOST:
      lv_anim_delete(h->bar, nullptr);
      lv_obj_set_width(h->bar, 0);
      break;
    case LV_EVENT_DELETE:
      delete h;
      break;
    default: break;
  }
}

void makeHold(lv_obj_t* btn, void (*cb)()) {
  auto* h = new HoldState;
  h->cb = cb;
  h->bar = plain(btn);
  lv_obj_set_size(h->bar, 0, 6);
  lv_obj_align(h->bar, LV_ALIGN_BOTTOM_LEFT, 0, 0);
  fill(h->bar, P.acc);
  lv_obj_add_flag(h->bar, LV_OBJ_FLAG_IGNORE_LAYOUT);
  lv_obj_add_flag(btn, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_set_style_clip_corner(btn, true, 0);
  for (auto code : {LV_EVENT_PRESSED, LV_EVENT_PRESSING, LV_EVENT_SHORT_CLICKED, LV_EVENT_RELEASED, LV_EVENT_PRESS_LOST,
                    LV_EVENT_DELETE})
    lv_obj_add_event_cb(btn, holdEvent, code, h);
}

// ---- Face (the simulator's 120-unit face, scaled) ----
void faceArc(lv_obj_t* p, double k, double cx, double cy, double r, int a0, int a1, lv_color_t col, int w) {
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

lv_obj_t* faceDot(lv_obj_t* p, double k, double cx, double cy, double dia, lv_color_t col, int ring = 0) {
  const int d = static_cast<int>(lround(dia * k));
  lv_obj_t* o = box(p, static_cast<int>(lround(cx * k)) - d / 2, static_cast<int>(lround(cy * k)) - d / 2, d, d);
  lv_obj_set_style_radius(o, LV_RADIUS_CIRCLE, 0);
  if (ring) {
    lv_obj_set_style_border_color(o, col, 0);
    lv_obj_set_style_border_width(o, ring, 0);
  } else {
    fill(o, col);
  }
  return o;
}

void drawFace(lv_obj_t* host, model::Mood m) {
  lv_obj_clean(host);
  // The size set on the box, not lv_obj_get_width(): that is 0 until LVGL
  // runs its layout, which made every face draw at zero size.
  const int px = static_cast<int>(lv_obj_get_style_width(host, LV_PART_MAIN));
  const double k = px / 120.0;
  const lv_color_t col = moodColour(m);
  const int w = k < 1 ? 2 : static_cast<int>(lround(5 * k));
  const int bw = k < 1 ? 2 : static_cast<int>(lround(3.5 * k));
  const lv_font_t* sym = k < 1 ? &lv_font_montserrat_10 : &lv_font_montserrat_28;

  if (!S.st->smileys) {  // plain status glyph instead of a face
    lv_obj_t* g = faceDot(host, k, 60, 60, 110, col, bw);
    fill(g, col, 36);
    const char* s = m == model::Mood::Happy     ? LV_SYMBOL_OK
                    : m == model::Mood::Meh     ? LV_SYMBOL_MINUS
                    : m == model::Mood::Worried ? LV_SYMBOL_WARNING
                    : m == model::Mood::Down    ? LV_SYMBOL_CLOSE
                                                : LV_SYMBOL_REFRESH;
    lv_obj_t* l = label(g, k < 1 ? &lv_font_montserrat_20 : &lv_font_montserrat_48, col, s);
    lv_obj_center(l);
    return;
  }
  lv_obj_t* head = faceDot(host, k, 60, 60, 100, col, bw);
  fill(head, col, 36);  // ~14 %
  switch (m) {
    case model::Mood::Happy:
      faceDot(host, k, 43, 50, 11, col);
      faceDot(host, k, 77, 50, 11, col);
      faceArc(host, k, 60, 58, 25, 29, 151, col, w);
      if (k >= 1) {
        faceDot(host, k, 29, 66, 10, col);
        faceDot(host, k, 91, 66, 10, col);
        // cheeks are 25 % opacity in the simulator
        lv_obj_set_style_bg_opa(lv_obj_get_child(host, -1), 64, 0);
        lv_obj_set_style_bg_opa(lv_obj_get_child(host, -2), 64, 0);
      }
      break;
    case model::Mood::Meh: {
      faceDot(host, k, 43, 50, 11, col);
      faceDot(host, k, 77, 50, 11, col);
      lv_obj_t* mouth = box(host, static_cast<int>(lround(42 * k)), static_cast<int>(lround(80 * k)) - w / 2,
                            static_cast<int>(lround(36 * k)), w);
      fill(mouth, col);
      lv_obj_set_style_radius(mouth, w / 2, 0);
      break;
    }
    case model::Mood::Worried:
      faceDot(host, k, 43, 50, 11, col);
      faceDot(host, k, 77, 50, 11, col);
      faceArc(host, k, 60, 104, 25, 225, 315, col, w);
      break;
    case model::Mood::Down:
      for (int x : {43, 77}) {
        lv_obj_t* e = label(host, sym, col, LV_SYMBOL_CLOSE);
        lv_obj_update_layout(e);
        lv_obj_set_pos(e, static_cast<int>(lround(x * k)) - lv_obj_get_width(e) / 2,
                       static_cast<int>(lround(49 * k)) - lv_obj_get_height(e) / 2);
      }
      faceArc(host, k, 60, 103, 23, 219, 321, col, w);
      break;
    default:  // rebooting
      faceDot(host, k, 43, 50, 18, col, w);
      faceDot(host, k, 77, 50, 18, col, w);
      faceDot(host, k, 60, 82, 13, col, w);
      break;
  }
}

void fmtRate(char* out, size_t n, double v, bool off) {
  if (off) snprintf(out, n, "-");
  else if (v < 0.05) snprintf(out, n, "0");
  else if (v < 10) snprintf(out, n, "%.1f", v);
  else snprintf(out, n, "%d", static_cast<int>(lround(v)));
}

bool routerOff() {
  const auto m = S.st->home.mood;
  return m == model::Mood::Down || m == model::Mood::Rebooting;
}

// ---- Navigation ----
void go(Page p, Sub s = Sub::None) {
  S.page = p;
  S.sub = s;
  S.needRebuild = true;
  S.pinEntry.clear();  // a PIN typed half-way never survives leaving the pad
}

// ---- Rail and top bar ----
const char* const kPages[5] = {"Home", "Devices", "Diagnose", "Actions", "Settings"};
const char* const kRailIcons[5] = {LV_SYMBOL_HOME, LV_SYMBOL_LIST, LV_SYMBOL_EYE_OPEN, LV_SYMBOL_POWER,
                                   LV_SYMBOL_SETTINGS};

void buildRail(lv_obj_t* scr) {
  lv_obj_t* rail = box(scr, 0, 0, kRail, kH);
  fill(rail, P.rail);
  const int top = 6, h = (kH - 12) / 5;
  for (int i = 0; i < 5; ++i) {
    const bool on = static_cast<int>(S.page) == i;
    lv_obj_t* b = box(rail, 0, top + i * h, kRail, h);
    onClick(b, [](lv_event_t* e) { go(static_cast<Page>(fromUser(e))); }, asUser(i));
    const lv_color_t c = on ? P.acc : P.railink;
    lv_obj_t* icon = label(b, &lv_font_montserrat_20, c, kRailIcons[i]);
    lv_obj_align(icon, LV_ALIGN_CENTER, 0, -9);
    lv_obj_t* name = label(b, &lv_font_montserrat_10, c, kPages[i]);
    lv_obj_align(name, LV_ALIGN_CENTER, 0, 13);
    if (!on) lv_obj_set_style_opa(b, 204, 0);
    if (on) {
      lv_obj_t* bar = box(b, 0, 12, 3, h - 24);
      fill(bar, P.acc);
      lv_obj_set_style_radius(bar, 2, 0);
    }
  }
}

// Wi-Fi badge: the Wi-Fi symbol in a ring. On = green ring with a tick badge,
// off = red ring with a red slash (the symbol font has no "Wi-Fi off").
// d = outer size in px.
lv_obj_t* wifiBadge(lv_obj_t* parent, int d, bool on) {
  const lv_color_t ring = on ? P.ok : P.bad;
  const int t = d >= 40 ? d / 12 : 2;
  lv_obj_t* g = plain(parent);
  lv_obj_set_size(g, d, d);
  lv_obj_add_flag(g, LV_OBJ_FLAG_OVERFLOW_VISIBLE);
  lv_obj_t* r = plain(g);
  lv_obj_set_size(r, d, d);
  lv_obj_set_style_radius(r, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_style_border_color(r, ring, 0);
  lv_obj_set_style_border_width(r, t, 0);
  const lv_font_t* f = d >= 56 ? &lv_font_montserrat_28 : d >= 36 ? &lv_font_montserrat_20
                     : d >= 24 ? &lv_font_montserrat_14 : &lv_font_montserrat_10;
  lv_obj_t* l = label(g, f, on ? P.ink : P.mut, LV_SYMBOL_WIFI);
  lv_obj_center(l);
  if (!on) {
    struct Pts { int d; lv_point_precise_t p[2]; };
    static Pts pool[6] = {};
    Pts* slot = &pool[0];
    for (auto& s : pool)
      if (s.d == d || !s.d) { slot = &s; break; }
    slot->d = d;
    const lv_value_precise_t a = d * 0.2f, b = d * 0.8f;
    slot->p[0] = {b, a};
    slot->p[1] = {a, b};
    lv_obj_t* ln = lv_line_create(g);
    lv_line_set_points(ln, slot->p, 2);
    lv_obj_set_style_line_color(ln, ring, 0);
    lv_obj_set_style_line_width(ln, t, 0);
    lv_obj_set_style_line_rounded(ln, true, 0);
    lv_obj_set_pos(ln, 0, 0);
  } else if (d >= 24) {
    const int bd = d * 2 / 5;
    lv_obj_t* b = box(g, d - bd + d / 10, d - bd + d / 10, bd, bd);
    fill(b, ring);
    lv_obj_set_style_radius(b, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_border_color(b, P.s1, 0);
    lv_obj_set_style_border_width(b, 2, 0);
    lv_obj_center(label(b, bd >= 22 ? &lv_font_montserrat_14 : &lv_font_montserrat_10, lv_color_white(), LV_SYMBOL_OK));
  }
  return g;
}

lv_obj_t* ssidPill(lv_obj_t* parent, const char* text, lv_color_t fg, bool off = false) {
  lv_obj_t* p = plain(parent);
  lv_obj_set_size(p, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
  fill(p, P.s1);
  lv_obj_set_style_radius(p, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_style_pad_hor(p, 8, 0);
  lv_obj_set_style_pad_ver(p, 3, 0);
  lv_obj_set_flex_flow(p, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(p, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_column(p, 5, 0);
  wifiBadge(p, 16, !off);
  lv_obj_t* l = label(p, &lv_font_montserrat_12, fg, text);
  fitLabel(l, 110);
  return p;
}

const char* subTitle() {
  switch (S.sub) {
    case Sub::Guest: return "Guest Wi-Fi";
    case Sub::Speed: return "Line speed";
    case Sub::AboutRouter: return "About router";
    case Sub::AboutScreen: return "About screen";
    case Sub::Pin:
      return S.pinFor == decltype(S.pinFor)::Reboot ? "Reboot router" : S.pinBlock ? "Block device" : "Allow device";
    case Sub::Device: return "Device";
    case Sub::Log: return "Outage log";
    case Sub::History: return "History";
    default: return kPages[static_cast<int>(S.page)];
  }
}

void buildTop(lv_obj_t* scr) {
  lv_obj_t* top = box(scr, kRail, 0, kW - kRail, kTop);
  lv_obj_set_style_pad_hor(top, kPad, 0);
  lv_obj_set_flex_flow(top, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(top, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_column(top, 8, 0);
  if (S.sub != Sub::None) {
    lv_obj_t* back = pill(top, 30, 26, P.s1, P.pur, LV_SYMBOL_LEFT, &lv_font_montserrat_14);
    onClick(back, [](lv_event_t*) {
      if (S.page == Page::Devices && S.sub == Sub::Pin) go(Page::Devices, Sub::Device);
      else go(S.page);
    });
  }
  label(top, &lv_font_montserrat_18, P.ink, subTitle());
  if (S.sub == Sub::History) {  // range tabs in the top bar
    lv_obj_t* sp = plain(top);
    lv_obj_set_height(sp, 1);
    lv_obj_set_flex_grow(sp, 1);
    static const char* const kTabs[3] = {"30 min", "24 h", "7 days"};
    for (int i = 0; i < 3; ++i) {
      const bool on = S.st->histRange == i;
      lv_obj_t* t = pill(top, 64, 26, on ? P.pur : P.s1, on ? P.onpur : P.pur, kTabs[i], &lv_font_montserrat_12);
      if (!on) {
        lv_obj_set_style_border_color(t, P.line, 0);
        lv_obj_set_style_border_width(t, 1, 0);
      }
      onClick(t, [](lv_event_t* e) {
        S.st->histRange = fromUser(e);
        S.needRebuild = true;
      }, asUser(i));
    }
    return;
  }
  lv_obj_t* mid = plain(top);
  lv_obj_set_height(mid, LV_SIZE_CONTENT);
  lv_obj_set_flex_grow(mid, 1);
  lv_obj_set_flex_flow(mid, LV_FLEX_FLOW_ROW);
  lv_obj_set_style_pad_column(mid, 6, 0);
  lv_obj_set_style_pad_left(mid, 4, 0);
  if (S.page == Page::Home) {
    ssidPill(mid, S.st->ssid.c_str(), P.pur);
    if (S.st->guestOn) ssidPill(mid, S.st->guestSsid.c_str(), P.acc);
    else ssidPill(mid, "Guest off", P.mut, true);
  }
  S.clock = label(top, &lv_font_montserrat_14, P.mut, S.st->home.clock);
  label(top, &lv_font_montserrat_14, P.mut, LV_SYMBOL_WIFI);
}

// ---- Home ----
// Status first (what a glance needs: is the internet OK?), live speed second.
// The speed bars use a log scale from 0.1 Mbit/s to the line's usable rate, so
// everyday use (0.2-5 Mbit/s) visibly moves them and a full download still
// reaches the end. User request 2026-12-12 (the old round gauges hardly moved).
constexpr int kStatusH = 158, kSpeedY = kTop + kStatusH + 8;
constexpr double kLogLo = 0.1;  // Mbit/s at the bar's start

double logPos(double mbps, double top) {
  if (top <= kLogLo * 2) top = 100;
  if (mbps <= kLogLo) return 0;
  const double f = log10(mbps / kLogLo) / log10(top / kLogLo);
  return f < 0 ? 0 : f > 1 ? 1 : f;
}

SpeedRow speedRow(lv_obj_t* card, int y, bool down) {
  SpeedRow r;
  const lv_color_t col = down ? P.acc : P.pur;
  lv_obj_t* ic = label(card, &lv_font_montserrat_16, col, down ? LV_SYMBOL_DOWN : LV_SYMBOL_UP);
  lv_obj_set_pos(ic, 12, y - 9);
  labelAt(card, &lv_font_montserrat_14, P.ink, down ? "Down" : "Up", 34, y - 8);
  constexpr int bx = 82;
  r.barW = kBodyW - bx - 110;
  lv_obj_t* track = box(card, bx, y - 5, r.barW, 10);
  fill(track, P.track);
  lv_obj_set_style_radius(track, 5, 0);
  r.fill = box(track, 0, 0, 0, 10);
  fill(r.fill, col);
  lv_obj_set_style_radius(r.fill, 5, 0);
  r.value = label(card, &lv_font_montserrat_16, P.ink, "-");
  lv_obj_set_width(r.value, 96);
  lv_obj_set_style_text_align(r.value, LV_TEXT_ALIGN_RIGHT, 0);
  lv_obj_set_pos(r.value, kBodyW - 12 - 96, y - 10);
  return r;
}

void setSpeed(SpeedRow& r, double mbps, int line, bool off) {
  if (!r.fill) return;
  const int w = off ? 0 : static_cast<int>(lround(logPos(mbps, line > 0 ? line : 100) * r.barW));
  lv_obj_set_width(r.fill, w > 0 && w < 10 ? 10 : w);
  char v[24], n[16];
  fmtRate(n, sizeof n, mbps, off);
  snprintf(v, sizeof v, off ? "%s" : "%s Mbit/s", n);
  if (strcmp(lv_label_get_text(r.value), v) != 0) lv_label_set_text(r.value, v);
}

void buildHome(lv_obj_t* scr) {
  lv_obj_t* home = box(scr, kBodyX, 0, kBodyW, kH);
  lv_obj_add_flag(home, LV_OBJ_FLAG_OVERFLOW_VISIBLE);

  // Status panel
  S.strip = card(home, 0, kTop, kBodyW, kStatusH);
  lv_obj_set_style_border_side(S.strip, LV_BORDER_SIDE_LEFT, 0);
  lv_obj_set_style_border_width(S.strip, 6, 0);
  onClick(S.strip, [](lv_event_t*) {
    if (S.cb.moodTap) S.cb.moodTap();
    else go(Page::Diagnose);
  });
  S.face = box(S.strip, 14, (kStatusH - 104) / 2, 104, 104);
  constexpr int tx = 134, tw = kBodyW - tx - 12;
  S.moodT = labelAt(S.strip, &lv_font_montserrat_28, P.ink, "", tx, 14, tw);
  S.moodSub = labelAt(S.strip, &lv_font_montserrat_14, P.mut, "", tx, 50);
  lv_obj_set_size(S.moodSub, tw, 36);
  lv_label_set_long_mode(S.moodSub, LV_LABEL_LONG_DOT);
  const char* const names[3] = {"PING", "DEVICES", "WI-FI"};
  constexpr int chipW = (tw - 16) / 3;
  for (int i = 0; i < 3; ++i) {
    lv_obj_t* ch = box(S.strip, tx + i * (chipW + 8), kStatusH - 14 - 44, chipW, 44);
    fill(ch, P.bg);
    lv_obj_set_style_radius(ch, 10, 0);
    S.chipVal[i] = label(ch, &lv_font_montserrat_16, P.ink, "-");
    lv_obj_align(S.chipVal[i], LV_ALIGN_TOP_MID, 0, 5);
    lv_obj_t* n = label(ch, &lv_font_montserrat_10, P.mut, names[i]);
    lv_obj_set_style_text_letter_space(n, 1, 0);
    lv_obj_align(n, LV_ALIGN_BOTTOM_MID, 0, -5);
  }

  // Speed panel
  lv_obj_t* sp = card(home, 0, kSpeedY, kBodyW, kBodyBottom - kSpeedY);
  lv_obj_t* h = labelAt(sp, &lv_font_montserrat_10, P.mut, "SPEED NOW", 12, 8);
  lv_obj_set_style_text_letter_space(h, 1, 0);
  S.lineLbl = label(sp, &lv_font_montserrat_10, P.mut, "");
  lv_obj_align(S.lineLbl, LV_ALIGN_TOP_RIGHT, -12, 8);
  S.sdn = speedRow(sp, 38, true);
  S.sup = speedRow(sp, 66, false);
  // log-scale marks under the up bar
  constexpr int bx = 82;
  const int bw = S.sup.barW;
  const int line = S.st->lineKnown ? S.st->lineDn : 100;
  static const double marks[] = {1, 10, 100};
  for (double m : marks) {
    if (m >= line) break;
    char t[8];
    snprintf(t, sizeof t, "%g", m);
    lv_obj_t* l = label(sp, &lv_font_montserrat_10, P.mut, t);
    lv_obj_set_pos(l, bx + static_cast<int>(logPos(m, line) * bw) - 4, 78);
  }
}

// ---- Devices ----
constexpr int kDevPerPage = 12;  // 2 columns x 6 rows (7 rows made the two text lines overlap)
constexpr int kDevRows = kDevPerPage / 2;

const char* devSymbol(DevIcon i) {
  switch (i) {
    case DevIcon::Monitor: return LV_SYMBOL_IMAGE;
    case DevIcon::Tablet: return LV_SYMBOL_CALL;
    case DevIcon::Wifi: return LV_SYMBOL_WIFI;
    case DevIcon::Drive: return LV_SYMBOL_DRIVE;
    case DevIcon::Loop: return LV_SYMBOL_LOOP;
    case DevIcon::Bell: return LV_SYMBOL_BELL;
    case DevIcon::Tint: return LV_SYMBOL_TINT;
    default: return LV_SYMBOL_CHARGE;
  }
}

void buildDevices(lv_obj_t* scr) {
  std::vector<const Device*> all;
  int online = 0;
  for (const auto& d : S.st->devices)
    if (!d.away) all.push_back(&d), ++online;
  for (const auto& d : S.st->devices)
    if (d.away) all.push_back(&d);
  const int pages = (static_cast<int>(all.size()) + kDevPerPage - 1) / kDevPerPage;
  if (S.devPage >= pages) S.devPage = 0;

  char head[48];
  if (S.st->routerStale) snprintf(head, sizeof head, "Stale list");
  else snprintf(head, sizeof head, "%d online - %d away", online, static_cast<int>(all.size()) - online);
  labelAt(scr, &lv_font_montserrat_14, P.ink, head, kBodyX + 2, kTop + 1);
  if (pages > 1) {
    char pg[16];
    snprintf(pg, sizeof pg, "%d / %d " LV_SYMBOL_RIGHT, S.devPage + 1, pages);
    lv_obj_t* b = pill(scr, 70, 22, P.s1, P.pur, pg, &lv_font_montserrat_12);
    lv_obj_set_pos(b, kBodyX + kBodyW - 70, kTop - 2);
    onClick(b, [](lv_event_t*) {
      ++S.devPage;
      S.needRebuild = true;
    });
  } else {
    lv_obj_t* n = label(scr, &lv_font_montserrat_10, P.mut, S.st->devicesNote.c_str());
    lv_obj_align(n, LV_ALIGN_TOP_RIGHT, -kPad, kTop + 4);
  }

  const int y0 = kTop + 23, gap = 4, colW = (kBodyW - 8) / 2;
  const int rowH = (kBodyBottom - y0 - (kDevRows - 1) * gap) / kDevRows;
  lv_obj_t* grid = box(scr, kBodyX, y0, kBodyW, kBodyBottom - y0);
  lv_obj_add_flag(grid, LV_OBJ_FLAG_OVERFLOW_VISIBLE);
  if (S.st->routerStale) lv_obj_set_style_opa(grid, 102, 0);
  for (int i = 0; i < kDevPerPage; ++i) {
    const size_t idx = static_cast<size_t>(S.devPage * kDevPerPage + i);
    if (idx >= all.size()) break;
    const Device& d = *all[idx];
    const int col = i / kDevRows, row = i % kDevRows;  // fill the left column first
    lv_obj_t* c = card(grid, col * (colW + 8), row * (rowH + gap), colW, rowH, 10);
    if (d.away) lv_obj_set_style_opa(c, LV_OPA_50, 0);
    if (d.blocked) {
      lv_obj_set_style_border_color(c, P.bad, 0);
      lv_obj_set_style_border_width(c, 2, 0);
    }
    onClick(c, [](lv_event_t* e) {
      const size_t i = static_cast<size_t>(fromUser(e));
      if (i >= S.st->devices.size()) return;
      S.selName = S.st->devices[i].name;
      S.selIp = S.st->devices[i].ip;
      go(Page::Devices, Sub::Device);
    }, asUser(static_cast<int>(all[idx] - S.st->devices.data())));
    lv_obj_t* ic = box(c, 8, (rowH - 24) / 2, 24, 24);
    fill(ic, P.track, LV_OPA_50);
    lv_obj_set_style_radius(ic, 8, 0);
    if (d.icon == DevIcon::Monitor) screenIcon(ic, 14, P.pur);
    else lv_obj_center(label(ic, &lv_font_montserrat_12, P.pur, devSymbol(d.icon)));
    const int ty = (rowH - 32) / 2;  // name (15 px) + gap + detail (12 px), centred
    labelAt(c, &lv_font_montserrat_12, P.ink, d.name.c_str(), 40, ty, colW - 40 - 26);
    if (d.blocked) labelAt(c, &lv_font_montserrat_10, P.bad, "internet blocked", 40, ty + 18, colW - 40 - 26);
    else labelAt(c, &lv_font_montserrat_10, P.mut, d.away ? "away" : d.conn.c_str(), 40, ty + 18, colW - 40 - 26);
    if (!d.away && d.signal > 0) {
      for (int b = 0; b < 3; ++b) {
        const int bh = 4 + 4 * b;
        lv_obj_t* bar = box(c, colW - 8 - 13 + b * 5, rowH / 2 + 6 - bh, 3, bh);
        fill(bar, b < d.signal ? P.pur : P.track);
        lv_obj_set_style_radius(bar, 1, 0);
      }
    }
  }
}

// ---- One device (Devices > tap) ----
const Device* selectedDevice() {
  for (const auto& d : S.st->devices)
    if ((!S.selIp.empty() && d.ip == S.selIp) || (S.selIp.empty() && d.name == S.selName)) return &d;
  return nullptr;
}

void buildDevice(lv_obj_t* scr) {
  const Device* d = selectedDevice();
  if (!d) {
    labelAt(scr, &lv_font_montserrat_14, P.mut, "This device is no longer in the router's list.", kBodyX, kTop + 10);
    return;
  }
  lv_obj_t* c = card(scr, kBodyX, kTop, kBodyW, 150, 14);
  lv_obj_t* ic = box(c, 16, 16, 44, 44);
  fill(ic, P.track, LV_OPA_50);
  lv_obj_set_style_radius(ic, 12, 0);
  if (d->icon == DevIcon::Monitor) screenIcon(ic, 26, P.pur);
  else lv_obj_center(label(ic, &lv_font_montserrat_20, P.pur, devSymbol(d->icon)));
  labelAt(c, &lv_font_montserrat_20, P.ink, d->name.c_str(), 74, 16, kBodyW - 74 - 14);
  std::string state = d->blocked ? "Internet blocked" : d->away ? "Not connected right now" : "Online";
  labelAt(c, &lv_font_montserrat_14, d->blocked ? P.bad : d->away ? P.mut : P.ok, state.c_str(), 74, 44, kBodyW - 88);
  const char* sig[4] = {"-", "weak", "fair", "strong"};
  char rows[160];
  snprintf(rows, sizeof rows, "Connection:  %s\nAddress:  %s\nWi-Fi signal:  %s", d->conn.c_str(),
           d->ip.empty() ? "none" : d->ip.c_str(), sig[d->signal < 4 ? d->signal : 0]);
  lv_obj_t* r = labelAt(c, &lv_font_montserrat_12, P.mut, rows, 16, 76, kBodyW - 32);
  lv_obj_set_style_text_line_space(r, 5, 0);

  const bool self = !d->ip.empty() && d->ip == S.st->screenIp;
  const char* note = d->ip.empty() ? "No address known, so the router can't block it."
                     : self        ? "This is the screen itself; blocking it would stop its internet checks."
                                   : d->blocked ? "Tap to give this device its internet back (needs the PIN)."
                                                : "Blocks the internet for this device only. Others are not affected. Needs the PIN.";
  lv_obj_t* n = labelAt(scr, &lv_font_montserrat_12, P.mut, note, kBodyX + 2, kTop + 162);
  lv_obj_set_width(n, kBodyW - 4);
  lv_label_set_long_mode(n, LV_LABEL_LONG_WRAP);
  if (d->ip.empty() || self) return;
  lv_obj_t* b = pill(scr, 200, 44, d->blocked ? P.ok : P.bad, lv_color_white(),
                     d->blocked ? LV_SYMBOL_OK "  Allow internet" : LV_SYMBOL_CLOSE "  Block internet", &lv_font_montserrat_16);
  lv_obj_set_pos(b, kBodyX + (kBodyW - 200) / 2, kBodyBottom - 48);
  onClick(b, [](lv_event_t*) {
    const Device* dv = selectedDevice();
    if (!dv) return;
    if (S.st->rebootPin.empty()) {
      toast("Set REBOOT_PIN in secrets.h first");
      return;
    }
    S.pinFor = decltype(S.pinFor)::Block;
    S.pinBlock = !dv->blocked;
    go(Page::Devices, Sub::Pin);
  });
}

// ---- Diagnose ----
void buildDiagnose(lv_obj_t* scr) {
  lv_obj_t* v = card(scr, kBodyX, kTop, kBodyW, LV_SIZE_CONTENT, 12);
  lv_obj_set_style_border_side(v, LV_BORDER_SIDE_LEFT, 0);
  lv_obj_set_style_border_width(v, 5, 0);
  lv_obj_set_style_border_color(v, moodColour(S.st->home.mood), 0);
  lv_obj_set_style_pad_hor(v, 12, 0);
  lv_obj_set_style_pad_ver(v, 9, 0);
  lv_obj_t* vt = label(v, &lv_font_montserrat_14, P.ink, S.st->verdict.c_str());
  lv_obj_set_width(vt, kBodyW - 5 - 24);
  lv_label_set_long_mode(vt, LV_LABEL_LONG_WRAP);
  lv_obj_update_layout(v);
  const int vEnd = kTop + lv_obj_get_height(v);

  const int footY = kBodyBottom - 30;
  const int cy = (vEnd + footY) / 2 - 14;
  static const char* const names[5] = {"This screen", "Router", "Line", "Internet", "DNS"};
  static const char* const icons[5] = {LV_SYMBOL_IMAGE, LV_SYMBOL_WIFI, LV_SYMBOL_SHUFFLE, LV_SYMBOL_GPS,
                                       LV_SYMBOL_DRIVE};
  auto cxOf = [](int i) { return kBodyX + kBodyW * (2 * i + 1) / 10; };
  for (int i = 0; i < 4; ++i) {  // connectors behind the nodes
    lv_obj_t* l = box(scr, cxOf(i) + 27, cy - 2, cxOf(i + 1) - cxOf(i) - 54, 4);
    fill(l, S.st->check[i] == model::Check::Ok ? P.ok : P.track);
    lv_obj_set_style_radius(l, 2, 0);
  }
  for (int i = 0; i < 5; ++i) {
    const model::Check c = S.st->check[i];
    lv_color_t nb = P.track, nf = P.mut, bc = P.track;
    const char* badge = nullptr;
    switch (c) {
      case model::Check::Ok: nb = P.pur; nf = P.onpur; bc = P.ok; badge = LV_SYMBOL_OK; break;
      case model::Check::Warn: nb = P.warn; nf = lv_color_hex(0x3C1E3B); bc = P.warn; badge = "!"; break;
      case model::Check::Bad: nb = P.bad; nf = lv_color_white(); bc = P.bad; badge = LV_SYMBOL_CLOSE; break;
      default: break;
    }
    const int cx = cxOf(i);
    lv_obj_t* n = box(scr, cx - 25, cy - 25, 50, 50);
    fill(n, nb);
    lv_obj_set_style_radius(n, LV_RADIUS_CIRCLE, 0);
    if (i == 0) screenIcon(n, 24, nf);
    else lv_obj_center(label(n, &lv_font_montserrat_20, nf, icons[i]));
    if (badge) {
      lv_obj_t* b = box(scr, cx + 10, cy - 30, 20, 20);
      fill(b, bc);
      lv_obj_set_style_radius(b, LV_RADIUS_CIRCLE, 0);
      lv_obj_set_style_border_color(b, P.bg, 0);
      lv_obj_set_style_border_width(b, 2, 0);
      lv_obj_center(label(b, &lv_font_montserrat_10, lv_color_white(), badge));
    }
    lv_obj_t* nm = label(scr, &lv_font_montserrat_12, P.ink, names[i]);
    lv_obj_set_width(nm, kBodyW / 5);
    lv_obj_set_style_text_align(nm, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(nm, cx - kBodyW / 10, cy + 31);
    lv_obj_t* tx = label(scr, &lv_font_montserrat_10, P.mut, S.st->checkText[i].c_str());
    lv_obj_set_width(tx, kBodyW / 5);
    lv_obj_set_style_text_align(tx, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(tx, cx - kBodyW / 10, cy + 47);
  }

  char lb[24];
  snprintf(lb, sizeof lb, LV_SYMBOL_LIST "  Log (%d)", static_cast<int>(S.st->logRows.size()));
  lv_obj_t* lg = pill(scr, 96, 30, P.s1, P.pur, lb);
  lv_obj_set_style_border_color(lg, P.line, 0);
  lv_obj_set_style_border_width(lg, 1, 0);
  lv_obj_set_pos(lg, kBodyX + kBodyW - 118 - 8 - 96, footY);
  onClick(lg, [](lv_event_t*) { go(Page::Diagnose, Sub::Log); });
  lv_obj_t* hi = pill(scr, 92, 30, P.s1, P.pur, LV_SYMBOL_BARS "  History");
  lv_obj_set_style_border_color(hi, P.line, 0);
  lv_obj_set_style_border_width(hi, 1, 0);
  lv_obj_set_pos(hi, kBodyX + kBodyW - 118 - 8 - 96 - 8 - 92, footY);
  onClick(hi, [](lv_event_t*) { go(Page::Diagnose, Sub::History); });
  // "checked 4 s ago" fits in what is left of the row
  lv_obj_t* ck = labelAt(scr, &lv_font_montserrat_10, P.mut, S.st->checkedAt.c_str(), kBodyX + 2, footY + 2,
                         kBodyW - 118 - 96 - 92 - 24 - 4);
  lv_label_set_long_mode(ck, LV_LABEL_LONG_WRAP);
  lv_obj_t* run = pill(scr, 118, 30, P.acc, lv_color_white(), LV_SYMBOL_REFRESH "  Run again");
  lv_obj_set_pos(run, kBodyX + kBodyW - 118, footY);
  onClick(run, [](lv_event_t*) {
    if (S.cb.rerunChecks) S.cb.rerunChecks();
  });
}

// ---- History (Diagnose > History) ----
// Ping on top, a strip of the worst state per slot, traffic below. Slots come
// ready from model::History::series (oldest first, empty = no data).
int niceCeil(int v, int floor) {
  static const int k[] = {10, 20, 30, 50, 100, 150, 200, 300, 500, 1000, 2000, 5000, 10000};
  for (int x : k)
    if (x >= v && x >= floor) return x;
  return v;
}

lv_obj_t* histChart(lv_obj_t* scr, int y, int h, const char* title, const char* yMaxText) {
  lv_obj_t* c = card(scr, kBodyX, y, kBodyW, h, 10);
  labelAt(c, &lv_font_montserrat_10, P.mut, title, 10, 4);
  lv_obj_t* m = label(c, &lv_font_montserrat_10, P.mut, yMaxText);
  lv_obj_align(m, LV_ALIGN_TOP_RIGHT, -10, 4);
  lv_obj_t* ch = lv_chart_create(c);
  lv_obj_remove_style_all(ch);
  lv_obj_set_pos(ch, 8, 20);
  lv_obj_set_size(ch, kBodyW - 16, h - 26);
  lv_chart_set_type(ch, LV_CHART_TYPE_LINE);
  lv_chart_set_div_line_count(ch, 3, 0);
  lv_obj_set_style_line_color(ch, P.line, LV_PART_MAIN);
  lv_obj_set_style_line_width(ch, 1, LV_PART_MAIN);
  lv_obj_set_style_line_width(ch, 2, LV_PART_ITEMS);
  lv_obj_set_style_width(ch, 0, LV_PART_INDICATOR);  // no point dots
  lv_obj_set_style_height(ch, 0, LV_PART_INDICATOR);
  lv_obj_remove_flag(ch, LV_OBJ_FLAG_CLICKABLE);
  return ch;
}

void buildHistory(lv_obj_t* scr) {
  const int r = S.st->histRange < 0 || S.st->histRange > 2 ? 0 : S.st->histRange;
  const model::HistPoint* h = S.st->hist[r];
  const int n = h ? S.st->histN[r] : 0;
  int pingMax = 0, rateMax = 0;
  for (int i = 0; i < n; ++i) {
    const model::HistPoint& p = h[i];
    if (p.pingMs > pingMax) pingMax = p.pingMs;
    rateMax = std::max(rateMax, std::max<int>(p.down10, p.up10));
  }
  const int pTop = niceCeil(pingMax + pingMax / 5, 30);
  const int rTop = niceCeil((rateMax + 9) / 10, 10);  // Mbit/s
  char t[24];
  snprintf(t, sizeof t, "%d ms", pTop);
  lv_obj_t* pc = histChart(scr, kTop + 2, 104, "PING", t);
  snprintf(t, sizeof t, "%d Mbit/s", rTop);
  lv_obj_t* rc = histChart(scr, kTop + 2 + 104 + 18, 104, "TRAFFIC  (orange down, purple up)", t);
  lv_chart_set_point_count(pc, n ? n : 1);
  lv_chart_set_point_count(rc, n ? n : 1);
  lv_chart_set_range(pc, LV_CHART_AXIS_PRIMARY_Y, 0, pTop);
  lv_chart_set_range(rc, LV_CHART_AXIS_PRIMARY_Y, 0, rTop * 10);
  lv_chart_series_t* ps = lv_chart_add_series(pc, P.info, LV_CHART_AXIS_PRIMARY_Y);
  lv_chart_series_t* ds = lv_chart_add_series(rc, P.acc, LV_CHART_AXIS_PRIMARY_Y);
  lv_chart_series_t* us = lv_chart_add_series(rc, P.dark ? P.railink : P.pur, LV_CHART_AXIS_PRIMARY_Y);
  for (int i = 0; i < n; ++i) {
    const model::HistPoint& p = h[i];
    lv_chart_set_value_by_id(pc, ps, i, p.empty() || p.pingMs < 0 ? LV_CHART_POINT_NONE : std::min<int>(p.pingMs, pTop));
    lv_chart_set_value_by_id(rc, ds, i, p.empty() ? LV_CHART_POINT_NONE : p.down10);
    lv_chart_set_value_by_id(rc, us, i, p.empty() ? LV_CHART_POINT_NONE : p.up10);
  }
  lv_chart_refresh(pc);
  lv_chart_refresh(rc);

  // State strip between the charts: runs of the same state as one box each
  const int sy = kTop + 2 + 104 + 5, sw = kBodyW - 16, sx = kBodyX + 8;
  for (int i = 0; i < n;) {
    int j = i;
    while (j < n && h[j].state == h[i].state) ++j;
    const int x0 = sx + sw * i / n, x1 = sx + sw * j / n;
    lv_obj_t* b = box(scr, x0, sy, std::max(1, x1 - x0), 8);
    const uint8_t st = h[i].state;
    fill(b, st == model::HsOk ? P.ok : st == model::HsMeh ? P.warn : st == model::HsNoData ? P.track : P.bad);
    if (st == model::HsNoData) lv_obj_set_style_bg_opa(b, LV_OPA_50, 0);
    i = j;
  }
  static const char* const kAgo[3] = {"30 min ago", "24 h ago", "7 days ago"};
  labelAt(scr, &lv_font_montserrat_10, P.mut, kAgo[r], kBodyX + 2, kTop + 2 + 104 + 18 + 104 + 2);
  lv_obj_t* nw = label(scr, &lv_font_montserrat_10, P.mut, "now");
  lv_obj_set_pos(nw, kBodyX + kBodyW - 22, kTop + 2 + 104 + 18 + 104 + 2);
  lv_obj_t* sm = label(scr, &lv_font_montserrat_12, P.ink, S.st->histSummary[r].c_str());
  lv_obj_set_width(sm, kBodyW - 96);
  lv_label_set_long_mode(sm, LV_LABEL_LONG_DOT);
  lv_obj_set_style_text_align(sm, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_set_pos(sm, kBodyX + 64, kTop + 2 + 104 + 18 + 104 + 1);
}

// ---- Outage log (Diagnose > Log) ----
void buildLog(lv_obj_t* scr) {
  const State& st = *S.st;
  labelAt(scr, &lv_font_montserrat_12, P.mut, st.logSummary.c_str(), kBodyX + 2, kTop + 4, kBodyW - 120);
  lv_obj_t* clr = pill(scr, 108, 26, P.s1, P.mut, "hold to clear", &lv_font_montserrat_12);
  lv_obj_set_style_border_color(clr, P.line, 0);
  lv_obj_set_style_border_width(clr, 1, 0);
  lv_obj_set_pos(clr, kBodyX + kBodyW - 108, kTop - 2);
  makeHold(clr, [] {
    if (S.cb.clearLog) S.cb.clearLog();
    toast("Log cleared");
  });

  const int y0 = kTop + 30;
  lv_obj_t* list = box(scr, kBodyX, y0, kBodyW, kBodyBottom - y0);
  lv_obj_add_flag(list, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_add_flag(list, LV_OBJ_FLAG_CLICKABLE);  // needed to drag-scroll
  lv_obj_set_scroll_dir(list, LV_DIR_VER);
  lv_obj_set_flex_flow(list, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_style_pad_row(list, 5, 0);
  if (st.logRows.empty()) {
    lv_obj_t* e = label(list, &lv_font_montserrat_14, P.mut, "No drops recorded. The screen notes every outage here, with its time and length.");
    lv_obj_set_width(e, kBodyW - 10);
    lv_label_set_long_mode(e, LV_LABEL_LONG_WRAP);
    return;
  }
  for (const auto& r : st.logRows) {
    lv_obj_t* row = card(list, 0, 0, kBodyW - 6, 40, 10);
    lv_obj_remove_flag(row, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(row, LV_OBJ_FLAG_EVENT_BUBBLE);
    const lv_color_t col = r.open ? P.bad : r.severe ? P.acc : P.mut;
    lv_obj_t* dot = box(row, 10, 15, 10, 10);
    fill(dot, col);
    lv_obj_set_style_radius(dot, LV_RADIUS_CIRCLE, 0);
    labelAt(row, &lv_font_montserrat_14, P.ink, r.what.c_str(), 28, 3, kBodyW - 6 - 28 - 110);
    labelAt(row, &lv_font_montserrat_10, P.mut, r.when.c_str(), 28, 23, kBodyW - 6 - 28 - 110);
    lv_obj_t* d = label(row, &lv_font_montserrat_12, r.open ? P.bad : P.ink, r.dur.c_str());
    lv_obj_align(d, LV_ALIGN_RIGHT_MID, -10, 0);
  }
}

// ---- Actions ----
// wifi: -1 = use icon, 0 = Wi-Fi off badge, 1 = Wi-Fi on badge
// True if wrapping `text` into `width` would split a word: a single word wider
// than the line, or a line that would break inside a hyphenated word.
bool splitsAWord(const char* text, const lv_font_t* f, int width) {
  lv_point_t sz;
  lv_text_get_size(&sz, text, f, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
  if (sz.x <= width) return false;  // one line, nothing splits
  std::string word;
  for (const char* p = text;; ++p) {
    if (*p == ' ' || !*p) {
      lv_text_get_size(&sz, word.c_str(), f, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
      if (sz.x > width || word.find('-') != std::string::npos) return true;
      word.clear();
      if (!*p) return false;
    } else {
      word += *p;
    }
  }
}

lv_obj_t* actionCard(lv_obj_t* scr, int i, const char* icon, const char* name, const char* small, int kind, int wifi = -1) {
  const int w = (kBodyW - 30) / 4, h = kBodyBottom - kTop - 22;
  lv_obj_t* c = card(scr, kBodyX + i * (w + 10), kTop, w, h);
  lv_color_t fg = P.ink, ic = P.acc, sm = P.mut;
  if (kind == 1) {  // primary
    fill(c, P.acc);
    fg = ic = lv_color_white();
    sm = lv_color_hex(0xFFE4CF);
  } else if (kind == 2) {  // secondary
    fill(c, P.pur);
    fg = ic = sm = P.onpur;
  }
  lv_obj_t* col = plain(c);
  lv_obj_set_size(col, w - 8, LV_SIZE_CONTENT);
  lv_obj_set_flex_flow(col, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_flex_align(col, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_row(col, 6, 0);
  lv_obj_center(col);
  if (wifi >= 0) wifiBadge(col, 46, wifi == 1);
  else label(col, &lv_font_montserrat_28, ic, icon);
  // One size down rather than splitting a word ("Screensav|er", "Wi-|Fi").
  const lv_font_t* nf = splitsAWord(name, &lv_font_montserrat_14, w - 8) ? &lv_font_montserrat_12 : &lv_font_montserrat_14;
  lv_obj_t* n = label(col, nf, fg, name);
  lv_obj_set_width(n, w - 8);
  lv_obj_set_style_text_align(n, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_t* s = label(col, &lv_font_montserrat_10, sm, small);
  if (kind == 2) lv_obj_set_style_text_opa(s, 191, 0);
  lv_obj_set_width(s, w - 8);
  lv_obj_set_style_text_align(s, LV_TEXT_ALIGN_CENTER, 0);
  return c;
}

void buildActions(lv_obj_t* scr) {
  // Order: Reconnect, Guest Wi-Fi, Screensaver, Reboot router (the biggest step last, user 2026-12-13).
  // Reconnect drops everyone's internet for a few seconds: hold to confirm.
  lv_obj_t* a = actionCard(scr, 0, LV_SYMBOL_REFRESH, "Reconnect", "hold to re-dial", 1);
  makeHold(a, [] {
    if (S.cb.reconnect) S.cb.reconnect();
  });
  const bool pinSet = !S.st->rebootPin.empty();
  lv_obj_t* b = actionCard(scr, 3, LV_SYMBOL_POWER, "Reboot router", pinSet ? "needs PIN" : "PIN not set", 2);
  onClick(b, [](lv_event_t*) {
    if (S.st->rebootPin.empty()) toast("Set REBOOT_PIN in secrets.h to allow reboots");
    else {
      S.pinFor = decltype(S.pinFor)::Reboot;
      go(Page::Actions, Sub::Pin);
    }
  });
  char gs[32];
  if (!S.st->guestKnown) snprintf(gs, sizeof gs, "not read yet");
  else if (!S.st->guestOn) snprintf(gs, sizeof gs, "off");
  else if (S.st->guestCount >= 0) snprintf(gs, sizeof gs, "on - %d connected", S.st->guestCount);
  else snprintf(gs, sizeof gs, "on");
  const bool guestOff = S.st->guestKnown && !S.st->guestOn;
  lv_obj_t* g = actionCard(scr, 1, LV_SYMBOL_WIFI, "Guest Wi-Fi", gs, 0, S.st->guestKnown ? (guestOff ? 0 : 1) : -1);
  onClick(g, [](lv_event_t*) { go(Page::Actions, Sub::Guest); });
  lv_obj_t* s = actionCard(scr, 2, LV_SYMBOL_EYE_CLOSE, "Screensaver", "show now", 0);
  onClick(s, [](lv_event_t*) {
    S.forcedSaver = true;
    S.power = Power::Saver;
    S.needRebuild = true;
  });
  lv_obj_t* f = label(scr, &lv_font_montserrat_10, P.mut, S.st->lastReboot.c_str());
  lv_obj_align(f, LV_ALIGN_BOTTOM_MID, kRail / 2, -kPad);
}

// ---- Reboot PIN pad ----
// The PIN comes from secrets.h (REBOOT_PIN). Three wrong tries lock the pad,
// 60 s at first and doubling after each further miss.
constexpr size_t kPinMax = 8;

void pinShow(const char* msg, lv_color_t colour) {
  if (S.pinDots) {
    std::string d;
    for (size_t i = 0; i < S.pinEntry.size(); ++i) d += i ? " *" : "*";
    lv_label_set_text(S.pinDots, d.empty() ? "- - - -" : d.c_str());
  }
  if (S.pinMsg && msg) {
    lv_label_set_text(S.pinMsg, msg);
    lv_obj_set_style_text_color(S.pinMsg, colour, 0);
  }
}

void pinKey(lv_event_t* e) {
  const int k = fromUser(e);  // 0-9 digits, 10 delete, 11 OK
  const uint32_t now = lv_tick_get();
  if (S.pinLockUntil && static_cast<int32_t>(S.pinLockUntil - now) > 0) {
    char m[48];
    snprintf(m, sizeof m, "Locked - try again in %lu s",
             static_cast<unsigned long>((S.pinLockUntil - now + 999) / 1000));
    pinShow(m, P.bad);
    return;
  }
  if (k <= 9) {
    if (S.pinEntry.size() < kPinMax) S.pinEntry += static_cast<char>('0' + k);
    pinShow("", P.mut);
  } else if (k == 10) {
    if (!S.pinEntry.empty()) S.pinEntry.pop_back();
    pinShow("", P.mut);
  } else if (S.pinEntry == S.st->rebootPin) {
    S.pinWrong = 0;
    S.pinLockUntil = 0;
    if (S.pinFor == decltype(S.pinFor)::Reboot) {
      go(Page::Actions);
      if (S.cb.reboot) S.cb.reboot();
    } else {
      go(Page::Devices, Sub::Device);
      if (S.cb.blockDevice) S.cb.blockDevice(S.selIp.c_str(), S.pinBlock);
    }
  } else {
    S.pinEntry.clear();
    ++S.pinWrong;
    if (S.pinWrong >= 3) {
      S.pinLockUntil = now + (60000u << (S.pinWrong - 3 < 4 ? S.pinWrong - 3 : 4));
      pinShow("Wrong PIN - pad locked", P.bad);
    } else {
      pinShow(S.pinWrong == 1 ? "Wrong PIN - 2 tries left" : "Wrong PIN - 1 try left", P.bad);
    }
  }
}

void buildPin(lv_obj_t* scr) {
  constexpr int kKeyW = 66, kKeyH = 54, kKeyGap = 8;
  constexpr int kPadW = 3 * kKeyW + 2 * kKeyGap, kPadH = 4 * kKeyH + 3 * kKeyGap;
  const int px = kBodyX + kBodyW - kPadW, py = kTop + (kBodyBottom - kTop - kPadH) / 2;
  const int lw = px - kBodyX - 16;

  const bool reboot = S.pinFor == decltype(S.pinFor)::Reboot;
  lv_obj_t* t = labelAt(scr, &lv_font_montserrat_20, P.ink, "Enter the PIN", kBodyX, kTop + 34);
  lv_obj_set_width(t, lw);
  lv_obj_t* s = labelAt(scr, &lv_font_montserrat_12, P.mut,
                        reboot ? "The router restarts and the internet is gone for about a minute and a half."
                               : S.pinBlock ? "This device keeps its Wi-Fi but gets no internet until you allow it again."
                                            : "This device gets its internet back.", kBodyX,
                        kTop + 66);
  lv_obj_set_width(s, lw);
  lv_label_set_long_mode(s, LV_LABEL_LONG_WRAP);
  lv_obj_t* dots = card(scr, kBodyX, kTop + 130, lw, 52);
  S.pinDots = label(dots, &lv_font_montserrat_28, P.ink, "");
  lv_obj_center(S.pinDots);
  S.pinMsg = labelAt(scr, &lv_font_montserrat_14, P.mut, "", kBodyX, kTop + 196);
  lv_obj_set_width(S.pinMsg, lw);
  lv_label_set_long_mode(S.pinMsg, LV_LABEL_LONG_WRAP);
  pinShow(nullptr, P.mut);

  static const int kKeys[12] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 0, 11};
  for (int i = 0; i < 12; ++i) {
    const int k = kKeys[i];
    lv_obj_t* b = card(scr, px + (i % 3) * (kKeyW + kKeyGap), py + (i / 3) * (kKeyH + kKeyGap), kKeyW, kKeyH, 12);
    char txt[4];
    lv_color_t fg = P.ink;
    if (k == 11) {
      fill(b, P.pur);
      fg = P.onpur;
      snprintf(txt, sizeof txt, "%s", LV_SYMBOL_OK);
    } else if (k == 10) {
      fg = P.mut;
      snprintf(txt, sizeof txt, "%s", LV_SYMBOL_BACKSPACE);
    } else {
      snprintf(txt, sizeof txt, "%d", k);
    }
    lv_obj_center(label(b, &lv_font_montserrat_28, fg, txt));
    onClick(b, pinKey, asUser(k));
  }
}

std::string wifiQrText(const std::string& ssid, const std::string& pw) {
  auto esc = [](const std::string& v) {
    std::string o;
    for (char ch : v) {
      if (strchr("\\;,:\"", ch)) o += '\\';
      o += ch;
    }
    return o;
  };
  return "WIFI:T:WPA;S:" + esc(ssid) + ";P:" + esc(pw) + ";;";
}

void buildGuest(lv_obj_t* scr) {
  State& st = *S.st;
  if (!st.guestOn) {
    lv_obj_t* c = card(scr, kBodyX, kTop, kBodyW, kBodyBottom - kTop);
    lv_obj_t* col = plain(c);
    lv_obj_set_size(col, kBodyW, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(col, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(col, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(col, 8, 0);
    lv_obj_center(col);
    wifiBadge(col, 64, false);
    label(col, &lv_font_montserrat_20, P.ink, "Guest Wi-Fi is off");
    label(col, &lv_font_montserrat_12, P.mut, st.guestSsid.c_str());
    lv_obj_t* on = pill(col, 110, 34, P.acc, lv_color_white(), "Turn on");
    onClick(on, [](lv_event_t*) {
      if (S.cb.guestToggle) S.cb.guestToggle();
    });
    return;
  }
  // The code sits on its own white tile with a 16 px margin (about 4 modules,
  // the quiet zone scanners expect), so it scans the same on the dark theme.
  const int cardH = 186, qr = 120, tile = qr + 32;
  lv_obj_t* c = card(scr, kBodyX, kTop, kBodyW, cardH);
  const int tw = kBodyW - 32 - tile - 8;
  labelAt(c, &lv_font_montserrat_10, P.mut, "NETWORK NAME", 16, 22);
  labelAt(c, &lv_font_montserrat_20, P.ink, st.guestSsid.c_str(), 16, 36, tw);
  labelAt(c, &lv_font_montserrat_10, P.mut, "PASSWORD", 16, 94);
  lv_obj_t* pw = labelAt(c, &lv_font_montserrat_20, P.acc, st.guestPw.c_str(), 16, 108);
  lv_obj_set_width(pw, tw);
  lv_label_set_long_mode(pw, LV_LABEL_LONG_WRAP);

  const std::string q = wifiQrText(st.guestSsid, st.guestPw);
  lv_obj_t* qt = plain(c);
  lv_obj_set_size(qt, tile, tile);
  lv_obj_set_pos(qt, kBodyW - 12 - tile, 10);
  fill(qt, lv_color_white());
  lv_obj_set_style_radius(qt, 10, 0);
  lv_obj_t* code = lv_qrcode_create(qt);
  lv_qrcode_set_size(code, qr);
  lv_qrcode_set_dark_color(code, lv_color_black());
  lv_qrcode_set_light_color(code, lv_color_white());
  lv_qrcode_update(code, q.data(), q.size());
  lv_obj_center(code);
  lv_obj_t* scan = label(c, &lv_font_montserrat_10, P.mut, "Scan to join");
  lv_obj_set_width(scan, tile);
  lv_obj_set_style_text_align(scan, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_set_pos(scan, kBodyW - 12 - tile, 10 + tile + 6);

  const int barY = kTop + cardH + 10;
  char gn[32];
  if (st.guestCount < 0) snprintf(gn, sizeof gn, "Guest Wi-Fi is on");
  else if (st.guestCount == 0) snprintf(gn, sizeof gn, "No guests connected");
  else snprintf(gn, sizeof gn, "%d guest%s connected", st.guestCount, st.guestCount == 1 ? "" : "s");
  labelAt(scr, &lv_font_montserrat_12, P.mut, gn, kBodyX + 2, barY + 12, kBodyW - 150 - 10 - 90 - 8);
  lv_obj_t* off = plain(scr);
  lv_obj_set_size(off, 90, 38);
  fill(off, P.s1);
  lv_obj_set_style_radius(off, LV_RADIUS_CIRCLE, 0);
  lv_obj_t* offl = label(off, &lv_font_montserrat_12, P.ink, "Turn off");
  lv_obj_align(offl, LV_ALIGN_CENTER, 0, -6);
  lv_obj_t* offs = label(off, &lv_font_montserrat_10, P.mut, "hold 1.5 s");
  lv_obj_align(offs, LV_ALIGN_CENTER, 0, 9);
  if (P.dark) {
    lv_obj_set_style_border_color(off, P.line, 0);
    lv_obj_set_style_border_width(off, 1, 0);
  } else {
    lv_obj_set_style_shadow_width(off, 10, 0);
    lv_obj_set_style_shadow_opa(off, 22, 0);
    lv_obj_set_style_shadow_color(off, P.ink, 0);
  }
  lv_obj_set_pos(off, kBodyX + kBodyW - 150 - 10 - 90, barY);
  makeHold(off, [] {  // turning it off disconnects every guest
    if (S.cb.guestToggle) S.cb.guestToggle();
  });
  lv_obj_t* np = plain(scr);
  lv_obj_set_size(np, 150, 38);
  lv_obj_set_pos(np, kBodyX + kBodyW - 150, barY);
  fill(np, P.pur);
  lv_obj_set_style_radius(np, LV_RADIUS_CIRCLE, 0);
  lv_obj_t* npl = label(np, &lv_font_montserrat_12, P.onpur, LV_SYMBOL_REFRESH "  New password");
  lv_obj_align(npl, LV_ALIGN_CENTER, 0, -6);
  lv_obj_t* nps = label(np, &lv_font_montserrat_10, P.onpur, "hold 1.5 s");
  lv_obj_set_style_text_opa(nps, 191, 0);
  lv_obj_align(nps, LV_ALIGN_CENTER, 0, 9);
  makeHold(np, [] {
    if (S.cb.guestNewPassword) S.cb.guestNewPassword();
  });
  lv_obj_t* f = label(scr, &lv_font_montserrat_10, P.mut, "New password disconnects all guests");
  lv_obj_align(f, LV_ALIGN_BOTTOM_MID, kRail / 2, -kPad + 2);
}

// ---- Settings ----
lv_obj_t* settingRow(lv_obj_t* parent, int x, int y, int w, const char* icon, const char* name, bool* value) {
  lv_obj_t* r = box(parent, x, y, w, 37);
  lv_obj_set_style_border_side(r, LV_BORDER_SIDE_BOTTOM, 0);
  lv_obj_set_style_border_width(r, 1, 0);
  lv_obj_set_style_border_color(r, P.line, 0);
  lv_obj_t* ic = label(r, &lv_font_montserrat_14, P.pur, icon);
  lv_obj_align(ic, LV_ALIGN_LEFT_MID, 2, 0);
  lv_obj_t* n = label(r, &lv_font_montserrat_14, P.ink, name);
  lv_obj_align(n, LV_ALIGN_LEFT_MID, 26, 0);
  lv_obj_t* sw = lv_switch_create(r);
  lv_obj_set_size(sw, 38, 22);
  lv_obj_align(sw, LV_ALIGN_RIGHT_MID, -2, 0);
  lv_obj_remove_flag(sw, LV_OBJ_FLAG_CLICKABLE);  // the whole row toggles
  lv_obj_set_style_bg_color(sw, P.track, LV_PART_MAIN);
  lv_obj_set_style_bg_color(sw, P.acc, static_cast<lv_style_selector_t>(LV_PART_INDICATOR) | LV_STATE_CHECKED);
  lv_obj_set_style_bg_color(sw, lv_color_white(), LV_PART_KNOB);
  lv_obj_set_style_pad_all(sw, -3, LV_PART_KNOB);
  if (*value) lv_obj_add_state(sw, LV_STATE_CHECKED);
  onClick(
      r,
      [](lv_event_t* e) {
        bool* v = static_cast<bool*>(lv_event_get_user_data(e));
        *v = !*v;
        lv_obj_t* row = static_cast<lv_obj_t*>(lv_event_get_current_target(e));
        lv_obj_t* s = lv_obj_get_child(row, 2);
        if (*v) lv_obj_add_state(s, LV_STATE_CHECKED);
        else lv_obj_remove_state(s, LV_STATE_CHECKED);
        if (S.cb.settingsChanged) S.cb.settingsChanged();
        if (v == &S.st->dark || v == &S.st->smileys) S.needRebuild = true;
      },
      value);
  return r;
}

// "Screensaver after": tap to step through the choices.
constexpr int kSaverChoices[] = {15, 30, 60, 120, 300, 600};

void saverText(char* b, size_t n, int s) {
  if (s < 60) snprintf(b, n, "%d s", s);
  else snprintf(b, n, "%d min", s / 60);
}

void saverRow(lv_obj_t* scr, int x, int y, int w) {
  lv_obj_t* r = box(scr, x, y, w, 37);
  lv_obj_set_style_border_side(r, LV_BORDER_SIDE_BOTTOM, 0);
  lv_obj_set_style_border_width(r, 1, 0);
  lv_obj_set_style_border_color(r, P.line, 0);
  lv_obj_t* ic = label(r, &lv_font_montserrat_14, P.pur, LV_SYMBOL_EYE_CLOSE);
  lv_obj_align(ic, LV_ALIGN_LEFT_MID, 2, 0);
  lv_obj_t* nm = label(r, &lv_font_montserrat_14, P.ink, "Saver after");
  lv_obj_align(nm, LV_ALIGN_LEFT_MID, 26, 0);
  char b[16];
  saverText(b, sizeof b, S.st->saverAfterS);
  lv_obj_t* v = pill(r, 64, 24, P.track, P.ink, b, &lv_font_montserrat_12);
  lv_obj_remove_flag(v, LV_OBJ_FLAG_CLICKABLE);  // the whole row steps
  lv_obj_align(v, LV_ALIGN_RIGHT_MID, -2, 0);
  onClick(r, [](lv_event_t* e) {
    int& s = S.st->saverAfterS;
    size_t i = 0;
    while (i < sizeof kSaverChoices / sizeof *kSaverChoices && kSaverChoices[i] <= s) ++i;
    s = i < sizeof kSaverChoices / sizeof *kSaverChoices ? kSaverChoices[i] : kSaverChoices[0];
    char t[16];
    saverText(t, sizeof t, s);
    lv_obj_t* row = static_cast<lv_obj_t*>(lv_event_get_current_target(e));
    lv_label_set_text(lv_obj_get_child(lv_obj_get_child(row, 2), 0), t);
    if (S.cb.settingsChanged) S.cb.settingsChanged();
  });
}

constexpr const char* kSoundLevels[4] = {"Off", "Low", "Medium", "High"};

// Sound alerts: a tap steps Off -> Low -> Medium -> High; the app plays a preview.
void soundRow(lv_obj_t* scr, int x, int y, int w) {
  lv_obj_t* r = box(scr, x, y, w, 37);
  lv_obj_set_style_border_side(r, LV_BORDER_SIDE_BOTTOM, 0);
  lv_obj_set_style_border_width(r, 1, 0);
  lv_obj_set_style_border_color(r, P.line, 0);
  const int lv = S.st->soundLevel < 0 || S.st->soundLevel > 3 ? 2 : S.st->soundLevel;
  lv_obj_t* ic = label(r, &lv_font_montserrat_14, P.pur, lv ? LV_SYMBOL_VOLUME_MAX : LV_SYMBOL_MUTE);
  lv_obj_align(ic, LV_ALIGN_LEFT_MID, 2, 0);
  lv_obj_t* nm = label(r, &lv_font_montserrat_14, P.ink, "Sound alerts");
  lv_obj_align(nm, LV_ALIGN_LEFT_MID, 26, 0);
  lv_obj_t* v = pill(r, 64, 24, P.track, P.ink, kSoundLevels[lv], &lv_font_montserrat_12);
  lv_obj_remove_flag(v, LV_OBJ_FLAG_CLICKABLE);  // the whole row steps
  lv_obj_align(v, LV_ALIGN_RIGHT_MID, -2, 0);
  onClick(r, [](lv_event_t* e) {
    int& s = S.st->soundLevel;
    s = (s + 1) % 4;
    lv_obj_t* row = static_cast<lv_obj_t*>(lv_event_get_current_target(e));
    lv_label_set_text(lv_obj_get_child(row, 0), s ? LV_SYMBOL_VOLUME_MAX : LV_SYMBOL_MUTE);
    lv_label_set_text(lv_obj_get_child(lv_obj_get_child(row, 2), 0), kSoundLevels[s]);
    if (S.cb.settingsChanged) S.cb.settingsChanged();
  });
}

void linkCard(lv_obj_t* scr, int i, const char* icon, const char* name, Sub sub) {
  const int w = (kBodyW - 20) / 3;
  lv_obj_t* c = card(scr, kBodyX + i * (w + 10), kBodyBottom - 44, w, 44, 12);
  if (icon) {
    lv_obj_t* ic = label(c, &lv_font_montserrat_16, P.acc, icon);
    lv_obj_align(ic, LV_ALIGN_LEFT_MID, 12, 0);
  } else {  // nullptr = the drawn screen icon
    lv_obj_t* box20 = box(c, 10, 12, 20, 20);
    screenIcon(box20, 18, P.acc);
  }
  lv_obj_t* n = label(c, &lv_font_montserrat_14, P.ink, name);
  lv_obj_align(n, LV_ALIGN_LEFT_MID, 38, 0);
  lv_obj_t* ch = label(c, &lv_font_montserrat_12, P.mut, LV_SYMBOL_RIGHT);
  lv_obj_align(ch, LV_ALIGN_RIGHT_MID, -10, 0);
  onClick(c, [](lv_event_t* e) { go(Page::Settings, static_cast<Sub>(fromUser(e))); }, asUser(static_cast<int>(sub)));
}

void buildSettings(lv_obj_t* scr) {
  State& st = *S.st;
  const int colW = (kBodyW - 14) / 2, x0 = kBodyX, x1 = kBodyX + colW + 14;
  lv_obj_t* h1 = labelAt(scr, &lv_font_montserrat_10, P.mut, "DISPLAY", x0 + 2, kTop + 2);
  lv_obj_set_style_text_letter_space(h1, 1, 0);
  lv_obj_t* h2 = labelAt(scr, &lv_font_montserrat_10, P.mut, "WAKE AND SOUND", x1 + 2, kTop + 2);
  lv_obj_set_style_text_letter_space(h2, 1, 0);

  // Brightness
  const int by = kTop + 16;
  lv_obj_t* br = box(scr, x0, by, colW, 54);
  lv_obj_set_style_border_side(br, LV_BORDER_SIDE_BOTTOM, 0);
  lv_obj_set_style_border_width(br, 1, 0);
  lv_obj_set_style_border_color(br, P.line, 0);
  labelAt(br, &lv_font_montserrat_14, P.pur, LV_SYMBOL_EYE_OPEN, 2, 4);
  labelAt(br, &lv_font_montserrat_14, P.ink, "Brightness", 26, 4);
  S.brVal = label(br, &lv_font_montserrat_14, P.ink, "");
  lv_label_set_text_fmt(S.brVal, "%d %%", st.brightness);
  lv_obj_align(S.brVal, LV_ALIGN_TOP_RIGHT, -2, 4);
  lv_obj_t* sl = lv_slider_create(br);
  lv_obj_set_size(sl, colW - 20, 6);
  lv_obj_align(sl, LV_ALIGN_TOP_LEFT, 10, 34);
  lv_slider_set_range(sl, kMinBrightness, 100);  // never so dark the screen cannot be used
  lv_slider_set_value(sl, st.brightness, LV_ANIM_OFF);
  lv_obj_set_style_bg_color(sl, P.track, LV_PART_MAIN);
  lv_obj_set_style_bg_color(sl, P.acc, LV_PART_INDICATOR);
  lv_obj_set_style_bg_color(sl, P.acc, LV_PART_KNOB);
  lv_obj_set_style_pad_all(sl, 5, LV_PART_KNOB);
  lv_obj_set_ext_click_area(sl, 12);
  lv_obj_add_event_cb(
      sl,
      [](lv_event_t* e) {
        lv_obj_t* s = static_cast<lv_obj_t*>(lv_event_get_current_target(e));
        int v = (lv_slider_get_value(s) + 2) / 5 * 5;
        if (v < kMinBrightness) v = kMinBrightness;
        S.st->brightness = v;
        if (S.brVal) lv_label_set_text_fmt(S.brVal, "%d %%", v);
        if (S.cb.settingsChanged) S.cb.settingsChanged();
        S.backlight = -1;  // re-apply
      },
      LV_EVENT_VALUE_CHANGED, nullptr);

  int y = by + 54;
  settingRow(scr, x0, y, colW, LV_SYMBOL_IMAGE, "Smileys", &st.smileys);
  settingRow(scr, x0, y + 37, colW, LV_SYMBOL_EYE_CLOSE, "Dark theme", &st.dark);
  settingRow(scr, x0, y + 74, colW, LV_SYMBOL_LOOP, "Clock saver", &st.clockSaver);
  saverRow(scr, x0, y + 111, colW);
  y = kTop + 16;
  settingRow(scr, x1, y, colW, LV_SYMBOL_DOWN, "Auto-dim", &st.autoDim);
  settingRow(scr, x1, y + 37, colW, LV_SYMBOL_EYE_CLOSE, "Night window", &st.nightOn);
  settingRow(scr, x1, y + 74, colW, LV_SYMBOL_BELL, "Wake on alert", &st.wakeAlert);
  soundRow(scr, x1, y + 111, colW);
  settingRow(scr, x1, y + 148, colW, LV_SYMBOL_MUTE, "Quiet 22-07", &st.chimeQuiet);
  // "Wake on knock" comes back when the IMU is driven; a switch that does nothing is a bug.

  linkCard(scr, 0, LV_SYMBOL_CHARGE, "Speed", Sub::Speed);
  linkCard(scr, 1, LV_SYMBOL_WIFI, "Router", Sub::AboutRouter);
  linkCard(scr, 2, nullptr, "Screen", Sub::AboutScreen);
}

void buildSpeed(lv_obj_t* scr) {
  State& st = *S.st;
  lv_obj_t* seg = box(scr, kBodyX, kTop, kBodyW, 40);
  fill(seg, P.track);
  lv_obj_set_style_radius(seg, LV_RADIUS_CIRCLE, 0);
  for (int i = 0; i < 2; ++i) {
    const bool on = (i == 0) == st.speedAuto;
    lv_obj_t* b = pill(seg, kBodyW / 2 - 4, 34, on ? P.acc : P.track, on ? lv_color_white() : P.pur,
                       i == 0 ? "Auto" : "Manual");
    lv_obj_set_pos(b, i == 0 ? 3 : kBodyW / 2 + 1, 3);
    onClick(
        b,
        [](lv_event_t* e) {
          S.st->speedAuto = fromUser(e) == 0;
          if (S.cb.settingsChanged) S.cb.settingsChanged();
          S.needRebuild = true;
        },
        asUser(i));
  }
  lv_obj_t* c = card(scr, kBodyX, kTop + 50, kBodyW, kBodyBottom - kTop - 50);
  lv_obj_set_style_pad_hor(c, 16, 0);
  lv_obj_set_style_pad_ver(c, 12, 0);
  lv_obj_set_flex_flow(c, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_flex_align(c, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
  lv_obj_set_style_pad_row(c, 8, 0);
  if (st.speedAuto) {
    label(c, &lv_font_montserrat_16, P.ink, "Scale follows the router");
    char p[220];
    snprintf(p, sizeof p,
             "The gauges size themselves to the line rate the router reports (%d down, %d up) and grow if "
             "traffic ever goes beyond it. Upgrade your line and they follow.",
             st.lineDn, st.lineUp);
    lv_obj_t* t = label(c, &lv_font_montserrat_12, P.mut, p);
    lv_obj_set_width(t, kBodyW - 32);
    lv_label_set_long_mode(t, LV_LABEL_LONG_WRAP);
    char now[64];
    snprintf(now, sizeof now, "Down scale %d     Up scale %d     Mbit/s", scaleTopDown(), scaleTopUp());
    label(c, &lv_font_montserrat_14, P.acc, now);
  } else {
    static const int dnOpt[6] = {50, 100, 250, 500, 1000, 2000};
    static const int upOpt[6] = {10, 40, 100, 250, 500, 1000};
    for (int dir = 0; dir < 2; ++dir) {
      lv_obj_t* h = label(c, &lv_font_montserrat_10, P.mut, dir == 0 ? "DOWNLOAD PLAN, MBIT/S" : "UPLOAD PLAN, MBIT/S");
      lv_obj_set_style_text_letter_space(h, 1, 0);
      lv_obj_t* row = plain(c);
      lv_obj_set_size(row, kBodyW - 32, LV_SIZE_CONTENT);
      lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
      lv_obj_set_style_pad_column(row, 6, 0);
      for (int i = 0; i < 6; ++i) {
        const int v = dir == 0 ? dnOpt[i] : upOpt[i];
        const bool on = (dir == 0 ? st.planDn : st.planUp) == v;
        char t[8];
        snprintf(t, sizeof t, "%d", v);
        lv_obj_t* b = pill(row, 54, 32, on ? P.acc : P.bg, on ? lv_color_white() : P.ink, t);
        onClick(
            b,
            [](lv_event_t* e) {
              const int u = fromUser(e);
              (u >= 100000 ? S.st->planUp : S.st->planDn) = u % 100000;
              if (S.cb.settingsChanged) S.cb.settingsChanged();
              S.needRebuild = true;
            },
            asUser(dir * 100000 + v));
      }
    }
  }
}

void buildAbout(lv_obj_t* scr, const Rows& rows, const char* foot, bool stale,
                const std::vector<std::pair<int8_t, std::string>>* rate = nullptr) {
  const int n = static_cast<int>(rows.size()), nr = (n + 1) / 2, gap = 6;
  const int h = kBodyBottom - kTop - 20;
  const int rh = (h - gap * (nr - 1)) / nr, colW = (kBodyW - 8) / 2;
  for (int i = 0; i < n; ++i) {
    const int col = i % 2, row = i / 2;
    lv_obj_t* c = card(scr, kBodyX + col * (colW + 8), kTop + row * (rh + gap), colW, rh, 10);
    if (stale) lv_obj_set_style_opa(c, 102, 0);
    lv_obj_t* k = labelAt(c, &lv_font_montserrat_10, P.mut, rows[i].first.c_str(), 12, rh / 2 - 15);
    lv_obj_set_style_text_letter_space(k, 1, 0);
    // Rating ("normal", "low") in the key line's right corner, with a dot.
    if (rate && i < static_cast<int>(rate->size()) && (*rate)[i].first >= 0) {
      const lv_color_t rc = levelColour((*rate)[i].first);
      lv_obj_t* w = label(c, &lv_font_montserrat_10, rc, (*rate)[i].second.c_str());
      lv_obj_set_style_text_letter_space(w, 1, 0);
      lv_obj_align(w, LV_ALIGN_TOP_RIGHT, -12, rh / 2 - 15);
      lv_obj_t* d = box(c, 0, 0, 7, 7);
      fill(d, rc);
      lv_obj_set_style_radius(d, LV_RADIUS_CIRCLE, 0);
      lv_obj_align_to(d, w, LV_ALIGN_OUT_LEFT_MID, -4, 0);
    }
    const char* val = rows[i].second.c_str();
    lv_point_t vsz;
    lv_text_get_size(&vsz, val, &lv_font_montserrat_14, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    const bool fits = vsz.x <= colW - 24;
    lv_obj_t* v = labelAt(c, fits ? &lv_font_montserrat_14 : &lv_font_montserrat_12, P.ink, val, 12, rh / 2 - 2, colW - 24);
    lv_label_set_long_mode(v, LV_LABEL_LONG_SCROLL_CIRCULAR);  // still too long: scroll rather than cut
  }
  lv_obj_t* f = label(scr, &lv_font_montserrat_10, P.mut, foot);
  lv_obj_align(f, LV_ALIGN_BOTTOM_MID, kRail / 2, -kPad + 2);
}

// ---- Screensaver ----
// A calm bedside-clock look: large Lato Regular time (tabular digits, so it
// never jiggles), the date under it, and one quiet status line with a coloured
// dot. Off-white on near-black. Lato metrics per 1000 units: digit 580, colon
// 252, cap height 716, ascent 987, so "00:00" at 168 px is ~432 px wide and
// the digits ~120 px tall, starting 45 px below the label's top.
constexpr int kClockPx = 168;
constexpr int kDigitTop = (987 - 716) * kClockPx / 1000;
constexpr int kDigitH = 716 * kClockPx / 1000;
constexpr int kDatePx = 24, kStatusPx = 20;
constexpr int kSaverFace = 60;  // smiley in the status row: mood at a glance from afar
constexpr int kBlockH = kDigitH + 24 + kDatePx + 14 + kSaverFace;
constexpr int kDigitY = (kH - kBlockH) / 2;

const lv_font_t* latoFont(int px, const lv_font_t* fallback) {
  struct Slot { int px; const lv_font_t* f; };
  static Slot slots[3] = {};
  for (auto& s : slots) {
    if (s.px == px) return s.f ? s.f : fallback;
    if (!s.px) {
      s.px = px;
      s.f = lv_tiny_ttf_create_data(kLatoRegularTtf, kLatoRegularTtfSize, px);
      return s.f ? s.f : fallback;
    }
  }
  return fallback;
}

void buildSaver(lv_obj_t* scr) {
  fill(scr, lv_color_hex(0x09090C));
  if (S.power == Power::Off) return;
  const model::Mood m = S.st->home.mood;
  S.shownMood = m;
  S.haveMood = true;

  S.clock = label(scr, latoFont(kClockPx, &lv_font_montserrat_48), lv_color_hex(0xECECEF), S.st->home.clock);
  lv_obj_set_style_text_letter_space(S.clock, -2, 0);
  lv_obj_align(S.clock, LV_ALIGN_TOP_MID, 0, kDigitY - kDigitTop);

  lv_obj_t* date = label(scr, latoFont(kDatePx, &lv_font_montserrat_20), lv_color_hex(0x9B9BA5), S.st->dateText.c_str());
  fitLabel(date, kW - 40);
  lv_obj_align(date, LV_ALIGN_TOP_MID, 0, kDigitY + kDigitH + 24 - (987 - 716) * kDatePx / 1000);

  // status: coloured dot + text, centred as one row
  S.saverPill = plain(scr);
  lv_obj_set_size(S.saverPill, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
  lv_obj_set_flex_flow(S.saverPill, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(S.saverPill, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_column(S.saverPill, 14, 0);
  lv_obj_align(S.saverPill, LV_ALIGN_TOP_MID, 0, kDigitY + kDigitH + 24 + kDatePx + 14);
  S.saverDot = plain(S.saverPill);  // the face (or a dot with smileys off); refresh() watches it for mood changes
  if (S.st->smileys) {
    lv_obj_set_size(S.saverDot, kSaverFace, kSaverFace);
    S.face = S.saverDot;
    drawFace(S.face, m);
  } else {
    lv_obj_set_size(S.saverDot, 10, 10);
    fill(S.saverDot, moodColour(m));
    lv_obj_set_style_radius(S.saverDot, LV_RADIUS_CIRCLE, 0);
  }
  S.saverStatus = label(S.saverPill, latoFont(kStatusPx, &lv_font_montserrat_20), lv_color_hex(0x9B9BA5),
                        S.st->home.saverStatus.c_str());
  fitLabel(S.saverStatus, kW - 60);
}

bool inNight() {
  const int m = S.st->home.minuteOfDay;
  if (!S.st->nightOn || m < 0) return false;
  return m >= 22 * 60 || m < 6 * 60 + 30;  // default night window 22:00-06:30
}

// ---- Start-up screen ----
// From power-on until Wi-Fi, router and internet are known: a checklist
// instead of a blank screen or a false "router not answering".
constexpr const char* kStartSteps[4] = {"Screen", "Wi-Fi", "Router", "Internet"};

void updateStartup() {
  const State& st = *S.st;
  for (int i = 0; i < 4; ++i) {
    if (!S.startVal[i]) continue;
    const lv_color_t c = levelColour(st.startLevel[i]);
    if (strcmp(lv_label_get_text(S.startVal[i]), st.startText[i].c_str()) != 0)
      lv_label_set_text(S.startVal[i], st.startText[i].c_str());
    lv_obj_set_style_text_color(S.startVal[i], st.startLevel[i] < 0 ? P.mut : c, 0);
    fill(S.startDot[i], c);
    // Working steps pulse (dim on odd half-seconds) so the screen visibly lives.
    const bool dim = st.startLevel[i] < 0 && (S.now / 500) % 2;
    lv_obj_set_style_bg_opa(S.startDot[i], dim ? LV_OPA_30 : LV_OPA_COVER, 0);
  }
}

void buildStartup(lv_obj_t* scr) {
  lv_obj_t* t = label(scr, &lv_font_montserrat_28, P.ink, "Router Screen");
  lv_obj_align(t, LV_ALIGN_TOP_MID, 0, 26);
  lv_obj_t* v = label(scr, &lv_font_montserrat_14, P.mut, "Starting up  -  " FW_VERSION);
  lv_obj_align(v, LV_ALIGN_TOP_MID, 0, 66);
  constexpr int cw = 320, rowH = 44, ch = 4 * rowH + 12;
  lv_obj_t* c = card(scr, (kW - cw) / 2, 98, cw, ch, 14);
  for (int i = 0; i < 4; ++i) {
    const int y = 6 + i * rowH;
    lv_obj_t* d = box(c, 18, y + rowH / 2 - 6, 12, 12);
    lv_obj_set_style_radius(d, LV_RADIUS_CIRCLE, 0);
    S.startDot[i] = d;
    labelAt(c, &lv_font_montserrat_16, P.ink, kStartSteps[i], 42, y + rowH / 2 - 10);
    lv_obj_t* val = labelAt(c, &lv_font_montserrat_14, P.mut, "", 140, y + rowH / 2 - 8, cw - 140 - 18);
    lv_obj_set_style_text_align(val, LV_TEXT_ALIGN_RIGHT, 0);
    S.startVal[i] = val;
    if (i) {
      lv_obj_t* ln = box(c, 16, y, cw - 32, 1);
      fill(ln, P.line);
    }
  }
  lv_obj_t* h = label(scr, &lv_font_montserrat_12, P.mut, "Tap to skip");
  lv_obj_align(h, LV_ALIGN_BOTTOM_MID, 0, -12);
  updateStartup();
}

void doRebuild() {
  S.needRebuild = false;
  const bool dark = S.st->dark || inNight() || S.power != Power::Active;
  P = dark ? nightPal() : dayPal();
  S.darkBuilt = dark;
  lv_obj_t* scr = lv_screen_active();
  lv_obj_clean(scr);
  resetLive();
  lv_obj_remove_flag(scr, LV_OBJ_FLAG_SCROLLABLE);
  fill(scr, P.bg);
  S.startBuilt = S.st->starting;
  if (S.st->starting) {
    buildStartup(scr);
    return;
  }
  if (S.power != Power::Active) {
    buildSaver(scr);
    return;
  }
  switch (S.page) {
    case Page::Home: buildHome(scr); break;
    case Page::Devices:
      if (S.sub == Sub::Device) buildDevice(scr);
      else if (S.sub == Sub::Pin) buildPin(scr);
      else buildDevices(scr);
      break;
    case Page::Diagnose:
      if (S.sub == Sub::Log) buildLog(scr);
      else if (S.sub == Sub::History) buildHistory(scr);
      else buildDiagnose(scr);
      break;
    case Page::Actions:
      if (S.sub == Sub::Guest) buildGuest(scr);
      else if (S.sub == Sub::Pin) buildPin(scr);
      else buildActions(scr);
      break;
    case Page::Settings:
      if (S.sub == Sub::Speed) buildSpeed(scr);
      else if (S.sub == Sub::AboutRouter)
        buildAbout(scr, S.st->aboutRouter, S.st->routerFoot.c_str(), S.st->routerStale);
      else if (S.sub == Sub::AboutScreen)
        buildAbout(scr, S.st->aboutScreen, S.st->screenFoot.c_str(), false, &S.st->aboutScreenRate);
      else buildSettings(scr);
      break;
  }
  buildRail(scr);
  buildTop(scr);
  refresh();
}

void applyBacklight() {
  const bool night = inNight();
  constexpr int kNightLevel = 20, kSaverDay = 25, kSaverNight = 12;
  int b = S.st->brightness;
  if (b < kMinBrightness) b = kMinBrightness;
  if (S.power == Power::Off) b = 0;
  // Saver: at most kSaverDay by day, kSaverNight at night (user: dimmer, 2026-12-12);
  // never brighter than the user's own setting.
  else if (S.power == Power::Saver) {
    const int cap = night ? kSaverNight : kSaverDay;
    if (b > cap) b = cap;
  }
  else if (night) b = kNightLevel;
  if (b != S.backlight) {
    S.backlight = b;
    if (S.cb.setBacklight) S.cb.setBacklight(b);
  }
}

}  // namespace

void begin(State* state, const Callbacks& cb) {
  S.st = state;
  S.cb = cb;
  S.lastTouch = lv_tick_get();
  doRebuild();
  applyBacklight();
}

void rebuild() { S.needRebuild = true; }

void buttonPress() {
  S.lastTouch = lv_tick_get();
  if (S.power != Power::Active) {
    S.forcedSaver = false;  // tick() sees the fresh touch time and wakes
  } else {
    S.forcedSaver = true;
    S.power = Power::Saver;
    S.needRebuild = true;
  }
}

bool showPage(const char* n) {
  S.lastTouch = lv_tick_get();
  S.st->starting = !strcmp(n, "start");
  if (!strcmp(n, "update")) {  // the update screen as it looks mid-way (renders and checks)
    updateScreen(42, "Keep it plugged in. It restarts when done.");
    return true;
  }
  updateScreen(-1, nullptr);
  if (!strncmp(n, "history", 7)) {  // history, history24h, history7d
    S.st->histRange = !strcmp(n, "history24h") ? 1 : !strcmp(n, "history7d") ? 2 : 0;
    n = "history";
  }
  S.needRebuild = true;
  if (S.st->starting) return true;
  if (!strcmp(n, "saver")) {
    S.forcedSaver = true;
    S.power = Power::Saver;
    S.needRebuild = true;
    return true;
  }
  struct { const char* name; Page p; Sub s; } const k[] = {
      {"home", Page::Home, Sub::None},          {"devices", Page::Devices, Sub::None},
      {"diagnose", Page::Diagnose, Sub::None},  {"log", Page::Diagnose, Sub::Log}, {"history", Page::Diagnose, Sub::History},
      {"actions", Page::Actions, Sub::None},    {"guest", Page::Actions, Sub::Guest},
      {"settings", Page::Settings, Sub::None},  {"speed", Page::Settings, Sub::Speed},
      {"router", Page::Settings, Sub::AboutRouter}, {"screen", Page::Settings, Sub::AboutScreen}};
  for (const auto& e : k)
    if (!strcmp(n, e.name)) {
      S.forcedSaver = false;  // tick() sees the fresh touch time and wakes
      go(e.p, e.s);
      return true;
    }
  return false;
}

bool showingDiagnose() { return S.power == Power::Active && S.page == Page::Diagnose && S.sub == Sub::None; }
bool showingHistory() { return S.power == Power::Active && S.page == Page::Diagnose && S.sub == Sub::History; }
bool showingLog() { return S.power == Power::Active && S.page == Page::Diagnose && S.sub == Sub::Log; }

void refresh() {
  State& st = *S.st;
  const HomeData& d = st.home;
  if (st.starting != S.startBuilt) S.needRebuild = true;
  if (S.startBuilt) {
    updateStartup();
    return;
  }
  if (S.clock && strcmp(lv_label_get_text(S.clock), d.clock) != 0) lv_label_set_text(S.clock, d.clock);

  if (S.power != Power::Active) {
    if (S.saverDot && (!S.haveMood || S.shownMood != d.mood)) S.needRebuild = true;
    if (S.saverStatus && strcmp(lv_label_get_text(S.saverStatus), d.saverStatus.c_str()) != 0)
      lv_label_set_text(S.saverStatus, d.saverStatus.c_str());
    return;
  }
  if (S.page != Page::Home || !S.strip) return;
  const bool off = routerOff();
  setSpeed(S.sdn, d.downMbps, st.lineKnown ? st.lineDn : 0, off);
  setSpeed(S.sup, d.upMbps, st.lineKnown ? st.lineUp : 0, off);
  if (S.lineLbl && (S.shownLineDn != st.lineDn || S.shownLineUp != st.lineUp)) {
    S.shownLineDn = st.lineDn;
    S.shownLineUp = st.lineUp;
    if (st.lineKnown) lv_label_set_text_fmt(S.lineLbl, "full bar = your line, %d / %d Mbit/s", st.lineDn, st.lineUp);
    else lv_label_set_text(S.lineLbl, "line speed not known yet");
  }
  const char* title = d.title.empty() ? moodTitle(d.mood) : d.title.c_str();
  if (!S.haveMood || S.shownMood != d.mood || S.shownTitle != title) {
    S.haveMood = true;
    S.shownMood = d.mood;
    S.shownTitle = title;
    drawFace(S.face, d.mood);
    lv_obj_set_style_border_color(S.strip, moodColour(d.mood), 0);
    // Large title, but step down a size rather than cut it ("Router not answering").
    const int maxW = lv_obj_get_style_width(S.moodT, LV_PART_MAIN);
    lv_point_t sz;
    lv_text_get_size(&sz, title, &lv_font_montserrat_28, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    lv_obj_set_style_text_font(S.moodT, sz.x <= maxW ? &lv_font_montserrat_28 : &lv_font_montserrat_20, 0);
    lv_label_set_text(S.moodT, title);
  }
  if (strcmp(lv_label_get_text(S.moodSub), d.moodSub.c_str()) != 0) lv_label_set_text(S.moodSub, d.moodSub.c_str());
  char b[16];
  if (d.latencyMs >= 0) snprintf(b, sizeof b, "%d ms", d.latencyMs);
  else snprintf(b, sizeof b, "-");
  if (strcmp(lv_label_get_text(S.chipVal[0]), b) != 0) lv_label_set_text(S.chipVal[0], b);
  if (d.devices >= 0) snprintf(b, sizeof b, "%d", d.devices);
  else snprintf(b, sizeof b, "-");
  if (strcmp(lv_label_get_text(S.chipVal[1]), b) != 0) lv_label_set_text(S.chipVal[1], b);
  if (d.radiosOn >= 0) snprintf(b, sizeof b, "%d/%d", d.radiosOn, d.radiosTotal);
  else snprintf(b, sizeof b, "-");
  if (strcmp(lv_label_get_text(S.chipVal[2]), b) != 0) lv_label_set_text(S.chipVal[2], b);
}

void tick(uint32_t nowMs) {
  S.now = nowMs;
  State& st = *S.st;
  const bool night = inNight();
  const uint32_t idle = nowMs - S.lastTouch;
  // Screensaver after the chosen idle time (Settings), the same day and night.
  // Without the clock saver the screen goes dark 90 s after that.
  const int saverS = st.saverAfterS;
  const uint32_t dimAfter = saverS * 1000u, offAfter = (saverS + 90) * 1000u;
  Power p = Power::Active;
  if (st.starting) S.lastTouch = nowMs;  // no saver over the start-up screen
  if (S.forcedSaver) p = Power::Saver;
  if (st.autoDim) {
    if (idle >= dimAfter) p = Power::Saver;
    if (!st.clockSaver && idle >= offAfter) p = Power::Off;
  }
  const bool critical = st.home.mood == model::Mood::Worried || st.home.mood == model::Mood::Down;
  if (critical && st.wakeAlert && p == Power::Off) p = Power::Saver;
  if (p != S.power) {
    S.power = p;
    S.needRebuild = true;
  }
  const bool dark = st.dark || night || S.power != Power::Active;
  if (dark != S.darkBuilt) S.needRebuild = true;
  if (S.needRebuild) doRebuild();
  applyBacklight();
}

bool touch(bool pressed, uint32_t nowMs) {
  if (!pressed) {
    const bool was = S.swallow;
    S.swallow = false;
    return was;
  }
  if (S.swallow) return true;
  S.lastTouch = nowMs;
  if (S.st->starting) {  // a tap skips the start-up screen
    S.st->starting = false;
    S.swallow = true;
    S.needRebuild = true;
    return true;
  }
  if (S.power != Power::Active) {  // first touch only wakes
    S.forcedSaver = false;
    S.power = Power::Active;
    S.swallow = true;
    S.needRebuild = true;
    return true;
  }
  return false;
}

void updateScreen(int pct, const char* line) {
  static lv_obj_t *o = nullptr, *bar = nullptr, *num = nullptr, *sub = nullptr;
  if (pct < 0) {
    if (o) lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
    return;
  }
  if (!o) {  // full screen over everything, the same in both themes
    o = plain(lv_layer_top());
    lv_obj_set_size(o, kW, kH);
    fill(o, lv_color_hex(0x16181F));
    lv_obj_add_flag(o, LV_OBJ_FLAG_CLICKABLE);  // swallow taps while it shows
    lv_obj_t* t = label(o, &lv_font_montserrat_20, lv_color_hex(0xF4F5F8), "Updating the screen's software");
    lv_obj_align(t, LV_ALIGN_TOP_MID, 0, 70);
    num = label(o, &lv_font_montserrat_48, lv_color_hex(0xF4F5F8), "");
    lv_obj_align(num, LV_ALIGN_TOP_MID, 0, 112);
    bar = lv_bar_create(o);
    lv_obj_set_size(bar, 320, 10);
    lv_obj_align(bar, LV_ALIGN_TOP_MID, 0, 186);
    lv_bar_set_range(bar, 0, 100);
    lv_obj_set_style_bg_color(bar, lv_color_hex(0x262A34), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_bg_color(bar, lv_color_hex(0xFF9A4D), LV_PART_INDICATOR);
    sub = label(o, &lv_font_montserrat_14, lv_color_hex(0xA3A9B8), "");
    lv_obj_set_width(sub, 400);
    lv_obj_set_style_text_align(sub, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_long_mode(sub, LV_LABEL_LONG_WRAP);
    lv_obj_align(sub, LV_ALIGN_TOP_MID, 0, 214);
  }
  lv_obj_remove_flag(o, LV_OBJ_FLAG_HIDDEN);
  lv_label_set_text_fmt(num, "%d %%", pct > 100 ? 100 : pct);
  lv_bar_set_value(bar, pct > 100 ? 100 : pct, LV_ANIM_OFF);
  lv_label_set_text(sub, line ? line : "");
  S.lastTouch = S.now;  // no screensaver timeout during the update
}

void toast(const char* text) {
  static lv_obj_t* t = nullptr;
  static lv_timer_t* timer = nullptr;
  if (!t) {
    t = plain(lv_layer_top());
    lv_obj_set_pos(t, kBodyX, kTop + 2);
    lv_obj_set_size(t, kBodyW, LV_SIZE_CONTENT);
    lv_obj_set_style_radius(t, 12, 0);
    lv_obj_set_style_pad_hor(t, 12, 0);
    lv_obj_set_style_pad_ver(t, 8, 0);
    lv_obj_t* l = label(t, &lv_font_montserrat_14, lv_color_white(), "");
    lv_obj_set_width(l, kBodyW - 24);
    lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
  }
  fill(t, P.pur);
  lv_obj_t* l = lv_obj_get_child(t, 0);
  lv_obj_set_style_text_color(l, P.onpur, 0);
  lv_label_set_text(l, text);
  lv_obj_remove_flag(t, LV_OBJ_FLAG_HIDDEN);
  if (timer) lv_timer_delete(timer);
  timer = lv_timer_create(
      [](lv_timer_t*) {
        lv_obj_add_flag(t, LV_OBJ_FLAG_HIDDEN);
        timer = nullptr;
      },
      2500, nullptr);
  lv_timer_set_repeat_count(timer, 1);
}

Power power() { return S.power; }
int scaleTopDown() { return S.st ? model::scaleFor(S.st->home.downBase).top : 0; }
int scaleTopUp() { return S.st ? model::scaleFor(S.st->home.upBase).top : 0; }

}  // namespace ui
