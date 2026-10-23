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
