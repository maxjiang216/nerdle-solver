# Maxi rules, answer history and pools

Checked 2026-10-22 against the live game (`maxi.nerdlegame.com`, bundle `main.2b2baaae.js`,
chunks `696.2bcf6b5d` and `981.fd3bbb33`), the FAQ (`faqs.nerdlegame.com`) and all 1,372 official
Maxi answers (#1, 2023-01-20 to #1372, 2026-10-22) in [data/answers/maxi_answers_history.tsv](../data/answers/maxi_answers_history.tsv).

## Pools

| File | Size | What |
|---|---|---|
| `data/equations_10.txt` | 2,011,319 | Answer pool: every shape seen in answers, nothing that never is |
| `data/maxi_guesses.txt` | 2,197,321 | Guess list (not tracked, `scripts/fetch_maxi_guesses.sh`); superset of the answer pool |

Build both with `make maxi_pools`. All 1,372 answers are in the answer pool, all lines of both
files pass the game's own validity check (below), and no answer has repeated so far.

The answer pool is `./generate_maxi --no-pointless-brackets` (2,036,124) minus
`scripts/filter_maxi_answers.py`. Each excluded shape matches 0 answers:

| Excluded shape | In unfiltered pool | Expected in 1,372 answers | Seen |
|---|---|---|---|
| Pointless brackets `(n)`, `(8²)`, `13-(8*1)`, `(a+b)+c` | 2.7% | ~37 | 0 |
| Right side of 4+ digits (`=1458`) | 1.14% | 15.6 | 0 |
| Bracketed negative `(-` | 0.51% | 7.0 | 0 |
| Nested or two pairs of brackets | 0.04% | 0.5 | 0 |
| Left side without `+ - * /` (e.g. `12²=144`) | 0.01% | 0.2 | 0 |
| Starts with `(` | (not generated) | — | 0 |

The last three are too rare to prove anything; they are dropped because they never occur.

The guess list is [pedrokkrause/Nerdle-Equations](https://github.com/pedrokkrause/Nerdle-Equations)
`maxi_equations.txt` (pinned). It is our full pool plus 95,060 equations starting with `(` and 185
with `(-b²)` evaluated the game's way.

## Answers are not uniform

| Feature | Answers | Answer pool |
|---|---|---|
| Brackets | 24.4% | 0.5% |
| `²` or `³` | 37.4% | 30.9% |
| Division | 28.8% | 23.4% |
| `=0` | 7.2% | 3.1% |
| Bracket then power `)²` | 7.6% | 0.46% (unfiltered) |
| Right side of 3 digits | 6.7% | 17.1% (unfiltered) |

Brackets are ~49× more common in answers than in the pool, so a prior beats uniform for
average-case play. The answer pages also carry trivia badges (`order important`, `order confusion`,
`partial fraction`, `partial negative`, `triple digits`, `quadruple digits`), kept in the history
file. `partial fraction` (18) and `partial negative` (81) confirm that answers may have fractional
or negative intermediate values. `order important` mostly marks answers where left-to-right
evaluation gives a different value than operator precedence; it is not a rule.

## Guess validity (game code)

A guess is accepted when it has exactly one `=`, no blanks, and both sides evaluate (with the
game's evaluator) to values within 1e-7. Nothing else is enforced: leading zeros, lone zeros, a
left side starting with `-` or `(`, and an expression on the right (`1+7=2*4`) only show a hint,
and the guess is still played. The real guess set is therefore larger than `maxi_guesses.txt`.

The evaluator rewrites `²` as `^2` (and `²` followed by a digit as `^2*`, same for `³`), `^` as
`**`, then uses a generic expression library. Its unary minus is not standard maths:

| Expression | Game | Standard |
|---|---|---|
| `-5²` (at the start) | 25 | -25 |
| `(-5²)`, `1+(-5²)` | -25, -24 | same |
| `30+-5²` | 5 | 5 |
| `2*-5²`, `-5²*2` | 50, 50 | -50, -50 |

Our generator's parser gives 25 for `(-5²)`, which made 299 equations like `7+(-2²)=11` wrong.
They are all bracketed negatives, so the answer filter removes them; the guess list has the
correct versions.

## Commutative answers

A setting (on by default, `disallowCommut` in local storage) accepts a reordered guess as the win.
Tile colours are always computed against the real solution; only the win check changes. A guess
`g` wins against solution `s` when `g != s` and all of:

1. `g` and `s` use the same multiset of tiles;
2. Maxi only: every number (digit run) in `s` also occurs in `g`;
3. value of `g`'s left side equals the absolute value of `s`'s right side (within 1e-4);
4. with every number `n` replaced by `(n+n*n/(n+1))`, both left sides evaluate equal (within
   1e-5). This fingerprints the expression structure, so `a+b` matches `b+a` but `a-b` does not
   match `b-a`.

The relation is symmetric on both pools. Over the old 2,102,375 pool it forms 547,954 classes of
size ≥ 2 (largest 27). Of the 1,372 answers, 1,158 have at least one twin in the answer pool (mean
3.2, max 23) and 1,256 in the guess list.

Consequence for strategies: with the setting on, guessing `g` at the end of a bucket wins for every
answer in `g`'s class, but the feedback partition of every guess is unchanged.

## Empirical findings (for an answer prior)

Full tables: [maxi_answer_trends.txt](maxi_answer_trends.txt) (`python3 scripts/maxi_answer_trends.py`).

- **Shape is the main signal.** Replacing numbers by `N`, answers use 316 of the pool's 1,128
  shapes. The 812 unseen shapes hold 26.9% of the pool (368 answers expected, 0 seen), led by
  `N+N=N` and `N-N=N` (7.6% of the pool each). Bracketed shapes are 50–110× enriched
  (`N*(N-N)=N` 3.8% of answers vs 0.05% of the pool). The top 50 shapes cover 61% of answers, the
  top 200 cover 91.5%.
- **New shapes:** 141 shapes occur once (10.3% of answers), so about 10% of tomorrow's probability
  belongs to an unseen shape (Good-Turing). The falling new-shape rate (43% of days in 2023, 12% in
  2026) is what a fixed distribution gives: shuffling the day order reproduces every year's count.
- **Other effects** (answer rate / pool rate): exactly 2 operators ×1.28, one operator ×0.14,
  mixing `+-` with `*/` ×1.32, all operators the same ×0.54, `*` ×1.33, `/` ×1.23, operand 1
  ×1.28, all left-side numbers single digit ×1.77, a 3-digit number on the left ×0.24, right side
  of 1 digit ×1.51, 3 digits ×0.38, `=0` ×2.35, right side equal to an operand ×1.62, ≤4 distinct
  digits ×1.67. Several overlap with shape.
- **No drift** by year and no day-of-week pattern.
- **No consecutive-day effect.** Shared tiles, same-position tiles, same shape, operator pattern
  or right side at lags 1, 2, 3, 7 all match shuffled order (4 of ~70 tests at p < 0.05, none
  after correcting for the number of tests). Unlike Wordle, yesterday's answer carries no
  information.
- **No repeats** in 1,372 days.
