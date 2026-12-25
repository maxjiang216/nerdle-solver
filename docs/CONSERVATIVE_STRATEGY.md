# Conservative strategy for Micro / Mini / Midi / Classic (2026-10-23 to 24)

The strategy `./play` uses for the 5-8 tile single-equation games.

## Objective ("conservative")

Minimise the worst case first, then the number of equations needing that many guesses, then the next
level down, and so on: lexicographic minimisation of (#solved in exactly 6, 5, ..., 2, 1 guesses).
The histogram determines the mean, so the mean is never a separate tie-break. Any pool equation may be
guessed (not only remaining candidates). With a worst-case target of 4 this is the same as: maximise
the number solved within 3 guesses, then within 2.

## Results (all exact for the stated opener; the openers were searched over ALL pool openers)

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

## Files and tools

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
  back to greedy partition (tie depth 0) otherwise. Both trees are committed; rebuild with
  `./conservative_tree --pool data/equations_7.txt --opening 26-19=7 --out data/midi_conservative_tree.tsv` and
  `./conservative_tree --pool data/equations_8.txt --opening 46+32=78 --out data/classic_conservative_tree.tsv`.
  Modes: `--opening EQ --out TREE` (one opener), `--search K [--min-distinct D] [--skip-distinct D]
  [--baseline EQ] [--cutoff C] [--target 4] [--log-secs 180] [--out TREE]` (opener search),
  `--lb-stats K` (bound vs true slot-4 count), `--gcache` (shared set cache, off by default).
- `scripts/replay_interactive.py N [limit]`: plays every equation through `./nerdle --len N`.
- `scripts/fetch_answers.py <micro|mini|midi|classic> [first-date]`: scrapes past answers from
  `nerdlegame.com/answers/<game>/<game>-nerdle-answer-YYYY-MM-DD.html` (never today or later; resumable;
  retries because DNS flaked). `scripts/maxi_prior.py` now takes `--game classic`.
- `Makefile`: `nerdle` is built with `-fopenmp` now; the Midi tree needs `data/midi_conservative_tree.tsv`.

## The lower bound used to search all openers (exact, not an approximation)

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

## Runs (logs in [results/](results/), `<name>.log`)

| Run | What | Outcome |
|---|---|---|
| `midi_all_openers` | `conservative_tree --pool data/equations_7.txt --search 7000 --baseline 6+25=31 --target 4 --out data/midi_best_tree.tsv` | 6,631 of 6,662 pruned by bound, 31 solved, 0 unresolved; best `26-19=7` (2:332 3:5475 4:853). Bounds 155 s |
| `classic_openers_distinct` | `--pool data/equations_8.txt --search 20000 --min-distinct 8 --baseline 52-34=18 --target 4` | 3,329 of 3,332 pruned, 3 solved; best `46+32=78`. Bounds 1,228 s (machine heavily loaded) |
| `classic_rest` | `--search 20000 --skip-distinct 8 --baseline 46+32=78 --cutoff 1587 --target 4 --log-secs 180` | all 14,392 repeated-symbol openers have bound > 1,587; none can beat `46+32=78`. Bounds 879 s |
| `replay_midi_best`, `replay_classic_best` | `python3 scripts/replay_interactive.py 7` / `8` | match the solver exactly, 0 fails |

## Performance journal for `conservative_tree` (what to reuse)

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

## Answer histories (`data/answers/*_answers_history.tsv`)

classic 1,723 rows (2022-01-23..2026-10-22, 11 dates failed on DNS; seeded from ggrecon.com's archive, filtered to
valid classic equations, then completed from nerdlegame.com; ggrecon game numbers are one lower than nerdlegame's and
17 of its lines had truncated answers), micro 1,510, mini 1,737, midi 1,734 (3 dates failed). Findings so far:
- Classic is almost uniform: the best shape-level prior (`maxi_prior.py backtest_hier --game classic`) gains only
  about 0.09 bits/day over uniform (Maxi: 1.23). Not wired in anywhere.
- Classic answers never repeat: 1,585 distinct of 1,590 (5 repeated pairs; about 71 expected if drawn with
  replacement). Excluding past answers is worth about log2(17723/16133) = 0.14 bits. Not implemented (decided to do it later).
  Repeat rates for micro/mini/midi were not analysed.

## Open items

1. Commutative-answer rule for Classic/Midi: check the game, then model it (win check and the lower bound both change).
2. Exclude previously used answers (also for Micro/Mini/Midi once their repeat rates are known).
3. A conservative strategy per opener for Maxi: buckets are far above 256 secrets, so the mask size needs raising.
4. Only the suggested guesses keep the guarantee: if the user types their own guess the solver falls back to greedy partition.
