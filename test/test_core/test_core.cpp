#include <core.h>
#include <unity.h>

using namespace core;

void setUp() {}
void tearDown() {}

struct StrReader : ByteReader {
  std::string s;
  size_t i = 0;
  explicit StrReader(const std::string& v) : s(v) {}
  int next() override { return i < s.size() ? (unsigned char)s[i++] : -1; }
};

static int holidaysIn(int y) {
  int n = 0;
  for (Date d{y, 1, 1}; d.y == y; d = addDays(d, 1)) n += isJapaneseHoliday(d);
  return n;
}

void test_holidays() {
  TEST_ASSERT_EQUAL(4, weekday({2026, 12, 24}));
  TEST_ASSERT_TRUE(isJapaneseHoliday({2026, 5, 6}));    // 5/3(日)の振替
  TEST_ASSERT_TRUE(isJapaneseHoliday({2026, 9, 22}));   // 国民の休日
  TEST_ASSERT_TRUE(isJapaneseHoliday({2027, 3, 22}));   // 春分の日(日)の振替
  TEST_ASSERT_TRUE(isJapaneseHoliday({2027, 1, 11}));   // 成人の日
  TEST_ASSERT_FALSE(isJapaneseHoliday({2026, 12, 24}));
  TEST_ASSERT_FALSE(isJapaneseHoliday({2026, 5, 7}));
  TEST_ASSERT_EQUAL(18, holidaysIn(2026));
}

void test_schedule_kind() {
  std::vector<std::string> extra{"12-31"};
  TEST_ASSERT_TRUE(isHolidaySchedule({2026, 12, 31}, extra));
  TEST_ASSERT_FALSE(isHolidaySchedule({2026, 12, 31}, {}));
  TEST_ASSERT_TRUE(isHolidaySchedule({2026, 12, 26}, {}));
}

void test_service_day() {
  ServiceTime a = toServiceTime({2027, 1, 1}, 0, 30, 5);
  TEST_ASSERT_TRUE(a.date == (Date{2026, 12, 31}));
  TEST_ASSERT_EQUAL(24 * 3600 + 1805, a.sec);
  TEST_ASSERT_TRUE(toServiceTime({2027, 1, 1}, 4, 0, 0).date == (Date{2027, 1, 1}));
}

void test_odpt_period() {
  TEST_ASSERT_FALSE(odptAllowed("", "2027-03-12", {2027, 1, 1}));
  TEST_ASSERT_TRUE(odptAllowed("t", "2027-03-12", {2027, 3, 12}));
  TEST_ASSERT_FALSE(odptAllowed("t", "2027-03-12", {2027, 3, 13}));
  TEST_ASSERT_FALSE(odptAllowed("t", "2027/03/12", {2027, 1, 1}));
  TEST_ASSERT_FALSE(odptAllowed("t", "", {2027, 1, 1}));
}

void test_text_timetable() {
  const std::string t =
      "dest: 大船  # 既定\r\n[weekday]\r\n5: 30 02/蒲田\r\n0: 10\r\nxx\r\n6: 61 7a 05\r\n[holiday]\n5: 11\n";
  Timetable w = parseTextTimetable(t, false);
  TEST_ASSERT_EQUAL(4, w.deps.size());
  TEST_ASSERT_EQUAL(302, w.deps[0].minute);
  TEST_ASSERT_EQUAL_STRING("蒲田", w.dests[w.deps[0].dest].c_str());
  TEST_ASSERT_EQUAL_STRING("大船", w.dests[w.deps[1].dest].c_str());
  TEST_ASSERT_EQUAL(24 * 60 + 10, w.deps[3].minute);
  TEST_ASSERT_EQUAL(3, w.errors);
  TEST_ASSERT_EQUAL(1, parseTextTimetable(t, true).deps.size());
}

static const char* kTimetable =
    "[{\"@id\":\"x\",\"odpt:stationTimetableObject\": ["
    "{\"odpt:departureTime\":\"23:58\",\"odpt:trainNumber\":\"2301A\",\"odpt:trainType\":\"odpt.TrainType:JR-East.Rapid\",\"odpt:destinationStation\":[\"odpt.Station:JR-East.KeihinTohokuNegishi.Kamata\"]},"
    "{\"odpt:arrivalTime\":\"23:59\"},"
    "{\"odpt:departureTime\":\"00:12\",\"odpt:trainNumber\":\"2401A\",\"odpt:destinationStation\":[\"odpt.Station:X.Unknown\"]}"
    "],\"odpt:calendar\":\"odpt.Calendar:Weekday\"}]";

void test_station_timetable() {
  StrReader r(kTimetable);
  Timetable t;
  TEST_ASSERT_TRUE(parseStationTimetable(r, t));
  TEST_ASSERT_EQUAL(2, t.deps.size());
  TEST_ASSERT_EQUAL_STRING("快速・蒲田", t.dests[t.deps[0].dest].c_str());
  TEST_ASSERT_EQUAL_STRING("Unknown", t.dests[t.deps[1].dest].c_str());
  TEST_ASSERT_EQUAL(1452, t.deps[1].minute);
  // 途中で切断・空・HTML エラーは失敗扱い
  std::string s = kTimetable;
  for (size_t cut : {(size_t)80, (size_t)200, s.find("],\"odpt:calendar")}) {
    StrReader c(s.substr(0, cut));
    Timetable u;
    TEST_ASSERT_FALSE(parseStationTimetable(c, u));
  }
  StrReader e("[]"), h("<html>");
  Timetable u;
  TEST_ASSERT_FALSE(parseStationTimetable(e, u));
  TEST_ASSERT_FALSE(parseStationTimetable(h, u));
}

void test_trains_and_info() {
  StrReader r("[ {\"odpt:trainNumber\":\"2301A\",\"odpt:delay\":180,\"x\":{\"y\":[1]}} ,\n{\"odpt:trainNumber\":\"1B\"}]");
  std::vector<TrainDelay> d;
  TEST_ASSERT_TRUE(parseTrains(r, d));
  TEST_ASSERT_EQUAL(1, d.size());
  TEST_ASSERT_EQUAL(180, d[0].sec);
  StrReader empty("[]"), bad("{\"error\":1}"), cut("[{\"odpt:trainNumber\":\"1\"}");
  TEST_ASSERT_TRUE(parseTrains(empty, d));
  TEST_ASSERT_FALSE(parseTrains(bad, d));
  TEST_ASSERT_FALSE(parseTrains(cut, d));

  StrReader i(
      "[{\"odpt:railway\":\"A\",\"odpt:trainInformationText\":{\"ja\":\"平常運転\"}},"
      "{\"odpt:railway\":\"B\",\"odpt:trainInformationStatus\":{\"ja\":\"遅延\"},\"odpt:trainInformationText\":{\"ja\":\"人身事故\"}},"
      "{\"odpt:railway\":\"C\",\"odpt:trainInformationText\":\"運転見合わせ\"},"
      "{\"odpt:railway\":\"D\",\"odpt:trainInformationStatus\":{\"ja\":\"お知らせ\"},\"odpt:trainInformationText\":{\"ja\":\"工事\"}}]");
  std::vector<LineInfo> v;
  TEST_ASSERT_TRUE(parseTrainInfo(i, v));
  TEST_ASSERT_EQUAL(4, v.size());
  TEST_ASSERT_TRUE(v[3].notice && !v[3].abnormal);
  TEST_ASSERT_FALSE(v[0].abnormal || v[0].notice);
  TEST_ASSERT_TRUE(v[1].abnormal);
  TEST_ASSERT_EQUAL_STRING("遅延 人身事故", v[1].text.c_str());
  TEST_ASSERT_TRUE(v[2].abnormal);
}

void test_next_trains() {
  Timetable a, b;
  a.add(600, "A", "1");
  a.add(610, "A", "2");
  a.add(620, "A", "3");
  b.add(605, "B", "9");
  b.add(610, "A", "2");  // a と同じ列車
  std::vector<TrainDelay> d(1);
  strcpy(d[0].train, "1");
  d[0].sec = 420;  // 10:00 発が 10:07 に
  auto n = nextTrains({{&a, &d}, {&b, nullptr}}, 602 * 60, 3);
  TEST_ASSERT_EQUAL(3, n.size());
  TEST_ASSERT_EQUAL(605, n[0].minute);
  TEST_ASSERT_EQUAL(-1, n[0].delaySec);
  TEST_ASSERT_EQUAL(600, n[1].minute);
  TEST_ASSERT_EQUAL(300, n[1].waitSec);
  TEST_ASSERT_EQUAL(420, n[1].delaySec);
  TEST_ASSERT_EQUAL(610, n[2].minute);
  // リアルタイム情報なしなら時刻表どおり過ぎた扱い
  TEST_ASSERT_EQUAL(610, nextTrains({{&a, nullptr}}, 602 * 60, 3)[0].minute);
  TEST_ASSERT_EQUAL(4, nextTrains({{&a, &d}, {&b, nullptr}}, 602 * 60, 9).size());
}

void test_paginate() {
  auto p = paginate("あいう\nえ", 2);
  TEST_ASSERT_EQUAL(3, p.size());
  TEST_ASSERT_EQUAL_STRING("う ", p[1].c_str());
  TEST_ASSERT_EQUAL(0, paginate("", 5).size());
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_holidays);
  RUN_TEST(test_schedule_kind);
  RUN_TEST(test_service_day);
  RUN_TEST(test_odpt_period);
  RUN_TEST(test_text_timetable);
  RUN_TEST(test_station_timetable);
  RUN_TEST(test_trains_and_info);
  RUN_TEST(test_next_trains);
  RUN_TEST(test_paginate);
  return UNITY_END();
}
