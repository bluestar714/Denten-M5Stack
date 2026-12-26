// 端末に依存しないロジック(日付・時刻表・ODPT の JSON 解析)。native でテストする。
#pragma once
#include <stdint.h>
#include <string>
#include <vector>

namespace core {

// ---- 日付 ----
struct Date {
  int y, m, d;
};
inline bool operator==(const Date& a, const Date& b) { return a.y == b.y && a.m == b.m && a.d == b.d; }
inline bool operator!=(const Date& a, const Date& b) { return !(a == b); }

int weekday(const Date& d);  // 0=日
Date addDays(Date d, int n);
std::string toIso(const Date& d);  // YYYY-MM-DD
bool isJapaneseHoliday(const Date& d);

// 終電は日付をまたぐので、4:00 までは前日のダイヤとして扱う。
constexpr int kDayStartHour = 4;
struct ServiceTime {
  Date date;
  int sec;  // date の 0:00 からの秒数(最大 28 時間未満)
};
ServiceTime toServiceTime(const Date& d, int hour, int min, int sec);

// extra は "MM-DD" の一覧(年末年始など土休日ダイヤで動く日)。
bool isHolidaySchedule(const Date& d, const std::vector<std::string>& extra);

// ODPT を使ってよいか(until は最終日 YYYY-MM-DD。形式不正なら使わない)。
bool odptAllowed(const std::string& token, const std::string& until, const Date& today);

// ---- 時刻表 ----
struct Departure {
  int16_t minute;  // 運行日 0:00 からの分
  uint8_t dest;    // Timetable::dests の添字
  char train[10];  // 列車番号(手入力の時刻表では空)
};
struct Timetable {
  std::vector<std::string> dests;
  std::vector<Departure> deps;
  int errors = 0;
  void add(int minute, const std::string& dest, const std::string& train);
  void sort();
};

// 手入力の時刻表テキスト。書式は README 参照。
Timetable parseTextTimetable(const std::string& text, bool holiday);

// ---- ODPT JSON(大きいので1要素ずつ読む) ----
class ByteReader {
 public:
  virtual ~ByteReader() {}
  int read();  // 終端・エラーは -1
  int peek();
  size_t readBytes(char* buf, size_t n);  // ArduinoJson 用

 protected:
  virtual int next() = 0;

 private:
  int peeked_ = -2;
};

struct TrainDelay {
  char train[10];
  int16_t sec;
};
struct LineInfo {
  std::string railway;
  bool abnormal;  // 遅延・運休など
  bool notice;    // 「お知らせ」(工事予告や混雑案内など。遅延とは限らない)
  std::string text;
};

// いずれも途中で切れた・壊れた応答なら false。
bool parseStationTimetable(ByteReader& in, Timetable& out);
bool parseTrains(ByteReader& in, std::vector<TrainDelay>& out);
bool parseTrainInfo(ByteReader& in, std::vector<LineInfo>& out);
std::string stationNameJa(const std::string& odptStationId);
std::string trainTypeJa(const std::string& odptTrainType);  // 普通・不明は空

// ---- 次の電車 ----
struct LineSource {
  const Timetable* timetable;
  const std::vector<TrainDelay>* delays;  // リアルタイム情報が無ければ nullptr
};
struct NextTrain {
  int line;
  int minute;    // 時刻表上の発車(分)
  int waitSec;   // 遅れを含めた残り秒
  int delaySec;  // -1 = 不明
  std::string dest;
};
std::vector<NextTrain> nextTrains(const std::vector<LineSource>& lines, int nowSec, size_t count);

// UTF-8 を n 文字ごとに区切る(長い運行情報のページ送り用)。
std::vector<std::string> paginate(const std::string& s, size_t chars);

}  // namespace core
