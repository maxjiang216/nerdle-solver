# Docs index

Start with [HANDOFF.md](HANDOFF.md) for what is still open.

| Doc | What it covers |
|---|---|
| [CONSERVATIVE_STRATEGY.md](CONSERVATIVE_STRATEGY.md) | Exact worst-case-first play for Micro, Mini, Midi, Classic (what `./play` uses) |
| [MICRO_STRATEGY.md](MICRO_STRATEGY.md) | The older minimum-mean Bellman policy for Micro (web UI, `bench_nerdle`) |
| [MAXI_RULES.md](MAXI_RULES.md) | Maxi game rules read from its JavaScript, answer and guess pools, answer trends |
| [MAXI_PRIOR.md](MAXI_PRIOR.md) | Predicting Maxi answers from history; prior-weighted play replayed on real days |
| [MAXI_FOUR_GUESSES.md](MAXI_FOUR_GUESSES.md) | Proof that `56+4-21=39` cannot guarantee Maxi in 4 |
| [MAXI_FIRST_PARTITION_SWEEP.md](MAXI_FIRST_PARTITION_SWEEP.md) | Exact partition counts for Maxi openers |
| [IE_RULES.md](IE_RULES.md) | nerdle.ie 12-tile clone: target generator, solver, benchmarks |
| [EXT_RULES.md](EXT_RULES.md) | Our own extended variant: draft rules, counts, C++ port plan |
| [PARTITION_BROWSER_ARTIFACTS.md](PARTITION_BROWSER_ARTIFACTS.md) | Static files behind the web UI |

Data and logs:

- `results/`: logs of the runs the docs quote (`runs/` itself is untracked).
- `maxi_answer_trends.txt`: full output of `scripts/maxi_answer_trends.py`.
- `../data/answers/`: past official answers for Micro, Mini, Midi, Classic and Maxi.
