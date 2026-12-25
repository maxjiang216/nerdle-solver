# nerdle.ie (rocketgames clone)

nerdle.ie embeds the rocketgames Nerdle game
(`files.rocketgames.io/uploads/games/n/nerdle/files/116c67/`, script `assets/js/ob_nerdle.js`,
assets version 1.26). It is not official Nerdle: lengths go up to 12 and the target is drawn at
random on every game, not from a daily list. Read from the obfuscated script on 2026-10-24.

## How the target is drawn

`generate(length, ops)` with ops = `+ - * /` by default (each operator uniform):

1. Number of operators k. `calOperatorsCountProb(L)`: k from 1 to floor((L-5)/2 + 1), weighted
   towards the most. For L = 12 the 1- and 2-operator weights are moved onto 3 and 4, so
   P(k=3) = 0.2027, P(k=4) = 0.7973. Every 12-tile answer has 3 or 4 operators.
2. Digit lengths. n = k + 2 numbers (the last is the RHS), D = L - k - 1 digits. Each LHS length is
   `toInt(rand * (D/n + 1) + 1)`; retried (k fixed) until the RHS length D - sum is positive.
   L = 12: with 4 operators, five LHS numbers of 1 digit (RHS 2 digits) or one 2-digit number
   (RHS 1 digit); with 3 operators, four LHS numbers of 1-3 digits.
3. Each LHS number uniform among numbers of that length: no leading zero, no standalone 0.
4. Accept if the JS value is an integer >= 0 with exactly the RHS length, and `checkExpr` passes:
   every `/` divides its immediate left operand exactly (or the value of the `/` chain before it).
   So `8*3/4=6` can never be an answer (3/4 is not an integer) but `8*4/2=16` can. Otherwise the
   whole draw is repeated from step 1.

Every answer arises from one draw, so its probability is exact:
P(eq) ∝ P(k) · P(lengths | k) · Π 1/(9·10^(l-1)) · 4^-k. `generate_ie` enumerates this.

| L | Answers | Entropy | Uniform |
|---|---|---|---|
| 8 | 17,171 | 13.24 bits | 14.07 |
| 10 | 1,338,834 | 18.90 bits | 20.35 |
| 12 | 51,003,262 | 23.61 bits | 25.60 |

The script also contains a second, two-operand template generator; it is not used.

## Guesses

A guess is accepted when (a) it has an `=`, no two operators in a row, at least one operator, and
(b) the script's `KT` check: it rewrites `=` as `==`, drops a 0 that follows an operator or the
start (unless it is the last tile), and `eval`s the result. Answers are always valid guesses;
`nerdle_ie` only suggests pool equations. Feedback is standard Nerdle (greens first, then purples
left to right).

## Tools

- `make generate_ie && ./generate_ie --len 12` → `data/ie_12.tsv` (eq, probability; ~1.4 GB,
  ~1 min on 20 threads).
- `make nerdle_ie && ./nerdle_ie` — interactive. First run caches `data/ie_12.bin`.
  `--strategy partition` (default: most distinct feedback classes among the candidates, ties to
  candidates, then probability) or `entropy`; `--search-opening`, `--bench N`, `--opening EQ`.

## Openers (12 tiles, sampled search: 20,000 pool openers, top 200 recounted exactly)

| Strategy | Opener | Classes (full pool) | Info |
|---|---|---|---|
| partition | `3*8/2+7-5=14` | 174,242 | 14.84 bits |
| entropy | `2*4+6+8-3=19` | 168,795 | 15.10 bits |

Only pool equations were tried as openers; a non-answer guess (zeros, two operands) might do better.

## Benchmarks (1,000 answers sampled from the true distribution)

| Strategy | Mean | 2 | 3 | 4 | 5 | Failed | Log |
|---|---|---|---|---|---|---|---|
| partition (default) | 3.505 | 9 | 505 | 458 | 28 | 0 | [log](results/ie12_partition_bench.log) |
| entropy, 4 bits per guess | 3.487 | 4 | 524 | 453 | 19 | 0 | [log](results/ie12_entropy_bench.log) |

The gap is within sampling noise.
