/**
 * Answer pool + exact answer probabilities for the rocketgames Nerdle clone (nerdle.ie), any
 * length. Mirrors its generator (ob_nerdle.js, class exported as `uZ`, called as
 * generate(length, ['+','-','*','/'])):
 *
 *   loop:
 *     k   = number of operators, P(k) from calOperatorsCountProb(L) (L=12: 3 or 4 ops only)
 *     n   = k + 2 numbers (the last is the RHS), D = L - k - 1 digits in total
 *     len = generateLengths(n, D): each of the n-1 LHS lengths is toInt(rand*(D/n+1) + 1);
 *           retried (with k fixed) until the RHS length D - sum is > 0
 *     each LHS number uniform over [10^(l-1), 10^l)   (no leading zero, no standalone 0)
 *     each operator uniform over + - * /
 *     accept if JS eval is an integer >= 0, its decimal length is the RHS length, and checkExpr
 *     (every '/' divides its immediate left operand -- or the value of a preceding '/' chain --
 *     exactly; a*b/c needs c | b, not c | a*b)
 *
 * Each accepted string arises from exactly one draw, so
 *   P(eq) ∝ P(k) * P(len | k, rhs>0) * prod 1/(9*10^(l-1)) * 4^-k.
 *
 * Output: TSV "equation<TAB>probability" (normalized), sorted by probability descending.
 *
 * Usage: ./generate_ie [--len 12] [--out data/ie_12.tsv]
 */
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

#ifdef _OPENMP
#include <omp.h>
#endif

namespace {

std::vector<double> ops_count_probs(int L) {
    int lo = 1, hi = static_cast<int>((L - 5) / 2.0 + 1);
    std::vector<double> p;
    if (lo == hi) {
        p = {1.0};
    } else {
        double acc = 0;
        for (int k = hi; k >= lo; k--) {
            double v = (k == lo) ? 1 - acc : 1 - acc - (1 - acc) / (k + 0.1);
            acc += v;
            p.push_back(v);
        }
        std::reverse(p.begin(), p.end());
    }
    if (L == 12) {
        p[2] += p[0];
        p[3] += p[1];
        p[0] = p[1] = 0;
    }
    return p;  // p[i] = P(i+1 operators)
}

// P(toInt(rand*(hi-1)+1) == l) for rand uniform in [0,1)
double len_prob(double hi, int l) {
    double w = hi - 1, a = l - 1, b = std::min<double>(l, w);
    return b > a ? (b - a) / w : 0;
}

long long pow10i(int e) {
    long long r = 1;
    while (e-- > 0) r *= 10;
    return r;
}

// checkExpr + evaluation on numbers v[0..m-1] and ops o[0..m-2]. Returns false if rejected.
bool eval_ok(const long long* v, const char* o, int m, long long& out) {
    // checkExpr, token walk: `left` is the dividend, `cur_right` the number after the last op.
    long long left = v[0], cur_right = -1;
    char prev = 0;
    for (int i = 0; i < m; i++) {
        if (i > 0) cur_right = v[i];
        if (i == m - 1) break;
        const char op = o[i];
        if (prev == '/') {
            if (cur_right == 0 || left % cur_right != 0) return false;
            left /= cur_right;
        } else if (prev != 0) {
            left = cur_right;
        }
        cur_right = -1;
        prev = op;
    }
    if (prev == '/') {
        if (cur_right == 0 || left % cur_right != 0) return false;
    }
    // evaluate with precedence, left-associative; divisions are exact by the check above
    long long sum = 0, term = v[0];
    int sign = 1;
    for (int i = 0; i < m - 1; i++) {
        char op = o[i];
        long long x = v[i + 1];
        if (op == '*') term *= x;
        else if (op == '/') {
            if (term % x != 0) return false;  // cannot happen after checkExpr
            term /= x;
        } else {
            sum += sign * term;
            sign = (op == '+') ? 1 : -1;
            term = x;
        }
    }
    sum += sign * term;
    out = sum;
    return true;
}

int ndigits(long long x) {
    int d = 1;
    while (x >= 10) x /= 10, d++;
    return d;
}

}  // namespace

int main(int argc, char** argv) {
    int L = 12;
    std::string out_path;
    for (int i = 1; i < argc; i++) {
        std::string a = argv[i];
        if (a == "--len" && i + 1 < argc) L = std::atoi(argv[++i]);
        else if (a == "--out" && i + 1 < argc) out_path = argv[++i];
    }
    if (out_path.empty()) out_path = "data/ie_" + std::to_string(L) + ".tsv";

    const char OPS[4] = {'+', '-', '*', '/'};
    std::vector<double> pk = ops_count_probs(L);
    struct Row {
        std::string eq;
        double w;
    };
    std::vector<Row> rows;

    for (int k = 1; k <= static_cast<int>(pk.size()); k++) {
        if (pk[k - 1] <= 0) continue;
        const int n = k + 2, m = n - 1, D = L - k - 1;
        const double hi = static_cast<double>(D) / n + 2;
        int maxl = 1;
        while (len_prob(hi, maxl + 1) > 0) maxl++;
        maxl = std::min(maxl, 8);  // generateValues rejects lengths >= 9

        // all LHS length vectors with rhs > 0, and their within-k normalizer
        std::vector<std::vector<int>> lvs;
        double norm = 0;
        std::vector<int> lv(m, 1);
        while (true) {
            int s = 0;
            double p = 1;
            for (int l : lv) s += l, p *= len_prob(hi, l);
            if (D - s > 0) {
                lvs.push_back(lv);
                norm += p;
            }
            int j = 0;
            while (j < m && ++lv[j] > maxl) lv[j++] = 1;
            if (j == m) break;
        }
        // retries with an rhs <= 0 or a length >= 9 do not change relative weights within k
        for (const auto& lens : lvs) {
            int s = 0;
            double w = pk[k - 1] / norm * std::pow(0.25, k);
            for (int l : lens) {
                s += l;
                w *= len_prob(hi, l) / (9.0 * pow10i(l - 1));
            }
            const int r = D - s;
            long long nvals = 1;
            std::vector<long long> lo(m), cnt(m);
            for (int i = 0; i < m; i++) {
                lo[i] = pow10i(lens[i] - 1);
                cnt[i] = 9 * lo[i];
                nvals *= cnt[i];
            }
            long long nops = 1;
            for (int i = 0; i < k; i++) nops *= 4;
#pragma omp parallel
            {
                std::vector<Row> local;
                std::vector<long long> v(m);
                std::vector<char> o(k);
#pragma omp for schedule(dynamic, 1024)
                for (long long idx = 0; idx < nvals; idx++) {
                    long long t = idx;
                    for (int i = 0; i < m; i++) v[i] = lo[i] + t % cnt[i], t /= cnt[i];
                    for (long long oi = 0; oi < nops; oi++) {
                        long long u = oi;
                        for (int i = 0; i < k; i++) o[i] = OPS[u & 3], u >>= 2;
                        long long res;
                        if (!eval_ok(v.data(), o.data(), m, res)) continue;
                        if (res < 0 || ndigits(res) != r) continue;
                        std::string eq;
                        for (int i = 0; i < m; i++) {
                            eq += std::to_string(v[i]);
                            if (i < k) eq += o[i];
                        }
                        eq += '=';
                        eq += std::to_string(res);
                        local.push_back({std::move(eq), w});
                    }
                }
#pragma omp critical
                rows.insert(rows.end(), std::make_move_iterator(local.begin()),
                            std::make_move_iterator(local.end()));
            }
            std::fprintf(stderr, "k=%d lens=", k);
            for (int l : lens) std::fprintf(stderr, "%d", l);
            std::fprintf(stderr, " rhs=%d total=%zu\n", r, rows.size());
        }
    }

    double total = 0;
    for (const auto& r : rows) total += r.w;
    std::sort(rows.begin(), rows.end(), [](const Row& a, const Row& b) {
        return a.w != b.w ? a.w > b.w : a.eq < b.eq;
    });
    std::ofstream f(out_path);
    if (!f) {
        std::cerr << "Cannot write " << out_path << "\n";
        return 1;
    }
    char buf[64];
    for (const auto& r : rows) {
        std::snprintf(buf, sizeof buf, "%.10g", r.w / total);
        f << r.eq << '\t' << buf << '\n';
    }
    double ent = 0;
    for (const auto& r : rows) {
        double p = r.w / total;
        ent -= p * std::log2(p);
    }
    std::cout << "L=" << L << " equations=" << rows.size() << " entropy=" << ent << " bits"
              << " (uniform would be " << std::log2(static_cast<double>(rows.size())) << ")\n";
    std::cout << "Saved to " << out_path << "\n";
    return 0;
}
