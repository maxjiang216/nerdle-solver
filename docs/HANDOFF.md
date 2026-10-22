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
