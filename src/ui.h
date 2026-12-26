// 画面描画。実機と Mac のプレビュー(sim/)で共用する。
#pragma once
#include <M5GFX.h>

#include <string>
#include <vector>

namespace ui {

struct Row {
  uint32_t color;
  std::string time, line, dest;
  int waitMin;
  int delayMin;  // -1 = リアルタイム情報なし
};
enum class Status { Normal, Warning, Notice, Muted };

struct View {
  std::string clock, date;
  bool live = false;
  bool hasWeather = false;
  float temp = 0, tempMax = 0, tempMin = 0;
  int weatherCode = 0, rainPercent = 0;
  std::string status;
  Status statusKind = Status::Muted;
  std::vector<Row> rows;
  std::string message;  // rows が空のときに表示(\n で改行)
  std::vector<std::string> tabs;
  size_t selected = 0;
};

constexpr int kWidth = 320, kHeight = 240, kRows = 4, kStatusChars = 19;

const char* weatherText(int wmoCode);
// g は画面の y=oy から始まる帯。全画面分のメモリを確保せずに描くため。
void draw(lgfx::LovyanGFX& g, const View& v, int oy);
void drawInfo(lgfx::LovyanGFX& g, const std::vector<std::string>& lines, int oy);

}  // namespace ui
