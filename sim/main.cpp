// 画面を PNG に書き出すプレビュー。表示内容はすべて架空のサンプル。
#define SDL_MAIN_HANDLED
#include <stdio.h>
#include <stdlib.h>

#include "../src/ui.h"

static void save(const std::string& path, void (*fn)(lgfx::LovyanGFX&, int)) {
  // 実機と同じく帯ごとに描いて合成し、継ぎ目の不具合も見えるようにする
  M5Canvas full, band;
  full.setColorDepth(16);
  band.setColorDepth(16);
  full.createSprite(ui::kWidth, ui::kHeight);
  band.createSprite(ui::kWidth, 60);
  for (int y = 0; y < ui::kHeight; y += 60) {
    fn(band, y);
    band.pushSprite(&full, 0, y);
  }
  size_t len = 0;
  void* png = full.createPng(&len, 0, 0, ui::kWidth, ui::kHeight);
  FILE* f = fopen(path.c_str(), "wb");
  if (!f || !png) {
    fprintf(stderr, "cannot write %s\n", path.c_str());
    exit(1);
  }
  fwrite(png, 1, len, f);
  fclose(f);
  free(png);
}

static ui::View base() {
  ui::View v;
  v.clock = "16:20";
  v.date = "12/24(木) 土休日";
  v.hasWeather = true;
  v.temp = 13.9;
  v.tempMax = 16.2;
  v.tempMin = 4.7;
  v.weatherCode = 2;
  v.rainPercent = 100;
  v.tabs = {"東京", "上野", "新宿"};
  return v;
}

int main(int argc, char** argv) {
  std::string dir = argc > 1 ? argv[1] : ".";
  save(dir + "/timetable.png", [](lgfx::LovyanGFX& g, int oy) {
    ui::View v = base();
    v.status = "時刻表のみ(遅延情報なし)";
    v.rows = {{0x00B2E5, "16:21", "京浜東北線", "大船", 0, -1},
              {0x00B2E5, "16:27", "京浜東北線", "蒲田", 6, -1},
              {0x00B2E5, "16:33", "京浜東北線", "大船", 12, -1},
              {0x00B2E5, "16:39", "京浜東北線", "磯子", 18, -1}};
    ui::draw(g, v, oy);
  });
  save(dir + "/live.png", [](lgfx::LovyanGFX& g, int oy) {
    ui::View v = base();
    v.live = true;
    v.weatherCode = 63;
    v.temp = -10.5;
    v.selected = 2;
    v.status = "埼京線 遅延 車両点検の影響で一部列車に";
    v.statusKind = ui::Status::Warning;
    v.rows = {{0x00B2E5, "16:18", "京浜東北線", "大船", 1, 3},
              {0x00AC9A, "16:25", "埼京線", "羽沢横浜国大", 5, 0},
              {0xF68B1E, "16:26", "上野東京(宇都宮)", "小田原", 118, 12},
              {0xE21F26, "16:31", "湘南新宿ライン", "逗子", 11, -1}};
    ui::draw(g, v, oy);
  });
  save(dir + "/empty.png", [](lgfx::LovyanGFX& g, int oy) {
    ui::View v = base();
    v.hasWeather = false;
    v.selected = 1;
    v.message = "時刻表が未登録です\ndata/tt/ のファイルに入力してください";
    ui::draw(g, v, oy);
  });
  return 0;
}
