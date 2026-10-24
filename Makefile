# Nerdle solver build
# Prefer Clang when it can build OpenMP code (needs libomp: libomp-dev / `brew install libomp`):
# its binaries ran 1.05-1.9x faster than GCC's on this repo's tools with identical output.
# Otherwise fall back to g++. Override with `make CXX=g++` (or any compiler).
ifeq ($(origin CXX),default)
CXX := $(shell printf 'int main(){}' | clang++ -fopenmp -x c++ - -o /dev/null >/dev/null 2>&1 && echo clang++ || echo g++)
endif
CXXFLAGS = -O3 -std=c++17
SRCDIR = src
BINDIR = .

.PHONY: all clean micro_policy mini_policy canonical_tables report_partition_8 report_partition_maxi browser_partition_data browser_partition_data_web prepare_web_deploy

TOOLS = generate generate_maxi solve solve_adaptive solve_binerdle solve_quadnerdle bench_nerdle bench_partition_aggregate bench_entropy_aggregate nerdle nerdle_micro binerdle bench_binerdle quadnerdle bench_quadnerdle optimal_expected optimal_subgame midi_exact compare_subgame_entropy compare_full_restricted_subgame explore_first_guess first_guess_tiered_sim first_guess_recursive_ev first_guess_staged_sample trace_target compare_bellman solver_json compare_first_8 list_partition_failures_8 maxi_unique_partition_sample maxi_first_partition_sweep maxi_guarantee maxi_weighted generate_ie nerdle_ie conservative_optimal binerdle_guarantee partition_report browser_partition_artifacts

all: $(TOOLS)

# Headers include each other, so rebuild every tool when any header changes (extra
# prerequisites only; each recipe still compiles its own .cpp).
$(TOOLS): $(wildcard $(SRCDIR)/*.hpp)

generate: $(SRCDIR)/generate.cpp $(SRCDIR)/equation_canonical.hpp
	$(CXX) $(CXXFLAGS) -fopenmp -I$(SRCDIR) -o $(BINDIR)/$@ $(SRCDIR)/generate.cpp

generate_maxi: $(SRCDIR)/generate_maxi.cpp $(SRCDIR)/equation_canonical.hpp
	$(CXX) $(CXXFLAGS) -fopenmp -I$(SRCDIR) -o $(BINDIR)/$@ $(SRCDIR)/generate_maxi.cpp

solve: $(SRCDIR)/solve.cpp $(SRCDIR)/equation_canonical.hpp $(SRCDIR)/nerdle_core.hpp
	$(CXX) $(CXXFLAGS) -fopenmp -o $(BINDIR)/$@ $(SRCDIR)/solve.cpp

solve_adaptive: $(SRCDIR)/solve_adaptive.cpp $(SRCDIR)/equation_canonical.hpp $(SRCDIR)/nerdle_core.hpp
	$(CXX) $(CXXFLAGS) -fopenmp -o $(BINDIR)/$@ $(SRCDIR)/solve_adaptive.cpp

solve_binerdle: $(SRCDIR)/solve_binerdle.cpp $(SRCDIR)/nerdle_core.hpp
	$(CXX) $(CXXFLAGS) -fopenmp -o $(BINDIR)/$@ $(SRCDIR)/solve_binerdle.cpp

solve_quadnerdle: $(SRCDIR)/solve_quadnerdle.cpp $(SRCDIR)/nerdle_core.hpp
	$(CXX) $(CXXFLAGS) -fopenmp -o $(BINDIR)/$@ $(SRCDIR)/solve_quadnerdle.cpp

bench_nerdle: $(SRCDIR)/bench_nerdle.cpp $(SRCDIR)/bench_solve.hpp $(SRCDIR)/equation_canonical.hpp $(SRCDIR)/nerdle_core.hpp $(SRCDIR)/micro_policy.hpp $(SRCDIR)/optimal_policy_build.hpp
	$(CXX) $(CXXFLAGS) -fopenmp -o $(BINDIR)/$@ $(SRCDIR)/bench_nerdle.cpp

bench_partition_aggregate: $(SRCDIR)/partition_report.cpp $(SRCDIR)/equation_canonical.hpp $(SRCDIR)/nerdle_core.hpp
	$(CXX) $(CXXFLAGS) -fopenmp -I$(SRCDIR) -o $(BINDIR)/$@ $(SRCDIR)/partition_report.cpp

bench_entropy_aggregate: $(SRCDIR)/bench_entropy_aggregate.cpp $(SRCDIR)/equation_canonical.hpp $(SRCDIR)/nerdle_core.hpp
	$(CXX) $(CXXFLAGS) -fopenmp -Isrc -o $(BINDIR)/$@ $(SRCDIR)/bench_entropy_aggregate.cpp

compare_bellman: $(SRCDIR)/compare_bellman.cpp $(SRCDIR)/bench_solve.hpp $(SRCDIR)/equation_canonical.hpp $(SRCDIR)/nerdle_core.hpp $(SRCDIR)/micro_policy.hpp $(SRCDIR)/optimal_policy_build.hpp
	$(CXX) $(CXXFLAGS) -fopenmp -o $(BINDIR)/$@ $(SRCDIR)/compare_bellman.cpp

nerdle: $(SRCDIR)/nerdle.cpp $(SRCDIR)/nerdle_interactive.cpp $(SRCDIR)/nerdle_interactive.hpp $(SRCDIR)/bench_solve.hpp $(SRCDIR)/equation_canonical.hpp $(SRCDIR)/nerdle_core.hpp $(SRCDIR)/micro_policy.hpp $(SRCDIR)/optimal_policy_build.hpp
	$(CXX) $(CXXFLAGS) -fopenmp -o $(BINDIR)/$@ $(SRCDIR)/nerdle.cpp $(SRCDIR)/nerdle_interactive.cpp

nerdle_micro: $(SRCDIR)/nerdle_micro.cpp $(SRCDIR)/nerdle_interactive.cpp $(SRCDIR)/nerdle_interactive.hpp $(SRCDIR)/bench_solve.hpp $(SRCDIR)/equation_canonical.hpp $(SRCDIR)/nerdle_core.hpp $(SRCDIR)/micro_policy.hpp $(SRCDIR)/optimal_policy_build.hpp
	$(CXX) $(CXXFLAGS) -o $(BINDIR)/$@ $(SRCDIR)/nerdle_micro.cpp $(SRCDIR)/nerdle_interactive.cpp

solver_json: $(SRCDIR)/solver_json.cpp $(SRCDIR)/bench_solve.hpp $(SRCDIR)/binerdle_partition.hpp $(SRCDIR)/equation_canonical.hpp $(SRCDIR)/nerdle_core.hpp $(SRCDIR)/micro_policy.hpp $(SRCDIR)/quad_partition.hpp
	$(CXX) $(CXXFLAGS) -fopenmp -o $(BINDIR)/$@ $(SRCDIR)/solver_json.cpp

browser_partition_artifacts: $(SRCDIR)/browser_partition_artifacts.cpp $(SRCDIR)/partition_greedy.hpp $(SRCDIR)/equation_canonical.hpp $(SRCDIR)/nerdle_core.hpp $(SRCDIR)/micro_policy.hpp
	$(CXX) $(CXXFLAGS) -fopenmp -I$(SRCDIR) -o $(BINDIR)/$@ $(SRCDIR)/browser_partition_artifacts.cpp

# Copy Micro Bellman policy for static web (use committed web/data copy, or data/ after make micro_policy)
.PHONY: micro_policy_web
micro_policy_web:
	@mkdir -p web/data
	@test -f web/data/optimal_policy_5.bin || test -f data/optimal_policy_5.bin || (echo "missing Micro policy — add web/data/optimal_policy_5.bin or run: make micro_policy" && exit 1)
	@if [ -f web/data/optimal_policy_5.bin ]; then :; else cp -f data/optimal_policy_5.bin web/data/optimal_policy_5.bin; fi

# Static JSON for browser partition mode (requires generated data/equations_*.txt)
BROWSER_PARTITION_OUT = web/data/partition
.PHONY: browser_partition_data
browser_partition_data: browser_partition_artifacts micro_policy_web
	./browser_partition_artifacts --pool data/equations_5.txt --kind classic --out $(BROWSER_PARTITION_OUT)
	./browser_partition_artifacts --pool data/equations_6.txt --kind classic --out $(BROWSER_PARTITION_OUT)
	./browser_partition_artifacts --pool data/equations_7.txt --kind classic --out $(BROWSER_PARTITION_OUT)
	./browser_partition_artifacts --pool data/equations_8.txt --kind classic --out $(BROWSER_PARTITION_OUT)
	./browser_partition_artifacts --pool data/equations_10.txt --kind classic --out $(BROWSER_PARTITION_OUT) --opening-buckets-only
	./browser_partition_artifacts --pool data/equations_6.txt --kind binerdle --out $(BROWSER_PARTITION_OUT)
	./browser_partition_artifacts --pool data/equations_8.txt --kind binerdle --out $(BROWSER_PARTITION_OUT)
	./browser_partition_artifacts --pool data/equations_8.txt --kind quad --out $(BROWSER_PARTITION_OUT)

# Same as browser_partition_data but Maxi skips canonical rank/full-pool output for fast Vercel builds.
.PHONY: browser_partition_data_web
browser_partition_data_web: browser_partition_artifacts micro_policy_web
	./browser_partition_artifacts --pool data/equations_5.txt --kind classic --out $(BROWSER_PARTITION_OUT)
	./browser_partition_artifacts --pool data/equations_6.txt --kind classic --out $(BROWSER_PARTITION_OUT)
	./browser_partition_artifacts --pool data/equations_7.txt --kind classic --out $(BROWSER_PARTITION_OUT)
	./browser_partition_artifacts --pool data/equations_8.txt --kind classic --out $(BROWSER_PARTITION_OUT)
	./browser_partition_artifacts --pool data/equations_10.txt --kind classic --out $(BROWSER_PARTITION_OUT) --opening-buckets-only
	./browser_partition_artifacts --pool data/equations_6.txt --kind binerdle --out $(BROWSER_PARTITION_OUT)
	./browser_partition_artifacts --pool data/equations_8.txt --kind binerdle --out $(BROWSER_PARTITION_OUT)
	./browser_partition_artifacts --pool data/equations_8.txt --kind quad --out $(BROWSER_PARTITION_OUT)

# Maxi answer pool (data/equations_10.txt) and guess list (data/maxi_guesses.txt). See docs/MAXI_RULES.md.
.PHONY: maxi_pools
maxi_pools: generate_maxi
	./generate_maxi --no-pointless-brackets
	python3 scripts/filter_maxi_answers.py data/equations_10.txt
	./scripts/fetch_maxi_guesses.sh

# Full static web rebuild (pools + optional micro_policy + partition JSON + esbuild bundle)
prepare_web_deploy:
	./scripts/prepare_web_deploy.sh

partition_report: $(SRCDIR)/partition_report.cpp $(SRCDIR)/equation_canonical.hpp $(SRCDIR)/nerdle_core.hpp
	$(CXX) $(CXXFLAGS) -fopenmp -I$(SRCDIR) -o $(BINDIR)/$@ $(SRCDIR)/partition_report.cpp

# 8-tile: same partition+report engine; increase --tie-depth stepwise (0,1,2,…) to measure cost
report_partition_8: partition_report
	./partition_report --pool data/equations_8.txt --tie-depth 0

# Maxi: full pool is ~1.8M; use --max for a prefix (canonical order) so the report n×n table + policy eval fit RAM/time
report_partition_maxi: partition_report
	./partition_report --pool data/equations_10.txt --tie-depth 0 --max 15000

compare_first_8: $(SRCDIR)/compare_first_8.cpp $(SRCDIR)/equation_canonical.hpp $(SRCDIR)/nerdle_core.hpp
	$(CXX) $(CXXFLAGS) -fopenmp -I$(SRCDIR) -o $(BINDIR)/$@ $(SRCDIR)/compare_first_8.cpp

list_partition_failures_8: $(SRCDIR)/list_partition_failures_8.cpp $(SRCDIR)/equation_canonical.hpp $(SRCDIR)/nerdle_core.hpp
	$(CXX) $(CXXFLAGS) -fopenmp -I$(SRCDIR) -o $(BINDIR)/$@ $(SRCDIR)/list_partition_failures_8.cpp

maxi_unique_partition_sample: $(SRCDIR)/maxi_unique_partition_sample.cpp $(SRCDIR)/equation_canonical.hpp $(SRCDIR)/nerdle_core.hpp
	$(CXX) $(CXXFLAGS) -fopenmp -I$(SRCDIR) -o $(BINDIR)/$@ $(SRCDIR)/maxi_unique_partition_sample.cpp

maxi_first_partition_sweep: $(SRCDIR)/maxi_first_partition_sweep.cpp $(SRCDIR)/equation_canonical.hpp $(SRCDIR)/nerdle_core.hpp
	$(CXX) $(CXXFLAGS) -fopenmp -I$(SRCDIR) -o $(BINDIR)/$@ $(SRCDIR)/maxi_first_partition_sweep.cpp

maxi_guarantee: $(SRCDIR)/maxi_guarantee.cpp $(SRCDIR)/equation_canonical.hpp $(SRCDIR)/nerdle_core.hpp
	$(CXX) $(CXXFLAGS) -fopenmp -I$(SRCDIR) -o $(BINDIR)/$@ $(SRCDIR)/maxi_guarantee.cpp

maxi_weighted: $(SRCDIR)/maxi_weighted.cpp $(SRCDIR)/nerdle_core.hpp $(SRCDIR)/feedback_batch.hpp
	$(CXX) $(CXXFLAGS) -fopenmp -I$(SRCDIR) -o $(BINDIR)/$@ $(SRCDIR)/maxi_weighted.cpp

# nerdle.ie (rocketgames clone): answer pool + exact probabilities, weighted solver. See docs/IE_RULES.md.
generate_ie: $(SRCDIR)/generate_ie.cpp
	$(CXX) $(CXXFLAGS) -fopenmp -o $(BINDIR)/$@ $(SRCDIR)/generate_ie.cpp

nerdle_ie: $(SRCDIR)/nerdle_ie.cpp $(SRCDIR)/nerdle_core.hpp
	$(CXX) $(CXXFLAGS) -fopenmp -I$(SRCDIR) -o $(BINDIR)/$@ $(SRCDIR)/nerdle_ie.cpp

data/ie_12.tsv: generate_ie
	./generate_ie --len 12 --out $@

binerdle_guarantee: $(SRCDIR)/binerdle_guarantee.cpp $(SRCDIR)/nerdle_core.hpp
	$(CXX) $(CXXFLAGS) -fopenmp -I$(SRCDIR) -o $(BINDIR)/$@ $(SRCDIR)/binerdle_guarantee.cpp

maxi_opening_partition_stats: $(SRCDIR)/maxi_opening_partition_stats.cpp $(SRCDIR)/nerdle_core.hpp
	$(CXX) $(CXXFLAGS) -I$(SRCDIR) -o $(BINDIR)/$@ $(SRCDIR)/maxi_opening_partition_stats.cpp

binerdle: $(SRCDIR)/binerdle.cpp $(SRCDIR)/binerdle_partition.hpp $(SRCDIR)/nerdle_core.hpp
	$(CXX) $(CXXFLAGS) -fopenmp -o $(BINDIR)/$@ $(SRCDIR)/binerdle.cpp

bench_binerdle: $(SRCDIR)/bench_binerdle.cpp $(SRCDIR)/binerdle_partition.hpp $(SRCDIR)/nerdle_core.hpp
	$(CXX) $(CXXFLAGS) -fopenmp -o $(BINDIR)/$@ $<

quadnerdle: $(SRCDIR)/quadnerdle.cpp $(SRCDIR)/binerdle_partition.hpp $(SRCDIR)/quad_partition.hpp $(SRCDIR)/nerdle_core.hpp
	$(CXX) $(CXXFLAGS) -fopenmp -o $(BINDIR)/$@ $(SRCDIR)/quadnerdle.cpp

bench_quadnerdle: $(SRCDIR)/bench_quadnerdle.cpp
	$(CXX) $(CXXFLAGS) -fopenmp -o $(BINDIR)/$@ $<

optimal_expected: $(SRCDIR)/optimal_expected.cpp $(SRCDIR)/equation_canonical.hpp $(SRCDIR)/nerdle_core.hpp $(SRCDIR)/micro_policy.hpp
	$(CXX) $(CXXFLAGS) -o $(BINDIR)/$@ $(SRCDIR)/optimal_expected.cpp

optimal_subgame: $(SRCDIR)/optimal_subgame.cpp $(SRCDIR)/subgame_optimal.hpp $(SRCDIR)/nerdle_core.hpp $(SRCDIR)/micro_policy.hpp
	$(CXX) $(CXXFLAGS) -o $(BINDIR)/$@ $(SRCDIR)/optimal_subgame.cpp

midi_exact: $(SRCDIR)/midi_exact.cpp $(SRCDIR)/subgame_optimal.hpp $(SRCDIR)/nerdle_core.hpp $(SRCDIR)/micro_policy.hpp
	$(CXX) $(CXXFLAGS) -o $(BINDIR)/$@ $(SRCDIR)/midi_exact.cpp

compare_subgame_entropy: $(SRCDIR)/compare_subgame_entropy.cpp $(SRCDIR)/subgame_optimal.hpp $(SRCDIR)/nerdle_core.hpp $(SRCDIR)/micro_policy.hpp
	$(CXX) $(CXXFLAGS) -fopenmp -o $(BINDIR)/$@ $(SRCDIR)/compare_subgame_entropy.cpp

compare_full_restricted_subgame: $(SRCDIR)/compare_full_restricted_subgame.cpp $(SRCDIR)/subgame_optimal.hpp $(SRCDIR)/nerdle_core.hpp $(SRCDIR)/micro_policy.hpp
	$(CXX) $(CXXFLAGS) -fopenmp -o $(BINDIR)/$@ $(SRCDIR)/compare_full_restricted_subgame.cpp

explore_first_guess: $(SRCDIR)/explore_first_guess.cpp $(SRCDIR)/subgame_optimal.hpp $(SRCDIR)/nerdle_core.hpp $(SRCDIR)/micro_policy.hpp
	$(CXX) $(CXXFLAGS) -fopenmp -o $(BINDIR)/$@ $(SRCDIR)/explore_first_guess.cpp

first_guess_tiered_sim: $(SRCDIR)/first_guess_tiered_sim.cpp $(SRCDIR)/bench_solve.hpp $(SRCDIR)/subgame_optimal.hpp $(SRCDIR)/nerdle_core.hpp $(SRCDIR)/micro_policy.hpp
	$(CXX) $(CXXFLAGS) -fopenmp -o $(BINDIR)/$@ $(SRCDIR)/first_guess_tiered_sim.cpp

first_guess_recursive_ev: $(SRCDIR)/first_guess_recursive_ev.cpp $(SRCDIR)/subgame_optimal.hpp $(SRCDIR)/nerdle_core.hpp $(SRCDIR)/micro_policy.hpp
	$(CXX) $(CXXFLAGS) -o $(BINDIR)/$@ $(SRCDIR)/first_guess_recursive_ev.cpp

first_guess_staged_sample: $(SRCDIR)/first_guess_staged_sample.cpp $(SRCDIR)/bench_solve.hpp $(SRCDIR)/subgame_optimal.hpp $(SRCDIR)/nerdle_core.hpp $(SRCDIR)/micro_policy.hpp
	$(CXX) $(CXXFLAGS) -fopenmp -o $(BINDIR)/$@ $(SRCDIR)/first_guess_staged_sample.cpp

equation_canonical_table: $(SRCDIR)/equation_canonical_table.cpp $(SRCDIR)/equation_canonical.hpp
	$(CXX) $(CXXFLAGS) -I$(SRCDIR) -o $(BINDIR)/$@ $(SRCDIR)/equation_canonical_table.cpp

# TSV: equation, distinct, purple, green, partition — canonical row order
canonical_tables: equation_canonical_table
	mkdir -p data/canonical_tables
	./equation_canonical_table data/equations_5.txt --out data/canonical_tables/eq_5.tsv
	./equation_canonical_table data/equations_6.txt --out data/canonical_tables/eq_6.tsv
	./equation_canonical_table data/equations_7.txt --out data/canonical_tables/eq_7.tsv
	./equation_canonical_table data/equations_8.txt --out data/canonical_tables/eq_8.tsv --max 10000
	./equation_canonical_table data/equations_10.txt --out data/canonical_tables/eq_10.tsv --max 5000

# Regenerate after changing equations or Bellman tie-break in optimal_expected.cpp
conservative_optimal: $(SRCDIR)/conservative_optimal.cpp $(SRCDIR)/equation_canonical.hpp $(SRCDIR)/nerdle_core.hpp $(SRCDIR)/micro_policy.hpp
	$(CXX) $(CXXFLAGS) -o $(BINDIR)/$@ $(SRCDIR)/conservative_optimal.cpp

# Exact conservative decision tree / opener search for pools above 256 equations (Midi, Classic).
# -march=native: uses AVX2 popcount/compare where available (scalar fallbacks exist).
conservative_tree: $(SRCDIR)/conservative_tree.cpp $(SRCDIR)/nerdle_core.hpp $(SRCDIR)/micro_policy.hpp
	$(CXX) $(CXXFLAGS) -march=native -fopenmp -I$(SRCDIR) -o $(BINDIR)/$@ $(SRCDIR)/conservative_tree.cpp

# Conservative (lexicographic worst-case-first) optimal policies for the interactive Micro/Mini play.
data/conservative_policy_5.bin: conservative_optimal data/equations_5.txt
	./conservative_optimal data/equations_5.txt --write-policy $@ > /dev/null
data/conservative_policy_6.bin: conservative_optimal data/equations_6.txt
	./conservative_optimal data/equations_6.txt --write-policy $@ > /dev/null

micro_policy: optimal_expected data/equations_5.txt
	./optimal_expected data/equations_5.txt --write-policy data/optimal_policy_5.bin --quiet

mini_policy: optimal_expected data/equations_6.txt
	./optimal_expected data/equations_6.txt --write-policy data/optimal_policy_6.bin --quiet

trace_target: $(SRCDIR)/trace_target.cpp $(SRCDIR)/equation_canonical.hpp $(SRCDIR)/nerdle_core.hpp
	$(CXX) $(CXXFLAGS) -fopenmp -o $(BINDIR)/$@ $(SRCDIR)/trace_target.cpp

clean:
	rm -f $(BINDIR)/generate $(BINDIR)/generate_maxi $(BINDIR)/solve \
	      $(BINDIR)/solve_adaptive $(BINDIR)/solve_binerdle $(BINDIR)/solve_quadnerdle \
	      $(BINDIR)/bench_nerdle $(BINDIR)/nerdle $(BINDIR)/nerdle_micro $(BINDIR)/binerdle \
	      $(BINDIR)/bench_binerdle $(BINDIR)/quadnerdle $(BINDIR)/bench_quadnerdle \
	      $(BINDIR)/optimal_expected $(BINDIR)/equation_canonical_table \
	      $(BINDIR)/optimal_subgame $(BINDIR)/midi_exact $(BINDIR)/compare_subgame_entropy \
	      $(BINDIR)/compare_full_restricted_subgame $(BINDIR)/explore_first_guess \
	      $(BINDIR)/first_guess_tiered_sim $(BINDIR)/first_guess_recursive_ev \
	      $(BINDIR)/first_guess_staged_sample $(BINDIR)/trace_target $(BINDIR)/compare_bellman \
	      $(BINDIR)/solver_json $(BINDIR)/partition_report $(BINDIR)/compare_first_8 \
	      $(BINDIR)/list_partition_failures_8 $(BINDIR)/maxi_unique_partition_sample \
	      $(BINDIR)/maxi_first_partition_sweep $(BINDIR)/maxi_guarantee $(BINDIR)/binerdle_guarantee $(BINDIR)/bench_partition_aggregate \
	      $(BINDIR)/bench_entropy_aggregate $(BINDIR)/browser_partition_artifacts \
	      $(BINDIR)/generate_ie $(BINDIR)/nerdle_ie
