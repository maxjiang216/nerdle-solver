/**
 * Exact "conservative" optimum: lexicographically minimize (#secrets needing the most guesses,
 * ..., #needing 2, #needing 1) under optimal play, over a pool small enough for bitmask DP
 * (Micro 127, Mini 206).
 *
 * Any pool equation may be guessed (not only remaining candidates). Each state's value is the
 * histogram h[j] = number of its secrets solved by exactly the j-th further guess. Lexicographic
 * order from the largest j down is preserved under adding vectors, so cells of a guess can be
 * optimized independently and the DP is exact. The histogram fixes the mean, so no separate
 * tie-break on E[guesses] is needed; remaining ties use canonical equation order.
 *
 * Usage: ./conservative_optimal data/equations_5.txt [--write-policy PATH] [--list-first]
 * The policy file has the same format as optimal_expected's (nerdle::load_micro_policy).
 */

#include "equation_canonical.hpp"
#include "micro_policy.hpp"
#include "nerdle_core.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <string>
#include <unordered_map>
#include <vector>

using nerdle::CanonicalEqKey;
using nerdle::PolicyMask;
using nerdle::PolicyMaskHash;
using nerdle::canonical_keys_for_pool;
using nerdle::canonical_less;
using nerdle::eq_mask;
using nerdle::for_each_bit;
using nerdle::full_policy_mask;
using nerdle::popcount;
using nerdle::set_bit;

constexpr int H = 12; /* histogram slots 1..H-1 */
using Vec = std::array<int32_t, H>;

static bool lex_less(const Vec& a, const Vec& b) {
    for (int j = H - 1; j >= 1; j--)
        if (a[j] != b[j])
            return a[j] < b[j];
    return false;
}

int main(int argc, char** argv) {
    std::string path = "data/equations_5.txt", write_policy_path;
    bool list_first = false;
    for (int i = 1; i < argc; i++) {
        std::string a = argv[i];
        if (a == "--list-first")
            list_first = true;
        else if (a == "--write-policy" && i + 1 < argc)
            write_policy_path = argv[++i];
        else if (a[0] != '-')
            path = a;
    }
    std::ifstream f(path);
    if (!f) {
        std::cerr << "Cannot open " << path << "\n";
        return 1;
    }
    std::vector<std::string> eqs;
    for (std::string line; std::getline(f, line);)
        if (!line.empty())
            eqs.push_back(line);
    const int n = static_cast<int>(eqs.size());
    if (n < 1 || n > 256) {
        std::cerr << "Need 1..256 equations (bitmask).\n";
        return 1;
    }
    const int N = static_cast<int>(eqs[0].size());

    std::vector<std::vector<uint32_t>> fb(n, std::vector<uint32_t>(n));
    for (int g = 0; g < n; g++)
        for (int s = 0; s < n; s++)
            fb[g][s] = nerdle::compute_feedback_packed(eqs[g], eqs[s], N);

    std::unordered_map<PolicyMask, Vec, PolicyMaskHash> memo;
    Vec single{};
    single[1] = 1;

    /** Histogram if g is played on mask; false if g makes no progress. */
    auto eval = [&](auto&& self, PolicyMask mask, int g, Vec& out) -> bool {
        std::unordered_map<uint32_t, PolicyMask> cells;
        bool gin = false;
        for_each_bit(mask, [&](int i) {
            cells[fb[g][i]] = set_bit(cells[fb[g][i]], i);
            if (i == g)
                gin = true;
        });
        if (!gin && cells.size() <= 1)
            return false;
        out = Vec{};
        if (gin)
            out[1] = 1;
        for (const auto& kv : cells) {
            PolicyMask sub = kv.second;
            if (gin && popcount(sub) == 1 && (sub.w[g / 64] >> (g % 64) & 1ull))
                continue; /* the green cell holds only g, already counted */
            if (eq_mask(sub, mask))
                return false;
            Vec v = popcount(sub) == 1 ? single : self(self, sub);
            for (int j = 1; j < H - 1; j++)
                out[j + 1] += v[j];
            if (v[H - 1] != 0) {
                std::cerr << "histogram overflow\n";
                std::exit(2);
            }
        }
        return true;
    };

    auto V = [&](auto&& self, PolicyMask mask) -> Vec {
        if (popcount(mask) == 1)
            return single;
        auto it = memo.find(mask);
        if (it != memo.end())
            return it->second;
        Vec best{};
        bool have = false;
        for (int g = 0; g < n; g++) {
            Vec v;
            if (!eval(self, mask, g, v))
                continue;
            if (!have || lex_less(v, best)) {
                best = v;
                have = true;
            }
        }
        if (!have) {
            std::cerr << "no informative guess (bug)\n";
            std::exit(2);
        }
        memo[mask] = best;
        return best;
    };
    auto Vmemo = [&](PolicyMask m) -> Vec { return popcount(m) == 1 ? single : memo.at(m); };

    const std::vector<CanonicalEqKey>& keys = canonical_keys_for_pool(eqs);
    auto best_guess = [&](PolicyMask mask) -> int {
        if (popcount(mask) == 1) {
            int only = -1;
            for_each_bit(mask, [&](int i) { only = i; });
            return only;
        }
        Vec best{};
        int bg = -1;
        for (int g = 0; g < n; g++) {
            Vec v;
            auto self = [&](auto&&, PolicyMask m) { return Vmemo(m); };
            if (!eval(self, mask, g, v))
                continue;
            if (bg < 0 || lex_less(v, best) || (!lex_less(best, v) && canonical_less(g, bg, eqs, keys))) {
                best = v;
                bg = g;
            }
        }
        return bg;
    };

    PolicyMask full = full_policy_mask(n);
    auto t0 = std::chrono::steady_clock::now();
    Vec opt = V(V, full);
    double sec = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();

    auto show = [&](const Vec& v) {
        double sum = 0;
        int cnt = 0;
        for (int j = 1; j < H; j++) {
            sum += static_cast<double>(j) * v[j];
            cnt += v[j];
        }
        std::cout << "mean " << std::fixed << std::setprecision(4) << sum / cnt << "  dist";
        for (int j = 1; j < H; j++)
            if (v[j])
                std::cout << "  " << j << ":" << v[j];
    };

    std::cout << path << ": " << n << " equations, " << memo.size() << " DP states, " << sec << " s\n";
    std::cout << "Conservative optimum: ";
    show(opt);
    std::cout << "\n";

    std::vector<std::pair<Vec, int>> rows;
    for (int g = 0; g < n; g++) {
        Vec v;
        auto self = [&](auto&& s2, PolicyMask m) -> Vec { return V(V, m); };
        if (eval(self, full, g, v))
            rows.push_back({v, g});
    }
    std::sort(rows.begin(), rows.end(), [&](const auto& a, const auto& b) { return lex_less(a.first, b.first); });
    int ties = 0;
    for (const auto& r : rows)
        if (!lex_less(opt, r.first))
            ties++;
    std::cout << "Optimal first guesses (" << ties << "):";
    for (int i = 0; i < std::min<int>(ties, 12); i++)
        std::cout << " " << eqs[rows[i].second];
    std::cout << "\nPolicy first guess: " << eqs[best_guess(full)] << "\n";
    if (list_first)
        for (int i = 0; i < std::min<int>(rows.size(), 25); i++) {
            std::cout << "  " << eqs[rows[i].second] << "  ";
            show(rows[i].first);
            std::cout << "\n";
        }

    if (!write_policy_path.empty()) {
        std::vector<std::pair<PolicyMask, uint8_t>> entries;
        for (const auto& kv : memo)
            if (popcount(kv.first) >= 2)
                entries.push_back({kv.first, static_cast<uint8_t>(best_guess(kv.first))});
        std::ofstream wf(write_policy_path, std::ios::binary);
        const uint32_t magic = nerdle::kMicroPolicyMagic;
        const uint32_t ver = (n <= 128) ? nerdle::kPolicyFormatVer1 : nerdle::kPolicyFormatVer2;
        const uint32_t nent = static_cast<uint32_t>(entries.size());
        const uint8_t neq = static_cast<uint8_t>(n);
        wf.write(reinterpret_cast<const char*>(&magic), 4);
        wf.write(reinterpret_cast<const char*>(&ver), 4);
        wf.write(reinterpret_cast<const char*>(&neq), 1);
        char pad[3] = {};
        wf.write(pad, 3);
        wf.write(reinterpret_cast<const char*>(&nent), 4);
        for (const auto& e : entries) {
            if (ver == nerdle::kPolicyFormatVer1) {
                wf.write(reinterpret_cast<const char*>(&e.first.w[0]), 8);
                wf.write(reinterpret_cast<const char*>(&e.first.w[1]), 8);
            } else {
                wf.write(reinterpret_cast<const char*>(e.first.w), 32);
            }
            wf.write(reinterpret_cast<const char*>(&e.second), 1);
        }
        std::cout << "Wrote " << nent << " policy entries to " << write_policy_path << "\n";
    }
    return 0;
}
