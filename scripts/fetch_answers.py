#!/usr/bin/env python3
"""Scrape past Nerdle answers (never today or later) into data/answers/<game>_answers_history.tsv.

Usage: fetch_answers.py <micro|mini|midi|classic> [first-date]

Source: https://www.nerdlegame.com/answers/<game>/<game>-nerdle-answer-YYYY-MM-DD.html
(game numbers are taken from the page; early numbering skips days). Resumable: dates already in the TSV are skipped.
"""
import concurrent.futures as cf
import csv
import datetime as dt
import html
import os
import re
import sys
import time
import urllib.request

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
GAME = sys.argv[1] if len(sys.argv) > 1 else "classic"
OUT = os.path.join(ROOT, "data", "answers", f"{GAME}_answers_history.tsv")
DAY1 = dt.date.fromisoformat(sys.argv[2]) if len(sys.argv) > 2 else dt.date(2022, 1, 23)
URL = "https://www.nerdlegame.com/answers/" + GAME + "/" + GAME + "-nerdle-answer-{}.html"


def fetch(date):
    assert date < dt.date.today(), "refusing to fetch today or later"
    for attempt in range(3):
        try:
            req = urllib.request.Request(URL.format(date), headers={"User-Agent": "Mozilla/5.0"})
            page = urllib.request.urlopen(req, timeout=20).read().decode("utf-8", "replace")
            break
        except Exception as e:
            err = e
            time.sleep(2 * (attempt + 1))
    else:
        return date, None, f"fetch failed: {err}"
    m = re.search(r'class="answer-box"[^>]*>\s*([^<\s][^<]*?)\s*<', page)
    g = re.search(GAME + r" nerdle solution #(\d+)", page)
    if not m or not g:
        return date, None, "answer not found"
    game = int(g.group(1))
    if date.strftime("%B %-d, %Y") not in page:
        return date, None, "page date does not match"
    badges = re.findall(r'class="stat-badge[^"]*">\s*([^<]*?)\s*<', page)
    return date, (game, html.unescape(m.group(1)), "; ".join(html.unescape(b) for b in badges)), None


def main():
    have = {}
    if os.path.exists(OUT):
        for r in csv.DictReader(open(OUT, encoding="utf-8"), delimiter="\t"):
            have[r["date"]] = r
    todo = [DAY1 + dt.timedelta(d) for d in range((dt.date.today() - DAY1).days) if str(DAY1 + dt.timedelta(d)) not in have]
    print(f"{len(have)} have, {len(todo)} to fetch", flush=True)
    bad = 0

    def save():
        with open(OUT, "w", encoding="utf-8", newline="") as f:
            w = csv.DictWriter(f, ["date", "game", "answer", "badges"], delimiter="\t", lineterminator="\n")
            w.writeheader()
            for k in sorted(have):
                w.writerow(have[k])

    with cf.ThreadPoolExecutor(4) as ex:
        for i, (date, row, err) in enumerate(ex.map(fetch, todo), 1):
            if err:
                bad += 1
                print(f"{date}: {err}", file=sys.stderr, flush=True)
            else:
                have[str(date)] = dict(date=str(date), game=row[0], answer=row[1], badges=row[2])
            if i % 25 == 0:
                save()
                print(f"{i}/{len(todo)} done, {bad} failures", flush=True)
    save()
    print(f"wrote {len(have)} rows, {bad} failures")


if __name__ == "__main__":
    main()
