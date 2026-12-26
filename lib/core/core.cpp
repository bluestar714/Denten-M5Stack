#include "core.h"

#include <ArduinoJson.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <algorithm>

namespace core {

// ---- 日付 ----
static bool leap(int y) { return (y % 4 == 0 && y % 100 != 0) || y % 400 == 0; }
static int daysIn(int y, int m) {
  static const int d[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
  return m == 2 && leap(y) ? 29 : d[m - 1];
}

int weekday(const Date& d) {
  static const int t[] = {0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4};
  int y = d.m < 3 ? d.y - 1 : d.y;
  return (y + y / 4 - y / 100 + y / 400 + t[d.m - 1] + d.d) % 7;
}

Date addDays(Date d, int n) {
  for (; n > 0; n--) {
    if (++d.d > daysIn(d.y, d.m)) {
      d.d = 1;
      if (++d.m > 12) d.m = 1, d.y++;
    }
  }
  for (; n < 0; n++) {
    if (--d.d < 1) {
      if (--d.m < 1) d.m = 12, d.y--;
      d.d = daysIn(d.y, d.m);
    }
  }
  return d;
}

std::string toIso(const Date& d) {
  char b[40];
  snprintf(b, sizeof b, "%04d-%02d-%02d", d.y, d.m, d.d);
  return b;
}

// 振替休日・国民の休日を除いた祝日(2022年以降の祝日法)
static bool baseHoliday(const Date& d) {
  const bool monday = weekday(d) == 1;
  const int nth = (d.d - 1) / 7 + 1;
  const int k = d.y - 1980;
  switch (d.m) {
    case 1: return d.d == 1 || (monday && nth == 2);
    case 2: return d.d == 11 || d.d == 23;
    case 3: return d.d == (int)(20.8431 + 0.242194 * k) - k / 4;
    case 4: return d.d == 29;
    case 5: return d.d >= 3 && d.d <= 5;
    case 7: return monday && nth == 3;
    case 8: return d.d == 11;
    case 9: return (monday && nth == 3) || d.d == (int)(23.2488 + 0.242194 * k) - k / 4;
    case 10: return monday && nth == 2;
    case 11: return d.d == 3 || d.d == 23;
  }
  return false;
}

bool isJapaneseHoliday(const Date& d) {
  if (baseHoliday(d)) return true;
  // 振替休日: 直前まで続く祝日の中に日曜がある
  for (Date p = addDays(d, -1); baseHoliday(p); p = addDays(p, -1))
    if (weekday(p) == 0) return true;
  // 国民の休日: 前後を祝日に挟まれた日
  return weekday(d) != 0 && baseHoliday(addDays(d, -1)) && baseHoliday(addDays(d, 1));
}

ServiceTime toServiceTime(const Date& d, int hour, int min, int sec) {
  int s = hour * 3600 + min * 60 + sec;
  if (hour < kDayStartHour) return {addDays(d, -1), s + 86400};
  return {d, s};
}

bool isHolidaySchedule(const Date& d, const std::vector<std::string>& extra) {
  int w = weekday(d);
  if (w == 0 || w == 6 || isJapaneseHoliday(d)) return true;
  return std::find(extra.begin(), extra.end(), toIso(d).substr(5)) != extra.end();
}

bool odptAllowed(const std::string& token, const std::string& until, const Date& today) {
  if (token.empty() || until.size() != 10 || until[4] != '-' || until[7] != '-') return false;
  for (int i : {0, 1, 2, 3, 5, 6, 8, 9})
    if (until[i] < '0' || until[i] > '9') return false;
  return toIso(today) <= until;
}

// ---- 時刻表 ----
static void copyTrain(char (&dst)[10], const char* src) {
  strncpy(dst, src, sizeof dst - 1);
  dst[sizeof dst - 1] = 0;
}

void Timetable::add(int minute, const std::string& dest, const std::string& train) {
  size_t i = std::find(dests.begin(), dests.end(), dest) - dests.begin();
  if (i == dests.size()) {
    if (i >= 255) return;
    dests.push_back(dest);
  }
  Departure d;
  d.minute = minute;
  d.dest = i;
  copyTrain(d.train, train.c_str());
  deps.push_back(d);
}

void Timetable::sort() {
  std::stable_sort(deps.begin(), deps.end(),
                   [](const Departure& a, const Departure& b) { return a.minute < b.minute; });
}

static std::string trim(const std::string& s) {
  size_t a = s.find_first_not_of(" \t\r"), b = s.find_last_not_of(" \t\r");
  return a == std::string::npos ? "" : s.substr(a, b - a + 1);
}

static int smallNumber(const std::string& s) {  // 1〜2桁の数字以外は -1
  if (s.empty() || s.size() > 2) return -1;
  for (char c : s)
    if (c < '0' || c > '9') return -1;
  return atoi(s.c_str());
}

Timetable parseTextTimetable(const std::string& text, bool holiday) {
  Timetable tt;
  std::string dest;
  bool inSection = false;
  for (size_t pos = 0; pos < text.size();) {
    size_t eol = text.find('\n', pos);
    if (eol == std::string::npos) eol = text.size();
    std::string line = text.substr(pos, eol - pos);
    pos = eol + 1;
    line = trim(line.substr(0, line.find('#')));
    if (line.empty()) continue;
    if (line[0] == '[') {
      if (line != "[weekday]" && line != "[holiday]") tt.errors++;
      inSection = line == (holiday ? "[holiday]" : "[weekday]");
      continue;
    }
    size_t colon = line.find(':');
    if (colon == std::string::npos) {
      tt.errors++;
      continue;
    }
    std::string key = trim(line.substr(0, colon)), rest = line.substr(colon + 1);
    if (key == "dest") {  // 既定の行き先(全区分共通)
      dest = trim(rest);
      continue;
    }
    int hour = smallNumber(key);
    if (hour < 0 || hour > 27) {
      tt.errors++;
      continue;
    }
    if (hour < kDayStartHour) hour += 24;
    for (size_t p = 0; (p = rest.find_first_not_of(" \t", p)) != std::string::npos;) {
      size_t e = rest.find_first_of(" \t", p);
      if (e == std::string::npos) e = rest.size();
      std::string tok = rest.substr(p, e - p);
      p = e;
      size_t slash = tok.find('/');
      int min = smallNumber(tok.substr(0, slash));
      if (min < 0 || min > 59) {
        tt.errors++;
        continue;
      }
      if (inSection) tt.add(hour * 60 + min, slash == std::string::npos ? dest : tok.substr(slash + 1), "");
    }
  }
  tt.sort();
  return tt;
}

// ---- ODPT JSON ----
int ByteReader::read() {
  if (peeked_ != -2) {
    int c = peeked_;
    if (c != -1) peeked_ = -2;  // 終端は保持する
    return c;
  }
  return next();
}
int ByteReader::peek() {
  if (peeked_ == -2) peeked_ = next();
  return peeked_;
}
size_t ByteReader::readBytes(char* buf, size_t n) {
  size_t i = 0;
  for (int c; i < n && (c = read()) >= 0;) buf[i++] = (char)c;
  return i;
}

static int peekToken(ByteReader& in) {
  while (in.peek() == ' ' || in.peek() == '\n' || in.peek() == '\r' || in.peek() == '\t') in.read();
  return in.peek();
}
static bool expect(ByteReader& in, char c) {
  if (peekToken(in) != c) return false;
  in.read();
  return true;
}

// 配列の要素を1つずつ filter 付きで解析して fn に渡す。
template <typename F>
static bool eachObject(ByteReader& in, const JsonDocument& filter, F fn) {
  if (!expect(in, '[')) return false;
  if (peekToken(in) == ']') return in.read(), true;
  for (;;) {
    if (peekToken(in) != '{') return false;
    JsonDocument doc;
    if (deserializeJson(doc, in, DeserializationOption::Filter(filter),
                        DeserializationOption::NestingLimit(12)))
      return false;
    fn(doc);
    int c = peekToken(in);
    in.read();
    if (c == ']') return true;
    if (c != ',') return false;
  }
}

// "key" を探して直後の ':' まで読み進める。key は引用符を両端にだけ含むこと。
static bool seekKey(ByteReader& in, const char* key) {
  size_t i = 0;
  for (int c; (c = in.read()) >= 0;) {
    i = c == key[i] ? i + 1 : (c == key[0] ? 1 : 0);
    if (!key[i]) return expect(in, ':');
  }
  return false;
}

static std::string firstString(JsonVariantConst v) {
  if (v.is<JsonArrayConst>()) v = v[0];
  return v | "";
}

bool parseStationTimetable(ByteReader& in, Timetable& out) {
  JsonDocument filter;
  filter["odpt:departureTime"] = true;
  filter["odpt:trainNumber"] = true;
  filter["odpt:destinationStation"] = true;
  filter["odpt:trainType"] = true;
  bool found = false;
  while (seekKey(in, "\"odpt:stationTimetableObject\"")) {
    found = true;
    bool ok = eachObject(in, filter, [&](JsonDocument& o) {
      int h, m;
      if (sscanf(o["odpt:departureTime"] | "", "%d:%d", &h, &m) != 2) return;  // 到着のみ
      if (h < kDayStartHour) h += 24;
      std::string type = trainTypeJa(o["odpt:trainType"] | "");
      out.add(h * 60 + m,
              (type.empty() ? "" : type + "・") + stationNameJa(firstString(o["odpt:destinationStation"])),
              o["odpt:trainNumber"] | "");
    });
    if (!ok) return false;
  }
  out.sort();
  return found && !out.deps.empty();
}

bool parseTrains(ByteReader& in, std::vector<TrainDelay>& out) {
  JsonDocument filter;
  filter["odpt:trainNumber"] = true;
  filter["odpt:delay"] = true;
  return eachObject(in, filter, [&](JsonDocument& o) {
    if (!o["odpt:delay"].is<int>()) return;
    TrainDelay t;
    copyTrain(t.train, o["odpt:trainNumber"] | "");
    t.sec = std::max(0, std::min(32000, o["odpt:delay"].as<int>()));
    if (t.train[0]) out.push_back(t);
  });
}

static std::string jaText(JsonVariantConst v) {
  if (v.is<const char*>()) return v.as<const char*>();
  return v["ja"] | "";
}

bool parseTrainInfo(ByteReader& in, std::vector<LineInfo>& out) {
  JsonDocument filter;
  filter["odpt:railway"] = true;
  filter["odpt:trainInformationStatus"] = true;
  filter["odpt:trainInformationText"] = true;
  return eachObject(in, filter, [&](JsonDocument& o) {
    LineInfo i;
    i.railway = o["odpt:railway"] | "";
    if (i.railway.empty()) return;
    std::string status = jaText(o["odpt:trainInformationStatus"]);
    std::string text = jaText(o["odpt:trainInformationText"]);
    // 平常時は status が省略されることがある
    const std::string& s = status.empty() ? text : status;
    i.notice = status == "お知らせ";
    i.abnormal = !i.notice && !s.empty() && s.find("平常") == std::string::npos;
    i.text = status.empty() || text.empty() ? status + text : status + " " + text;
    out.push_back(i);
  });
}

std::string trainTypeJa(const std::string& id) {
  static const char* const names[][2] = {
      {"Rapid", "快速"},
      {"CommuterRapid", "通勤快速"},
      {"SpecialRapid", "特別快速"},
      {"LimitedExpress", "特急"},
  };
  std::string last = id.substr(id.rfind('.') + 1);
  for (auto& n : names)
    if (last == n[0]) return n[1];
  return "";
}

std::string stationNameJa(const std::string& id) {
  static const char* const names[][2] = {
      {"Ofuna", "大船"},         {"Isogo", "磯子"},           {"Sakuragicho", "桜木町"},
      {"Kamata", "蒲田"},        {"Tsurumi", "鶴見"},         {"HigashiKanagawa", "東神奈川"},
      {"Yokohama", "横浜"},      {"Shinagawa", "品川"},       {"Tokyo", "東京"},
      {"Ueno", "上野"},          {"HigashiJujo", "東十条"},   {"Akabane", "赤羽"},
      {"MinamiUrawa", "南浦和"}, {"Omiya", "大宮"},           {"Shinjuku", "新宿"},
      {"Ikebukuro", "池袋"},     {"Osaki", "大崎"},           {"ShinKiba", "新木場"},
      {"Ebina", "海老名"},       {"HazawaYokohamaKokudai", "羽沢横浜国大"},
      {"Zushi", "逗子"},         {"Yokosuka", "横須賀"},      {"Kurihama", "久里浜"},
      {"Fujisawa", "藤沢"},      {"Hiratsuka", "平塚"},       {"Kozu", "国府津"},
      {"Odawara", "小田原"},     {"Atami", "熱海"},           {"Ito", "伊東"},
      {"Numazu", "沼津"},        {"Chigasaki", "茅ケ崎"},     {"Totsuka", "戸塚"},
  };
  std::string last = id.substr(id.rfind('.') + 1);  // 見つからなければ npos+1 = 0
  for (auto& n : names)
    if (last == n[0]) return n[1];
  return last;
}

// ---- 次の電車 ----
std::vector<NextTrain> nextTrains(const std::vector<LineSource>& lines, int nowSec, size_t count) {
  std::vector<NextTrain> out;
  std::vector<const char*> trains;  // out と同じ並び
  for (size_t li = 0; li < lines.size(); li++) {
    if (!lines[li].timetable) continue;
    for (const Departure& d : lines[li].timetable->deps) {
      int delay = -1;
      if (lines[li].delays && d.train[0])
        for (const TrainDelay& t : *lines[li].delays)
          if (!strcmp(t.train, d.train)) delay = t.sec;
      int wait = d.minute * 60 + std::max(0, delay) - nowSec;
      if (wait < 0) continue;
      // 直通列車が複数路線の時刻表に載っていたら1本にまとめる
      bool dup = false;
      for (size_t i = 0; i < out.size(); i++)
        dup |= d.train[0] && out[i].minute == d.minute && !strcmp(trains[i], d.train);
      if (dup) continue;
      size_t at = out.size();
      while (at > 0 && out[at - 1].waitSec > wait) at--;
      if (at >= count) continue;
      const Timetable& tt = *lines[li].timetable;
      out.insert(out.begin() + at, NextTrain{(int)li, d.minute, wait, delay, tt.dests[d.dest]});
      trains.insert(trains.begin() + at, d.train);
      if (out.size() > count) out.pop_back(), trains.pop_back();
    }
  }
  return out;
}

std::vector<std::string> paginate(const std::string& s, size_t chars) {
  std::vector<std::string> pages;
  size_t n = 0;
  for (size_t i = 0; i < s.size(); i++) {
    bool head = ((unsigned char)s[i] & 0xC0) != 0x80;
    if (head && n++ % chars == 0) pages.push_back("");
    if (!pages.empty()) pages.back() += s[i] == '\n' || s[i] == '\r' ? ' ' : s[i];
  }
  return pages;
}

}  // namespace core
