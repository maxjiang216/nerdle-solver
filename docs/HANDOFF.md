# Open work

What is unfinished, by topic. Finished results live in the topic docs (index: [README.md](README.md)).

## Main threads

| Thread | Next step | Details |
|---|---|---|
| Extended variant (our own game) | Repeat the 9-tile count, then write the C++ generator for 10 tiles | [EXT_RULES.md](EXT_RULES.md) |
| Maxi with the answer prior | Explain the 99.74% predicted P(<=3), pick the opening with the prior, wire it into the interactive solver | [MAXI_PRIOR.md](MAXI_PRIOR.md) |
| Conservative play, 5-8 tiles | Commutative answers, excluding past answers | [CONSERVATIVE_STRATEGY.md](CONSERVATIVE_STRATEGY.md) |

## Searches cut short by compute or time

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

- The interactive CLI and web UI do not read the Maxi override files (`data/maxi_*_overrides.tsv`).
- The web UI does not use the conservative strategy; it still plays partition (and Bellman for Micro).
- `./play` has no nerdle.ie mode; run `./nerdle_ie` directly.
- No guarantee search for Quad Nerdle.
- The `-5²` parser bug in `generate_maxi` only affects bracketed negatives, which the answer filter
  drops. The generator itself is not fixed.
