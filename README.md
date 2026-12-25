# Nerdle Solver

Solvers for [Nerdle](https://www.nerdlegame.com/), [Binerdle](https://www.nerdlegame.com/binerdle.html), and [Quad Nerdle](https://www.nerdlegame.com/quadnerdle.html). Supports Micro (5 tiles), Mini (6), Midi (7), Classic (8) and Maxi (10), plus Binerdle Mini (6) and Normal (8), Quad Nerdle (4 equations in 10 tries), and the 12-tile nerdle.ie clone.

```bash
./play classic     # micro | mini | midi | classic | maxi | binerdle-mini | binerdle | quad
```

`./play` builds what it needs and starts the interactive solver. For 5-8 tiles it plays an exact strategy that minimises the worst case first, then the number of equations that need it ([docs/CONSERVATIVE_STRATEGY.md](docs/CONSERVATIVE_STRATEGY.md)):

| Mode | Opener | Worst case | Mean guesses |
|------|--------|-----------|--------------|
| Micro | `5-1=4` | 4 | 2.945 |
| Mini | `28/7=4` | 3 | 2.646 |
| Midi | `26-19=7` | 4 | 3.078 |
| Classic | `46+32=78` | 4 | 3.025 |

Documentation index: [docs/README.md](docs/README.md). Open work: [docs/HANDOFF.md](docs/HANDOFF.md).

---

## Project structure

```
nerdle_solver/
├── play                  # Build and start an interactive solver
├── src/                  # C++ source
│   └── nerdle_core.hpp   # Shared plain-Nerdle: packed feedback, entropy, v1/v2 selectors
├── web/                  # Browser UI (static TS bundle + partition JSON + Micro policy)
├── scripts/              # Answer scraping, Maxi prior, replay checks, extended-variant counter
├── data/                 # Equation pools, strategy files, past answers (data/answers/)
├── docs/                 # Rules, strategies, results (index: docs/README.md)
├── Makefile
└── README.md
```

---

## Quick reference

```bash
# First-time setup
make                           # build C++ tools
./generate --len 5             # micro (outputs to data/)
./generate --len 6             # mini
./generate --len 7             # midi
./generate --len 8             # classic
./generate_maxi [--no-pointless-brackets]  # maxi (10 tiles, ²³ brackets)

# Nerdle
./solve data/equations_5.txt   # optimal first guess
./bench_nerdle data/equations_8.txt
./nerdle --len 6               # interactive solver-assist (5,6,7,8,10)
./nerdle_micro                 # Micro (5-tile) only; same engine as ./nerdle --len 5

# Binerdle (guess 2 equations in 7 tries)
./solve_binerdle data/equations_6.txt
./binerdle --len 6             # mini, interactive player
./binerdle --len 8             # normal, interactive player
./bench_binerdle data/equations_6.txt
./bench_binerdle data/equations_8.txt

# Quad Nerdle (guess 4 equations in 10 tries)
./solve_quadnerdle data/equations_8.txt   # optimal 1st guess (stratified, --no-stratify for plain)
./quadnerdle --len 8                      # interactive player
./bench_quadnerdle data/equations_8.txt   # benchmark (sampled distinct quadruples)
```

---

## Web UI

The static pages under `web/` run **in the browser only**: **partition** for all modes except Micro strategy choice; **Micro (5-tile)** adds **Bellman (optimal)** vs **partition** using `web/data/optimal_policy_5.bin`. There is no Python web server or `POST /api/step` in this UI.

```bash
# One-shot: partition JSON + Micro policy + esbuild bundle (needs pools in data/)
make prepare_web_deploy
# Same script: ./scripts/prepare_web_deploy.sh
# After TS-only changes: ./scripts/prepare_web_deploy.sh --web-only

# Manual steps (equivalent to full prepare_web_deploy):
make browser_partition_artifacts
make browser_partition_data_web
cd web && npm install && npm run build
# Optional: http://127.0.0.1:8123/ — npm run dev
```

- **Artifacts:** `make browser_partition_data_web` writes `web/data/partition/{classic,binerdle,quad}_nN/` (see [docs/PARTITION_BROWSER_ARTIFACTS.md](docs/PARTITION_BROWSER_ARTIFACTS.md)) from tracked `data/equations_{5,6,7,8,10}.txt`, runs `micro_policy_web` (uses committed `web/data/optimal_policy_5.bin` or copies from `data/optimal_policy_5.bin` after `make micro_policy`). Maxi (`n=10`) generates opening feedback buckets without `pool_full.json`, so the static UI can continue after the recommended first guess without committing generated bucket files.
- **Regression check:** `npm run validate:partition --prefix web` compares the browser partition engine to `./solver_json` (the binary is only used for that test, not by the UI).
- **Strategies (web):** Bellman = precomputed Micro policy; partition = browser partition engine for all lengths/modes.

### Deploying to Vercel (GitHub)

1. **Commit** source and small inputs: `data/equations_{5,6,7,8,10}.txt`, `web/data/optimal_policy_5.bin`, `web/src/**`, `Makefile`, `src/browser_partition_artifacts.cpp`, `scripts/prepare_web_deploy.sh`, `web/package*.json`, etc. Do **not** commit generated `web/data/partition/**` or `web/app.bundle.js` (they are gitignored; Vercel creates them at build time).
2. In Vercel: **Import** the repo → **Root Directory**: `.` (repository root) → Framework: **Other**. Either rely on [vercel.json](vercel.json) or set manually:
   - **Install Command**: `npm ci --prefix web`
   - **Build Command**: `bash ./scripts/prepare_web_deploy.sh`
   - **Output Directory**: `web`
3. The build image must provide **`g++` with OpenMP** (`-fopenmp`) for `browser_partition_artifacts`. If a Vercel image ever lacks it, use a **custom build image** or move artifact generation to GitHub Actions and deploy the prebuilt `web/` output.
4. Node **18+** matches `engines` in `web/package.json`.

---

## Common use cases

| Goal | Command |
|------|---------|
| Generate equations | `./generate --len N` or `./generate_maxi` |
| Best first guess | `./solve data/equations_N.txt` |
| Nerdle benchmark | `./bench_nerdle data/equations_N.txt` |
| Exact min E[guesses] (uniform prior) | `./optimal_expected data/equations_5.txt` (add `--no-simulate` to skip guess-count distribution) |
| Trace optimal vs entropy+v2 for one target | `./trace_target data/equations_5.txt '9*1=9'` |
| Partition policy (EV + exact guess distribution) | `./partition_report --pool data/equations_8.txt --tie-depth 6` (add `--no-exact-aggregate` to skip the slow full-pool walk) |
| Interactive Nerdle | `./nerdle --len 5\|6\|7\|8\|10` |
| Micro (5-tile) interactive | `./nerdle_micro` or `./nerdle --len 5` — strategy notes: [docs/MICRO_STRATEGY.md](docs/MICRO_STRATEGY.md) |
| Binerdle optimal 1st | `./solve_binerdle data/equations_6.txt` |
| Binerdle interactive | `./binerdle --len 6` or `--len 8` |
| Binerdle benchmark | `./bench_binerdle data/equations_6.txt` |
| Quad Nerdle optimal 1st | `./solve_quadnerdle data/equations_8.txt` |
| Quad Nerdle interactive | `./quadnerdle --len 8` |
| Quad Nerdle benchmark | `./bench_quadnerdle data/equations_8.txt` |
| Web solver UI | `make prepare_web_deploy` (serve `web/` over HTTP); TS-only: `./scripts/prepare_web_deploy.sh --web-only` |

---

## Detailed usage

### 1. Generate equations

**By default**, standalone 0 on the left-hand side is excluded (official Nerdle rules).

```bash
./generate --len 5
./generate --len 6
./generate --len 7
./generate --len 8
```

**Micro Bellman policy** (`bench_nerdle`, `solver_json`, web UI): after generating `data/equations_5.txt`, build the lookup table used for exact min-expected-guess play:

```bash
make micro_policy
```

Why Bellman, how ties are broken, and how this differs from the six-try-aware partition policy: **[docs/MICRO_STRATEGY.md](docs/MICRO_STRATEGY.md)**.

`bench_nerdle` takes **`--strategy bellman`** (default for Micro when the file exists), **`--strategy entropy`** for the v2 selector, or **`--strategy partition`**: among remaining candidate equations, maximize the number of distinct feedback patterns on **S**; among ties, maximize **P(solve within the tries left)** (uniform prior on **S**), then minimize **E[guesses]** under the same partition policy (computed recursively). Smallest index last. For pools larger than 128 equations, only the partition + index rule is used (no DP).

**Options:**
- `--len N` — Equation length, 5-8 (default: 8)
- `--allow-bare` — Include bare LHS (e.g. `18=18`); default: LHS must have ≥1 operator
- `--allow-standalone-zero` — Include equations with standalone 0 on LHS
- `--no-zero` — Exclude equations where the result is 0

**Maxi (10 tiles):**
```bash
make maxi_pools   # answer pool data/equations_10.txt (2,011,319) + guess list data/maxi_guesses.txt (2,197,321)
```
`make maxi_pools` runs `./generate_maxi --no-pointless-brackets` (2,036,124), then `scripts/filter_maxi_answers.py` drops shapes that never occur in the 1,372 official answers (bracketed negatives, left side without an operator, right side of 4+ digits), then downloads the guess list. Pointless brackets = removal yields same result (e.g. `(2)`, `(a+b)+c`); necessary ones like `3*(9+4)=39` are kept. `./generate_maxi` without the flag gives 2,102,375. Rules and evidence: [docs/MAXI_RULES.md](docs/MAXI_RULES.md); answer history: [data/answers/maxi_answers_history.tsv](data/answers/maxi_answers_history.tsv).

**Solve and benchmark Maxi:**
```bash
./solve data/equations_10.txt            # optimal first guess (may take a while)
./bench_nerdle data/equations_10.txt     # 6 tries, uses first eq as guess until solve is run
```

---

### 2. Optimal first guess (`solve`)

```bash
./solve data/equations_5.txt
./solve data/equations_8.txt
```

Finds the entropy-optimal first guess. Uses OpenMP for parallel computation.

---

### 3. Interactive Nerdle (`nerdle`)

Solver-assisted play for single-equation Nerdle. Play on [nerdlegame.com](https://www.nerdlegame.com/); enter your guess and the feedback (G/P/B) you received; the tool suggests the next guess.

```bash
./nerdle --len 5     # micro
./nerdle --len 6     # mini
./nerdle --len 7     # midi
./nerdle --len 8     # classic
./nerdle --len 10    # maxi (²³ brackets)
./nerdle --len 5 --strategy partition   # greedy max-feedback-partition (5, 6 and 10 tiles)
```

Defaults: the conservative strategy for 5-8 tiles, entropy for Maxi. For Midi and Classic the strategy is a committed decision tree (`data/{midi,classic}_conservative_tree.tsv`); if you type a different guess, the solver falls back to greedy partition and the worst-case guarantee no longer holds. `python3 scripts/replay_interactive.py N` plays every equation through `./nerdle`.

Press Enter to use the suggested guess, or type your own. Type `y` when you solve it. Requires `data/equations_N.txt` (run `./generate --len N` or `./generate_maxi` first).

---

### 4. Binerdle (`binerdle`)

Guess 2 Nerdle equations in 7 tries. **One guess per turn** applies to both; you get separate feedback for each equation. The two equations are always distinct. Uses stratified sampling when the candidate pair space is large.

```bash
./binerdle --len 6     # mini (6-tile equations)
./binerdle --len 8     # normal (8-tile equations)
./binerdle --len 8 --strategy partition
```

Enter feedback for each equation (G/P/B or `y` if correct). You can override the suggested guess by typing your own (same length); press Enter to use the suggestion. `--strategy partition` chooses from the union of the two remaining candidate sets and maximizes the chance of solving one board now and the other on the next guess; ties use canonical equation order.

---

### 5. Quad Nerdle (`quadnerdle`)

Guess 4 Nerdle equations in 10 tries. **One guess per turn** applies to all four; you get separate feedback for each equation. All 4 equations are always distinct. Uses stratified Monte Carlo for entropy when the candidate space is large.

```bash
./quadnerdle --len 8
```

Enter feedback for each of the 4 equations (G/P/B or `y` if correct). Recommended first guess: **1\*15-9=6** (Quad-optimal) or **43-27=16** (Binerdle optimal). Run `./solve_quadnerdle data/equations_8.txt` to recompute.

---

### 6. Benchmark (`bench_nerdle`)

```bash
./bench_nerdle data/equations_8.txt
./bench_nerdle data/equations_8.txt --selector v2   # default is v2
./bench_nerdle data/equations_10.txt --sample 5000   # Maxi: sample 5k (full ~1.8M takes hours)
./bench_nerdle data/equations_8.txt --selector v1    # legacy: 300-guess pool, 1-ply entropy only
./bench_nerdle data/equations_5.txt --strategy partition
```

Simulates the solver against all equations and reports mean/max guesses and distribution. **`--strategy`**: Micro defaults to **Bellman** when `data/optimal_policy_5.bin` exists; otherwise **entropy** with **`--selector v2`** (default): full guess pool (or candidate ∪ random sample for Maxi-sized sets), 1-ply entropy plus a small bonus when the guess is still a candidate, then a 2-ply tiebreak on the top finalists. **`v1`** reproduces the older subsampled-pool benchmark for comparison. **`--strategy partition`** uses the rule above (recursive P / EV tie-breaks when the equation pool has ≤128 entries).

---

### 7. Binerdle benchmark (`bench_binerdle`)

```bash
./bench_binerdle data/equations_6.txt   # mini, exhaustive n×n pairs
./bench_binerdle data/equations_8.txt   # normal, exhaustive n×n pairs
./bench_binerdle --strategy partition data/equations_6.txt
./bench_binerdle --strategy partition --sample 100000 --seed 42 data/equations_6.txt   # Monte Carlo
```

Simulates Binerdle with one shared guess per turn. Reports mean guesses and distribution. Turns = when both candidate sets are reduced to one equation each (same stopping rule as the benchmark loop). By default it runs **all** ordered pairs (i,j), including i=j; use **`--sample K`** for **K** Monte Carlo samples (uniform random i and j in `[0,n)` with replacement) and **`--seed S`** for a fixed RNG seed (default 42 when seed unset and sample mode is used).

**Partition strategy — Monte Carlo guess-count distribution** (representative; regenerate after changing `data/equations_*.txt`):

| Pool | Samples | Seed | Mean turns | Distribution (turns: count, %) | Fail 8+ |
|------|--------|------|------------|--------------------------------|---------|
| Mini 6 `data/equations_6.txt` (206 eq) | 100000 | 42 | 2.832 | 1:1509 (1.5%) · 2:38860 (38.9%) · 3:34910 (34.9%) · 4:24331 (24.3%) · 5:390 (0.4%) | 0 |
| Normal 8 `data/equations_8.txt` (~17.7k eq) | 15000 | 42 | 3.544 | 1:3 (0.0%) · 2:2285 (15.2%) · 3:4242 (28.3%) · 4:6676 (44.5%) · 5:1643 (11.0%) · 6:121 (0.8%) · 7:28 (0.2%) | 2 (0.01%) |

Commands used for the table:

```text
./bench_binerdle --strategy partition --sample 100000 --seed 42 data/equations_6.txt
./bench_binerdle --strategy partition --sample 15000  --seed 42 data/equations_8.txt
```

The Normal 8 run uses fewer samples because each pair is more expensive; the two failures in 15k samples are rare events (Monte Carlo noise around a small true failure rate).

---

**Guaranteed Binerdle (`binerdle_guarantee`).** Exact search over still-possible answer *pairs* (two different equations, one shared guess per turn, a board is done once guessed exactly). After the opening both boards share the same buckets, so the work splits into independent (bucket i, bucket j) subproblems solved in parallel. `--width 0` (default) tries every pool equation at every node, so "impossible" is a proof; `--width M` tries the M most promising guesses (remaining candidates and strong openers first, then the whole pool) to find strategies faster. Every found strategy is replayed as real games (all pairs for small pools, random pairs otherwise).

| Mode | Pairs | Min guaranteed | Opener | Mean (replay) | One fewer |
|------|-------|----------------|--------|---------------|-----------|
| Bi-mini (6) | 42,230 | **5** | `4*7=28` | 3.873 | impossible (exhaustive) |
| Binerdle (8) | 314,087,006 | **≤ 6** | `52-34=18` | 4.463 (200k sample) | 5 not found at width 20 |

```bash
./binerdle_guarantee --pool data/equations_6.txt --min
./binerdle_guarantee --pool data/equations_8.txt --tries 6 --opening 52-34=18 --width 20
./binerdle_guarantee --pool data/equations_6.txt --single   # cross-check: same search, one board
```

`--single` reproduces the single-board minimums found by `maxi_guarantee` (Micro 4, Mini 3, Midi 4).

---

### 8. Quad Nerdle benchmark (`bench_quadnerdle`)

```bash
./bench_quadnerdle data/equations_8.txt
./bench_quadnerdle data/equations_8.txt --sample 10000
./bench_quadnerdle data/equations_8.txt --single    # use 48-32=16 as first guess
./bench_quadnerdle data/equations_8.txt --binerdle  # use 43-27=16 as first guess
```

Simulates Quad Nerdle over **sampled distinct** quadruples (all 4 equations different). Default 5000 samples. Compare single vs Binerdle first guess with `--single` / `--binerdle`.

---

### 9. Maxi with an answer prior (`maxi_weighted`)

Official Maxi answers are not uniform over the pool. Weighting candidates by a prior fitted on past answers raised P(solved within 3) from 61.97% to 69.55% on 660 real answers from 2025-01-01 (mean 3.405 to 3.323). This is a replay tool; `./play maxi` does not use the prior yet. See [docs/MAXI_PRIOR.md](docs/MAXI_PRIOR.md).

### 10. nerdle.ie, 12 tiles (`nerdle_ie`)

```bash
make data/ie_12.tsv nerdle_ie   # 51,003,262 answers with exact probabilities, ~1.4 GB, ~1 min
./nerdle_ie                     # interactive; --strategy partition|entropy, --bench N
```

Mean about 3.5 guesses, no failures in 1,000 sampled games. See [docs/IE_RULES.md](docs/IE_RULES.md).

### 11. Extended variant (draft)

Our own variant with decimals, powers, factorials and absolute values. Only the rules and a reference counter (`scripts/ext_nerdle.py`) exist so far. See [docs/EXT_RULES.md](docs/EXT_RULES.md).

---

## Nerdle rules (summary)

- Each guess is a valid arithmetic equation
- Characters: `0-9`, `+`, `-`, `*`, `/`, `=`
- Exactly one `=`, with only a number to the right
- Standard order of operations (* and / before + and -)
- LHS must have at least one operator (no bare numbers like `18=18`)
- No standalone 0 on the LHS (0 may appear in 10, 20, etc., or on the RHS)
- Feedback: **G** = correct char, correct position; **P** = correct char, wrong position; **B** = char not in solution

---

## Dependencies

- **C++ compiler with OpenMP** — `clang++` with libomp (`apt install libomp-dev`, `brew install libomp`) is preferred; `g++` with `-fopenmp` works too
- **Node.js** (optional) — `cd web && npm install` to build the browser bundle (`esbuild`)

---

## Build

```bash
make -j4          # build all tools (uses clang++ if it can compile OpenMP, else g++)
make CXX=g++      # force a compiler
make clean        # remove binaries
```

Clang 18 builds ran 1.05–1.9× faster than GCC 13 builds here with identical output (largest gains in per-pair feedback code: `solve` 2.8 → 1.4 s, `partition_report` Maxi tie_depth 6 14.1 → 10.1 s; already-vectorized batched loops gain ~5–10%).

---

## Optimal first guesses (precomputed)

These tables describe the entropy, Bellman and greedy partition strategies used by `solve`, `bench_nerdle` and `partition_report`. `./play` uses the conservative openers at the top of this file for 5-8 tiles.

**Nerdle (single):**

| Length | First guess | Entropy |
|--------|-------------|---------|
| 5 (micro) | 3+2=5 | Precomputed Bellman policy (`data/optimal_policy_5.bin`; see `make micro_policy`) |
| 6 (mini) | 4*7=28 | 5.82 bits |
| 7 (midi) | 4+27=31 | ~8.26 bits |
| 8 (classic) | 48-32=16 | 9.78 bits |
| 10 (maxi) | 56+4-21=39 | 1-ply entropy: run `./solve data/equations_10.txt` (bits depend on the generated pool) |

**Binerdle (pair space, distinct equations):**

| Length | First guess | Notes |
|--------|-------------|------|
| 6 (mini) | 4*7=28 | Same as single |
| 8 (normal) | 43-27=16 | Slightly better than 48-32=16 for distinct pairs |

**Quad Nerdle (quad space, len 8):**

| First guess | Notes |
|-------------|-------|
| 1\*15-9=6 | Quad-optimal (stratified MC) |
| 43-27=16 | Binerdle optimal; very close |
| 48-32=16 | Single Nerdle optimal; very close |

Run `./solve_quadnerdle data/equations_8.txt` to recompute. **All 4 equations are always distinct** (space = P(n,4) = n×(n-1)×(n-2)×(n-3), not n⁴). Uses **adaptive strategy** with stratified sampling and a 200k-quad tiebreaker when the top 2 are within 0.02 bits. Use `--no-stratify` for plain random sampling.

**Benchmark stats (lengths 5–10, entropy v2 / Bellman):** `bench_nerdle` uses **precomputed Bellman** for Micro (len 5) when `data/optimal_policy_5.bin` is present; other lengths use **v2** (full equation pool + 2-ply; see `src/nerdle_core.hpp`).

| Length | EV guesses | 2 guesses | 3 guesses | 4 guesses | 5 guesses |
|--------|------------|-----------|-----------|-----------|-----------|
| 5 (micro) | 2.94 | 23.6% | 57.5% | 16.5% | 1.6% |
| 6 (mini) | 2.64 | 35.4% | 63.6% | 0.5% | 0% |
| 7 (midi) | 3.08 | 6.1% | 79.6% | 14.3% | 0% |
| 8 (classic) | 3.03 | 7.6% | 81.4% | 11.0% | 0.006% |
| 10 (maxi) | ~3.43 | — | — | — | — |

*Rows 5–8: full equation lists. Maxi: 500-equation random sample (`--selector v2`; sampling uses `--sample` with fixed shuffle seed 42). A 5k-sample v1 run on Maxi was ~3.65 EV; v2 is slower on Maxi—use `--sample`.*

**Partition policy** (greedy max distinct feedbacks; with `tie_depth` ≥ 1, refine ties by recursive “solve in 1, 2, …” comparison — the same engine as `./partition_report`). The table is the **exact aggregate** from `./partition_report --pool data/equations_N.txt --tie-depth 6` (full pools; root model and exact sections match). `tie_depth=6` is high enough in practice for strong tie resolution on these pools. The **first guess** column is the policy pick at the root (not necessarily the entropy-optimal row in the `solve` table above).

| Length | First guess (partition) | Mean guesses | 1 | 2 | 3 | 4 | 5 | 6 | fail in 6 |
|--------|------------------------|-------------|---|---|---|---|---|---|---|
| 5 (micro) | 3+2=5 | 2.961 | 1 | 31 | 74 | 15 | 5 | 1 | 0 |
| 6 (mini) | 4*7=28 | 2.641 | 1 | 74 | 129 | 2 | 0 | 0 | 0 |
| 7 (midi) | 6+25=31 | 3.138 | 1 | 611 | 4756 | 1107 | 140 | 38 | 8 |
| 8 (classic) | 52-34=18 | 3.048 | 1 | 1702 | 13544 | 2410 | 60 | 6 | 0 |
| 10 (maxi) | 56+4-21=39† | 3.447 | 1 | 25028 | 1160996 | 870997 | 42190 | 2747 | 416 |

*Columns 1–6: number of equations solved in exactly that many guesses; **fail in 6**: not solved within six tries (bucket 7 in tool output).*

*†Maxi: exact aggregate for the **~2.1M** pool is computed with a **fixed root opening** (same first guess as the partition policy, `--opening`); the tool skips building a full root n×n feedback matrix, buckets secrets by the opening’s feedback, then runs per-bucket subproblems. Progress on stderr estimates wall time. Example (representative; pool size **2102375**):*

```text
  [progress] fixed-opening buckets: 24750/25029  elapsed_s=33.89  rate_buckets/s=730.2  eta_s(rough)=0.382
  [progress] fixed-opening buckets: 24875/25029  elapsed_s=34.01  rate_buckets/s=731.5  eta_s(rough)=0.211
  [progress] fixed-opening buckets: 25000/25029  elapsed_s=34.17  rate_buckets/s=731.6  eta_s(rough)=0.0396
  [progress] fixed-opening buckets: 25029/25029  elapsed_s=34.32  rate_buckets/s=729.3  eta_s(rough)=0

--- Exact aggregate over all 2102375 secrets (same policy; no sampling) ---
First guess in walk: 56+4-21=39  (root from --opening)
Mean total guesses: 3.447233248
Exact distribution: 1:1 2:25028 3:1160996 4:870997 5:42190 6:2747 7:416
  (bucket 7 = not solved in 6): 416
Exact-aggregate wall time: 34.57156782 s
```

```bash
./partition_report --pool data/equations_10.txt --tie-depth 6 --opening '56+4-21=39'
```

*Use `./bench_partition_aggregate` for the same binary and flags as `partition_report` (e.g. `--progress` for long runs). For very large pools, `--no-exact-aggregate` prints only the root model (EV, rounded distribution) without walking the full tree. If RAM is tight on Maxi, `--no-child-tables` skips per-bucket n×n feedback tables (slower, less memory).*

**Maxi — unique‑symbol cascade (record).** A separate, heavy search (`cascade_9_to_4` style: restrict legal first guesses to equations that use at most **K** distinct tile symbols, then take the one with the largest **partition count** — distinct feedbacks vs the full Maxi pool). Off‑cloud batch output saved here so the numbers are not re-derived later:

| K (max distinct symbols) | max_partitions | Equation |
|---------------------------|---------------|----------|
| 4 | 5478 | `25+5+22=52` |
| 5 | 9161 | `22+1+21=44` |
| 6 | 12321 | `244-211=33` |
| 7 | 15593 | `42+2-11=33` |
| 8 | 18557 | `46+2-12=36` |
| 9 | 21678 | `48+2-14=36` |

The **K = 10** (full symbol diversity) winner matches the max‑partition first guess from this repository — `kMaxiPartitionFixedOpening` in `src/partition_greedy.hpp` (`56+4-21=39`) and `./partition_report --pool data/equations_10.txt --tie-depth 6` on the generated pool. So the cascade and the in‑repo partition policy agree at the top level; the table above is the intermediate rungs (K = 4 … 9) only.

**Maxi — guaranteed solve in 6 (`maxi_guarantee`).** Greedy partition (tie_depth 0) after `56+4-21=39` misses 508 equations (416 at tie_depth 6). `./maxi_guarantee` walks each opening-feedback bucket and, wherever the greedy subtree would run out of tries, backtracks: other candidate guesses first, then any pool equation (normal mode). Each node where it departs from greedy is written as an override; `data/maxi_guarantee_overrides.tsv` (425 lines) is the result for the committed pool.

```bash
make maxi_guarantee
./maxi_guarantee --overrides data/maxi_guarantee_overrides.tsv   # search (~3 s, 4 threads with AVX2)
./maxi_guarantee --verify data/maxi_guarantee_overrides.tsv      # independent replay of every secret
```

| Policy | Mean guesses | 1 | 2 | 3 | 4 | 5 | 6 | fail in 6 |
|--------|-------------|---|---|---|---|---|---|---|
| greedy + overrides | 3.4415 | 1 | 24688 | 1121331 | 821814 | 39499 | 3986 | **0** |

Override format: `<feedback after guess 1> … <feedback after guess k>` TAB `<guess k+1>`; any node not listed plays greedy (max distinct feedbacks among remaining candidates, lowest pool index on ties). The overrides are tied to this exact pool file and its order — regenerate them after changing `data/equations_10.txt`. Candidate-only play (`--hard-mode`: every guess must be a remaining candidate, stricter than Nerdle's hard mode) cannot be guaranteed with this opening: an exhaustive candidate search leaves 18 buckets (201 equations) unsolved, e.g. `56/7+11=19, 56/7+51=59, …, 56/7+91=99`.

Variants (all verified with `--verify`; pass the same `--tries` when verifying):

| Run | Guarantee | Solved within 3 | Mean |
|-----|-----------|-----------------|------|
| `--tries 6` (default, `data/maxi_guarantee_overrides.tsv`) | 6 | 1,146,020 (56.98%) | 3.4415 |
| `--tries 5` | **5** | 1,146,020 (56.98%) | 3.4411 |
| `--max-three --three-sample 20000` (`data/maxi_three_overrides.tsv`) | 6 | **1,203,496 (59.84%)** | 3.4119 |

`--tries 4` was not reached: the search leaves every opening bucket of ~1,100+ secrets unsolved. `--max-three` picks guess 2 to maximize its feedback classes (= secrets solved by guess 3) over the bucket's candidates plus a fixed random pool sample, keeping the tries guarantee; on the previous 2,102,375 pool a 2,000 sample gave 57.39% and 20,000 gave 59.03% (~20 s on the current pool), and the full pool would be ~100× the 20k cost.

**Smallest guarantee per mode (normal mode: any pool equation may be guessed).** `maxi_guarantee` works for any length (`--pool data/equations_N.txt`); `--opening search` tries openers by partition count and stops at the first that solves every equation within `--tries`, and `--exhaustive` lifts every search limit so that "no opener works" is a proof.

| Mode | Pool | Min guaranteed | Opener | Mean | Proof that one fewer fails |
|------|------|----------------|--------|------|---------------------------|
| Micro (5) | 127 | **4** | `5-1=4` | 2.961 | exhaustive, 3 tries |
| Mini (6) | 206 | **3** | `28/7=4` | 2.646 | exhaustive, 2 tries |
| Midi (7) | 6,661 | **4** | `6+25=31` | 3.124 | exhaustive, 3 tries (12 s) |
| Classic (8) | 17,723 | **4** | `52-34=18` | 3.047 | exhaustive, 3 tries (81 s) |
| Maxi (10) | 2,102,375 | **≤ 5** | `56+4-21=39` | 3.448 | 4 not found (below) |

```bash
./maxi_guarantee --pool data/equations_8.txt --opening search --exhaustive --tries 3   # proof: none
./maxi_guarantee --pool data/equations_8.txt --opening 52-34=18 --tries 4 --overrides /tmp/c4.tsv
./maxi_guarantee --pool data/equations_8.txt --opening 52-34=18 --tries 4 --verify /tmp/c4.tsv
```

"Exhaustive" covers guesses from the pool file only; the game also accepts some equations the pool excludes as answers (e.g. lone zeros), which could only help. Maxi in 4 after `56+4-21=39`: in the largest bucket (3,614) the best sampled guess 2 leaves classes of 105, 68, 62, … that no single pool equation separates — mostly bracket placements of one equation (`18-(7*2)=4`, `18-(2*7)=4`, `18-(2)*7=4`, …), so a pool without pointless brackets is the first thing to try. Follow-up: with a cleaned answer pool, `--guesses` (full guess list) and `--cores` (unseparable-core learning), two buckets of `56+4-21=39` are **proven** to have no 3-guess finish, so that opening cannot guarantee 4. See [docs/MAXI_FOUR_GUESSES.md](docs/MAXI_FOUR_GUESSES.md).

**Batched feedback (`src/feedback_batch.hpp`).** Search loops score one guess against many secrets, so secrets are stored tile-major in blocks of 32 and one guess tile is compared against 32 secrets per vector instruction (AVX2, chosen at run time; ~3.5 ns per pair vs ~30 ns for `compute_feedback_packed`). CPUs without AVX2, and non-x86 builds, fall back to the per-pair routine with identical results; `NERDLE_NO_BATCH=1` forces the fallback for testing. Used by `maxi_guarantee` and `maxi_first_partition_sweep` (4-symbol rung: 6.5 s → 1.2 s).

---

## Why different games favour different first guesses

**Single Nerdle** maximizes H(fb) — how evenly the guess partitions the solution space. A guess like `48-32=16` is optimal because it creates many distinct feedback patterns with similar probability.

**Binerdle** maximizes H(fb₁, fb₂) over *pairs* of equations. This equals H(fb₁) + H(fb₂|fb₁). A guess that’s good for single might induce correlated feedback when applied to two equations (similar equations → similar feedback). `43-27=16` is slightly better than `48-32=16` for pairs because it tends to produce more *independent* feedback across the two slots — knowing fb₁ gives less information about fb₂.

**Quad Nerdle** maximizes H(fb₁, fb₂, fb₃, fb₄). We want each successive conditional entropy H(fbₖ|fb₁…fbₖ₋₁) to stay high. A guess that “spreads out” feedback across equations with different structure (operators, digits, result size) is better for Quad: it reduces correlation between the four patterns. A guess optimal for single might cluster too much feedback into a few joint patterns when applied to four diverse equations.

---

## Stratified sampling

Plain Monte Carlo can undersample certain equation families (e.g. division-heavy or small-result equations). **Stratified sampling** classifies each equation by type (operator mix + result magnitude bucket) and samples proportionally from each stratum. This yields lower variance and a more stable ranking of guesses. Used in:

- **solve_quadnerdle** — for finding the optimal first guess (use `--no-stratify` to disable)
- **quadnerdle** — for subsequent guesses when the candidate space exceeds 50k
- **binerdle** — for subsequent guesses when the pair space exceeds 50k

Implementation uses 16 strata and proportional allocation.

---

## Hardest equations (most guesses to solve)

None require 6 guesses; these take the maximum (5 for len 5/7/8/10, 4 for len 6):

| Length | Max guesses | Equations |
|-------|-------------|-----------|
| 5 (micro) | 5 | `1*5=5`, `5/5=1`, `9*1=9`, `9/1=9` |
| 6 (mini) | 4 | `12-9=3` |
| 7 (midi) | 5 | `13*1=13`, `13/1=13`, `25-25=0`, `25/25=1`, `37/37=1`, `50/50=1`, `63*1=63`, `63/1=63`, `69/69=1`, `93-91=2`, `93-92=1`, `99/99=1` |
| 8 (classic) | 5 | `12-7-4=1`, `14-7-5=2`, `14/1/7=2`, `17+40=57`, `17-7-7=3`, `39+20=59`, `40+48=88`, `66-16=50`, `7/21*9=3`, `9*1*8=72`, `9+6+8=23`, `9+7+5=21` |
| 10 (maxi) | 5 | *(from 5k sample; full list not computed)* |