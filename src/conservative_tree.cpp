/**
 * Exact conservative strategy for a larger pool, given a fixed opening guess.
 *
 * After the opening, secrets split by feedback into independent buckets (each must have <= 256
 * secrets). Each bucket is solved exactly by bitmask DP; guesses may be ANY pool equation. The
 * objective is lexicographic on the histogram of guesses needed (worst case first), which is
 * additive over buckets, so the per-bucket optima combine into the optimum for the opening.
 * See conservative_optimal.cpp for the single-state version.
 *
 * Output: decision tree, one line per node with >= 2 candidates:
 *   <feedback after guess 1> <feedback after guess 2> ... TAB <guess to play at that node>
 * Nodes with a single candidate are not listed (play that equation).
 *
 * Usage: ./conservative_tree --pool data/equations_7.txt --opening 6+25=31 --out data/x.tsv
 *          [--bucket-only FB] [--list-openers K]
 */
#include "nerdle_core.hpp"
#include "micro_policy.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <map>
#include <mutex>
#include <set>
#ifdef __AVX2__
#include <immintrin.h>
#endif
#include <string>
#include <unordered_map>
#include <vector>

#ifdef _OPENMP
#include <omp.h>
#endif

using nerdle::PolicyMask;
using nerdle::PolicyMaskHash;
using nerdle::eq_mask;
using nerdle::for_each_bit;
using nerdle::popcount;
using nerdle::set_bit;

constexpr int H = 12;
using Vec = std::array<int32_t, H>;

static bool lex_less(const Vec& a, const Vec& b) {
    for (int j = H - 1; j >= 1; j--)
        if (a[j] != b[j])
            return a[j] < b[j];
    return false;
}

struct Bucket {
    std::vector<int> secrets; /* pool indices */
    std::string fb;
    std::vector<std::pair<std::string, std::string>> lines; /* path, guess */
    Vec hist{};
};

/**
 * Exact values of small candidate sets, shared by every opener and bucket. The value of a set of
 * secrets depends only on the set (guesses are the global pool), so a set seen under another
 * opener can be reused. Keyed by a 128-bit commutative hash of the pool indices.
 */
struct SetKey {
    uint64_t a, b;
    bool operator==(const SetKey& o) const { return a == o.a && b == o.b; }
};
struct SetKeyHash {
    size_t operator()(const SetKey& k) const { return static_cast<size_t>(k.a ^ (k.b * 0x9E3779B97F4A7C15ull)); }
};
struct GlobalCache {
    static constexpr int SHARDS = 256;
    struct Val {
        Vec v;
        int g;
    };
    std::mutex mu[SHARDS];
    std::unordered_map<SetKey, Val, SetKeyHash> map[SHARDS];
    bool get(const SetKey& k, Val& out) {
        const int sh = static_cast<int>(k.a % SHARDS);
        std::lock_guard<std::mutex> lk(mu[sh]);
        auto it = map[sh].find(k);
        if (it == map[sh].end())
            return false;
        out = it->second;
        return true;
    }
    void put(const SetKey& k, const Val& v) {
        const int sh = static_cast<int>(k.a % SHARDS);
        std::lock_guard<std::mutex> lk(mu[sh]);
        map[sh].emplace(k, v);
    }
};
GlobalCache gcache;
bool use_gcache = false; // measured: no speedup across openers (105 s vs 113 s on 30 openers); enable with --gcache
constexpr int KCACHE = 24; /* cache states of at most this many secrets */

/**
 * Exact solver for one bucket. fb[g*m + s] = feedback of guess g on bucket secret s.
 *
 * Pruning (exact): the lexicographic optimum first minimises the worst case D = mind(state), so
 * only partitions whose every cell can finish within D-1 further guesses can be optimal; mind and
 * the yes/no test feas(cell, d) use early exit instead of exact values. Partial histograms only
 * grow, so a partition is abandoned once its partial sum is already lexicographically worse than
 * the best found.
 */
struct Solver {
    const std::vector<std::string>& eqs;
    int n, m;
    std::vector<uint32_t> fb;
    struct Entry {
        Vec v;
        int g;
    };
    std::unordered_map<PolicyMask, Entry, PolicyMaskHash> memo;
    /* worst-case knowledge per state: infeasible within lo guesses, feasible within hi guesses */
    struct Bound {
        int lo = 1, hi = 99;
    };
    std::unordered_map<PolicyMask, Bound, PolicyMaskHash> bounds;
    std::vector<int> secret_pool_idx;
    Vec single{};
    bool inner_parallel = true;

    /* Per guess g: its feedback classes over the whole bucket, as secret masks.
     * Splitting any state `mask` by g is then { cm & mask } over g's classes. */
    std::vector<PolicyMask> cm;      /* flattened class masks */
    std::vector<uint32_t> cm_code;   /* feedback code of each class */
    std::vector<uint32_t> cm_start;  /* n + 1 offsets into cm */
    std::vector<int> sidx;           /* bucket secret index of guess g, or -1 */
    int nw;                          /* 64-bit words used by masks (m + 63) / 64 */

    Solver(const std::vector<std::string>& e, const std::vector<int>& secrets, const std::vector<uint16_t>& fbm,
           bool par)
        : eqs(e), n(static_cast<int>(e.size())), m(static_cast<int>(secrets.size())), secret_pool_idx(secrets),
          inner_parallel(par), sidx(e.size(), -1), nw((static_cast<int>(secrets.size()) + 63) / 64) {
        single[1] = 1;
        for (int s = 0; s < m; s++)
            sidx[secrets[s]] = s;
        std::vector<std::vector<std::pair<uint32_t, PolicyMask>>> per(n);
        cid.assign(static_cast<size_t>(n) * m, 0); /* class id of secret s under guess g */
#pragma omp parallel for schedule(static) if (par)
        for (int g = 0; g < n; g++) {
            /* Group the bucket's secrets by feedback code with a stamped table (no sort). Class ids
             * are in order of first appearance. */
            static thread_local std::vector<uint32_t> stamp;
            static thread_local std::vector<uint8_t> id_of;
            static thread_local uint32_t gen = 0;
            if (stamp.empty()) {
                stamp.assign(65536, 0);
                id_of.assign(65536, 0);
            }
            ++gen;
            const uint16_t* row = &fbm[static_cast<size_t>(g) * n];
            auto& cl = per[g];
            for (int s = 0; s < m; s++) {
                const uint16_t c = row[secrets[s]];
                if (stamp[c] != gen) {
                    stamp[c] = gen;
                    id_of[c] = static_cast<uint8_t>(cl.size());
                    cl.push_back({c, PolicyMask{}});
                }
                const uint8_t id = id_of[c];
                cl[id].second.w[s >> 6] |= 1ull << (s & 63);
                cid[static_cast<size_t>(g) * m + s] = id;
            }
        }
        cm_start.assign(n + 1, 0);
        for (int g = 0; g < n; g++)
            cm_start[g + 1] = cm_start[g] + static_cast<uint32_t>(per[g].size());
        cm.reserve(cm_start[n]);
        cm_code.reserve(cm_start[n]);
        for (int g = 0; g < n; g++)
            for (auto& pr : per[g]) {
                cm_code.push_back(pr.first);
                cm.push_back(pr.second);
            }
        /* Reduce the guess list; exact for both rules because a state's value depends only on the
         * partition it induces and on whether the guess is itself a candidate:
         *  - same partition of the whole bucket -> same split of every sub-state: keep one;
         *  - a non-secret guess whose bucket partition is refined by another guess's (finer or equal
         *    classes, no larger worst-case histogram: every cell of the coarser guess splits into
         *    cells of the finer one, so the coarser strategy restricted to them finishes no later)
         *    is dominated. Secrets are always kept (they can win outright). */
        std::unordered_map<uint64_t, int> seen;
        std::vector<int> cand;
        for (int g = 0; g < n; g++) {
            if (sidx[g] >= 0) {
                cand.push_back(g);
                continue;
            }
            uint64_t h = 0;
            for (uint32_t i = cm_start[g]; i < cm_start[g + 1]; i++) {
                uint64_t acc = 0;
                for (int w = 3; w >= 0; w--)
                    acc = mix64(cm[i].w[w] + acc);
                h += acc;
            }
            if (seen.emplace(h, g).second)
                cand.push_back(g);
        }
        auto ncl = [&](int g) { return cm_start[g + 1] - cm_start[g]; };
        std::stable_sort(cand.begin(), cand.end(), [&](int a, int b) { return ncl(a) > ncl(b); });
        std::vector<int> doms; /* kept guesses, finest first */
        /* Prefilter: if d refines g, every secret pair that g separates is also separated by d.
         * sig[g] bit q = "g separates sampled pair q"; (sig[g] & ~sig[d]) != 0 rules d out cheaply. */
        std::vector<uint64_t> sig(n, 0);
        if (m >= 2) {
            uint8_t pi[64], pj[64];
            uint64_t r = 0x9E3779B97F4A7C15ull;
            for (int q = 0; q < 64; q++) {
                r = r * 6364136223846793005ull + 1442695040888963407ull;
                pi[q] = static_cast<uint8_t>((r >> 33) % m);
                pj[q] = static_cast<uint8_t>((pi[q] + 1 + (r >> 17) % (m - 1)) % m);
            }
            for (int g : cand) {
                const uint8_t* cg = &cid[static_cast<size_t>(g) * m];
                uint64_t v = 0;
                for (int q = 0; q < 64; q++)
                    v |= static_cast<uint64_t>(cg[pi[q]] != cg[pj[q]]) << q;
                sig[g] = v;
            }
        }
        for (int g : cand) {
            bool dominated = false;
            if (sidx[g] < 0) {
                for (int d : doms) {
                    if (ncl(d) <= ncl(g))
                        break; /* equal class count + refinement would mean the same partition (deduped) */
                    if (sig[g] & ~sig[d])
                        continue;
                    /* d refines g iff every class of d lies inside one class of g: look up the g-class
                     * of the class's first secret and test the subset relation on the masks. */
                    bool ok = true;
                    const uint8_t* cg = &cid[static_cast<size_t>(g) * m];
                    for (uint32_t i = cm_start[d]; i < cm_start[d + 1] && ok; i++) {
                        const PolicyMask& cd_mask = cm[i];
                        int first = 0;
                        while (!cd_mask.w[first >> 6])
                            first += 64;
                        first += __builtin_ctzll(cd_mask.w[first >> 6]);
                        const PolicyMask& cg_mask = cm[cm_start[g] + cg[first]];
                        for (int w = 0; w < 4; w++)
                            ok &= (cd_mask.w[w] & ~cg_mask.w[w]) == 0;
                    }
                    if (ok) {
                        dominated = true;
                        break;
                    }
                }
            }
            if (!dominated) {
                act.push_back(g);
                doms.push_back(g);
            }
        }
        std::sort(act.begin(), act.end());
        build_separation();
    }

    /* sep[pair(i,j)] = bitset over act positions of guesses that put secrets i and j in different
     * classes. The guesses separating every pair of a state are the AND of its pairs' bitsets. */
    static constexpr int KFAST = 10; /* largest state size answered from the pair bitsets */
    std::vector<int> actpos;
    std::vector<uint64_t> sep;
    int aw = 0;
    size_t pair_index(int i, int j) const { return static_cast<size_t>(i) * (2 * m - i - 1) / 2 + (j - i - 1); }

    void build_separation() {
        actpos.assign(n, -1);
        for (size_t a = 0; a < act.size(); a++)
            actpos[act[a]] = static_cast<int>(a);
        aw = static_cast<int>((act.size() + 63) / 64);
        sep.assign(static_cast<size_t>(m) * (m - 1) / 2 * aw, 0);
        /* Transposed class ids, one row per secret across the active guesses (padded to 32 so the
         * AVX2 loop below can compare 32 guesses per instruction). */
        const size_t na = act.size(), rowlen = (na + 31) & ~size_t(31);
        std::vector<uint8_t> t(static_cast<size_t>(m) * rowlen, 0);
        for (size_t a = 0; a < na; a++) {
            const uint8_t* row = &cid[static_cast<size_t>(act[a]) * m];
            for (int i = 0; i < m; i++)
                t[static_cast<size_t>(i) * rowlen + a] = row[i];
        }
        const uint64_t tail = (na & 63) ? ((1ull << (na & 63)) - 1) : ~0ull;
        for (int i = 0; i < m; i++)
            for (int j = i + 1; j < m; j++) {
                uint64_t* out = &sep[pair_index(i, j) * aw];
                const uint8_t* ri = &t[static_cast<size_t>(i) * rowlen];
                const uint8_t* rj = &t[static_cast<size_t>(j) * rowlen];
                for (size_t a = 0; a < rowlen; a += 32) {
#ifdef __AVX2__
                    const __m256i x = _mm256_loadu_si256(reinterpret_cast<const __m256i*>(ri + a));
                    const __m256i y = _mm256_loadu_si256(reinterpret_cast<const __m256i*>(rj + a));
                    const uint32_t diff = ~static_cast<uint32_t>(_mm256_movemask_epi8(_mm256_cmpeq_epi8(x, y)));
#else
                    uint32_t diff = 0;
                    for (int q = 0; q < 32; q++)
                        diff |= static_cast<uint32_t>(ri[a + q] != rj[a + q]) << q;
#endif
                    out[a >> 6] |= static_cast<uint64_t>(diff) << (a & 32);
                }
                out[aw - 1] &= tail; /* drop padding lanes */
            }
    }

    /** For a state of 2..KFAST secrets: does some guess separate all of them? Sets `g` to a
     *  candidate (secret in the state) if one separates the rest, else to any separating guess.
     *  Returns 0 = none, 1 = separating guess that is not a candidate, 2 = a candidate separates. */
    int fully_separable(PolicyMask mask, int& g) const {
        uint8_t sec[KFAST];
        int k = 0;
        for_each_bit(mask, [&](int x) { sec[k++] = static_cast<uint8_t>(x); });
        std::vector<uint64_t> f(aw, ~0ull);
        for (int i = 0; i < k; i++)
            for (int j = i + 1; j < k; j++) {
                const uint64_t* pb = &sep[pair_index(sec[i], sec[j]) * aw];
                for (int w = 0; w < aw; w++)
                    f[w] &= pb[w];
            }
        for (int i = 0; i < k; i++) { /* a candidate that separates everyone wins outright */
            const int ap = actpos[secret_pool_idx[sec[i]]];
            if (ap >= 0 && (f[ap >> 6] >> (ap & 63) & 1ull)) {
                g = secret_pool_idx[sec[i]];
                return 2;
            }
        }
        for (int w = 0; w < aw; w++) {
            const uint64_t bits = f[w] & ((w == aw - 1 && (act.size() & 63)) ? ((1ull << (act.size() & 63)) - 1) : ~0ull);
            if (bits) {
                g = act[(w << 6) + __builtin_ctzll(bits)];
                return 1;
            }
        }
        return 0;
    }
    std::vector<int> act; /* active guesses (see above) */
    std::vector<uint8_t> cid; /* cid[g * m + s]: class id of bucket secret s under guess g */

    using Cells = std::vector<std::pair<uint32_t, PolicyMask>>;
    struct Part {
        int g;
        bool gin;
        Cells cells;
        int max_cell;
    };

    static uint64_t mix64(uint64_t x) {
        x += 0x9E3779B97F4A7C15ull;
        x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ull;
        x = (x ^ (x >> 27)) * 0x94D049BB133111EBull;
        return x ^ (x >> 31);
    }

    /** Cells of guess g over mask (only non-empty classes). */
    void cells_of(PolicyMask mask, int g, Cells& cells, bool& gin) const {
        cells.clear();
        gin = sidx[g] >= 0 && (mask.w[sidx[g] >> 6] >> (sidx[g] & 63) & 1ull);
        for (uint32_t i = cm_start[g]; i < cm_start[g + 1]; i++) {
            PolicyMask sub;
            bool any = false;
            for (int w = 0; w < 4; w++) {
                sub.w[w] = cm[i].w[w] & mask.w[w];
                any |= sub.w[w] != 0;
            }
            if (any)
                cells.push_back({cm_code[i], sub});
        }
    }

    template <int NW>
    void summarize(PolicyMask mask, std::vector<uint64_t>& hash, std::vector<int16_t>& maxc,
                   std::vector<int16_t>& ncell, std::vector<char>& gins, std::vector<char>& ok,
                   bool par) const {
        const int na = static_cast<int>(act.size());
#pragma omp parallel for schedule(static) if (par)
        for (int a = 0; a < na; a++) {
            const int g = act[a];
            uint64_t h = 0;
            int mc = 0, nc = 0;
            for (uint32_t i = cm_start[g]; i < cm_start[g + 1]; i++) {
                uint64_t x[NW];
                uint64_t any = 0;
                int pc = 0;
                for (int w = 0; w < NW; w++) {
                    x[w] = cm[i].w[w] & mask.w[w];
                    any |= x[w];
                    pc += __builtin_popcountll(x[w]);
                }
                uint64_t acc = 0;
                for (int w = NW - 1; w >= 0; w--)
                    acc = mix64(x[w] + acc);
                const uint64_t nz = any != 0; /* branch-free: empty classes add nothing */
                nc += static_cast<int>(nz);
                mc = pc > mc ? pc : mc;
                h += acc & (0 - nz);
            }
            const int si = sidx[g];
            const bool gin = si >= 0 && (mask.w[si >> 6] >> (si & 63) & 1ull);
            gins[g] = gin;
            ok[g] = gin || nc > 1;
            ncell[g] = static_cast<int16_t>(nc);
            maxc[g] = static_cast<int16_t>(mc);
            hash[g] = h ^ (gin ? 0x5bd1e995ull : 0);
        }
    }

    /** Same outputs as summarize<>, for states of k <= 16 secrets, read straight from the class ids:
     *  the partition's canonical labeling (each secret labelled by the first secret in its class)
     *  packs into 64 bits and mix64 is a bijection, so the hash is collision-free. */
    void summarize_small(PolicyMask mask, int k, std::vector<uint64_t>& hash, std::vector<int16_t>& maxc,
                         std::vector<int16_t>& ncell, std::vector<char>& gins, std::vector<char>& ok,
                         bool par) const {
        uint8_t sec[16];
        int kk = 0;
        for_each_bit(mask, [&](int s) { sec[kk++] = static_cast<uint8_t>(s); });
        const int na = static_cast<int>(act.size());
#pragma omp parallel for schedule(static) if (par)
        for (int a = 0; a < na; a++) {
            const int g = act[a];
            const uint8_t* row = &cid[static_cast<size_t>(g) * m];
            uint8_t l[16];
            for (int i = 0; i < k; i++)
                l[i] = row[sec[i]];
            uint64_t canon = 0;
            uint8_t cnt[16] = {};
            int nc = 0, mc = 0;
            for (int i = 0; i < k; i++) {
                int first = i;
                for (int j = 0; j < i; j++)
                    if (l[j] == l[i]) {
                        first = j;
                        break;
                    }
                canon |= static_cast<uint64_t>(first) << (4 * i);
                nc += first == i;
                const int c = ++cnt[first];
                mc = c > mc ? c : mc;
            }
            const int si = sidx[g];
            const bool gin = si >= 0 && (mask.w[si >> 6] >> (si & 63) & 1ull);
            gins[g] = gin;
            ok[g] = gin || nc > 1;
            ncell[g] = static_cast<int16_t>(nc);
            maxc[g] = static_cast<int16_t>(mc);
            hash[g] = mix64(canon) ^ (gin ? 0x5bd1e995ull : 0);
        }
    }

    std::unordered_map<PolicyMask, std::vector<int>, PolicyMaskHash> rep_cache;

    /** One representative guess per distinct partition of `mask` (a candidate when possible),
     *  most balanced first. Cached per state. */
    const std::vector<int>& rep_order(PolicyMask mask) {
        auto it = rep_cache.find(mask);
        if (it != rep_cache.end())
            return it->second;
        const int k = popcount(mask);
        std::vector<uint64_t> hash(n);
        std::vector<int16_t> maxc(n), ncell(n);
        std::vector<char> gins(n), ok(n);
        const bool par = inner_parallel && k >= 12;
        if (k <= 16) {
            summarize_small(mask, k, hash, maxc, ncell, gins, ok, par);
        } else {
            switch (nw) {
            case 1: summarize<1>(mask, hash, maxc, ncell, gins, ok, par); break;
            case 2: summarize<2>(mask, hash, maxc, ncell, gins, ok, par); break;
            case 3: summarize<3>(mask, hash, maxc, ncell, gins, ok, par); break;
            default: summarize<4>(mask, hash, maxc, ncell, gins, ok, par); break;
            }
        }
        std::unordered_map<uint64_t, int> rep;
        rep.reserve(act.size());
        for (int g : act) {
            if (!ok[g])
                continue;
            auto r = rep.find(hash[g]);
            if (r == rep.end())
                rep[hash[g]] = g;
            else if (gins[g] && !gins[r->second])
                r->second = g;
        }
        std::vector<int> out;
        out.reserve(rep.size());
        for (auto& kv : rep)
            out.push_back(kv.second);
        std::sort(out.begin(), out.end(), [&](int a, int b) {
            if (maxc[a] != maxc[b])
                return maxc[a] < maxc[b];
            if (ncell[a] != ncell[b])
                return ncell[a] > ncell[b];
            return a < b;
        });
        return rep_cache.emplace(mask, std::move(out)).first->second;
    }

    Part make_part(PolicyMask mask, int g) const {
        Part pt;
        pt.g = g;
        cells_of(mask, g, pt.cells, pt.gin);
        pt.max_cell = 0;
        return pt;
    }

    bool own_cell(const Part& pt, const std::pair<uint32_t, PolicyMask>& c) const {
        if (!pt.gin || popcount(c.second) != 1)
            return false;
        int only = -1;
        for_each_bit(c.second, [&](int s) { only = s; });
        return secret_pool_idx[only] == pt.g;
    }

    /** Can `mask` be finished within d further guesses (any pool guess allowed)? */
    bool feas(PolicyMask mask, int d) {
        const int k = popcount(mask);
        if (k == 1)
            return d >= 1;
        if (d <= 1)
            return false;
        if (k == 2)
            return true; /* guess one, then the other */
        if (k <= KFAST) {
            int g;
            if (fully_separable(mask, g)) /* worst case 2 */
                return true;
            if (d == 2)
                return false;
        }
        Bound& bd = bounds[mask];
        if (bd.hi <= d)
            return true;
        if (bd.lo >= d)
            return false;
        bool found = false;
        for (int pg : rep_order(mask)) {
            const Part pt = make_part(mask, pg);
            bool good = true;
            /* big cells first: they fail soonest */
            std::vector<const std::pair<uint32_t, PolicyMask>*> cs;
            for (const auto& c : pt.cells)
                if (!own_cell(pt, c))
                    cs.push_back(&c);
            std::sort(cs.begin(), cs.end(), [](auto* a, auto* b) { return popcount(a->second) > popcount(b->second); });
            for (auto* c : cs) {
                if (!feas(c->second, d - 1)) {
                    good = false;
                    break;
                }
            }
            if (good) {
                found = true;
                break;
            }
        }
        Bound& b2 = bounds[mask]; /* map may have rehashed */
        if (found)
            b2.hi = std::min(b2.hi, d);
        else
            b2.lo = std::max(b2.lo, d);
        return found;
    }

    int mind(PolicyMask mask) {
        if (popcount(mask) == 1)
            return 1;
        for (int d = 2; d < H - 1; d++)
            if (feas(mask, d))
                return d;
        std::cerr << "no strategy within " << H - 2 << " guesses\n";
        std::exit(2);
    }

    SetKey set_key(PolicyMask mask) const {
        SetKey k{0, 0};
        for_each_bit(mask, [&](int sec) {
            const uint64_t id = static_cast<uint64_t>(secret_pool_idx[sec]);
            k.a += mix64(id ^ 0xA5A5A5A55A5A5A5Aull);
            k.b += mix64(id * 3 + 0x123456789ABCDEFull);
        });
        return k;
    }

    const Entry& V(PolicyMask mask) {
        auto it = memo.find(mask);
        if (it != memo.end())
            return it->second;
        const int kk = popcount(mask);
        SetKey key{0, 0};
        const bool cacheable = use_gcache && kk >= 3 && kk <= KCACHE;
        if (cacheable) {
            key = set_key(mask);
            GlobalCache::Val gv;
            if (gcache.get(key, gv)) {
                Entry e{};
                e.v = gv.v;
                e.g = gv.g;
                return memo.emplace(mask, e).first->second;
            }
        }
        if (popcount(mask) == 2) { /* guess either secret: one wins now, the other next */
            int first = -1;
            for_each_bit(mask, [&](int sec) { if (first < 0) first = sec; });
            Entry e{};
            e.v[1] = 1;
            e.v[2] = 1;
            e.g = secret_pool_idx[first];
            return memo.emplace(mask, e).first->second;
        }
        if (popcount(mask) <= KFAST) {
            int g;
            const int r = fully_separable(mask, g);
            if (r) { /* worst case 2: a separating candidate leaves k-1 for guess 2, else all k */
                Entry e{};
                const int k = popcount(mask);
                if (r == 2) {
                    e.v[1] = 1;
                    e.v[2] = k - 1;
                } else {
                    e.v[2] = k;
                }
                e.g = g;
                return memo.emplace(mask, e).first->second;
            }
        }
        const int D = mind(mask);
        Entry best{};
        bool have = false, best_gin = false;
        for (int pg : rep_order(mask)) {
            const Part pt = make_part(mask, pg);
            std::vector<const std::pair<uint32_t, PolicyMask>*> cs;
            bool good = true;
            for (const auto& c : pt.cells) {
                if (own_cell(pt, c))
                    continue;
                if (!feas(c.second, D - 1)) {
                    good = false;
                    break;
                }
                cs.push_back(&c);
            }
            if (!good)
                continue;
            std::sort(cs.begin(), cs.end(), [](auto* a, auto* b) { return popcount(a->second) > popcount(b->second); });
            Vec out{};
            if (pt.gin)
                out[1] = 1;
            bool pruned = false;
            for (auto* c : cs) {
                Vec v = popcount(c->second) == 1 ? single : V(c->second).v;
                for (int j = 1; j < H - 1; j++)
                    out[j + 1] += v[j];
                if (have && lex_less(best.v, out)) { /* partial sum already worse: sums only grow */
                    pruned = true;
                    break;
                }
            }
            if (pruned)
                continue;
            if (!have || lex_less(out, best.v) || (!lex_less(best.v, out) && pt.gin && !best_gin)) {
                best = {out, pt.g};
                best_gin = pt.gin;
                have = true;
            }
        }
        if (cacheable)
            gcache.put(key, {best.v, best.g});
        return memo.emplace(mask, best).first->second;
    }

    void emit(PolicyMask mask, const std::string& path, std::vector<std::pair<std::string, std::string>>& lines, int N) {
        if (popcount(mask) == 1)
            return;
        int g = V(mask).g;
        lines.push_back({path, eqs[g]});
        Cells cells;
        bool gin;
        cells_of(mask, g, cells, gin);
        for (const auto& c : cells)
            emit(c.second, path + " " + nerdle::feedback_packed_to_string(c.first, N), lines, N);
    }
};

namespace {

/* Periodic progress line on stderr: tick(f) prints f() at most once per interval (default 180 s). */
struct Progress {
    std::chrono::steady_clock::time_point t0 = std::chrono::steady_clock::now();
    std::atomic<long> last_ms{0};
    long interval_ms = 180000;
    double elapsed() const { return std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count(); }
    template <class F>
    void tick(F&& f) {
        const long now = static_cast<long>(elapsed() * 1000);
        long prev = last_ms.load();
        if (now - prev >= interval_ms && last_ms.compare_exchange_strong(prev, now)) {
            static std::mutex out;
            std::lock_guard<std::mutex> lk(out);
            std::cerr << "[" << static_cast<int>(now / 1000) << " s] " << f() << std::endl;
        }
    }
};
Progress progress;

std::vector<std::string> eqs;
std::vector<uint16_t> fbm; /* fbm[g * n + s] = feedback code of guess g on secret s */
int n = 0, N = 0;

std::vector<Bucket> make_buckets(int og) {
    std::unordered_map<uint16_t, Bucket> bm;
    for (int s = 0; s < n; s++) {
        Bucket& b = bm[fbm[static_cast<size_t>(og) * n + s]];
        b.secrets.push_back(s);
    }
    std::vector<Bucket> out;
    for (auto& kv : bm) {
        kv.second.fb = nerdle::feedback_packed_to_string(kv.first, N);
        out.push_back(std::move(kv.second));
    }
    std::sort(out.begin(), out.end(), [](const Bucket& a, const Bucket& b) {
        return a.secrets.size() != b.secrets.size() ? a.secrets.size() > b.secrets.size() : a.fb < b.fb;
    });
    return out;
}

Vec all_mask_hist(Solver& sv, int m) {
    PolicyMask all{};
    for (int s = 0; s < m; s++) all = set_bit(all, s);
    return sv.V(all).v;
}

void print_vec(const Vec& total) {
    double sum = 0;
    int cnt = 0;
    for (int j = 1; j < H; j++) { sum += double(j) * total[j]; cnt += total[j]; }
    std::cout << "mean " << std::fixed << std::setprecision(4) << sum / cnt << "  dist";
    for (int j = 1; j < H; j++) if (total[j]) std::cout << "  " << j << ":" << total[j];
}

/**
 * Full or screened evaluation of one opener. With `target` > 0 the opener is rejected as soon as
 * a bucket cannot finish within target-1 further guesses (cheap yes/no test); with `best` set it
 * is abandoned once the running total is lexicographically worse than best (partial sums only
 * grow). Returns false when rejected/abandoned. `keep_tree` also records the decision tree.
 */
bool evaluate(int og, int target, const Vec* best, Vec& total, std::vector<Bucket>& buckets, bool keep_tree,
              const char** why) {
    buckets = make_buckets(og);
    total = Vec{};
    if (!buckets.empty() && buckets[0].secrets.size() > 256) { /* masks hold 256 secrets */
        *why = "unsolved: bucket larger than 256";
        return false;
    }
    std::atomic<bool> stop{false};
    std::atomic<int> reason{0};
    std::atomic<int> buckets_done{0};
    std::mutex mu;
    const int nb = static_cast<int>(buckets.size());
#pragma omp parallel for schedule(dynamic, 1)
    for (int b = 0; b < nb; b++) {
        if (stop.load())
            continue;
        Bucket& bk = buckets[b];
        Vec h{};
        if (bk.secrets.size() == 1) {
            h[bk.fb == std::string(N, 'G') ? 1 : 2] = 1;
        } else {
            Solver sv(eqs, bk.secrets, fbm, false);
            PolicyMask all{};
            for (int s = 0; s < static_cast<int>(bk.secrets.size()); s++) all = set_bit(all, s);
            if (target > 0 && !sv.feas(all, target - 1)) {
                reason = 1;
                stop = true;
                continue;
            }
            Vec v = sv.V(all).v;
            for (int j = 1; j < H - 1; j++) h[j + 1] = v[j];
            if (keep_tree)
                sv.emit(all, bk.fb, bk.lines, N);
        }
        bk.hist = h;
        const int finished = ++buckets_done;
        progress.tick([&] {
            return "solving opener " + eqs[og] + ": " + std::to_string(finished) + "/" + std::to_string(nb) +
                   " buckets done (largest-first)";
        });
        std::lock_guard<std::mutex> lk(mu);
        for (int j = 1; j < H; j++) total[j] += h[j];
        if (best && lex_less(*best, total)) {
            reason = 2;
            stop = true;
        }
    }
    if (stop.load()) {
        *why = reason == 1 ? "cannot guarantee target" : "worse than best so far";
        return false;
    }
    return true;
}

/**
 * Lower bound on the number of secrets that need a 4th guess (or more) after opener `og`:
 * guess 3 can finish at most one secret per feedback class of guess 2, so a bucket of size k has
 * at least k - (max over guesses of its class count) secrets left for guess 4. Valid for any
 * worst-case target; ignores whether guess 3 can also split the rest of its class.
 */
int lower_bound4(int og, int cutoff = -1) {
    /* Sequential over buckets (largest first); every term is >= 0, so the running sum is itself a
     * valid lower bound and the opener can be dropped as soon as it exceeds `cutoff`. */
    std::vector<Bucket> bks = make_buckets(og);
    static thread_local std::vector<uint32_t> stamp;
    static thread_local uint32_t gen = 0;
    if (stamp.empty())
        stamp.assign(65536, 0);
    int total = 0;
    for (const Bucket& bk : bks) {
        const auto& sec = bk.secrets;
        const int m = static_cast<int>(sec.size());
        if (m < 2)
            continue;
        int best = 0;
        for (int g = 0; g < n && best < m; g++) { /* best == m: every secret separated, term 0 */
            ++gen;
            const uint16_t* row = &fbm[static_cast<size_t>(g) * n];
            int ncl = 0;
            for (int s = 0; s < m; s++) {
                const uint16_t c = row[sec[s]];
                if (stamp[c] != gen) {
                    stamp[c] = gen;
                    ncl++;
                }
            }
            best = ncl > best ? ncl : best;
        }
        total += m - best;
        if (cutoff >= 0 && total > cutoff)
            return total;
    }
    return total;
}

} // namespace

int main(int argc, char** argv) {
    std::string pool_path = "data/equations_7.txt", opening, out_path, only_fb, baseline;
    int search_k = 0, target = 4, min_distinct = 0, lb_stats = 0, cutoff = -1, skip_distinct = 0;
    for (int i = 1; i < argc; i++) {
        std::string a = argv[i];
        if (a == "--pool" && i + 1 < argc) pool_path = argv[++i];
        else if (a == "--opening" && i + 1 < argc) opening = argv[++i];
        else if (a == "--out" && i + 1 < argc) out_path = argv[++i];
        else if (a == "--search" && i + 1 < argc) search_k = std::atoi(argv[++i]);
        else if (a == "--target" && i + 1 < argc) target = std::atoi(argv[++i]);
        else if (a == "--min-distinct" && i + 1 < argc) min_distinct = std::atoi(argv[++i]);
        else if (a == "--baseline" && i + 1 < argc) baseline = argv[++i];
        else if (a == "--gcache") use_gcache = true;
        else if (a == "--lb-stats" && i + 1 < argc) lb_stats = std::atoi(argv[++i]);
        else if (a == "--cutoff" && i + 1 < argc) cutoff = std::atoi(argv[++i]);
        else if (a == "--skip-distinct" && i + 1 < argc) skip_distinct = std::atoi(argv[++i]);
        else if (a == "--log-secs" && i + 1 < argc) progress.interval_ms = 1000L * std::atoi(argv[++i]);
    }
    {
        std::ifstream f(pool_path);
        for (std::string l; std::getline(f, l);)
            if (!l.empty()) eqs.push_back(l);
    }
    n = static_cast<int>(eqs.size());
    N = static_cast<int>(eqs[0].size());
    fbm.resize(static_cast<size_t>(n) * n);
#pragma omp parallel for schedule(static)
    for (int g = 0; g < n; g++)
        for (int s = 0; s < n; s++)
            fbm[static_cast<size_t>(g) * n + s] = static_cast<uint16_t>(nerdle::compute_feedback_packed(eqs[g], eqs[s], N));
    auto index_of = [&](const std::string& e) {
        for (int i = 0; i < n; i++) if (eqs[i] == e) return i;
        return -1;
    };

    auto write_tree = [&](std::vector<Bucket>& bks) {
        if (out_path.empty()) return;
        std::vector<std::pair<std::string, std::string>> all;
        for (auto& bk : bks) all.insert(all.end(), bk.lines.begin(), bk.lines.end());
        std::sort(all.begin(), all.end());
        std::ofstream o(out_path);
        for (auto& l : all) o << l.first << '\t' << l.second << '\n';
        std::cerr << "wrote " << all.size() << " nodes to " << out_path << "\n";
    };

    if (lb_stats > 0) {
        /* sample openers evenly from all pool equations with all-distinct symbols */
        std::vector<int> pickable;
        for (int g = 0; g < n; g++) {
            std::set<char> sy(eqs[g].begin(), eqs[g].end());
            if (static_cast<int>(sy.size()) >= (min_distinct ? min_distinct : N)) pickable.push_back(g);
        }
        const int step = std::max<int>(1, static_cast<int>(pickable.size()) / lb_stats);
        std::cout << "opener  lb4  true4  true3  (true3 = solved at guess 3)\n";
        for (size_t idx = 0; idx < pickable.size(); idx += step) {
            const int g = pickable[idx];
            std::vector<Bucket> bks;
            Vec total;
            const char* why = "";
            if (!evaluate(g, 0, nullptr, total, bks, false, &why)) continue;
            std::cout << eqs[g] << "  " << lower_bound4(g) << "  " << total[4] << "  " << total[3] << "\n" << std::flush;
        }
        return 0;
    }
    if (search_k == 0) {
        int og = index_of(opening);
        if (og < 0) { std::cerr << "--opening required (and must be in the pool)\n"; return 1; }
        std::vector<Bucket> bks;
        Vec total;
        const char* why = "";
        auto t0 = std::chrono::steady_clock::now();
        evaluate(og, 0, nullptr, total, bks, true, &why);
        std::cout << "opening " << opening << ": ";
        print_vec(total);
        std::cout << "  (" << std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count() << " s)\n";
        write_tree(bks);
        return 0;
    }

    /* Opener search: rank candidates by number of opening classes (more, then smaller largest
     * bucket), screen each for the guarantee, solve with early abort against the best so far. */
    struct Cand { int g, classes, largest; };
    std::vector<Cand> cands;
    for (int g = 0; g < n; g++) {
        if (min_distinct > 0 || skip_distinct > 0) {
            std::set<char> sy(eqs[g].begin(), eqs[g].end());
            if (min_distinct > 0 && static_cast<int>(sy.size()) < min_distinct) continue;
            if (skip_distinct > 0 && static_cast<int>(sy.size()) >= skip_distinct) continue; /* already covered */
        }
        std::unordered_map<uint16_t, int> cnt;
        int lg = 0;
        for (int s = 0; s < n; s++) lg = std::max(lg, ++cnt[fbm[static_cast<size_t>(g) * n + s]]);
        cands.push_back({g, static_cast<int>(cnt.size()), lg});
    }
    std::sort(cands.begin(), cands.end(), [](const Cand& a, const Cand& b) {
        return a.classes != b.classes ? a.classes > b.classes : a.largest < b.largest;
    });
    if (static_cast<int>(cands.size()) > search_k) cands.resize(search_k);
    /* With a worst-case target of 4, lexicographic order starts with the number of secrets that
     * need a 4th guess. lower_bound4 is a cheap bound on it, so: try openers in increasing bound
     * order and stop for good once the bound exceeds the best count found. */
    std::vector<int> lb(n, 0);
    const bool use_lb = (target == 4);
    if (use_lb) {
        auto tl = std::chrono::steady_clock::now();
        std::atomic<int> done_lb{0}, over_cut{0};
        const int nc = static_cast<int>(cands.size());
#pragma omp parallel for schedule(dynamic, 8)
        for (int i = 0; i < nc; i++) {
            lb[cands[i].g] = lower_bound4(cands[i].g, cutoff);
            const int d = ++done_lb;
            if (cutoff >= 0 && lb[cands[i].g] > cutoff) ++over_cut;
            progress.tick([&] {
                const double el = progress.elapsed();
                return "bounds: " + std::to_string(d) + "/" + std::to_string(nc) + " openers, " +
                       std::to_string(over_cut.load()) + " already above cutoff, " +
                       std::to_string(static_cast<int>(d / std::max(el, 1.0) * 60)) + " openers/min, ETA " +
                       std::to_string(static_cast<int>(el * (nc - d) / std::max(d, 1) / 60)) + " min";
            });
        }
        if (cutoff >= 0) /* keep only openers whose (possibly partial) bound is within the cutoff */
            cands.erase(std::remove_if(cands.begin(), cands.end(), [&](const Cand& c) { return lb[c.g] > cutoff; }),
                        cands.end());
        std::stable_sort(cands.begin(), cands.end(), [&](const Cand& a, const Cand& b) { return lb[a.g] < lb[b.g]; });
        std::cerr << "lower bounds for " << nc << " openers in "
                  << std::chrono::duration<double>(std::chrono::steady_clock::now() - tl).count() << " s; "
                  << cands.size() << " within cutoff"
                  << (cands.empty() ? std::string() : "; smallest " + std::to_string(lb[cands[0].g]) + ", largest kept " +
                                                          std::to_string(lb[cands.back().g]))
                  << "\n";
    }
    if (!baseline.empty()) {
        int bg = index_of(baseline);
        if (bg >= 0) cands.insert(cands.begin(), {bg, 0, 0});
    }
    std::cerr << cands.size() << " openers to try (target worst case " << target << ")\n";

    Vec best{};
    bool have = false;
    int best_g = -1;
    int tried = 0, screened_out = 0, abandoned = 0, unsolved = 0;
    auto t0 = std::chrono::steady_clock::now();
    int pruned_by_bound = 0;
    for (size_t ci = 0; ci < cands.size(); ci++) {
        const Cand& c = cands[ci];
        if (use_lb && have && lb[c.g] > best[4]) { /* sorted by bound: every later opener is out too */
            pruned_by_bound = static_cast<int>(cands.size() - ci);
            break;
        }
        std::vector<Bucket> bks;
        Vec total;
        const char* why = "";
        bool ok = evaluate(c.g, target, have ? &best : nullptr, total, bks, false, &why);
        tried++;
        double el = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        if (!ok) {
            (why[0] == 'c' ? screened_out : why[0] == 'u' ? unsolved : abandoned)++;
            if (tried % 25 == 0)
                std::cerr << tried << "/" << cands.size() << " tried, " << screened_out << " cannot guarantee, "
                          << abandoned << " worse than best, " << el << " s\n";
            continue;
        }
        std::cout << eqs[c.g] << ": lb4 " << lb[c.g] << " classes " << c.classes << " largest " << c.largest << "  ";
        print_vec(total);
        if (!have || lex_less(total, best)) {
            have = true; best = total; best_g = c.g;
            std::cout << "   <-- best";
        }
        std::cout << "  [" << el << " s]\n" << std::flush;
    }
    std::cout << "pruned by lower bound without solving: " << pruned_by_bound << "\n";
    std::cout << "unsolved (a bucket over 256 secrets and bound not above best): " << unsolved << "\n";
    std::cout << "tried " << tried << ", " << screened_out << " cannot guarantee " << target << ", " << abandoned
              << " worse than best\n";
    if (best_g >= 0) {
        std::cout << "BEST opener " << eqs[best_g] << ": ";
        print_vec(best);
        std::cout << "\n";
        if (!out_path.empty()) {
            std::vector<Bucket> bks;
            Vec total;
            const char* why = "";
            evaluate(best_g, 0, nullptr, total, bks, true, &why);
            write_tree(bks);
        }
    }
    return 0;
}
