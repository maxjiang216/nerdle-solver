#!/usr/bin/env python3
"""
How official Maxi answers differ from the answer pool, and from each other day to day.

Sections:
  1. Feature enrichment: answer rate vs pool rate (operators, brackets, powers, numbers, digits)
  2. Shapes (digits replaced by N) and operator patterns, answers vs pool
  3. Drift by year
  4. Day of week
  5. Consecutive-day correlation, with permutation tests (shuffled day order)

Inputs: data/answers/maxi_answers_history.tsv, data/equations_10.txt
Output: docs/maxi_answer_trends.txt (also printed)
Usage:  python3 scripts/maxi_answer_trends.py [--perm 5000]
"""

import csv
import datetime
import math
import os
import re
import sys
from collections import Counter
from fractions import Fraction

import numpy as np

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
N_PERM = int(sys.argv[sys.argv.index("--perm") + 1]) if "--perm" in sys.argv else 5000
SYMBOLS = "0123456789+-*/=()²³"

out_lines = []


def emit(s=""):
    print(s)
    out_lines.append(s)


# ---------------------------------------------------------------------------
# Evaluation with intermediate values (answer-pool equations have no unary minus)
# ---------------------------------------------------------------------------

TOKEN = re.compile(r"\d+|[-+*/()²³]")


def eval_lhs(lhs):
    """Return (value, list of every intermediate value) using standard precedence."""
    toks = TOKEN.findall(lhs)
    pos = 0
    inter = []

    def peek():
        return toks[pos] if pos < len(toks) else None

    def take():
        nonlocal pos
        pos += 1
        return toks[pos - 1]

    def atom():
        t = take()
        if t == "(":
            v = expr()
            take()
        else:
            v = Fraction(int(t))
        while peek() in ("²", "³"):
            v = v ** (2 if take() == "²" else 3)
            inter.append(v)
        return v

    def term():
        v = atom()
        while peek() in ("*", "/"):
            op = take()
            r = atom()
            v = v * r if op == "*" else v / r
            inter.append(v)
        return v

    def expr():
        v = term()
        while peek() in ("+", "-"):
            op = take()
            r = term()
            v = v + r if op == "+" else v - r
            inter.append(v)
        return v

    return expr(), inter


def left_to_right_differs(lhs):
    """True if evaluating top-level + - * / strictly left to right changes the value."""
    parts = re.findall(r"\([^()]*\)[²³]?|\d+[²³]?|[-+*/]", lhs)
    if len(parts) < 3:
        return False
    v = eval_lhs(parts[0])[0]
    for i in range(1, len(parts) - 1, 2):
        r = eval_lhs(parts[i + 1])[0]
        op = parts[i]
        v = v + r if op == "+" else v - r if op == "-" else v * r if op == "*" else v / r
    return v != eval_lhs(lhs)[0]


# ---------------------------------------------------------------------------
# Features
# ---------------------------------------------------------------------------


def shape(eq):
    return re.sub(r"\d+", "N", eq)


def op_pattern(eq):
    return "".join(c for c in eq.split("=")[0] if c in "+-*/")


def features(eq):
    lhs, rhs = eq.split("=")
    ops = op_pattern(eq)
    nums = re.findall(r"\d+", lhs)
    _, inter = eval_lhs(lhs)
    f = {
        "ops=1": len(ops) == 1,
        "ops=2": len(ops) == 2,
        "ops=3": len(ops) == 3,
        "has +": "+" in ops,
        "has -": "-" in ops,
        "has *": "*" in ops,
        "has /": "/" in ops,
        "mixes +- with */": bool(set(ops) & set("+-")) and bool(set(ops) & set("*/")),
        "all ops same": len(set(ops)) == 1,
        "repeated op": len(set(ops)) < len(ops),
        "brackets": "(" in lhs,
        "bracket then power )²": bool(re.search(r"\)[²³]", lhs)),
        "power on number": bool(re.search(r"\d[²³]", lhs)),
        "has ²": "²" in lhs,
        "has ³": "³" in lhs,
        "two powers": len(re.findall(r"[²³]", lhs)) >= 2,
        "precedence matters": left_to_right_differs(lhs),
        "partial negative": any(v < 0 for v in inter),
        "partial fraction": any(v.denominator != 1 for v in inter),
        "rhs=0": rhs == "0",
        "rhs 1 digit": len(rhs) == 1,
        "rhs 2 digits": len(rhs) == 2,
        "rhs 3 digits": len(rhs) == 3,
        "a 3-digit number on lhs": any(len(n) >= 3 for n in nums),
        "operand 1": "1" in nums,
        "operand 0": "0" in nums,
        "*1 or /1 or 1*": bool(re.search(r"[*/]1(?!\d)|(?<!\d)1\*", lhs)),
        "rhs equals an operand": rhs in nums,
        "4+ numbers on lhs": len(nums) >= 4,
        "all lhs numbers 1 digit": all(len(n) == 1 for n in nums),
        "repeated digit in eq": max(Counter(c for c in eq if c.isdigit()).values()) >= 2,
        "<=4 distinct digits": len(set(c for c in eq if c.isdigit())) <= 4,
        ">=7 distinct digits": len(set(c for c in eq if c.isdigit())) >= 7,
    }
    for d in "0123456789":
        f[f"digit {d} present"] = d in eq
    return f


# ---------------------------------------------------------------------------
# Helpers
# ---------------------------------------------------------------------------


def binom_z(k, n, p):
    """Two-sided normal-approximation p-value for k successes in n trials at rate p."""
    if p <= 0 or p >= 1:
        return float("nan")
    sd = math.sqrt(n * p * (1 - p))
    z = (k - n * p) / sd
    return math.erfc(abs(z) / math.sqrt(2))


def fmt_p(p):
    return "<1e-12" if p < 1e-12 else f"{p:.1e}" if p < 1e-3 else f"{p:.3f}"


def load():
    rows = list(csv.DictReader(open(os.path.join(ROOT, "data", "answers", "maxi_answers_history.tsv"), encoding="utf-8"), delimiter="\t"))
    pool = [l.strip() for l in open(os.path.join(ROOT, "data", "equations_10.txt"), encoding="utf-8") if l.strip()]
    return rows, pool


# ---------------------------------------------------------------------------
# Sections
# ---------------------------------------------------------------------------


def section_enrichment(answers, pool_feats, ans_feats):
    emit("=" * 78)
    emit("1. FEATURE ENRICHMENT (answer rate / pool rate; p = two-sided binomial, normal approx)")
    emit("=" * 78)
    n = len(answers)
    names = list(ans_feats[0])
    pool_rate = {k: np.mean([f[k] for f in pool_feats]) for k in names}
    emit(f"{'feature':28}{'answers':>9}{'pool':>9}{'ratio':>8}{'obs':>6}{'exp':>8}  p")
    for k in names:
        obs = sum(f[k] for f in ans_feats)
        pr = pool_rate[k]
        ratio = (obs / n) / pr if pr > 0 else float("inf")
        emit(f"{k:28}{100*obs/n:8.1f}%{100*pr:8.1f}%{ratio:8.2f}{obs:6d}{n*pr:8.1f}  {fmt_p(binom_z(obs, n, pr))}")
    emit()


def section_shapes(answers, pool):
    emit("=" * 78)
    emit("2. OPERATOR PATTERNS AND SHAPES")
    emit("=" * 78)
    n = len(answers)
    for title, fn, top in (("operator pattern (lhs, in order)", op_pattern, 30), ("operator multiset", lambda e: "".join(sorted(op_pattern(e))), 20), ("shape (numbers -> N)", shape, 30)):
        pa = Counter(fn(e) for e in answers)
        pp = Counter(fn(e) for e in pool)
        np_ = len(pool)
        emit(f"-- {title}: {len(pa)} seen in answers, {len(pp)} in pool")
        emit(f"{'value':22}{'answers':>8}{'ans%':>7}{'pool%':>8}{'ratio':>7}")
        for v, c in pa.most_common(top):
            pr = pp[v] / np_
            emit(f"{v:22}{c:8d}{100*c/n:6.1f}%{100*pr:7.2f}%{(c/n)/pr if pr else float('inf'):7.2f}")
        never = [(v, pp[v]) for v in pp if v not in pa]
        never.sort(key=lambda x: -x[1])
        exp_never = sum(c for _, c in never) / np_ * n
        emit(f"   pool values never seen in answers: {len(never)} (pool share {100*sum(c for _, c in never)/np_:.1f}%, expected {exp_never:.1f} answers)")
        emit("   largest never-seen: " + ", ".join(f"{v} ({100*c/np_:.2f}%)" for v, c in never[:10]))
        emit()


def section_drift(rows, ans_feats, keys):
    emit("=" * 78)
    emit("3. DRIFT BY YEAR (share of answers with feature)")
    emit("=" * 78)
    years = sorted({r["date"][:4] for r in rows})
    emit(f"{'feature':28}" + "".join(f"{y:>8}" for y in years))
    emit(f"{'n':28}" + "".join(f"{sum(r['date'][:4] == y for r in rows):8d}" for y in years))
    for k in keys:
        cells = []
        for y in years:
            idx = [i for i, r in enumerate(rows) if r["date"][:4] == y]
            cells.append(f"{100*np.mean([ans_feats[i][k] for i in idx]):7.1f}%")
        emit(f"{k:28}" + "".join(cells))
    emit()


def section_weekday(rows, ans_feats, keys):
    emit("=" * 78)
    emit("4. DAY OF WEEK (share of answers with feature)")
    emit("=" * 78)
    names = ["Mon", "Tue", "Wed", "Thu", "Fri", "Sat", "Sun"]
    wd = [datetime.date.fromisoformat(r["date"]).weekday() for r in rows]
    emit(f"{'feature':28}" + "".join(f"{d:>7}" for d in names))
    for k in keys:
        cells = []
        for d in range(7):
            idx = [i for i, w in enumerate(wd) if w == d]
            cells.append(f"{100*np.mean([ans_feats[i][k] for i in idx]):6.1f}%")
        emit(f"{k:28}" + "".join(cells))
    emit()


def section_consecutive(answers, ans_feats):
    emit("=" * 78)
    emit(f"5. CONSECUTIVE-DAY CORRELATION (permutation test, {N_PERM} shuffles)")
    emit("=" * 78)
    emit("ratio = observed / mean under shuffled day order (same answers, random order).")
    emit("p_low = P(shuffle <= observed), p_high = P(shuffle >= observed).")
    n = len(answers)
    sym_idx = {c: i for i, c in enumerate(SYMBOLS)}
    counts = np.zeros((n, len(SYMBOLS)), dtype=np.int16)
    for i, e in enumerate(answers):
        for c in e:
            counts[i, sym_idx[c]] += 1
    chars = np.array([[sym_idx[c] for c in e] for e in answers], dtype=np.int16)
    digits = counts[:, :10] > 0
    ops = np.array([op_pattern(e) for e in answers])
    shapes = np.array([shape(e) for e in answers])
    rhs = np.array([e.split("=")[1] for e in answers])
    eqpos = np.array([e.index("=") for e in answers])
    bin_keys = ["brackets", "has ²", "has ³", "has /", "rhs=0", "ops=3", "partial fraction", "partial negative"]
    bins = {k: np.array([f[k] for f in ans_feats]) for k in bin_keys}

    def stats(order, lag):
        a, b = order[:-lag], order[lag:]
        s = {
            "shared tiles (multiset)": np.minimum(counts[a], counts[b]).sum(1).mean(),
            "shared distinct digits": (digits[a] & digits[b]).sum(1).mean(),
            "same-position tiles": (chars[a] == chars[b]).sum(1).mean(),
            "same '=' position": (eqpos[a] == eqpos[b]).mean(),
            "same operator pattern": (ops[a] == ops[b]).mean(),
            "same shape": (shapes[a] == shapes[b]).mean(),
            "same rhs": (rhs[a] == rhs[b]).mean(),
        }
        for k, v in bins.items():
            s[f"both {k}"] = (v[a] & v[b]).mean()
        for p in range(10):
            s[f"same tile pos {p + 1}"] = (chars[a, p] == chars[b, p]).mean()
        return s

    rng = np.random.default_rng(12345)
    idx = np.arange(n)
    for lag in (1, 2, 3, 7):
        obs = stats(idx, lag)
        sims = [stats(rng.permutation(idx), lag) for _ in range(N_PERM)]
        emit(f"-- lag {lag}")
        for k, v in obs.items():
            if lag > 1 and k.startswith("same tile pos"):
                continue
            sv = np.array([s[k] for s in sims])
            emit(f"  {k:28} obs {v:7.4f}  shuffled {sv.mean():7.4f}  ratio {v / sv.mean():6.3f}  p_low {np.mean(sv <= v):.4f}  p_high {np.mean(sv >= v):.4f}")
    emit()
    emit("Per-symbol carryover: P(symbol today | symbol yesterday) / P(symbol today)")
    present = counts > 0
    cells = []
    for j, c in enumerate(SYMBOLS):
        y, t = present[:-1, j], present[1:, j]
        base = t.mean()
        cond = t[y].mean() if y.sum() else float("nan")
        cells.append(f"{c} {cond / base:4.2f} (n={int(present[:, j].sum())})")
    for i in range(0, len(cells), 5):
        emit("  " + "   ".join(cells[i:i + 5]))
    emit()


def main():
    rows, pool = load()
    answers = [r["answer"] for r in rows]
    emit(f"Maxi answers: {len(answers)} ({rows[0]['date']} .. {rows[-1]['date']}), pool: {len(pool)}")
    emit(f"Repeated answers: {len(answers) - len(set(answers))}")
    emit()
    ans_feats = [features(e) for e in answers]
    pool_feats = [features(e) for e in pool]

    badge_check = Counter()
    for r, f in zip(rows, ans_feats):
        b = set(r["badges"].split(",")) if r["badges"] else set()
        for name, key in (("partial negative", "partial negative"), ("partial fraction", "partial fraction"), ("order important", "precedence matters")):
            badge_check[(name, name in b, f[key])] += 1
    emit("Site badges vs computed features (badge, computed): counts")
    for name in ("partial negative", "partial fraction", "order important"):
        emit(f"  {name:18} " + "  ".join(f"{int(b)}{int(c)}:{badge_check[(name, b, c)]}" for b in (True, False) for c in (True, False)))
    emit()

    section_enrichment(answers, pool_feats, ans_feats)
    section_shapes(answers, pool)
    keys = ["ops=1", "ops=2", "ops=3", "brackets", "has ²", "has ³", "has /", "rhs=0", "rhs 3 digits", "partial fraction", "partial negative", "precedence matters"]
    section_drift(rows, ans_feats, keys)
    section_weekday(rows, ans_feats, keys)
    section_consecutive(answers, ans_feats)

    with open(os.path.join(ROOT, "docs", "maxi_answer_trends.txt"), "w", encoding="utf-8") as fh:
        fh.write("\n".join(out_lines) + "\n")


if __name__ == "__main__":
    main()
