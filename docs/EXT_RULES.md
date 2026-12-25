# Extended Nerdle (our own variant): rules draft

Reference implementation: `scripts/ext_nerdle.py` (exact rationals). Its `dp` (grammar DP over
value multisets) and `brute` (parse every tile string) counters agree for 4-6 tiles in both
bracket modes.

## Tiles

`0-9 . + - * / ^ ! ( ) | =`.

Dropped (2026-10-24): `//`, `%`, `{x}` (fractional part). They collapse too many LHS onto one
value (`1.xxx//1=1`, `x%1=0`), which makes answers unguessable.

## Operations

| Tile | Meaning |
|---|---|
| `+ - * /` | usual; `/` is exact (rational) division |
| `^` | power, integer exponent only (negative allowed: `2^(-1)=0.5`); `0^0`, `0^-n` invalid |
| `!` | factorial of a non-negative integer only |
| `\|x\|` | absolute value |
| `( )` | grouping |
| `.` | decimal point |

## Trivial operations are invalid

An operation whose operand value hides the other operand is invalid. It is judged by value,
so `(3-3)*x` and `x*(4-3)` are out like `0*x` and `x*1`.

| Op | Banned left values | Banned right values |
|---|---|---|
| `+` | 0 | 0 |
| `-` | 0 (`0-x` is `-x`) | 0 |
| `*` | 0, 1 | 0, 1 |
| `/` | 0 | 1 |
| `^` | 0, 1, -1 (`(-1)^n` only shows parity) | 0, 1 |
| `!` | `2!` (= 2) | |
| `\|x\|` | x >= 0 (only `\|negative\|` is allowed) | |

`0!` and `1!` are allowed (both 1). Consequence: a BIG value can no longer collapse back to a
short one, so BIG LHS are never answers.

Everything stays rational: no fractional exponents (`4^0.5` is invalid), no fractional or
negative factorials. Division by zero is invalid.

## Precedence (high to low)

1. `!` (postfix, on an atom: number or bracketed group). `2^3! = 2^6`. `n!!` is not allowed;
   write `(n!)!`.
2. `^`, right-associative. `2^3^2 = 2^9`. The exponent cannot start with `-`; write `2^(-1)`.
3. `* /`, left-associative.
4. Leading `-`: only at the start of an expression (LHS start, or right after `(` or `|`). It
   negates the whole first term, as if it were `0-`: `-2^2 = -4`. No `--`, no `3*-2`; write
   `3*(-2)`.
5. `+ -`, left-associative.

No implicit multiplication. Because of that, `|` is unambiguous: it closes if the tile before it
ends an operand (digit, `)`, `!`, closing `|`), otherwise it opens. Every valid string has
exactly one parse.

## Numbers

- No leading zeros (`05`), no trailing fractional zeros (`2.0`, `1.50`), no bare point (`.5`,
  `5.`). `0` and `0.5` are fine.

## Equation

- `LHS = RHS`, exactly one `=`.
- RHS is a plain number in canonical form: optional `-`, no operations. The LHS value must be a
  terminating decimal (`1/3` can never be an answer).
- The LHS must contain an operation: not just a number or a negated number.
- Commutative variants count separately (`2+3=5` and `3+2=5` are both answers).
- Strict mode (`--strict`) rejects pointless brackets: a `( )` pair whose removal gives the same
  parse tree, e.g. `(2)+3`, `((a))`, `(a*b)*c`, `(-2)+3`, `2^(3^2)`. Needed: `(-2)^2`, `(3!)!`,
  `(-2)*3` (the parse differs from `-2*3`, even though the value doesn't).

## Decided

- Negative RHS allowed (decided 2026-10-24).
- No `√`, no choose (2026-10-24).

## Huge values

Values wider than 4096 bits (or `n!` with n > 400) are BIG: tracked only by sign and whether
they are known integers. A BIG is never a short RHS. The smallest BIG takes 4 tiles (`999!`),
so with at most 8 LHS tiles (10-tile game) two BIGs never meet, and a BIG only returns to a
short value through `x*0`, `0/x`, `x^0`, `1^n`, `0^n`, `(-1)^n`. The trivial-operation ban
rules all of those out, so `0^999!=0` and `999!^0=1`, answers before the ban, no longer are.
Anything still unsettled is UNK; the counters report both (`big=`, `unk=`). unk = 0 through 8
tiles under the current rules, and at 9 tiles before the ban.

## Counts (loose / strict brackets)

With the trivial-operation ban (current rules):

| Tiles | Loose | Strict |
|---|---|---|
| 5 | 105 | 105 |
| 6 | 395 | 389 |
| 7 | 6,542 | 6,228 |
| 8 | 28,419 | 27,130 |

Before the ban:

| Tiles | Loose | Strict | BIG LHS |
|---|---|---|---|
| 5 | 233 | 233 | 0 |
| 6 | 1,214 | 1,206 | 623 |
| 7 | 20,906 | 20,218 | 11,608 |
| 8 | 180,529 | 176,531 | 300,308 |
| 9 | | 2,317,153 | 5,843,674 |

Python DP, single thread: 8 tiles 14 s; 9 tiles before the ban 5 min, 5.3 GB peak
([log](results/ext_dp9.log)). Before dropping `// % {}`, 8 tiles strict was 1,182,543
([log](results/ext_dp8.log)). The 9-tile count under the current rules is missing: run `ext_dp9b`
(`python3 scripts/ext_nerdle.py dp 9 --strict`) died without output and has not been repeated.

## Next: C++ port for 10 tiles (`src/generate_ext.cpp`, not started)

Python cannot do 10 tiles: the literals alone are 9e7 Fractions. Design notes:

- Store (class, length) value tables only up to length 6; stream lengths 7-8 (top-level LHS)
  without storing. Length-6 table sizes (strict): 1.23M literals + ~770k other distinct
  values; ~2.9M non-literal expression strings. Literals need no stored strings (literal ==
  canonical RHS form of its value).
- K[7], K[8] only appear under `!` (always BIG) or as trivial `-lit`, so they need no values.
- With the trivial-operation ban, a BIG (>4096 bits) never collapses back, so the C++ can just
  drop BIG values. Needs bignum anyway (`99!/98!=99` is a 10-tile answer): mpq_class (gmpxx is
  installed), maybe an int64 fast path later.
- Top-level length-8 work is ~1e9 pair ops; fine with OpenMP.
- Validate: C++ counts must match `scripts/ext_nerdle.py dp` for 5-9 tiles, both modes.
