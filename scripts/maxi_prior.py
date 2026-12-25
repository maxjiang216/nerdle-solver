#!/usr/bin/env python3
"""
Naive-Bayes answer prior for Maxi, with a walk-forward backtest against the uniform pool.

Model: P(e) ∝ Π_k r_k(v_k(e)), r_k(v) = smoothed answer share of value v / pool share of v,
then P = (1 - eps) * P_nb + eps * uniform(pool). Smoothing adds alpha_k pseudo-answers spread
in proportion to the pool, so a value never seen in answers keeps ratio alpha/(n+alpha) > 0.

Variants (suffix _adj = one raking pass, _rake = five; see NaiveBayes.fit):
  uniform       every pool equation equal
  shape         shape only (numbers -> N)
  nb_within     shape + number features (sizes, digits, rhs); overlaps shape, so it double-counts
  nb_all        shape + every feature in scripts/maxi_answer_trends.py

Backtest: for each day d >= --start, fit on days < d and score bits = -log2 P(answer_d).
Tunes alpha and eps on --tune-until, reports both periods.

Usage: python3 scripts/maxi_prior.py backtest [--start 2024-01-01] [--tune-until 2024-12-31] [--variants shape,nb_within,nb_all]
       python3 scripts/maxi_prior.py top [--variant nb_within] [--n 30]   # tomorrow's most likely
Caches pool features in cache/maxi_features.npz.
"""

import csv
import math
import os
import re
import sys
from multiprocessing import Pool

import numpy as np

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from maxi_answer_trends import features as trend_features  # noqa: E402

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


def arg(name, default):
    return sys.argv[sys.argv.index(name) + 1] if name in sys.argv else default


# --game maxi (default) or classic: picks the answer history, answer pool and feature cache.
GAME = arg("--game", "maxi")
HISTORY, POOL = {"maxi": ("maxi_answers_history.tsv", "equations_10.txt"),
                 "classic": ("classic_answers_history.tsv", "equations_8.txt")}[GAME]
CACHE = os.path.join(ROOT, "cache", f"{GAME}_features.npz")


# ---------------------------------------------------------------------------
# Features: each is a small categorical value per equation
# ---------------------------------------------------------------------------


def within_shape(eq):
    lhs, rhs = eq.split("=")
    nums = re.findall(r"\d+", lhs)
    distinct = len(set(c for c in eq if c.isdigit()))
    return {
        "rhs": "0" if rhs == "0" else f"{len(rhs)}d",
        "max_operand_digits": str(max(len(n) for n in nums)),
        "operand_1": str("1" in nums),
        "distinct_digits": str(min(max(distinct, 3), 7)),
        "rhs_is_operand": str(rhs in nums),
    }


def all_features(eq):
    f = {"shape": re.sub(r"\d+", "N", eq)}
    f.update(within_shape(eq))
    f.update({f"t:{k}": str(v) for k, v in trend_features(eq).items()})
    return f


WITHIN = ["shape", "rhs", "max_operand_digits", "operand_1", "distinct_digits", "rhs_is_operand"]


def encode(eqs, names, vocab=None):
    """Integer matrix [len(eqs), len(names)] plus per-feature vocab lists."""
    vocab = vocab or {k: {} for k in names}
    with Pool() as p:
        feats = p.map(all_features, eqs, chunksize=4096)
    m = np.empty((len(eqs), len(names)), dtype=np.int32)
    for i, f in enumerate(feats):
        for j, k in enumerate(names):
            m[i, j] = vocab[k].setdefault(f[k], len(vocab[k]))
    return m, vocab


def load():
    rows = list(csv.DictReader(open(os.path.join(ROOT, "data", "answers", HISTORY), encoding="utf-8"), delimiter="\t"))
    pool = [l.strip() for l in open(os.path.join(ROOT, "data", POOL), encoding="utf-8") if l.strip()]
    names = list(all_features(pool[0]))
    if os.path.exists(CACHE) and np.load(CACHE, allow_pickle=True)["n"] == len(pool):
        z = np.load(CACHE, allow_pickle=True)
        pm, vocab = z["m"], z["vocab"].item()
    else:
        pm, vocab = encode(pool, names)
        os.makedirs(os.path.dirname(CACHE), exist_ok=True)
        np.savez_compressed(CACHE, m=pm, vocab=np.array(vocab, dtype=object), n=len(pool))
    am, vocab = encode([r["answer"] for r in rows], names, vocab)
    return rows, pool, names, pm, am, vocab


# ---------------------------------------------------------------------------
# Model
# ---------------------------------------------------------------------------


class NaiveBayes:
    """Pool grouped by unique feature tuples so a refit touches ~10^5 rows, not 2M."""

    def __init__(self, pm, cols, vocab_sizes):
        self.cols = cols
        sub = pm[:, cols]
        self.tuples, self.inverse, self.counts = np.unique(sub, axis=0, return_inverse=True, return_counts=True)
        self.inverse = self.inverse.ravel()
        self.sizes = [vocab_sizes[c] for c in cols]
        n = len(pm)
        self.pool_share = [np.bincount(sub[:, j], minlength=s) / n for j, s in enumerate(self.sizes)]
        self.n_pool = n

    def _score(self):
        return sum(self.log_r[j][self.tuples[:, j]] for j in range(len(self.cols)))

    def fit(self, am_rows, alphas, passes=0):
        """Log-ratio tables from answers so far; alphas: one pseudo-count per column.

        passes=0: plain naive Bayes, every ratio against the raw pool share.
        passes>=1: raking. Each pass re-divides every feature's smoothed answer share by its share
        under the current model, so overlapping features stop double-counting.
        """
        t = len(am_rows)
        ans_share = [
            ((np.bincount(am_rows[:, j], minlength=s) if t else np.zeros(s)) + a * ps) / (t + a)
            for j, (s, ps, a) in enumerate(zip(self.sizes, self.pool_share, alphas))
        ]
        with np.errstate(divide="ignore", invalid="ignore"):
            self.log_r = [np.where(ps > 0, np.log(an / ps), 0.0) for an, ps in zip(ans_share, self.pool_share)]
            score = self._score()
            for _ in range(passes):
                for j, s in enumerate(self.sizes):
                    w = self.counts * np.exp(score - score.max())
                    model = np.bincount(self.tuples[:, j], weights=w, minlength=s) / w.sum()
                    step = np.where(model > 0, np.log(ans_share[j] / model), 0.0)
                    self.log_r[j] += step
                    score += step[self.tuples[:, j]]
        score = self._score()
        mx = score.max()
        self.log_z = mx + np.log(np.sum(self.counts * np.exp(score - mx)))
        return self

    def log_p(self, row):
        return sum(self.log_r[j][row[j]] for j in range(len(self.cols))) - self.log_z

    def log_p_pool(self):
        score = sum(self.log_r[j][self.tuples[:, j]] for j in range(len(self.cols))) - self.log_z
        return score[self.inverse]


def mix_bits(log_p_nb, n_pool, eps):
    p = (1 - eps) * np.exp(log_p_nb) + eps / n_pool
    return -np.log2(p)


# ---------------------------------------------------------------------------
# Backtest
# ---------------------------------------------------------------------------


def backtest():
    rows, pool, names, pm, am, vocab = load()
    sizes = [len(vocab[k]) for k in names]
    dates = np.array([r["date"] for r in rows])
    start, tune_until = arg("--start", "2024-01-01"), arg("--tune-until", "2024-12-31")
    days = np.where(dates >= start)[0]
    n_pool = len(pool)
    within = [names.index(k) for k in WITHIN]
    variants = {  # name: (columns, raking passes)
        "shape": ([names.index("shape")], 0),
        "nb_within": (within, 0),
        "nb_within_adj": (within, 1),
        "nb_within_rake": (within, 5),
        "nb_all": (list(range(len(names))), 0),
        "nb_all_rake": (list(range(len(names))), 5),
    }
    keep = arg("--variants", "shape,nb_within,nb_within_adj,nb_within_rake").split(",")
    variants = {k: v for k, v in variants.items() if k in keep}
    shape_alphas = [50, 150, 400, 1000]
    other_alphas = [5, 20, 100]
    epss = [0.0, 0.02, 0.05, 0.1, 0.2]
    uniform_bits = math.log2(n_pool)
    print(f"pool {n_pool}, uniform = {uniform_bits:.3f} bits/day; scoring {len(days)} days from {start}, tuning on <= {tune_until}")
    results = {}
    for vname, (cols, passes) in variants.items():
        nb = NaiveBayes(pm, cols, sizes)
        print(f"\n{vname}: {len(cols)} features, {len(nb.tuples)} unique tuples")
        grid = [(sa, oa) for sa in shape_alphas for oa in (other_alphas if len(cols) > 1 else [0])]
        for sa, oa in grid:
            alphas = [sa if names[c] == "shape" else oa for c in cols]
            lp = np.array([nb.fit(am[:d, cols], alphas, passes).log_p(am[d, cols]) for d in days])
            for eps in epss:
                bits = mix_bits(lp, n_pool, eps)
                results[(vname, sa, oa, eps)] = bits
    tune = dates[days] <= tune_until
    print(f"\n{'variant':10}{'a_shape':>8}{'a_other':>8}{'eps':>7}{'tune bits':>11}{'test bits':>11}{'test gain':>11}{'worst':>8}")
    best = {}
    for key, bits in results.items():
        v = key[0]
        if v not in best or bits[tune].mean() < results[best[v]][tune].mean():
            best[v] = key
    for v, key in best.items():
        b = results[key]
        _, sa, oa, eps = key
        print(f"{v:10}{sa:8}{oa:8}{eps:7.3f}{b[tune].mean():11.3f}{b[~tune].mean():11.3f}{uniform_bits - b[~tune].mean():11.3f}{b.max():8.1f}")
    print(f"{'uniform':10}{'':8}{'':8}{'':7}{uniform_bits:11.3f}{uniform_bits:11.3f}{0:11.3f}{uniform_bits:8.1f}")
    # Paired comparison on the test period
    print("\nPaired test-period differences (bits/day, SE):")
    keys = list(best.values())
    for i in range(len(keys)):
        for j in range(i + 1, len(keys)):
            d = results[keys[i]][~tune] - results[keys[j]][~tune]
            print(f"  {keys[i][0]} - {keys[j][0]}: {d.mean():+.3f} ± {d.std(ddof=1) / math.sqrt(len(d)):.3f}")
    print("\nSensitivity to eps (test bits, best alphas per variant):")
    for v, (_, sa, oa, _) in best.items():
        print(f"  {v:10}" + "  ".join(f"eps={e}: {results[(v, sa, oa, e)][~tune].mean():.3f}" for e in epss))


def top():
    rows, pool, names, pm, am, vocab = load()
    sizes = [len(vocab[k]) for k in names]
    v = arg("--variant", "nb_within")
    cols = [names.index("shape")] if v == "shape" else [names.index(k) for k in WITHIN] if v == "nb_within" else list(range(len(names)))
    sa, oa, eps = float(arg("--alpha-shape", 400)), float(arg("--alpha-other", 20)), float(arg("--eps", 0.02))
    passes = int(arg("--passes", 5))
    nb = NaiveBayes(pm, cols, sizes).fit(am[:, cols], [sa if names[c] == "shape" else oa for c in cols], passes)
    p = (1 - eps) * np.exp(nb.log_p_pool()) + eps / len(pool)
    order = np.argsort(-p)
    n = int(arg("--n", 30))
    print(f"{v}: top {n} of {len(pool)} (top 1k mass {p[order[:1000]].sum():.3f}, top 100k {p[order[:100000]].sum():.3f})")
    for i in order[:n]:
        print(f"  {p[i]:.2e}  {pool[i]}")


# ---------------------------------------------------------------------------
# Hierarchical model: P(e) = P(shape) * P(digit-shape | shape) * uniform within digit-shape
# ---------------------------------------------------------------------------

# Features constant within a shape; used to spread probability over shapes not yet seen.
STRUCTURAL = ["ops=1", "ops=2", "ops=3", "has +", "has -", "has *", "has /", "mixes +- with */", "all ops same",
              "repeated op", "brackets", "bracket then power )²", "power on number", "has ²", "has ³", "two powers"]


class Hierarchy:
    def __init__(self, pool, pm, names, sizes):
        self.n_pool = len(pool)
        ids = {}
        self.shape = np.array([ids.setdefault(re.sub(r"\d+", "N", e), len(ids)) for e in pool])
        self.shape_of_name = ids
        ids = {}
        self.dshape = np.array([ids.setdefault(re.sub(r"\d", "D", e), len(ids)) for e in pool])
        self.dshape_of_name = ids
        self.n_shape, self.n_dshape = self.shape.max() + 1, self.dshape.max() + 1
        self.shape_pool = np.bincount(self.shape, minlength=self.n_shape) / self.n_pool
        self.dshape_size = np.bincount(self.dshape, minlength=self.n_dshape)
        self.parent = np.zeros(self.n_dshape, dtype=np.int64)
        self.parent[self.dshape] = self.shape
        # Pool share of each digit-shape within its shape
        self.dshape_in_shape = self.dshape_size / np.bincount(self.shape, minlength=self.n_shape)[self.parent]
        cols = [names.index("t:" + k) for k in STRUCTURAL]
        self.struct = NaiveBayes(pm, cols, sizes)
        self.struct_cols = cols
        first = np.full(self.n_shape, -1)
        first[self.shape[::-1]] = np.arange(self.n_pool)[::-1]
        self.struct_tuple_of_shape = self.struct.inverse[first]

    def ids(self, eq):
        return self.shape_of_name.get(re.sub(r"\d+", "N", eq), -1), self.dshape_of_name.get(re.sub(r"\d", "D", eq), -1)

    def struct_base(self, am_rows, alpha_struct=20, passes=5):
        """Shape distribution from raked naive Bayes over structural features (constant per shape)."""
        if not len(am_rows):
            return self.shape_pool
        nb = self.struct.fit(am_rows[:, self.struct_cols], [alpha_struct] * len(self.struct_cols), passes)
        q = self.shape_pool * np.exp(nb._score()[self.struct_tuple_of_shape] - nb.log_z)
        return q / q.sum()

    def fit(self, ans_ids, alpha_shape, beta, q=None):
        """ans_ids: (shape, dshape) ids of past answers; q: base shape distribution (default pool share)."""
        t = len(ans_ids)
        q = self.shape_pool if q is None else q
        sc = np.bincount(ans_ids[:, 0], minlength=self.n_shape) if t else np.zeros(self.n_shape)
        dc = np.bincount(ans_ids[:, 1], minlength=self.n_dshape) if t else np.zeros(self.n_dshape)
        self.p_shape = (sc + alpha_shape * q) / (t + alpha_shape)
        if np.isinf(beta):
            self.p_d_given_s = self.dshape_in_shape
        else:
            self.p_d_given_s = (dc + beta * self.dshape_in_shape) / (sc[self.parent] + beta)
        return self

    def p(self, sid, did):
        return self.p_shape[sid] * self.p_d_given_s[did] / self.dshape_size[did]

    def p_pool(self):
        return self.p_shape[self.shape] * self.p_d_given_s[self.dshape] / self.dshape_size[self.dshape]


def backtest_hier():
    rows, pool, names, pm, am, vocab = load()
    sizes = [len(vocab[k]) for k in names]
    h = Hierarchy(pool, pm, names, sizes)
    answers = [r["answer"] for r in rows]
    ans_ids = np.array([h.ids(e) for e in answers])
    dates = np.array([r["date"] for r in rows])
    start, tune_until = arg("--start", "2024-01-01"), arg("--tune-until", "2024-12-31")
    days = np.where(dates >= start)[0]
    tune = dates[days] <= tune_until
    n_pool = len(pool)
    print(f"{h.n_shape} shapes, {h.n_dshape} digit-shapes; uniform = {math.log2(n_pool):.3f} bits/day")
    alphas, betas, epss = [100, 400, 1600, 6400, 25600, 1e9], [np.inf], [0.05, 0.1, 0.2]
    results = {}
    sp = int(arg("--struct-passes", 5))
    qs = {"pool": [None] * len(days), "struct": [h.struct_base(am[:d], passes=sp) for d in days]}
    for base in ("pool", "struct"):
        for a in alphas:
            for b in betas:
                p = np.array([h.fit(ans_ids[:d], a, b, q).p(*ans_ids[d]) for d, q in zip(days, qs[base])])
                for eps in epss:
                    results[(base, a, b, eps)] = -np.log2((1 - eps) * p + eps / n_pool)
        print(f"  done base={base}")
    print(f"\n{'base':8}{'alpha':>7}{'beta':>7}{'eps':>6}{'tune':>9}{'test':>9}{'gain':>8}{'worst':>7}")
    picks = {}
    for label, cond in (("shape only (pool base, beta=inf)", lambda k: k[0] == "pool" and np.isinf(k[2])),
                        ("+ digit-shape", lambda k: k[0] == "pool"),
                        ("+ struct base", lambda k: k[0] == "struct" and np.isinf(k[2])),
                        ("+ both", lambda k: k[0] == "struct")):
        key = min((k for k in results if cond(k)), key=lambda k: results[k][tune].mean())
        picks[label] = key
        b = results[key]
        print(f"{key[0]:8}{key[1]:7}{key[2]:7}{key[3]:6}{b[tune].mean():9.3f}{b[~tune].mean():9.3f}{math.log2(n_pool) - b[~tune].mean():8.3f}{b.max():7.1f}  {label}")
    base_key = picks["shape only (pool base, beta=inf)"]
    print("\nPaired test-period gain over shape only (bits/day, SE):")
    for label, key in picks.items():
        if key == base_key:
            continue
        d = results[base_key][~tune] - results[key][~tune]
        print(f"  {label:20} {d.mean():+.3f} ± {d.std(ddof=1) / math.sqrt(len(d)):.3f}")
    print("\nbeta sensitivity (pool base, best alpha/eps, test bits):",
          "  ".join(f"{b}: {min(results[('pool', a, b, e)][~tune].mean() for a in alphas for e in epss):.3f}" for b in betas))


DIGITS = [f"digit {d} present" for d in "0123456789"]


def export():
    """Write the best prior (structural base, alpha 25600, eps 0.02) as float32 weights, one per line of
    data/equations_10.txt, fit on answers before --cutoff. Sums to 1. Used by src/maxi_weighted.cpp."""
    rows, pool, names, pm, am, vocab = load()
    sizes = [len(vocab[k]) for k in names]
    cutoff = arg("--cutoff", "2025-01-01")
    t = sum(1 for r in rows if r["date"] < cutoff)
    h = Hierarchy(pool, pm, names, sizes)
    ans_ids = np.array([h.ids(r["answer"]) for r in rows])
    alpha, eps = float(arg("--alpha", 25600)), float(arg("--eps", 0.02))
    q = h.struct_base(am[:t])
    p = (1 - eps) * h.fit(ans_ids[:t], alpha, np.inf, q).p_pool() + eps / len(pool)
    out = arg("--out", os.path.join(ROOT, "cache", f"maxi_prior_{cutoff}.f32"))
    os.makedirs(os.path.dirname(out), exist_ok=True)
    p.astype(np.float32).tofile(out)
    order = np.argsort(-p)
    print(f"fit on {t} answers before {cutoff}; wrote {len(p)} weights to {out}; sum {p.sum():.6f}")
    print(f"mass of top 1k / 100k / 1M equations: {p[order[:1000]].sum():.3f} / {p[order[:100000]].sum():.3f} / {p[order[:1000000]].sum():.3f}")
    held = [i for i, r in enumerate(rows) if r["date"] >= cutoff]
    pos = {e: i for i, e in enumerate(pool)}
    ranks = np.empty(len(pool), dtype=np.int64)
    ranks[order] = np.arange(len(pool))
    r_ = np.array([ranks[pos[rows[i]["answer"]]] for i in held])
    print(f"held-out answers: {len(held)}; median rank {int(np.median(r_))} of {len(pool)}; within top 1k/10k/100k: "
          f"{np.mean(r_ < 1000):.3f} / {np.mean(r_ < 10000):.3f} / {np.mean(r_ < 100000):.3f}")


def backtest_digits():
    """Structural rake vs structural + digit-presence rake, each blended with shape counts.

    P(e) = P_shape(s) * w(e) / w(s), w = raked naive Bayes weight, P_shape = (c_s + alpha w(s)) / (t + alpha).
    Without digit features w is constant within a shape, which is the hierarchical model above.
    """
    rows, pool, names, pm, am, vocab = load()
    sizes = [len(vocab[k]) for k in names]
    ids = {}
    shape = np.array([ids.setdefault(re.sub(r"\d+", "N", e), len(ids)) for e in pool])
    ans_shape = np.array([ids[re.sub(r"\d+", "N", r["answer"])] for r in rows])
    n_shape = shape.max() + 1
    dates = np.array([r["date"] for r in rows])
    days = np.where(dates >= arg("--start", "2024-01-01"))[0]
    tune = dates[days] <= arg("--tune-until", "2024-12-31")
    n_pool = len(pool)
    alphas, epss = [400, 1600, 6400, 25600], [0.02, 0.05, 0.1]
    struct = [names.index("t:" + k) for k in STRUCTURAL]
    digits = [names.index("t:" + k) for k in DIGITS]
    results = {}
    for label, cols in (("struct", struct), ("struct+digits", struct + digits)):
        nb = NaiveBayes(pm, cols, sizes)
        print(f"{label}: {len(nb.tuples)} unique tuples")
        w_ans, w_shape = [], []
        for d in days:
            nb.fit(am[:d][:, cols], [20] * len(cols), 5)
            w = np.exp(nb.log_p_pool())
            ws = np.bincount(shape, weights=w, minlength=n_shape)
            w_ans.append(np.exp(nb.log_p(am[d, cols])))
            w_shape.append(ws)
        for a in alphas:
            p = np.empty(len(days))
            for i, d in enumerate(days):
                s, ws = ans_shape[d], w_shape[i]
                c = np.count_nonzero(ans_shape[:d] == s)
                p[i] = (c + a * ws[s]) / (d + a) * w_ans[i] / ws[s]
            for eps in epss:
                results[(label, a, eps)] = -np.log2((1 - eps) * p + eps / n_pool)
    print(f"\n{'model':15}{'alpha':>7}{'eps':>6}{'tune':>9}{'test':>9}{'gain':>8}{'worst':>7}")
    best = {}
    for k, b in results.items():
        if k[0] not in best or b[tune].mean() < results[best[k[0]]][tune].mean():
            best[k[0]] = k
    for k in best.values():
        b = results[k]
        print(f"{k[0]:15}{k[1]:7}{k[2]:6}{b[tune].mean():9.3f}{b[~tune].mean():9.3f}{math.log2(n_pool) - b[~tune].mean():8.3f}{b.max():7.1f}")
    d = results[best["struct"]][~tune] - results[best["struct+digits"]][~tune]
    print(f"\ndigits gain on test: {d.mean():+.3f} ± {d.std(ddof=1) / math.sqrt(len(d)):.3f} bits/day")
    nb = NaiveBayes(pm, struct + digits, sizes).fit(am[:, struct + digits], [20] * 26, 5)
    print("Fitted digit multipliers (present / absent), all days:")
    for j, k in enumerate(DIGITS):
        lr = nb.log_r[16 + j]
        v = vocab["t:" + k]
        print(f"  {k[6]}: x{math.exp(lr[v['True']] - lr[v['False']]):.2f}")


def backtest_order():
    """Structural base plus operator order / bracket position features. All are constant per shape."""
    rows, pool, names, pm, am, vocab = load()
    sizes_all = [len(vocab[k]) for k in names]
    ids = {}
    shape = np.array([ids.setdefault(re.sub(r"\d+", "N", e), len(ids)) for e in pool])
    shape_names = list(ids)
    n_shape, n_pool = len(ids), len(pool)
    ans_shape = np.array([ids[re.sub(r"\d+", "N", r["answer"])] for r in rows])
    first = np.full(n_shape, -1)
    first[shape[::-1]] = np.arange(n_pool)[::-1]
    shape_size = np.bincount(shape, minlength=n_shape)
    shape_pool = shape_size / n_pool
    struct = [names.index("t:" + k) for k in STRUCTURAL]
    base = pm[first][:, struct]
    base_sizes = [sizes_all[c] for c in struct]
    lhs = [s.split("=")[0] for s in shape_names]
    ops = lambda l: "".join(c for c in l if c in "+-*/")

    def cat(fn):
        u = {}
        col = np.array([u.setdefault(fn(l), len(u)) for l in lhs])
        return col, len(u)

    def bpos(l):
        if "(" not in l:
            return "none"
        return f"{int(l.startswith('('))}{int(bool(re.search(r'[)][²³]?$', l)))}"

    extra = {
        "first_op": cat(lambda l: ops(l)[:1] or "none"),
        "last_op": cat(lambda l: ops(l)[-1:] or "none"),
        "op_order": cat(lambda l: ops(l) or "none"),
        "bracket_pos": cat(bpos),
        "bracket_ops": cat(lambda l: (ops(re.search(r"\(([^()]*)\)", l).group(1)) or "none") if "(" in l else "none"),
    }
    variants = {
        "base16": [],
        "+first/last op": ["first_op", "last_op"],
        "+op_order": ["op_order"],
        "+bracket_pos": ["bracket_pos"],
        "+bracket_pos/ops": ["bracket_pos", "bracket_ops"],
        "+all": ["first_op", "last_op", "op_order", "bracket_pos", "bracket_ops"],
    }
    dates = np.array([r["date"] for r in rows])
    days = np.where(dates >= arg("--start", "2024-01-01"))[0]
    tune = dates[days] <= arg("--tune-until", "2024-12-31")
    alphas, epss = [1600, 6400, 25600], [0.02, 0.05, 0.1]
    uniform = math.log2(n_pool)
    results = {}
    for vname, extras in variants.items():
        F = np.column_stack([base] + [extra[k][0] for k in extras])
        sizes = base_sizes + [extra[k][1] for k in extras]
        nb = NaiveBayes(F[shape], list(range(F.shape[1])), sizes)
        tuple_of_shape = nb.inverse[first]
        AM = F[ans_shape]
        qs = []
        for d in days:
            nb.fit(AM[:d], [20] * F.shape[1], 5)
            q = shape_pool * np.exp(nb._score()[tuple_of_shape] - nb.log_z)
            qs.append(q / q.sum())
        for a in alphas:
            p = np.array([
                (np.count_nonzero(ans_shape[:d] == ans_shape[d]) + a * q[ans_shape[d]]) / (d + a) / shape_size[ans_shape[d]]
                for d, q in zip(days, qs)])
            for eps in epss:
                results[(vname, a, eps)] = -np.log2((1 - eps) * p + eps / n_pool)
        print(f"  done {vname} ({F.shape[1]} features)", flush=True)
    best = {}
    for k, b in results.items():
        if k[0] not in best or b[tune].mean() < results[best[k[0]]][tune].mean():
            best[k[0]] = k
    print(f"\n{'model':18}{'alpha':>7}{'eps':>6}{'tune':>9}{'test':>9}{'gain':>8}{'vs base16':>16}")
    ref = results[best["base16"]][~tune]
    for v, k in best.items():
        b = results[k]
        d = ref - b[~tune]
        print(f"{v:18}{k[1]:7}{k[2]:6}{b[tune].mean():9.3f}{b[~tune].mean():9.3f}{uniform - b[~tune].mean():8.3f}{d.mean():+9.3f} ±{d.std(ddof=1) / math.sqrt(len(d)):.3f}")


if __name__ == "__main__":
    {"backtest": backtest, "backtest_hier": backtest_hier, "backtest_digits": backtest_digits, "backtest_order": backtest_order, "export": export, "top": top}.get(sys.argv[1] if len(sys.argv) > 1 else "", lambda: sys.exit(__doc__))()
