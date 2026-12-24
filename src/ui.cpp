#include "ui.h"

#include <stdio.h>

namespace ui {
namespace {

constexpr uint32_t kBg = 0x10141Au, kPanel = 0x1C232Du, kText = 0xF2F5F8u, kSub = 0x9AA7B5u, kGood = 0x5FD38Du,
                   kWarn = 0xFFB454u, kAlert = 0xB3261Eu, kSun = 0xFFC83Du, kCloud = 0xC3CCD6u, kRain = 0x5AB0FFu;

const lgfx::IFont* const kSmall = &fonts::efontJA_12;
const lgfx::IFont* const kBody = &fonts::efontJA_16;
const lgfx::IFont* const kLarge = &fonts::efontJA_24_b;

void text(lgfx::LovyanGFX& g, const lgfx::IFont* f, uint32_t color, lgfx::textdatum_t datum, const std::string& s,
          int x, int y) {
  g.setFont(f);
  g.setTextColor(g.color888(color >> 16, color >> 8, color));
  g.setTextDatum(datum);
  g.drawString(s.c_str(), x, y);
}

uint32_t c(lgfx::LovyanGFX& g, uint32_t rgb) { return g.color888(rgb >> 16, rgb >> 8, rgb); }

void sun(lgfx::LovyanGFX& g, int x, int y, int r) {
  g.fillCircle(x, y, r, c(g, kSun));
  static const int8_t dir[8][2] = {{10, 0}, {7, 7}, {0, 10}, {-7, 7}, {-10, 0}, {-7, -7}, {0, -10}, {7, -7}};
  for (auto& d : dir)
    g.drawWideLine(x + d[0] * (r + 4) / 10, y + d[1] * (r + 4) / 10, x + d[0] * (r + 8) / 10, y + d[1] * (r + 8) / 10,
                   1, c(g, kSun));
}

void cloud(lgfx::LovyanGFX& g, int x, int y) {
  uint32_t col = c(g, kCloud);
  g.fillCircle(x - 9, y + 2, 8, col);
  g.fillCircle(x + 2, y - 3, 11, col);
  g.fillCircle(x + 13, y + 3, 7, col);
  g.fillRect(x - 9, y + 2, 22, 9, col);
}

void weatherIcon(lgfx::LovyanGFX& g, int code, int x, int y) {
  if (code <= 1) return sun(g, x, y, 11);
  if (code == 2) {
    sun(g, x + 8, y - 6, 8);
    return cloud(g, x - 2, y + 4);
  }
  if (code == 3) return cloud(g, x, y);
  if (code == 45 || code == 48) {
    for (int i = -1; i <= 1; i++) g.fillRoundRect(x - 16, y + i * 9 - 2, 32, 4, 2, c(g, kCloud));
    return;
  }
  cloud(g, x, y - 5);
  bool snow = (code >= 71 && code <= 77) || code == 85 || code == 86;
  for (int i = -1; i <= 1; i++) {
    if (snow)
      g.fillCircle(x + 2 + i * 10, y + 14, 2, c(g, kText));
    else
      g.drawWideLine(x + 3 + i * 10, y + 10, x + i * 10, y + 17, 1, c(g, code >= 95 ? kSun : kRain));
  }
}

}  // namespace

const char* weatherText(int w) {
  if (w <= 0) return "快晴";
  if (w == 1) return "晴れ";
  if (w == 2) return "晴れ時々曇り";
  if (w == 3) return "曇り";
  if (w <= 48) return "霧";
  if (w <= 57) return "霧雨";
  if (w <= 67) return "雨";
  if (w <= 77) return "雪";
  if (w <= 82) return "にわか雨";
  if (w <= 86) return "にわか雪";
  return "雷雨";
}

void draw(lgfx::LovyanGFX& g, const View& v, int oy) {
  using namespace lgfx;
  char b[48];
  g.fillScreen(c(g, kBg));

  // 上段: 時計・日付・データ種別
  text(g, kLarge, kText, middle_left, v.clock, 8, 15 - oy);
  text(g, kBody, kSub, middle_left, v.date, 80, 16 - oy);
  g.fillRoundRect(230, 6 - oy, 84, 19, 5, c(g, v.live ? kGood : kPanel));
  text(g, kSmall, v.live ? kBg : kSub, middle_center, v.live ? "リアルタイム" : "時刻表", 272, 16 - oy);

  // 天気
  g.fillRect(0, 30 - oy, kWidth, 56, c(g, kPanel));
  if (v.hasWeather) {
    weatherIcon(g, v.weatherCode, 32, 58 - oy);
    snprintf(b, sizeof b, "%.1f℃", v.temp);
    text(g, kLarge, kText, middle_left, b, 66, 58 - oy);
    text(g, kBody, kText, middle_left, weatherText(v.weatherCode), 160, 45 - oy);
    snprintf(b, sizeof b, "%.0f°/%.0f°", v.tempMax, v.tempMin);
    text(g, kBody, kSub, middle_left, b, 160, 70 - oy);
    snprintf(b, sizeof b, "降水%d%%", v.rainPercent);
    text(g, kBody, kRain, middle_right, b, 312, 70 - oy);
  } else {
    text(g, kBody, kSub, middle_center, "天気を取得中…", 160, 58 - oy);
  }

  // 運行情報
  if (v.statusKind == Status::Warning) g.fillRect(0, 87 - oy, kWidth, 22, c(g, kAlert));
  text(g, kBody, v.statusKind == Status::Normal ? kGood : v.statusKind == Status::Warning ? kText : kSub, middle_left,
       v.status, 8, 98 - oy);

  // 次の電車
  for (size_t i = 0; i < v.rows.size() && i < (size_t)kRows; i++) {
    const Row& r = v.rows[i];
    const int y = 110 + i * 26 - oy, mid = y + 13;
    g.fillRect(0, y + 3, 5, 21, c(g, r.color));
    text(g, kLarge, kText, middle_left, r.time, 10, mid);
    text(g, kSmall, kSub, top_left, r.line, 80, y - 1);
    text(g, kSmall, kText, top_left, r.dest.empty() ? "" : r.dest + "行", 80, y + 13);
    if (r.delayMin > 0) {
      snprintf(b, sizeof b, "+%d分", r.delayMin);
      text(g, kBody, kWarn, middle_right, b, 226, mid);
    } else if (r.delayMin == 0) {
      text(g, kSmall, kGood, middle_right, "定刻", 226, mid);
    }
    if (r.waitMin <= 0) {
      text(g, kBody, kWarn, middle_right, "まもなく", 312, mid);
    } else {
      text(g, kSmall, kSub, middle_left, "あと", 236, mid + 2);
      text(g, kSmall, kSub, middle_right, "分", 312, mid + 2);
      snprintf(b, sizeof b, "%d", r.waitMin);
      text(g, kLarge, kText, middle_right, b, 298, mid);
    }
  }
  if (v.rows.empty()) {
    int y = 150;
    for (size_t p = 0; p <= v.message.size();) {
      size_t e = v.message.find('\n', p);
      if (e == std::string::npos) e = v.message.size();
      text(g, kBody, kSub, middle_center, v.message.substr(p, e - p), 160, y - oy);
      y += 22;
      p = e + 1;
    }
  }

  // 下段: 物理ボタンの真上に並ぶ駅名
  for (size_t i = 0; i < v.tabs.size(); i++) {
    const int x = 12 + i * 100;
    if (i == v.selected) g.fillRoundRect(x, 217 - oy, 96, 21, 6, c(g, kText));
    text(g, kBody, i == v.selected ? kBg : kSub, middle_center, v.tabs[i], x + 48, 228 - oy);
  }
}

void drawInfo(lgfx::LovyanGFX& g, const std::vector<std::string>& lines, int oy) {
  g.fillScreen(c(g, kBg));
  int y = 6;
  for (auto& s : lines) {
    text(g, kSmall, kText, lgfx::top_left, s, 8, y - oy);
    y += 16;
  }
}

}  // namespace ui
