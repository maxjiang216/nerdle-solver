# Hand-off: what the cloud session could not do

Work on branch `claude/funny-mendel-4pwus6` (PR #23) ran in a sandbox with restricted network
access and 4 CPU cores. This lists what was blocked or cut short, so it can be picked up locally.

## Resolved locally (2026-10-22)

The network items and pool questions are done; see [MAXI_RULES.md](MAXI_RULES.md).

- All 1,372 official Maxi answers scraped: [maxi_answers_history.tsv](maxi_answers_history.tsv).
  Every one is in the pool; none starts with `(`, has a bracketed negative, a pointless bracket, or
  a right side of 4+ digits.
- Guess validity, the evaluator's unary-minus behaviour, and the exact commutative-answer rule
  were read from the game's JavaScript.
- `data/equations_10.txt` is now the answer pool (2,011,319; `make maxi_pools`). The guess list
  (2,197,321, every line game-valid) is `data/maxi_guesses.txt` via `scripts/fetch_maxi_guesses.sh`;
  pass it to `maxi_guarantee --guesses`.
- The `-5²` parser bug only affected bracketed negatives, which the answer filter drops. The
  generator itself is not fixed.
- `data/maxi_*_overrides.tsv` were rebuilt and verified on the new pool (README numbers updated).

## Cut short by compute or time

| Question | Status | Notes |
|---|---|---|
| Binerdle (8) in 5 | open | `binerdle_guarantee --tries 5 --opening 52-34=18 --width 0` timed out at 50 min. Needs proven-impossible caching per bucket pair and largest-first fail-fast. |
| Maxi in 4, other openings | open | One bucket proof ~70 min on one thread (`maxi_guarantee --cores`). Parallelizing the cover loop within a bucket is the next speedup. Best candidates by largest bucket: `35-8+67=94`, `37-8+65=94` (2,400). |
| Maxi in 4, commutative wins | not started | Rule now known (MAXI_RULES.md); only the win check changes. |
| Maxi max-three over the full pool | estimated ~1.8 h | Only 2k and 20k pool samples were run (57.39%, 59.03% solved by guess 3). |
| Full 10-symbol opener sweep on `data/equations_10.txt` | not run | ~5 min with batched feedback. |

## Not tested on other hardware

- The batched feedback (`src/feedback_batch.hpp`) runs only on x86 with AVX2 (checked at run
  time). ARM (Apple Silicon) uses the per-pair fallback; a NEON version was not written.
  AVX-512 (64 lanes) is not used.
- Clang builds need libomp (`libomp-dev`, `brew install libomp`); the Makefile falls back to
  `g++` otherwise. macOS builds were not tried.

## Not done

- The interactive CLI and web UI do not read the override files (`data/maxi_*_overrides.tsv`).
- No guarantee search for Quad Nerdle.

## Answer prior (in progress, 2026-10-22)

`scripts/maxi_prior.py` builds a prior over the answer pool from the answer history and scores it
walk-forward: each day from 2024-01-01 is predicted from earlier days only, as bits =
-log2 P(answer). Tuned on 2024, tested on 2025-01..2026-10. Uniform over the pool = 20.940 bits.

| Model (`backtest` / `backtest_hier`) | Test bits | Gain vs uniform |
|---|---|---|
| Uniform | 20.940 | 0 |
| Shape counts (numbers -> N), smoothed toward pool share, alpha 400 | 19.877 | 1.06 |
| + number features (rhs size, operand size, operand 1, distinct digits), plain naive Bayes | 20.005 | 0.94 |
| same, raked (5 passes) | 19.889 | 1.05 (tie with shape) |
| + digit-shape (`DD-D+D=DD`) within shape | no gain (best beta = inf) | |
| **Shape counts smoothed toward a raked naive Bayes over 16 structural features, alpha 6400, eps 0.05** | **19.707** | **1.23** |
| same with plain naive Bayes (0 passes) | 19.903 | 1.04 |

All mixed with eps × uniform(pool) so no answer has zero probability (worst day ~23.7 bits).

Findings:
- Number features within a shape add nothing: their enrichment in the trends report is the shape
  effect seen again (10 tiles fix the number sizes per shape).
- The 16 structural features (`STRUCTURAL` in the script: operator count, which operators, mixing,
  brackets, powers) overlap heavily, so plain naive Bayes double-counts and loses to shape counts;
  raking (iterative proportional fitting: rescale each feature's multiplier until the model's share
  matches the answers' share, repeat) fixes that and is the best model so far.
- "Raked naive Bayes" = same product-of-multipliers form, multipliers fit by raking (a max-entropy /
  log-linear model). Plain naive Bayes is one pass from 1.

Digit presence (`backtest_digits`, "digit d present" for 0-9 as within-shape features): no gain,
-0.002 ± 0.008 bits/day. Fitted multipliers are all x0.85-0.97 (fewer distinct digits overall, which
shape already captures); no single digit stands out. Raking now updates the score incrementally.

Operator order and bracket position (`backtest_order`, shape-level raking, same 16-feature base plus
extras; test gain over uniform / difference vs base16 in bits/day):

| Added to the 16 | Gain | vs base16 |
|---|---|---|
| nothing (base16) | 1.228 | 0 |
| first and last operator | 1.227 | -0.001 ± 0.008 |
| full operator order | 1.175 | -0.053 ± 0.019 |
| bracket position (starts / ends with a bracket) | 1.223 | -0.004 ± 0.011 |
| bracket position + operators inside the bracket | 1.014 | -0.213 ± 0.038 |
| all of the above | 1.176 | -0.052 ± 0.019 |

None helps. The `*-` vs `-*` difference in the trends report is already explained by the base
features; categorical features with many values (operator order, bracket contents) overfit ~1,000
days. The structural model is done at 16 features.

Solver replay (`src/maxi_weighted.cpp`, `make maxi_weighted`): opening `56+4-21=39`; guess 2 and guess >= 4
are the pool equation maximising the weighted chance of being solved by the next guess (sum over its
feedback classes of the largest weight in the class), guess 3 is the heaviest candidate. With equal
weights this is the equal-weighting baseline. Weights come from `python3 scripts/maxi_prior.py export`
(fit on answers before 2025-01-01; `cache/maxi_prior_2025-01-01.f32`). Test days are the 660 real
answers from 2025-01-01, replayed exactly (non-commutative win check; commutative mode not done).

Run `maxi_weighted_2025` (started 2026-10-22; log `runs/maxi_weighted_2025.log`, per-day
`runs/maxi_weighted_2025_per_day.tsv`):
`./maxi_weighted --weights cache/maxi_prior_2025-01-01.f32 --tests docs/maxi_answers_history.tsv --from 2025-01-01 --per-day runs/maxi_weighted_2025_per_day.tsv`
Check in the log: P(<=2), P(<=3), mean guesses for "equal weights" vs "prior"; the days-solved-only-by
counts (paired comparison); the prior model's own predicted P(<=3) vs the observed one (calibration).
A 22-day smoke test (October 2026, tiny buckets) showed nothing usable.

Result (13 min; log `runs/maxi_weighted_2025.log`, per-day `runs/maxi_weighted_2025_per_day.tsv`, both
untracked). 660 real answers from 2025-01-01, opening `56+4-21=39`:

| Policy | P(<=2) | P(<=3) | P(<=4) | Mean | Max | >6 |
|---|---|---|---|---|---|---|
| Equal weights | 0.76% | 61.97% | 96.82% | 3.405 | 5 | 0 |
| Prior | 0.45% | **69.55%** | 97.88% | **3.323** | 6 | 0 |

Paired: 85 days solved by guess 3 only by the prior policy, 35 only by equal weights. P(<=2) is noise
(prior 3 days, equal weights 5 of 660). The printed "prior model's own P(<=3)" of 99.74% does not
match the observed 69.55%; it is probably a bug in how that line is computed (J/W of the cached
guess-2 choice, with one-candidate buckets counted as 1), not in the replay. Check before trusting it.

Next:
1. Investigate the 99.74% predicted-P(<=3) line. Choose the opening with the prior (still fixed at
   `56+4-21=39`), add the commutative win check, and replay with a walk-forward prior. Original plan: replay real days with prior-weighted guessing vs uniform, scoring P(<=2),
   P(<=3), EV, in both commutative modes (game rule in MAXI_RULES.md). Model it on
   ~/projects/wordle_solver (`weighted_three_solver.cpp`, `backtest_weighted_three.py`).
2. Commutative mode only changes the win check; twin classes can be built from the rule.

## Conservative strategy for Micro / Mini / Midi / Classic (2026-10-23 to 24)

Nothing here is committed yet. `./play` is the new entry point (below).

### Objective ("conservative")

Minimise the worst case first, then the number of equations needing that many guesses, then the next
level down, and so on: lexicographic minimisation of (#solved in exactly 6, 5, ..., 2, 1 guesses).
The histogram determines the mean, so the mean is never a separate tie-break. Any pool equation may be
guessed (not only remaining candidates). With a worst-case target of 4 this is the same as: maximise
the number solved within 3 guesses, then within 2.

### Results (all exact for the stated opener; the openers were searched over ALL pool openers)

| Mode | Pool | Opener | Worst | Mean | 2 | 3 | 4 | How |
|---|---|---|---|---|---|---|---|---|
| Micro | 127 | `5-1=4` (unique optimum) | 4 | 2.9449 | 26 | 79 | 21 | `conservative_optimal`, full bitmask DP |
| Mini | 206 | `28/7=4` (unique optimum) | 3 | 2.6456 | 71 | 134 | - | same |
| Midi | 6,661 | `26-19=7` | 4 | 3.0779 | 332 | 5,475 | 853 | `conservative_tree --search` |
| Classic | 17,723 | `46+32=78` | 4 | 3.0254 | 1,135 | 15,000 | 1,587 | same |

Compared with what `./play` used before: Micro Bellman had mean 2.9449 but one equation (`1/1=1`)
needing 5; Mini min-mean had mean 2.6408 with two needing 4; Midi partition was 3.139 with 8 failures
in 6; Classic partition was 3.0476 with 66 needing 5 or 6. Other openers for reference:
Midi `6+25=31` 4:868 (mean 3.0724), `5+26=31` 4:864, `7+19=26` 4:855; Classic `52-34=18` 4:1,652 (mean 3.0210).
The best opener minimises the number needing 4 guesses, which costs a little mean (+0.005 Midi, +0.004 Classic).

Verification, all with 0 failures: every equation replayed through the real `./nerdle` with
`scripts/replay_interactive.py N` (Micro 2.9449, Mini 2.6456, Midi 3.0779, Classic 3.0254, distributions
equal to the solver's), and an independent Python walk of each tree file.

### Files and tools

- `play <mode|N>`: builds incrementally (`make`) and starts the interactive solver. Modes micro|5, mini|6,
  midi|7, classic|8, maxi|10, binerdle-mini, binerdle, quad. Extra args go to the solver.
- `src/conservative_optimal.cpp` (`make conservative_optimal`): exact DP over bitmask states for pools of
  at most 256 equations. Writes `data/conservative_policy_{5,6}.bin` (real `make` file targets; the old
  `micro_policy`/`mini_policy` targets are phony and rebuild every time, which is why `play` no longer
  calls them). The interactive solver reads these for Micro/Mini.
- `src/conservative_tree.cpp`: exact solver for larger pools given an opening guess. Buckets (secrets with
  the same opening feedback, at most 256 each) are independent, so each is solved by DP and the histograms
  add. Writes the decision tree (`<feedback path>` TAB `<guess>`) as `data/{midi,classic}_conservative_tree.tsv`
  (1,037 and 2,464 nodes); `nerdle_interactive.cpp` plays it while the user takes the suggested guesses and falls
  back to greedy partition (tie depth 0) otherwise. Not in the Makefile yet. Build with
  `g++ -O3 -march=native -std=c++17 -fopenmp -I src -o conservative_tree src/conservative_tree.cpp`.
  Modes: `--opening EQ --out TREE` (one opener), `--search K [--min-distinct D] [--skip-distinct D]
  [--baseline EQ] [--cutoff C] [--target 4] [--log-secs 180] [--out TREE]` (opener search),
  `--lb-stats K` (bound vs true slot-4 count), `--gcache` (shared set cache, off by default).
- `scripts/replay_interactive.py N [limit]`: plays every equation through `./nerdle --len N`.
- `scripts/fetch_answers.py <micro|mini|midi|classic> [first-date]`: scrapes past answers from
  `nerdlegame.com/answers/<game>/<game>-nerdle-answer-YYYY-MM-DD.html` (never today or later; resumable;
  retries because DNS flaked). `scripts/maxi_prior.py` now takes `--game classic`.
- `Makefile`: `nerdle` is built with `-fopenmp` now; the Midi tree needs `data/midi_conservative_tree.tsv`.

### The lower bound used to search all openers (exact, not an approximation)

With worst-case target 4, the first criterion is the number of secrets needing a 4th guess. For an opener's
bucket B of size k: guess 2 is the same for the whole bucket, so guess 3 is shared inside each of its
feedback classes and can finish at most one secret per class (and guess 2 finishes a secret only if it is itself
in B, as its own class). So at least `k - max over guesses of class count on B` secrets need a 4th guess;
sum over buckets. Never above the true count (checked: 38 midi openers, within 4-8%; classic within ~1%).
An opener whose bound exceeds the best known count loses on the first criterion, so it is discarded unsolved;
openers are tried in increasing bound order. Partial sums are valid too (terms are >= 0), so the bound
computation aborts per opener once it passes the cutoff. Ties (bound equal to the best) are not pruned.

Assumptions: an answer matches only by exact equation (the game may also accept commuted equivalents; only
modelled for Maxi, see MAXI_RULES.md); guesses are the pool in `data/equations_N.txt`; buckets above 256
secrets cannot be solved (none occurred).

### Runs (logs in `runs/<name>.log`, untracked)

| Run | What | Outcome |
|---|---|---|
| `midi_all_openers` | `conservative_tree --pool data/equations_7.txt --search 7000 --baseline 6+25=31 --target 4 --out data/midi_best_tree.tsv` | 6,631 of 6,662 pruned by bound, 31 solved, 0 unresolved; best `26-19=7` (2:332 3:5475 4:853). Bounds 155 s |
| `classic_openers_distinct` | `--pool data/equations_8.txt --search 20000 --min-distinct 8 --baseline 52-34=18 --target 4` | 3,329 of 3,332 pruned, 3 solved; best `46+32=78`. Bounds 1,228 s (machine heavily loaded) |
| `classic_rest` | `--search 20000 --skip-distinct 8 --baseline 46+32=78 --cutoff 1587 --target 4 --log-secs 180` | all 14,392 repeated-symbol openers have bound > 1,587; none can beat `46+32=78`. Bounds 879 s |
| `replay_midi_best`, `replay_classic_best` | `python3 scripts/replay_interactive.py 7` / `8` | match the solver exactly, 0 fails |

### Performance journal for `conservative_tree` (what to reuse)

Largest Midi bucket (131 secrets): 204 s at first, 5.5 s after exact pruning and class masks. Full Midi
tree for one opener: 88 s -> about 1.1 s with 20 threads (7.0 s single-thread pinned to a P-core). Classic
one opener: about 50 s under load (420 CPU-s). Things that helped: restricting to guesses that can reach the minimum
worst case with a yes/no feasibility test (exact), branch and bound on partial histograms, splitting a state by
a guess as `class_mask & state_mask` over precomputed per-guess class masks, merging guesses with identical
bucket partitions and dropping dominated non-secret guesses (a guess whose bucket partition is refined by
another's), a label-based path for states of 16 or fewer secrets, a closed form for 2 secrets, pair-separation
bitsets (one AND answers "does any guess separate this whole state?"), one bucket per thread. Time is almost
entirely in small states (sizes 2-24 are about 95%).
Things that did not help: inheriting the parent's scan list (16% slower), AVX2 pair-bitset build, stamped-table
grouping, a shared set cache across openers (105 s vs 113 s on 30 openers), pool-wide or theme-level dominance
(Midi: 6,661 of 6,661 guesses survive pool-wide, Classic 17,723 of 17,723; a 300-800 secret theme prunes 0-21%; only
bucket-sized sets of about 100 secrets prune about 75%), merging guesses that differ only in symbols absent from
a bucket (at most about 2x). `perf` needs `kernel.perf_event_paranoid` lowered (it was 4; set to 1 by hand for this
session). The CPU is hybrid, so pin single-thread timings with `taskset -c 0`.

### Answer histories (docs/*_answers_history.tsv, untracked)

classic 1,723 rows (2022-01-23..2026-10-22, 11 dates failed on DNS; seeded from ggrecon.com's archive, filtered to
valid classic equations, then completed from nerdlegame.com; ggrecon game numbers are one lower than nerdlegame's and
17 of its lines had truncated answers), micro 1,510, mini 1,737, midi 1,734 (3 dates failed). Findings so far:
- Classic is almost uniform: the best shape-level prior (`maxi_prior.py backtest_hier --game classic`) gains only
  about 0.09 bits/day over uniform (Maxi: 1.23). Not wired in anywhere.
- Classic answers never repeat: 1,585 distinct of 1,590 (5 repeated pairs; about 71 expected if drawn with
  replacement). Excluding past answers is worth about log2(17723/16133) = 0.14 bits. Not implemented (decided to do it later).
  Repeat rates for micro/mini/midi were not analysed.

### Open items

1. `README.md` still describes the old strategies (entropy v2 / partition defaults) and the old Micro/Mini policy files.
2. Done: `conservative_tree` has a Makefile rule (`make conservative_tree`) and both new tools are git-ignored; the
   numbered scratch binaries were deleted (`runs/conservative_tree_v*` hold copies of the versions used for the runs).
3. Commutative-answer rule for Classic/Midi: check the game, then model it (win check and the lower bound both change).
4. Exclude previously used answers (needs the history files; also enables it for Micro/Mini/Midi once repeat rates are known).
5. Maxi: interactive prior-weighted solver (see the section above) and, with the faster tree tool, a conservative
   strategy per opener for Maxi buckets (pool is far above 256 per bucket, so the mask size needs raising).
6. Only the suggested guesses keep the guarantee: if the user types their own guess the solver falls back to greedy partition.
7. Not part of this work, from the other session that was running at the same time (nerdle.ie, up to 12 tiles):
   `src/nerdle_core.hpp` has a one-line `case 12` feedback specialization and `docs/IE_RULES.md` describes that clone.
   Left untouched; commit them separately from the conservative-strategy changes.

## nerdle.ie 12-tile (2026-10-24)

Rules, generator and tools: [IE_RULES.md](IE_RULES.md). Pool `data/ie_12.tsv` (51,003,262 answers,
exact probabilities) from run `gen_ie12` (`./generate_ie --len 12`, ~1 min).
Run `ie12_partition_bench` (`./nerdle_ie --bench 1000`, partition, opener `3*8/2+7-5=14`, answers
sampled from the true distribution): mean 3.505; 2:9 3:505 4:458 5:28; no failures.
Entropy mode (opener `2*4+6+8-3=19`, bits-per-guess 4, run `ie12_bpg`): mean 3.487; 2:4 3:524
4:453 5:19. Later rows of `ie12_bpg` ran a rebuilt binary (partition default) and are not valid.
