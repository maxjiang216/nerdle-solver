/**
 * Prior-weighted Maxi play, replayed on real answers.
 *
 * Policy (given the opening and a weight per pool equation):
 *   guess 2 and guess >= 4: the pool equation g maximising J(g) = sum over feedback classes of g
 *     (within the remaining candidates) of the largest weight in the class, i.e. the weighted
 *     chance of being solved by the next guess after g; ties: the heavier g if g is itself a
 *     candidate (more chance of solving right now), then the lower pool index.
 *   guess 3: the heaviest remaining candidate (maximises the chance of solving at 3).
 * With all weights equal this is the equal-weighting baseline (maximise classes, then prefer
 * candidates). Test days are replayed exactly; only buckets that occur are searched, over the
 * whole pool.
 *
 * Usage: ./maxi_weighted --weights cache/maxi_prior_2025-01-01.f32 --tests data/answers/maxi_answers_history.tsv
 *          --from 2025-01-01 [--opening 56+4-21=39] [--pool data/equations_10.txt] [--per-day out.tsv]
 */
#include "feedback_batch.hpp"
#include "nerdle_core.hpp"

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <map>
#include <sstream>
#include <string>
#include <unordered_map>
#include <vector>

#ifdef _OPENMP
#include <omp.h>
#endif

namespace {

constexpr int N = 10;

std::string normalize_maxi_tiles(const std::string& s) {
    std::string out;
    for (size_t i = 0; i < s.size(); i++) {
        if (i + 1 < s.size() && static_cast<unsigned char>(s[i]) == 0xC2) {
            unsigned char c = static_cast<unsigned char>(s[i + 1]);
            if (c == 0xB2 || c == 0xB3) {
                out += (c == 0xB2) ? '\x01' : '\x02';
                i++;
                continue;
            }
        }
        out += s[i];
    }
    return out;
}

struct Choice {
    int g = -1;
    double J = -1, W = 0, self = -1;
};

class Player {
  public:
    Player(const std::vector<std::string>& eqs) : eqs_(eqs), in_set_(eqs.size(), 0) {}

    /** Best guess over the whole pool for candidate set C under weights w. */
    Choice choose(const std::vector<int>& C, const std::vector<double>& w) {
        nerdle::TransposedSecrets T;
        T.assign(eqs_, C.data(), C.size(), N);
        std::vector<double> wc(C.size());
        double W = 0;
        for (size_t i = 0; i < C.size(); i++) {
            wc[i] = w[static_cast<size_t>(C[i])];
            W += wc[i];
            in_set_[static_cast<size_t>(C[i])] = 1;
        }
        Choice best;
        best.W = W;
        const int n = static_cast<int>(eqs_.size());
#ifdef _OPENMP
#pragma omp parallel
#endif
        {
            std::vector<uint16_t> codes(T.blocks() * nerdle::TransposedSecrets::kLanes);
            std::vector<int> stamp(static_cast<size_t>(nerdle::pow3_table(N)), -1);
            std::vector<double> mx(static_cast<size_t>(nerdle::pow3_table(N)));
            std::vector<uint16_t> touched;
            Choice mine;
#ifdef _OPENMP
#pragma omp for schedule(dynamic, 4096) nowait
#endif
            for (int g = 0; g < n; g++) {
                nerdle::feedback_all(eqs_[static_cast<size_t>(g)].c_str(), T, codes.data());
                touched.clear();
                for (size_t i = 0; i < C.size(); i++) {
                    const uint16_t c = codes[i];
                    if (stamp[c] != g) {
                        stamp[c] = g;
                        mx[c] = wc[i];
                        touched.push_back(c);
                    } else if (wc[i] > mx[c]) {
                        mx[c] = wc[i];
                    }
                }
                double J = 0;
                for (uint16_t c : touched)
                    J += mx[c];
                const double self = in_set_[static_cast<size_t>(g)] ? w[static_cast<size_t>(g)] : 0.0;
                if (J > mine.J || (J == mine.J && self > mine.self)) {
                    mine.g = g;
                    mine.J = J;
                    mine.self = self;
                }
            }
#ifdef _OPENMP
#pragma omp critical
#endif
            {
                if (mine.g >= 0 && (mine.J > best.J || (mine.J == best.J && mine.self > best.self) ||
                                    (mine.J == best.J && mine.self == best.self && mine.g < best.g))) {
                    best.g = mine.g;
                    best.J = mine.J;
                    best.self = mine.self;
                }
            }
        }
        for (int c : C)
            in_set_[static_cast<size_t>(c)] = 0;
        return best;
    }

  private:
    const std::vector<std::string>& eqs_;
    std::vector<char> in_set_;
};

}  // namespace

int main(int argc, char** argv) {
    std::string pool_path = "data/equations_10.txt", weights_path, tests_path, per_day, opening = "56+4-21=39",
                from = "0000-00-00";
    for (int i = 1; i < argc; i++) {
        std::string a = argv[i];
        auto next = [&]() -> std::string { return (i + 1 < argc) ? argv[++i] : ""; };
        if (a == "--pool") pool_path = next();
        else if (a == "--weights") weights_path = next();
        else if (a == "--tests") tests_path = next();
        else if (a == "--from") from = next();
        else if (a == "--opening") opening = next();
        else if (a == "--per-day") per_day = next();
        else { std::cerr << "unknown option " << a << "\n"; return 1; }
    }
    if (weights_path.empty() || tests_path.empty()) {
        std::cerr << "need --weights and --tests\n";
        return 1;
    }
    std::vector<std::string> eqs;
    {
        std::ifstream f(pool_path);
        std::string line;
        while (std::getline(f, line))
            if (!line.empty())
                eqs.push_back(normalize_maxi_tiles(line));
    }
    const int n = static_cast<int>(eqs.size());
    std::vector<double> w_prior(static_cast<size_t>(n)), w_unif(static_cast<size_t>(n), 1.0);
    {
        std::ifstream f(weights_path, std::ios::binary);
        std::vector<float> buf(static_cast<size_t>(n));
        f.read(reinterpret_cast<char*>(buf.data()), static_cast<std::streamsize>(n * sizeof(float)));
        if (!f) { std::cerr << "weights file does not hold " << n << " floats\n"; return 1; }
        for (int i = 0; i < n; i++) w_prior[static_cast<size_t>(i)] = buf[static_cast<size_t>(i)];
    }
    std::unordered_map<std::string, int> at;
    at.reserve(eqs.size() * 2);
    for (int i = 0; i < n; i++) at.emplace(eqs[static_cast<size_t>(i)], i);

    struct Test { std::string date, text; int idx; };
    std::vector<Test> tests;
    {
        std::ifstream f(tests_path);
        std::string line;
        std::getline(f, line);
        while (std::getline(f, line)) {
            std::istringstream ss(line);
            std::string date, game, ans;
            std::getline(ss, date, '\t'); std::getline(ss, game, '\t'); std::getline(ss, ans, '\t');
            if (date < from) continue;
            auto it = at.find(normalize_maxi_tiles(ans));
            if (it == at.end()) { std::cerr << "answer not in pool: " << ans << "\n"; return 1; }
            tests.push_back({date, ans, it->second});
        }
    }
    const int open_idx = at.at(normalize_maxi_tiles(opening));
    std::cerr << "pool " << n << ", opening " << opening << ", " << tests.size() << " test days from " << from << "\n";

    /* Opening feedback of every pool equation, bucketed for the codes the tests need. */
    nerdle::TransposedSecrets all;
    {
        std::vector<int> idx(static_cast<size_t>(n));
        for (int i = 0; i < n; i++) idx[static_cast<size_t>(i)] = i;
        all.assign(eqs, idx.data(), idx.size(), N);
    }
    std::vector<uint16_t> codes(all.blocks() * nerdle::TransposedSecrets::kLanes);
    nerdle::feedback_all(eqs[static_cast<size_t>(open_idx)].c_str(), all, codes.data());
    std::map<uint32_t, std::vector<int>> bucket;
    for (const Test& t : tests) bucket[codes[static_cast<size_t>(t.idx)]];
    for (int i = 0; i < n; i++) {
        auto it = bucket.find(codes[static_cast<size_t>(i)]);
        if (it != bucket.end()) it->second.push_back(i);
    }
    std::cerr << tests.size() << " test days fall in " << bucket.size() << " opening buckets\n";

    Player player(eqs);
    struct Policy { const char* name; const std::vector<double>* w; std::map<uint32_t, Choice> g2; std::vector<int> guesses; };
    Policy pol[2] = {{"equal weights", &w_unif, {}, {}}, {"prior", &w_prior, {}, {}}};
    auto fb = [&](int g, int s) {
        return nerdle::compute_feedback_packed(eqs[static_cast<size_t>(g)].c_str(), eqs[static_cast<size_t>(s)].c_str(), N);
    };
    const uint32_t green = nerdle::all_green_packed(N);
    double predicted3 = 0;
    for (Policy& p : pol) {
        const std::vector<double>& w = *p.w;
        for (const Test& t : tests) {
            const uint32_t code1 = codes[static_cast<size_t>(t.idx)];
            if (t.idx == open_idx) { p.guesses.push_back(1); continue; }
            std::vector<int> C = bucket[code1];
            int count = 1;
            for (;;) {
                int g;
                if (C.size() == 1) {
                    g = C[0];
                } else if (count == 2) {
                    auto it = p.g2.find(code1);
                    if (it == p.g2.end()) {
                        it = p.g2.emplace(code1, player.choose(C, w)).first;
                        std::cerr << "  [" << p.name << "] bucket " << p.g2.size() << "/" << bucket.size() << " size " << C.size() << "\n";
                    }
                    g = it->second.g;
                } else if (count == 3) {
                    g = C[0];
                    for (int s : C) if (w[static_cast<size_t>(s)] > w[static_cast<size_t>(g)]) g = s;
                } else {
                    g = player.choose(C, w).g;
                }
                count++;
                if (g == t.idx) break;
                const uint32_t c = fb(g, t.idx);
                std::vector<int> next;
                for (int s : C) if (fb(g, s) == c) next.push_back(s);
                C.swap(next);
                if (count > 14) { count = 99; break; }
            }
            p.guesses.push_back(count);
            if (&p == &pol[1] && count >= 2) {
                auto it = p.g2.find(code1);
                if (it == p.g2.end()) predicted3 += 1.0; /* one-candidate bucket: solved at guess 2 */
                else if (it->second.W > 0) predicted3 += it->second.J / it->second.W;
            }
        }
    }

    std::cout << "\n" << tests.size() << " real answers from " << from << ", opening " << opening << "\n";
    std::cout << "policy          P(<=1)  P(<=2)  P(<=3)  P(<=4)  mean   max   >6\n";
    for (Policy& p : pol) {
        double c[5] = {};
        double sum = 0; int mx = 0, over6 = 0;
        for (int g : p.guesses) {
            for (int k = 1; k <= 4; k++) if (g <= k) c[k]++;
            sum += g; mx = std::max(mx, g); over6 += g > 6;
        }
        const double m = static_cast<double>(p.guesses.size());
        std::printf("%-14s %6.2f%% %6.2f%% %6.2f%% %6.2f%% %6.3f %4d %4d\n", p.name, 100 * c[1] / m, 100 * c[2] / m,
                    100 * c[3] / m, 100 * c[4] / m, sum / m, mx, over6);
    }
    int pa = 0, ua = 0, p2a = 0, u2a = 0;
    for (size_t i = 0; i < tests.size(); i++) {
        bool u3 = pol[0].guesses[i] <= 3, p3 = pol[1].guesses[i] <= 3;
        pa += p3 && !u3; ua += u3 && !p3;
        bool u2 = pol[0].guesses[i] <= 2, p2 = pol[1].guesses[i] <= 2;
        p2a += p2 && !u2; u2a += u2 && !p2;
    }
    std::cout << "days solved by 3 only by prior policy: " << pa << ", only by equal weights: " << ua << "\n";
    std::cout << "days solved by 2 only by prior policy: " << p2a << ", only by equal weights: " << u2a << "\n";
    std::printf("prior model's own P(<=3) for these days' buckets: %.2f%%\n", 100 * predicted3 / static_cast<double>(tests.size()));
    (void)green;
    if (!per_day.empty()) {
        std::ofstream o(per_day);
        o << "date\tanswer\tbucket_size\tequal\tprior\n";
        for (size_t i = 0; i < tests.size(); i++)
            o << tests[i].date << '\t' << tests[i].text << '\t' << bucket[codes[static_cast<size_t>(tests[i].idx)]].size()
              << '\t' << pol[0].guesses[i] << '\t' << pol[1].guesses[i] << '\n';
    }
    return 0;
}
