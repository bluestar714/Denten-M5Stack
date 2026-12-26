#include <ArduinoJson.h>
#include <HTTPClient.h>
#include <LittleFS.h>
#include <M5Unified.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <core.h>
#include <time.h>

#include "certs.h"
#include "ui.h"

using core::Date;
using core::Timetable;

namespace {

constexpr uint32_t kSec = 1000, kMin = 60 * kSec;
constexpr uint32_t kWeatherEvery = 10 * kMin, kWeatherStale = 120 * kMin;
constexpr uint32_t kDelayEvery = 60 * kSec, kDelayStale = 3 * kMin;
constexpr uint32_t kInfoEvery = 2 * kMin, kInfoStale = 6 * kMin;
constexpr uint32_t kRetry = kMin, kAuthRetry = 10 * kMin;
const char* const kOdptBase = "https://api-challenge.odpt.org/api/v4/";

// ---- 設定(起動後は読み取り専用) ----
struct Line {
  std::string name, file, railway, station, direction;
  uint32_t color = 0;

  // 以下は gLock で保護
  Timetable local, api;
  std::string localKey, apiKey;  // どの運行日・ダイヤ種別のデータか
  std::vector<core::TrainDelay> delays;
  bool hasDelays = false;
  uint32_t delaysAt = 0;

  // 以下は通信タスク専用
  uint32_t nextTimetable = 0, nextDelays = 0;
};
struct Station {
  std::string name;
  std::vector<Line> lines;
};
struct Config {
  std::string ssid, password, token, until, calWeekday, calHoliday;
  float lat = 0, lon = 0;
  std::vector<std::string> holidays;
  std::vector<Station> stations;
} cfg;
std::string gFatal;

// ---- UI と通信タスクの共有状態(gLock で保護) ----
SemaphoreHandle_t gLock;
struct Lock {
  Lock() { xSemaphoreTake(gLock, portMAX_DELAY); }
  ~Lock() { xSemaphoreGive(gLock); }
};
struct Weather {
  bool ok = false;
  uint32_t at = 0;
  float temp = 0, tmax = 0, tmin = 0;
  int code = 0, rain = 0;
} gWeather;
std::vector<core::LineInfo> gInfo;
bool gHasInfo = false;
uint32_t gInfoAt = 0;
std::string gLastError = "なし";
volatile size_t gSelected = 0;

bool due(uint32_t at) { return (int32_t)(millis() - at) >= 0; }
bool fresh(uint32_t at, uint32_t maxAge) { return millis() - at < maxAge; }

struct Now {
  Date date;
  int hour, min, sec;
  core::ServiceTime service;
  bool holiday;
  std::string key;
};
bool getNow(Now& n) {
  time_t t = time(nullptr);
  if (t < 1700000000) return false;  // NTP 未同期
  struct tm tm;
  localtime_r(&t, &tm);
  n.date = Date{tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday};
  n.hour = tm.tm_hour, n.min = tm.tm_min, n.sec = tm.tm_sec;
  n.service = core::toServiceTime(n.date, n.hour, n.min, n.sec);
  n.holiday = core::isHolidaySchedule(n.service.date, cfg.holidays);
  n.key = core::toIso(n.service.date) + (n.holiday ? "H" : "W");
  return true;
}

// ---- 設定の読み込み ----
bool readJson(const char* path, JsonDocument& doc) {
  File f = LittleFS.open(path);
  if (!f) {
    gFatal = std::string(path) + " がありません\nuploadfs を実行してください";
    return false;
  }
  DeserializationError e = deserializeJson(doc, f);
  if (e) gFatal = std::string(path) + " の書式エラー\n" + e.c_str();
  return !e;
}

bool loadConfig() {
  if (!LittleFS.begin(false)) {
    gFatal = "設定が書き込まれていません\nuploadfs を実行してください";
    return false;
  }
  JsonDocument c, s;
  if (!readJson("/config.json", c) || !readJson("/stations.json", s)) return false;
  cfg.ssid = c["wifi"]["ssid"] | "";
  cfg.password = c["wifi"]["password"] | "";
  cfg.lat = c["weather"]["latitude"] | 0.0f;
  cfg.lon = c["weather"]["longitude"] | 0.0f;
  cfg.token = c["odpt"]["token"] | "";
  cfg.until = c["odpt"]["until"] | "";
  cfg.calWeekday = s["calendars"]["weekday"] | "";
  cfg.calHoliday = s["calendars"]["holiday"] | "";
  for (JsonVariant h : s["holidayScheduleDates"].as<JsonArray>()) cfg.holidays.push_back(h | "");
  for (JsonObject st : s["stations"].as<JsonArray>()) {
    Station station;
    station.name = st["name"] | "";
    for (JsonObject l : st["lines"].as<JsonArray>()) {
      Line line;
      line.name = l["name"] | "";
      line.file = l["timetable"] | "";
      line.railway = l["railway"] | "";
      line.station = l["station"] | "";
      line.direction = l["direction"] | "";
      const char* color = l["color"] | "#808080";
      line.color = strtoul(color + (*color == '#'), nullptr, 16);
      station.lines.push_back(line);
    }
    cfg.stations.push_back(station);
  }
  if (cfg.stations.empty()) gFatal = "stations.json に駅がありません";
  if (cfg.ssid.empty()) gFatal = "config.json に Wi-Fi を\n設定してください";
  return gFatal.empty();
}

// ---- 通信 ----
class HttpReader : public core::ByteReader {
 public:
  HttpReader(WiFiClient& c, int length) : c_(c), left_(length), start_(millis()) {}

 protected:
  int next() override {
    if (pos_ < n_) return buf_[pos_++];
    while (left_ != 0 && millis() - start_ < 30 * kSec) {
      int a = c_.available();
      if (a > 0) {
        int want = std::min(a, (int)sizeof buf_);
        if (left_ > 0) want = std::min(want, left_);
        int got = c_.read(buf_, want);
        if (got <= 0) return -1;
        if (left_ > 0) left_ -= got;
        n_ = got;
        pos_ = 1;
        return buf_[0];
      }
      if (!c_.connected()) return -1;
      delay(5);
    }
    return -1;
  }

 private:
  WiFiClient& c_;
  int left_;  // 残りバイト数。-1 = 不明
  uint32_t start_;
  uint8_t buf_[512];
  int pos_ = 0, n_ = 0;
};

// what はエラー表示用。URL にはトークンが含まれるのでログに出さないこと。
template <typename F>
int httpGet(const char* what, const std::string& url, F parse) {
  WiFiClientSecure client;
  client.setCACert(kRootCerts);
  HTTPClient http;
  http.useHTTP10(true);  // chunked を避け、ストリームを直接解析する
  http.setConnectTimeout(10 * kSec);
  http.setTimeout(10 * kSec);
  int code = http.begin(client, url.c_str()) ? http.GET() : -1;
  bool ok = false;
  if (code == 200) {
    HttpReader in(client, http.getSize());
    ok = parse(in);
  }
  http.end();
  if (ok) {
    Serial.printf("%s 取得成功 最小heap=%u\n", what, (unsigned)ESP.getMinFreeHeap());
    return 200;
  }
  Now n;
  char b[96];
  bool t = getNow(n);
  snprintf(b, sizeof b, "%02d:%02d %s %s(%d)", t ? n.hour : 0, t ? n.min : 0, what,
           code == 200 ? "データ不正" : "取得失敗", code);
  Serial.println(b);
  Lock lock;
  gLastError = b;
  return code == 200 ? -100 : code;
}

bool fetchWeather() {
  char url[320];
  snprintf(url, sizeof url,
           "https://api.open-meteo.com/v1/forecast?latitude=%.3f&longitude=%.3f"
           "&current=temperature_2m,weather_code"
           "&daily=temperature_2m_max,temperature_2m_min,precipitation_probability_max"
           "&timezone=Asia%%2FTokyo&forecast_days=1",
           cfg.lat, cfg.lon);
  return httpGet("天気", url, [](core::ByteReader& in) {
           JsonDocument d;
           if (deserializeJson(d, in) || !d["current"]["temperature_2m"].is<float>()) return false;
           Lock lock;
           gWeather.temp = d["current"]["temperature_2m"];
           gWeather.code = d["current"]["weather_code"];
           gWeather.tmax = d["daily"]["temperature_2m_max"][0];
           gWeather.tmin = d["daily"]["temperature_2m_min"][0];
           gWeather.rain = d["daily"]["precipitation_probability_max"][0];
           gWeather.ok = true;
           gWeather.at = millis();
           return true;
         }) == 200;
}

std::string odptUrl(const char* type, const std::string& query) {
  return std::string(kOdptBase) + type + "?" + query + "&acl:consumerKey=" + cfg.token;
}
bool rejected(int code) { return code == 401 || code == 403; }

// 利用期間外になったら ODPT のデータを端末から消す。
void clearOdpt() {
  Lock lock;
  for (auto& s : cfg.stations)
    for (auto& l : s.lines) {
      l.api = Timetable();
      l.apiKey.clear();
      l.delays.clear();
      l.hasDelays = false;
    }
  gInfo.clear();
  gHasInfo = false;
}

void updateOdpt(const Now& n, uint32_t& nextInfo, uint32_t& blockedUntil) {
  if (!due(blockedUntil)) return;
  auto check = [&](int code) {
    if (rejected(code)) blockedUntil = millis() + kAuthRetry;  // 未承認・失効の間は間隔を空ける
    return !rejected(code);
  };
  const size_t selected = gSelected;
  for (Line& l : cfg.stations[selected].lines) {
    if (l.railway.empty()) continue;
    // apiKey を書くのはこのタスクだけなので、読むだけならロック不要
    if (l.apiKey != n.key && due(l.nextTimetable)) {
      Timetable tt;
      int code = httpGet("時刻表", odptUrl("odpt:StationTimetable",
                                           "odpt:station=" + l.station + "&odpt:railDirection=" + l.direction +
                                               "&odpt:calendar=" + (n.holiday ? cfg.calHoliday : cfg.calWeekday)),
                         [&](core::ByteReader& in) { return core::parseStationTimetable(in, tt); });
      l.nextTimetable = millis() + kRetry;
      if (code == 200) {
        Lock lock;
        std::swap(l.api, tt);
        l.apiKey = n.key;
      }
      if (!check(code)) return;
    }
    if (l.apiKey == n.key && due(l.nextDelays)) {
      std::vector<core::TrainDelay> d;
      int code = httpGet("列車位置", odptUrl("odpt:Train", "odpt:railway=" + l.railway),
                         [&](core::ByteReader& in) { return core::parseTrains(in, d); });
      l.nextDelays = millis() + kDelayEvery;
      if (code == 200) {
        Lock lock;
        l.delays.swap(d);
        l.hasDelays = true;
        l.delaysAt = millis();
      }
      if (!check(code)) return;
    }
    if (gSelected != selected) return;  // 駅が切り替わったら新しい駅を優先
  }
  if (due(nextInfo)) {
    std::vector<core::LineInfo> v;
    int code = httpGet("運行情報", odptUrl("odpt:TrainInformation", "odpt:operator=odpt.Operator:jre-is"),
                       [&](core::ByteReader& in) { return core::parseTrainInfo(in, v); });
    nextInfo = millis() + (code == 200 ? kInfoEvery : kRetry);
    if (code == 200) {
      Lock lock;
      gInfo.swap(v);
      gHasInfo = true;
      gInfoAt = millis();
    }
    check(code);
  }
}

void networkTask(void*) {
  uint32_t nextWeather = millis(), nextInfo = millis(), blockedUntil = millis(), nextWifi = millis() + 30 * kSec;
  bool hadOdpt = false;
  for (;; delay(200)) {
    Now n;
    const bool synced = getNow(n);
    // 期限切れの消去は Wi-Fi が切れていても行う
    const bool allowed = synced && core::odptAllowed(cfg.token, cfg.until, n.date);
    if (synced && !allowed && hadOdpt) {
      clearOdpt();
      hadOdpt = false;
    }
    if (WiFi.status() != WL_CONNECTED) {
      if (due(nextWifi)) {
        WiFi.disconnect();
        WiFi.begin(cfg.ssid.c_str(), cfg.password.c_str());
        nextWifi = millis() + 30 * kSec;
      }
      continue;
    }
    nextWifi = millis() + 30 * kSec;
    if (!synced) continue;  // 証明書の検証にも正しい時刻が必要
    if (due(nextWeather)) nextWeather = millis() + (fetchWeather() ? kWeatherEvery : kRetry);
    if (allowed) {
      hadOdpt = true;
      updateOdpt(n, nextInfo, blockedUntil);
    }
  }
}

// ---- 表示 ----
void loadLocalTimetables(const Now& n, Station& s) {
  for (Line& l : s.lines) {
    if (l.localKey == n.key) continue;
    l.localKey = n.key;
    l.local = Timetable();
    if (l.file.empty()) continue;
    File f = LittleFS.open(l.file.c_str());
    if (f) l.local = core::parseTextTimetable(f.readString().c_str(), n.holiday);
  }
}

void setStatus(ui::View& v, const Station& s, bool anyMissing) {
  std::string warnings, notices;
  size_t known = 0;
  if (gHasInfo && fresh(gInfoAt, kInfoStale))
    for (const Line& l : s.lines)
      for (const core::LineInfo& i : gInfo)
        if (i.railway == l.railway) {
          known++;
          std::string* to = i.abnormal ? &warnings : i.notice ? &notices : nullptr;
          if (to) *to += (to->empty() ? "" : " / ") + l.name + " " + i.text;
          break;
        }
  if (!warnings.empty() || !notices.empty()) {
    auto pages = core::paginate(warnings.empty() ? notices : warnings, ui::kStatusChars);
    v.status = pages[millis() / (4 * kSec) % pages.size()];
    v.statusKind = warnings.empty() ? ui::Status::Notice : ui::Status::Warning;
  } else if (anyMissing) {
    v.status = "時刻表が未登録の路線があります";
  } else if (known == s.lines.size()) {
    v.status = "平常運転";
    v.statusKind = ui::Status::Normal;
  } else {
    v.status = v.live ? "運行情報を取得できない路線あり" : "時刻表のみ(遅延情報なし)";
  }
}

ui::View buildView() {
  static const char* const kDays[] = {"日", "月", "火", "水", "木", "金", "土"};
  ui::View v;
  char b[64];
  for (auto& s : cfg.stations) v.tabs.push_back(s.name);
  v.selected = gSelected;
  Now n;
  if (!getNow(n)) {
    v.clock = "--:--";
    v.message = WiFi.status() == WL_CONNECTED ? "時刻を取得中…" : "Wi-Fi に接続中…";
    return v;
  }
  snprintf(b, sizeof b, "%02d:%02d", n.hour, n.min);
  v.clock = b;
  snprintf(b, sizeof b, "%d/%d(%s)%s", n.date.m, n.date.d, kDays[core::weekday(n.date)],
           n.holiday ? " 土休日" : " 平日");
  v.date = b;

  Lock lock;
  v.hasWeather = gWeather.ok && fresh(gWeather.at, kWeatherStale);
  v.temp = gWeather.temp, v.tempMax = gWeather.tmax, v.tempMin = gWeather.tmin;
  v.weatherCode = gWeather.code, v.rainPercent = gWeather.rain;

  Station& s = cfg.stations[gSelected];
  loadLocalTimetables(n, s);
  const bool allowed = core::odptAllowed(cfg.token, cfg.until, n.date);
  std::vector<core::LineSource> src;
  // timetable が空の路線は、手入力では別の路線のファイルにまとめてある(上野東京ライン)
  size_t expected = 0, missing = 0;
  for (Line& l : s.lines) {
    const bool api = allowed && l.apiKey == n.key;
    const bool live = api && l.hasDelays && fresh(l.delaysAt, kDelayStale);
    v.live |= live;
    src.push_back(core::LineSource{api ? &l.api : &l.local, live ? &l.delays : nullptr});
    if (api || !l.file.empty()) {
      expected++;
      missing += src.back().timetable->deps.empty();
    }
  }
  for (const core::NextTrain& t : core::nextTrains(src, n.service.sec, ui::kRows)) {
    const Line& l = s.lines[t.line];
    snprintf(b, sizeof b, "%02d:%02d", t.minute / 60 % 24, t.minute % 60);
    v.rows.push_back(ui::Row{l.color, b, l.name, t.dest, t.waitSec / 60, t.delaySec < 0 ? -1 : t.delaySec / 60});
  }
  if (missing == expected)
    v.message = "時刻表が未登録です\ndata/tt/ のファイルに入力してください";
  else
    v.message = "本日の電車は終了しました";
  setStatus(v, s, missing > 0 && missing < expected);
  return v;
}

std::vector<std::string> infoLines() {
  std::vector<std::string> out;
  Now n;
  const bool synced = getNow(n);
  out.push_back("でんてん (Denten)");
  out.push_back(std::string("IP: ") + WiFi.localIP().toString().c_str() + "  RSSI: " + std::to_string(WiFi.RSSI()));
  const char* mode = cfg.token.empty()                                            ? "未設定(時刻表で表示)"
                     : synced && core::odptAllowed(cfg.token, cfg.until, n.date) ? "利用期間内"
                                                                                  : "期間外(時刻表で表示)";
  out.push_back(std::string("ODPT: ") + mode + " 〜" + cfg.until);
  out.push_back("空きメモリ: " + std::to_string(ESP.getFreeHeap()) + " / 最小 " + std::to_string(ESP.getMinFreeHeap()));
  Lock lock;
  out.push_back("直近のエラー: " + gLastError);
  for (auto& s : cfg.stations)
    for (auto& l : s.lines)
      if (l.local.errors) out.push_back("書式エラー" + std::to_string(l.local.errors) + "件: " + l.file);
  out.push_back("");
  out.push_back("天気: Open-Meteo.com (CC BY 4.0)");
  out.push_back("鉄道: 公共交通オープンデータセンター");
  out.push_back("公共交通事業者により提供されたデータを元に");
  out.push_back("していますが、正確性・完全性は保証されません。");
  out.push_back("表示内容を事業者へ問い合わせないでください。");
  return out;
}

M5Canvas gBand(&M5.Display);
constexpr int kBandHeight = 60;

template <typename F>
void render(F draw) {
  for (int y = 0; y < ui::kHeight; y += kBandHeight) {
    draw(y);
    gBand.pushSprite(0, y);
  }
}

}  // namespace

void setup() {
  Serial.begin(115200);
  M5.begin(M5.config());
  // 横向きになる回転番号は機種やライブラリの版で異なるため、寸法で判断する
  if (M5.Display.width() < M5.Display.height()) M5.Display.setRotation(M5.Display.getRotation() ^ 1);
  Serial.printf("board=%d display=%dx%d rotation=%d\n", (int)M5.getBoard(), (int)M5.Display.width(),
                (int)M5.Display.height(), (int)M5.Display.getRotation());
  M5.Display.setBrightness(80);
  gBand.setColorDepth(16);
  gBand.createSprite(ui::kWidth, kBandHeight);
  gLock = xSemaphoreCreateMutex();
  if (!loadConfig()) return;
  configTzTime("JST-9", "ntp.nict.jp", "pool.ntp.org");
  WiFi.mode(WIFI_STA);
  WiFi.begin(cfg.ssid.c_str(), cfg.password.c_str());
  Serial.printf("heap=%u\n", (unsigned)ESP.getFreeHeap());
  xTaskCreatePinnedToCore(networkTask, "net", 16 * 1024, nullptr, 1, nullptr, 0);
}

void loop() {
  static uint32_t nextDraw = 0;
  static bool info = false;
  M5.update();
  bool changed = false;
  m5::Button_Class* const buttons[] = {&M5.BtnA, &M5.BtnB, &M5.BtnC};
  for (size_t i = 0; i < 3; i++) {
    if (buttons[i]->wasHold()) {
      info = !info;
      changed = true;
    } else if (buttons[i]->wasClicked()) {
      if (!info && i < cfg.stations.size()) gSelected = i;
      info = false;
      changed = true;
    }
  }
  if (changed || due(nextDraw)) {
    nextDraw = millis() + kSec;
    if (!gFatal.empty()) {
      ui::View v;
      v.message = gFatal;
      render([&](int y) { ui::draw(gBand, v, y); });
    } else if (info) {
      auto lines = infoLines();
      render([&](int y) { ui::drawInfo(gBand, lines, y); });
    } else {
      ui::View v = buildView();
      render([&](int y) { ui::draw(gBand, v, y); });
    }
  }
  delay(10);
}
