#!/usr/bin/env python3
"""トークン取得後に、stations.json の ID が ODPT の実データと合うか確認する。

使い方: python3 tools/check_odpt.py   (トークンは data/config.json から読む)
トークンは表示しない。
"""
import collections
import json
import pathlib
import sys
import urllib.error
import urllib.parse
import urllib.request

DATA = pathlib.Path(__file__).resolve().parent.parent / "data"
cfg = json.loads((DATA / "config.json").read_text())
st = json.loads((DATA / "stations.json").read_text())
token = cfg["odpt"]["token"]
if not token:
    sys.exit("data/config.json の odpt.token が空です")


def get(kind, **query):
    q = {f"odpt:{k}": v for k, v in query.items()} | {"acl:consumerKey": token}
    url = f"https://api-challenge.odpt.org/api/v4/odpt:{kind}?" + urllib.parse.urlencode(q, safe=":")
    try:
        with urllib.request.urlopen(url, timeout=30) as r:
            return json.load(r)
    except urllib.error.HTTPError as e:
        sys.exit(f"{kind}: HTTP {e.code}" + (" (トークンが未承認か無効です)" if e.code in (401, 403) else ""))


bad = 0
info = {i.get("odpt:railway"): i for i in get("TrainInformation", operator="odpt.Operator:jre-is")}
print(f"運行情報: {len(info)}路線")
trains = {}
for s in st["stations"]:
    for l in s["lines"]:
        print(f"\n■ {s['name']} {l['name']}")
        tts = get("StationTimetable", station=l["station"])
        for cal in st["calendars"].values():
            n = sum(len(t.get("odpt:stationTimetableObject", [])) for t in tts
                    if t.get("odpt:railDirection") == l["direction"] and t.get("odpt:calendar") == cal)
            print(f"  {'OK' if n else 'NG'} 時刻表 {cal}: {n}本")
            bad += not n
        if not tts:
            stations = get("Station", railway=l["railway"])
            print("  駅IDが見つかりません。この路線の駅:", [x["owl:sameAs"].split(".")[-1] for x in stations])
        for t in tts:
            dest = collections.Counter(str(o.get("odpt:destinationStation", ["?"])[0]).split(".")[-1]
                                       for o in t.get("odpt:stationTimetableObject", []))
            print(f"    {t.get('odpt:railDirection')} {t.get('odpt:calendar')}: {dict(dest.most_common(4))}")
        rw = l["railway"]
        if rw not in trains:
            trains[rw] = get("Train", railway=rw)
        nums = {o.get("odpt:trainNumber") for t in tts for o in t.get("odpt:stationTimetableObject", [])}
        hit = sum(t.get("odpt:trainNumber") in nums for t in trains[rw])
        print(f"  列車位置: {len(trains[rw])}本(うち時刻表と列車番号が一致 {hit}本)")
        ok = rw in info
        bad += not ok
        print(f"  {'OK' if ok else 'NG'} 運行情報")
if bad:
    print("\n提供されている運行情報の路線ID:", *sorted(map(str, info)), sep="\n  ")
sys.exit(f"\nNG が {bad} 件あります。data/stations.json を直してください" if bad else print("\nすべて OK"))
