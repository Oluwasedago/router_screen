// Renders the real screen UI (firmware/app/ui.cpp) on a PC, without the board:
// LVGL draws into memory and each frame is written as raw RGB565 (480x320).
// Data comes from the demo scenes (firmware/app/demo.cpp), never live values.
// Built and run by build.py, which also turns the frames into PNGs.
//
// Usage: render <outdir> <scene>:<page>:<name>[:<frames>] ...
//   scene  happy | slow | nointernet | weak | down | reboot | dns | loss, with -dark for the dark theme
//   page   home | devices | diagnose | log | actions | guest | settings |
//          speed | router | screen | saver
//   frames >1 writes <name>_000.raw ... at 15 frames per second (for video)
#include <lvgl.h>

#include <cstdio>
#include <cstring>
#include <string>

#include "demo.h"
#include "ui.h"

namespace {

constexpr int kW = 480, kH = 320;
uint32_t g_ms = 1000;
uint16_t g_fb[kW * kH];
ui::State g_st;
int g_scene = 1;
double g_dn = 0, g_up = 0;

uint32_t tickCb() { return g_ms; }

void flush(lv_display_t* d, const lv_area_t* a, uint8_t* px) {
  const int w = lv_area_get_width(a);
  const uint16_t* src = reinterpret_cast<const uint16_t*>(px);
  for (int y = a->y1; y <= a->y2; ++y, src += w) memcpy(g_fb + y * kW + a->x1, src, w * 2);
  lv_display_flush_ready(d);
}

// Advance time in 20 ms steps, as the board's loop does.
void run(int ms) {
  for (int t = 0; t < ms; t += 20) {
    g_ms += 20;
    demo::fill(g_st, g_scene, g_ms, g_dn, g_up);
    g_st.home.downMbps += (g_dn - g_st.home.downMbps) * 0.15;  // same easing as main.cpp
    g_st.home.upMbps += (g_up - g_st.home.upMbps) * 0.15;
    ui::tick(g_ms);
    ui::refresh();
    lv_timer_handler();
  }
}

bool save(const std::string& path) {
  lv_obj_invalidate(lv_screen_active());
  lv_refr_now(nullptr);
  FILE* f = fopen(path.c_str(), "wb");
  if (!f) return false;
  fwrite(g_fb, 2, kW * kH, f);
  fclose(f);
  return true;
}

}  // namespace

int main(int argc, char** argv) {
  if (argc < 3) {
    fprintf(stderr, "usage: render <outdir> <scene>:<page>:<name>[:<frames>] ...\n");
    return 2;
  }
  const std::string out = argv[1];
  lv_init();
  lv_tick_set_cb(tickCb);
  lv_display_t* d = lv_display_create(kW, kH);
  static uint16_t buf[kW * 40];
  lv_display_set_buffers(d, buf, nullptr, sizeof buf, LV_DISPLAY_RENDER_MODE_PARTIAL);
  lv_display_set_flush_cb(d, flush);

  // Fixed afternoon clock so the day theme and saver look the same every run.
  strcpy(g_st.home.clock, "14:32");
  g_st.home.minuteOfDay = 14 * 60 + 32;
  g_st.dateText = "Saturday, 12 December";
  g_st.rebootPin = "0000";
  demo::fill(g_st, g_scene, g_ms, g_dn, g_up);
  ui::Callbacks cb;
  ui::begin(&g_st, cb);
  run(500);

  for (int i = 2; i < argc; ++i) {
    char scene[24] = "", page[24] = "", name[64] = "";
    int frames = 1;
    if (sscanf(argv[i], "%23[^:]:%23[^:]:%63[^:]:%d", scene, page, name, &frames) < 3) {
      fprintf(stderr, "bad item: %s\n", argv[i]);
      return 2;
    }
    // "<scene>-dark" draws the dark theme.
    const size_t sl = strlen(scene);
    const bool dark = sl > 5 && !strcmp(scene + sl - 5, "-dark");
    if (dark) scene[sl - 5] = 0;
    const int s = demo::sceneFor(scene);
    if (s < 1) {
      fprintf(stderr, "unknown scene: %s\n", scene);
      return 2;
    }
    if (s != g_scene || dark != g_st.dark) {
      g_scene = s;
      g_st.dark = dark;
      ui::rebuild();
    }
    if (!ui::showPage(page)) {
      fprintf(stderr, "unknown page: %s\n", page);
      return 2;
    }
    run(1500);  // rebuild, settle, let the bars ease in
    for (int f = 0; f < frames; ++f) {
      char fn[96];
      if (frames > 1) snprintf(fn, sizeof fn, "%s_%03d.raw", name, f);
      else snprintf(fn, sizeof fn, "%s.raw", name);
      if (!save(out + "/" + fn)) {
        fprintf(stderr, "cannot write %s\n", fn);
        return 1;
      }
      run(66);
    }
    printf("%s\n", name);
  }
  return 0;
}
