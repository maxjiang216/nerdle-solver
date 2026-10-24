/**
 * Weighted solver for the rocketgames Nerdle clone (nerdle.ie), any length; built for 12 tiles.
 * Answer pool and exact answer probabilities come from ./generate_ie (data/ie_<L>.tsv); see
 * generate_ie.cpp for how the game draws its target.
 *
 * Guess choice (--strategy partition, default): most distinct feedback classes among the
 * candidates (counted over up to 1M of them), ties to candidates, then probability, then info.
 *
 * --strategy entropy: over a guess set (all candidates when few, else a weighted + uniform sample of the
 * candidates plus a uniform sample of the whole pool), minimise the estimated expected number of
 * further guesses
 *     cost(g) = 1 + (1 - p_g) * (H_C - I_g) / bits_per_guess
 * where p_g is g's probability among the candidates, H_C the candidates' entropy and I_g the
 * weighted entropy of g's feedback (expected information). Answers are a weighted sample when
 * there are more than --sample of them.
 *
 * Usage:
 *   ./nerdle_ie [--len 12]                         interactive
 *   ./nerdle_ie --search-opening [--guesses 20000] [--sample 200000]
 *   ./nerdle_ie --bench 1000 [--opening EQ]        play sampled answers, report guess counts
 */
#include "nerdle_core.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iostream>
#include <numeric>
#include <random>
#include <sstream>
#include <string>
#include <unordered_map>
#include <vector>

#ifdef _OPENMP
#include <omp.h>
#endif

namespace {

constexpr int MAX_TRIES = 6;

int L = 12;
size_t kSample = 200000;    // answers scored exactly up to this many, else weighted sample
size_t kGuesses = 3000;     // guesses scored per turn (opening search uses --guesses)
double kBitsPerGuess = 8.0;
size_t kClassCap = 1000000;  // partition: classes counted over at most this many candidates
bool kPartition = true;     // --strategy partition (default) | entropy

std::vector<char> eqs;     // L bytes per equation, pool order = data file order
std::vector<float> wts;    // answer probability

const char* eq(size_t i) { return &eqs[i * L]; }
std::string eq_str(size_t i) { return std::string(eq(i), L); }
uint32_t fb(const char* g, const char* s) { return nerdle::compute_feedback_packed(g, s, L); }

bool load_pool() {
    const std::string bin = "data/ie_" + std::to_string(L) + ".bin";
    const std::string tsv = "data/ie_" + std::to_string(L) + ".tsv";
    std::ifstream b(bin, std::ios::binary);
    if (b) {
        uint64_t n = 0;
        b.read(reinterpret_cast<char*>(&n), sizeof n);
        eqs.resize(n * L);
        wts.resize(n);
        b.read(eqs.data(), static_cast<std::streamsize>(eqs.size()));
        b.read(reinterpret_cast<char*>(wts.data()), static_cast<std::streamsize>(n * sizeof(float)));
        if (b) return true;
        eqs.clear();
        wts.clear();
    }
    std::ifstream f(tsv);
    if (!f) {
        std::cerr << "Cannot open " << tsv << ". Run ./generate_ie --len " << L << " first.\n";
        return false;
    }
    std::cerr << "Reading " << tsv << " (first run; caching to " << bin << ")...\n";
    std::string line;
    while (std::getline(f, line)) {
        size_t tab = line.find('\t');
        if (tab != static_cast<size_t>(L)) continue;
        eqs.insert(eqs.end(), line.begin(), line.begin() + L);
        wts.push_back(std::strtof(line.c_str() + tab + 1, nullptr));
    }
    std::ofstream o(bin, std::ios::binary);
    uint64_t n = wts.size();
    o.write(reinterpret_cast<const char*>(&n), sizeof n);
    o.write(eqs.data(), static_cast<std::streamsize>(eqs.size()));
    o.write(reinterpret_cast<const char*>(wts.data()), static_cast<std::streamsize>(n * sizeof(float)));
    return true;
}

/** Weighted answers to score against: all candidates, or a weighted sample with counts. */
struct Answers {
    std::vector<uint32_t> idx;
    std::vector<double> w;  // normalized to sum 1
};

Answers make_answers(const std::vector<uint32_t>& cand, std::mt19937_64& rng) {
    Answers a;
    if (cand.size() <= kSample) {
        double tot = 0;
        for (uint32_t i : cand) tot += wts[i];
        for (uint32_t i : cand) a.idx.push_back(i), a.w.push_back(wts[i] / tot);
        return a;
    }
    std::vector<double> cw(cand.size());
    for (size_t i = 0; i < cand.size(); i++) cw[i] = wts[cand[i]];
    std::discrete_distribution<size_t> d(cw.begin(), cw.end());
    std::unordered_map<uint32_t, int> cnt;
    for (size_t s = 0; s < kSample; s++) cnt[cand[d(rng)]]++;
    for (auto& [i, c] : cnt) a.idx.push_back(i), a.w.push_back(static_cast<double>(c) / kSample);
    return a;
}

double entropy_of(const std::vector<double>& w) {
    double h = 0;
    for (double x : w)
        if (x > 0) h -= x * std::log2(x);
    return h;
}

struct Scored {
    uint32_t g;
    double info, pg, cost;
    size_t classes;
};

/** partition: most feedback classes, then candidates, then likelier, then more info.
 *  entropy: lowest cost. */
bool better(const Scored& a, const Scored& b) {
    if (kPartition) {
        if (a.classes != b.classes) return a.classes > b.classes;
        if ((a.pg > 0) != (b.pg > 0)) return a.pg > 0;
        if (a.pg != b.pg) return a.pg > b.pg;
        if (a.info != b.info) return a.info > b.info;
        return a.g < b.g;
    }
    return a.cost != b.cost ? a.cost < b.cost : a.g < b.g;
}

/** Score every guess in `guesses` against `ans`; p_g from `pmap` (candidate probability). */
/** Feedback classes are counted over `cls` (unweighted candidates; skipped when empty). */
std::vector<Scored> score_guesses(const std::vector<uint32_t>& guesses, const Answers& ans,
                                  const std::unordered_map<uint32_t, double>& pmap, double HC,
                                  const std::vector<uint32_t>& cls = {}) {
    std::vector<Scored> out(guesses.size());
    const size_t P = static_cast<size_t>(std::pow(3, L));
#pragma omp parallel
    {
        std::vector<double> hist(P, 0.0);
        std::vector<uint32_t> touched;
        std::vector<uint64_t> seen((P + 63) / 64);
#pragma omp for schedule(dynamic, 4)
        for (size_t gi = 0; gi < guesses.size(); gi++) {
            const char* g = eq(guesses[gi]);
            touched.clear();
            for (size_t k = 0; k < ans.idx.size(); k++) {
                uint32_t c = fb(g, eq(ans.idx[k]));
                if (hist[c] == 0) touched.push_back(c);
                hist[c] += ans.w[k];
            }
            double info = 0;
            size_t classes = touched.size();
            if (!cls.empty()) {
                std::fill(seen.begin(), seen.end(), 0);
                classes = 0;
                for (uint32_t i : cls) {
                    uint32_t c = fb(g, eq(i));
                    uint64_t bit = 1ull << (c & 63);
                    if (!(seen[c >> 6] & bit)) seen[c >> 6] |= bit, classes++;
                }
            }
            for (uint32_t c : touched) {
                info -= hist[c] * std::log2(hist[c]);
                hist[c] = 0;
            }
            auto it = pmap.find(guesses[gi]);
            double pg = it == pmap.end() ? 0 : it->second;
            double rest = std::max(0.0, HC - info);
            out[gi] = {guesses[gi], info, pg, 1 + (1 - pg) * rest / kBitsPerGuess, classes};
        }
    }
    return out;
}

/** Guess for the current candidate set. */
uint32_t best_guess(const std::vector<uint32_t>& cand, std::mt19937_64& rng, bool verbose = false) {
    if (cand.size() <= 2) {
        return *std::max_element(cand.begin(), cand.end(),
                                 [](uint32_t a, uint32_t b) { return wts[a] < wts[b]; });
    }
    Answers ans = make_answers(cand, rng);
    std::unordered_map<uint32_t, double> pmap;
    {
        double tot = 0;
        for (uint32_t i : cand) tot += wts[i];
        for (uint32_t i : cand) pmap[i] = wts[i] / tot;
    }
    std::vector<double> pc;
    for (auto& kv : pmap) pc.push_back(kv.second);
    const double HC = entropy_of(pc);

    std::vector<uint32_t> guesses;
    if (cand.size() <= kGuesses) {
        guesses = cand;
    } else {
        // heaviest candidates + uniform candidates
        std::vector<uint32_t> s = cand;
        size_t top = kGuesses / 2;
        std::partial_sort(s.begin(), s.begin() + top, s.end(),
                          [](uint32_t a, uint32_t b) { return wts[a] > wts[b]; });
        guesses.assign(s.begin(), s.begin() + top);
        std::shuffle(s.begin() + top, s.end(), rng);
        guesses.insert(guesses.end(), s.begin() + top, s.begin() + kGuesses);
    }
    // non-candidates from the whole pool
    std::uniform_int_distribution<size_t> u(0, wts.size() - 1);
    for (size_t k = 0; k < kGuesses / 2; k++) guesses.push_back(static_cast<uint32_t>(u(rng)));

    std::vector<uint32_t> cls;
    if (kPartition) {
        cls = cand;
        if (cls.size() > kClassCap) {
            std::shuffle(cls.begin(), cls.end(), rng);
            cls.resize(kClassCap);
        }
    }
    auto sc = score_guesses(guesses, ans, pmap, HC, cls);
    std::sort(sc.begin(), sc.end(), better);
    if (verbose) {
        std::printf("  candidates %zu, entropy %.2f bits; top guesses:\n", cand.size(), HC);
        for (size_t i = 0; i < std::min<size_t>(5, sc.size()); i++)
            std::printf("    %s  classes %zu  info %.2f  p %.4f\n", eq_str(sc[i].g).c_str(),
                        sc[i].classes, sc[i].info, sc[i].pg);
    }
    return sc[0].g;
}

std::vector<uint32_t> filter(const std::vector<uint32_t>& cand, const char* g, uint32_t code) {
    std::vector<uint32_t> out;
#pragma omp parallel
    {
        std::vector<uint32_t> loc;
#pragma omp for schedule(static) nowait
        for (size_t k = 0; k < cand.size(); k++)
            if (fb(g, eq(cand[k])) == code) loc.push_back(cand[k]);
#pragma omp critical
        out.insert(out.end(), loc.begin(), loc.end());
    }
    std::sort(out.begin(), out.end());
    return out;
}

std::vector<uint32_t> all_indices() {
    std::vector<uint32_t> v(wts.size());
    std::iota(v.begin(), v.end(), 0u);
    return v;
}

long find_eq(const std::string& s) {
    if (static_cast<int>(s.size()) != L) return -1;
    for (size_t i = 0; i < wts.size(); i++)
        if (std::memcmp(eq(i), s.data(), L) == 0) return static_cast<long>(i);
    return -1;
}

int search_opening(size_t nguess) {
    std::mt19937_64 rng(1);
    auto cand = all_indices();
    Answers ans = make_answers(cand, rng);
    std::vector<double> all(wts.begin(), wts.end());
    const double HC = entropy_of(all);
    std::vector<uint32_t> guesses;
    std::vector<double> cw(wts.begin(), wts.end());
    std::discrete_distribution<size_t> d(cw.begin(), cw.end());
    std::uniform_int_distribution<size_t> u(0, wts.size() - 1);
    for (size_t k = 0; k < nguess / 2; k++) guesses.push_back(static_cast<uint32_t>(d(rng)));
    for (size_t k = 0; k < nguess / 2; k++) guesses.push_back(static_cast<uint32_t>(u(rng)));
    std::sort(guesses.begin(), guesses.end());
    guesses.erase(std::unique(guesses.begin(), guesses.end()), guesses.end());
    std::unordered_map<uint32_t, double> none;
    std::cerr << "scoring " << guesses.size() << " openings on " << ans.idx.size()
              << " sampled answers\n";
    auto sc = score_guesses(guesses, ans, none, HC);
    std::sort(sc.begin(), sc.end(), [](const Scored& a, const Scored& b) {
        return kPartition ? a.classes > b.classes : a.info > b.info;
    });
    // re-score the best on a fresh, 5x larger sample (partition: exact classes over the pool)
    size_t keep = std::min<size_t>(kPartition ? 200 : 50, sc.size());
    std::vector<uint32_t> top;
    for (size_t i = 0; i < keep; i++) top.push_back(sc[i].g);
    size_t old = kSample;
    kSample *= 5;
    std::mt19937_64 rng2(2);
    Answers big = make_answers(cand, rng2);
    kSample = old;
    auto sc2 = score_guesses(top, big, none, HC, kPartition ? cand : std::vector<uint32_t>{});
    std::sort(sc2.begin(), sc2.end(), [](const Scored& a, const Scored& b) {
        return kPartition ? a.classes > b.classes : a.info > b.info;
    });
    std::printf("pool entropy %.3f bits\n", HC);
    for (size_t i = 0; i < std::min<size_t>(20, sc2.size()); i++)
        std::printf("%s\t%zu classes\t%.4f bits\n", eq_str(sc2[i].g).c_str(), sc2[i].classes,
                    sc2[i].info);
    return 0;
}

int bench(int ngames, uint32_t opening) {
    std::mt19937_64 rng(7);
    std::vector<double> cw(wts.begin(), wts.end());
    std::discrete_distribution<size_t> d(cw.begin(), cw.end());
    // opening buckets once
    std::unordered_map<uint32_t, std::vector<uint32_t>> buckets;
    {
        std::vector<uint32_t> code(wts.size());
#pragma omp parallel for schedule(static)
        for (size_t i = 0; i < wts.size(); i++) code[i] = fb(eq(opening), eq(i));
        for (size_t i = 0; i < wts.size(); i++) buckets[code[i]].push_back(static_cast<uint32_t>(i));
    }
    std::vector<int> dist(MAX_TRIES + 2, 0);
    double sum = 0;
    for (int gnum = 0; gnum < ngames; gnum++) {
        uint32_t target = static_cast<uint32_t>(d(rng));
        int tries = 1;
        uint32_t g = opening;
        std::vector<uint32_t> cand;
        while (g != target) {
            uint32_t code = fb(eq(g), eq(target));
            cand = tries == 1 ? buckets[code] : filter(cand, eq(g), code);
            g = best_guess(cand, rng);
            tries++;
        }
        dist[std::min(tries, MAX_TRIES + 1)]++;
        sum += tries;
        if ((gnum + 1) % 50 == 0 || gnum + 1 == ngames) {
            std::printf("%d games  mean %.3f  ", gnum + 1, sum / (gnum + 1));
            for (int t = 1; t <= MAX_TRIES + 1; t++)
                std::printf("%s%d:%d", t == 1 ? "" : " ", t, dist[t]);
            std::printf("  (7 = failed)\n");
            std::fflush(stdout);
        }
    }
    return 0;
}

std::string upper(std::string s) {
    for (char& c : s) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    return s;
}

bool is_fb(const std::string& s) {
    if (static_cast<int>(s.size()) != L) return false;
    for (char c : upper(s))
        if (c != 'G' && c != 'P' && c != 'B') return false;
    return true;
}

int interactive(uint32_t opening) {
    std::mt19937_64 rng(std::random_device{}());
    std::printf("nerdle.ie solver, %d tiles, %zu possible answers.\n", L, wts.size());
    std::printf("Each turn: Enter feedback for the suggested guess (%d of G/P/B),\n"
                "or 'GUESS FEEDBACK' if you played something else; 'y' = solved, 'q' = quit.\n\n",
                L);
    while (true) {
        std::vector<uint32_t> cand = all_indices();
        uint32_t sugg = opening;
        for (int turn = 1; turn <= MAX_TRIES; turn++) {
            if (cand.size() == 1) {
                std::printf("Answer: %s\n", eq_str(cand[0]).c_str());
                break;
            }
            std::printf("Guess %d (%zu candidates): %s\n> ", turn, cand.size(), eq_str(sugg).c_str());
            std::fflush(stdout);
            std::string line;
            if (!std::getline(std::cin, line) || line == "q") return 0;
            if (line == "y") break;
            std::istringstream is(line);
            std::string a, b;
            is >> a >> b;
            std::string guess = eq_str(sugg), feedback;
            if (b.empty()) feedback = a;
            else guess = a, feedback = b;
            if (static_cast<int>(guess.size()) != L || !is_fb(feedback)) {
                std::printf("Need %d-char feedback (and a %d-char guess if given).\n", L, L);
                turn--;
                continue;
            }
            feedback = upper(feedback);
            if (feedback == std::string(L, 'G')) {
                std::printf("Solved in %d.\n", turn);
                break;
            }
            cand = filter(cand, guess.c_str(), nerdle::feedback_string_to_packed(feedback.c_str(), L));
            if (cand.empty()) {
                std::printf("No answer matches. Check the feedback.\n");
                break;
            }
            if (cand.size() <= 8) {
                std::vector<uint32_t> s = cand;
                std::sort(s.begin(), s.end(), [](uint32_t x, uint32_t y) { return wts[x] > wts[y]; });
                double tot = 0;
                for (uint32_t i : s) tot += wts[i];
                for (uint32_t i : s) std::printf("    %s  %.1f%%\n", eq_str(i).c_str(), 100 * wts[i] / tot);
            }
            sugg = best_guess(cand, rng, true);
        }
        std::printf("\nNew game (Enter) or q: ");
        std::string line;
        if (!std::getline(std::cin, line) || line == "q") return 0;
    }
}

}  // namespace

int main(int argc, char** argv) {
    std::string opening_s;
    int bench_n = 0;
    bool search = false;
    size_t search_guesses = 20000;
    for (int i = 1; i < argc; i++) {
        std::string a = argv[i];
        auto next = [&]() { return std::string(i + 1 < argc ? argv[++i] : ""); };
        if (a == "--len") L = std::stoi(next());
        else if (a == "--opening") opening_s = next();
        else if (a == "--bench") bench_n = std::stoi(next());
        else if (a == "--search-opening") search = true;
        else if (a == "--guesses") search_guesses = kGuesses = std::stoul(next());
        else if (a == "--sample") kSample = std::stoul(next());
        else if (a == "--bits-per-guess") kBitsPerGuess = std::stod(next());
        else if (a == "--strategy") kPartition = next() != "entropy";
    }
    if (!load_pool()) return 1;
    if (search) return search_opening(search_guesses);

    if (opening_s.empty()) {
        std::ifstream f("data/ie_" + std::to_string(L) + "_opening.txt");
        std::getline(f, opening_s);
    }
    if (opening_s.empty() && L == 12)
        opening_s = kPartition ? "3*8/2+7-5=14" : "2*4+6+8-3=19";  // --search-opening results
    long op = opening_s.empty() ? 0 : find_eq(opening_s);
    if (op < 0) {
        std::cerr << "Opening " << opening_s << " is not in the pool.\n";
        return 1;
    }
    if (bench_n > 0) return bench(bench_n, static_cast<uint32_t>(op));
    return interactive(static_cast<uint32_t>(op));
}
