// layout_gpu.cpp — Patch layout on the GPU (2026-12-03): row counts (below) and the cross field solve (end).
//
// A whole cell more (or fewer) along a "wire" — a run of quads from one 3-/5-sided patch to another,
// straight across each quad — keeps every 4-sided patch's facing sides equal. So every answer is a sum
// of wires, and the search moves wires, never single arcs:
//   catalogue (CPU)   every wire, mirror-merged, with the 3-/5-sided patches whose border parity it flips
//   1 grow    (GPU)   a swarm of copies (simulated annealing) adds and removes wires from zero; the spoke
//                     and odd-border prices ramp up as it cools
//   2 charges (GPU)   each odd-bordered patch left is a charge. Bellman-Ford, one thread per (charge, node),
//                     finds the cheapest wire chain from every charge to every other; the CPU pairs them
//                     all up (greedy, then 2-opt swaps) and applies the chains
//   3 descent (GPU)   every closed chain of 2-3 wires through every 3/5 patch priced at once; the CPU takes the
//                     best ones that don't overlap, again until nothing pays. "mend": longer loops for spoke breaks
//   4 polish  (GPU)   parallel tempering: copies at a ladder of temperatures, swapped now and then; moves =
//                     wire chains that close on themselves ("worms": no new charges) or one wire by 2 cells
//   7 cycles  (GPU)   short cold polish + descent from the best so far, kept when lower
// The answer goes back to patch_layout.cpp, which checks every rule again; on a miss it tries the next rung (pairs,
// unmirrored). The only count solver since 2026-12-04 (HiGHS, the MILP it was checked against, was removed).
//
// Mirror: a wire and its mirror image move together (once if they're the same wire). The charges are then
// mirror orbits; a wire that flips just one orbit (from a patch on the mirror line, or across the line to its
// own twin) links that orbit to "ground", which takes any number of them.
#include "layout_gpu.h"

#include "gpu_shaders_generated.h"

#ifdef CHISEL_LAYOUT_GPU_APP
#include <glad/glad.h>
#include <GLFW/glfw3.h>
#include <mutex>
#endif

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <climits>
#include <set>
#include <string>
#ifndef __EMSCRIPTEN__
#include <thread>
#endif
#include <vector>

namespace layout_gpu {
namespace {

using patch_layout::CountProblem;
constexpr uint32_t NONE = 0xFFFFFFFFu;

gpu::Device g_dev;
bool g_on = false;

// std140 Params: the block of count_swarm / count_charges / count_brute (.comp and .wgsl)
struct Params {
    uint32_t na, ng, nw, no;            // arcs, 3-/5-sided patches, wires, charge nodes (ground = no)
    uint32_t nrep, mode, moves, seed;   // replicas, 0 grow / 1 polish, moves per dispatch, dispatch seed
    float    Q, Pspk, ratio, Lp;        // odd-border price, spoke-miss price, spoke ratio, price per cell below 1
    float    worm_p, tscale;            // share of worm moves, temperature scale
    uint32_t off_adj_own, off_w_touch;  // adjacency entry -> its node (brute force over every node); per wire: side totals it moves
    uint32_t off_arc_ng, off_arc_side, off_ng_side, off_ng_arcs;
    uint32_t off_w_off, off_w_ent, off_w_ng_off, off_w_ng;
    uint32_t off_w_uv, off_adj_off, off_adj, worm_max;
    uint32_t flags, kbits, lo_hard, lin;
    uint32_t nsrc, nnode, node_t, maxdeg;   // charges: sources, nodes; brute: its node (NONE: all; then nsrc =
                                            // adjacency entries), widest adjacency
    float    pair_p, pair_w;                // a 4-sided candidate's 3/5 pair: its price, + per cell its facing sides differ
    uint32_t pad_p0, pad_p1;
};
static_assert(sizeof(Params) % 16 == 0, "std140 block");
constexpr uint32_t kNeedEven = 1u, kNeedSpokes = 2u, kRoundBest = 4u;
constexpr int kRep = 16;                // u32 words per replica: E, bestE, T, rng, odd, bad, low, acc, found

double pw(double d) {                   // chords of d^2 through 0 1 2 3 5 8 13 20, slope 50 past 20 (= HiGHS model)
    static const double B[] = {0, 1, 2, 3, 5, 8, 13, 20};
    for (int i = 0; i < 7; ++i) if (d <= B[i + 1]) return B[i] * B[i] + (B[i] + B[i + 1]) * (d - B[i]);
    return 400.0 + 50.0 * (d - 20.0);
}

struct Tab {
    const CountProblem* P = nullptr;
    int na = 0, nreg = 0, ng = 0, no = 0;
    bool sym = false;
    std::vector<int> ngid, ngreg, orb;          // patch -> 3/5 id; 3/5 id -> patch; 3/5 id -> charge node
    std::vector<std::array<int, 2>> side;       // arc -> its side index in regs[0], regs[1]
    double pair_p = 0, pair_w = 0;              // 4-sided entries (3/5 pair candidates): price of a pair, per cell
};

struct Pen { double Q = 0, Pspk = 0, Lp = 0; };

double arc_cost(const Tab& T, int a, int n, const Pen& pp) {
    const CountProblem& P = *T.P;
    const double d = std::fabs(double(n) - P.t[size_t(a)]);
    double c = P.lin ? P.w[size_t(a)] * d : P.w[size_t(a)] * pw(d);
    if (n < 1) c += pp.Lp * double(1 - n);
    return c;
}
// a 3-/5-sided patch: Q if its border is odd, + Pspk x how far its (half, when odd) spokes miss the rules
double ng_pen(const Tab& T, int g, const std::vector<int>& cnt, const Pen& pp, bool& odd, bool& bad) {
    const auto& sides = T.P->sides[size_t(T.ngreg[size_t(g)])];
    const int n = int(sides.size());
    long S[5] = {0, 0, 0, 0, 0}, sum = 0;
    for (int i = 0; i < n; ++i) { for (int a : sides[size_t(i)]) S[i] += cnt[size_t(a)]; sum += S[i]; }
    odd = (sum & 1) != 0;
    if (n == 4) {       // a 3/5 pair candidate: facing sides may differ, at the pair's price; every side needs room
        const long ad = std::labs(S[0] - S[2]) + std::labs(S[1] - S[3]);
        double pen = odd ? pp.Q : 0.0;
        bad = false;
        if (ad > 0) {
            const double rm = std::max(0.0, double(ad + 1 - std::min(std::min(S[0], S[1]), std::min(S[2], S[3]))));
            bad = rm > 0.0;
            pen += T.pair_p + T.pair_w * double(ad) + pp.Pspk * rm;
        }
        return pen;
    }
    const double Th = 0.5 * double(sum);
    double lo = 1e30, hi = -1e30;
    for (int k = 0; k < n; ++k) {
        const double sp = n == 3 ? Th - double(S[k]) : Th - double(S[(k + 2) % 5]) - double(S[(k + 3) % 5]);
        lo = std::min(lo, sp); hi = std::max(hi, sp);
    }
    const double miss = std::max(0.0, 1.0 - lo) + std::max(0.0, hi - T.P->spoke_ratio * std::max(lo, 1.0));
    bad = miss > 0.0;
    return (odd ? pp.Q : 0.0) + pp.Pspk * miss;
}
struct Stat { double E = 0, len = 0; int odd = 0, bad = 0, low = 0; };
Stat energy(const Tab& T, const std::vector<int>& cnt, const Pen& pp) {
    Stat s;
    for (int a = 0; a < T.na; ++a) {
        const double c = arc_cost(T, a, cnt[size_t(a)], Pen{});
        s.len += c; s.E += arc_cost(T, a, cnt[size_t(a)], pp); s.low += cnt[size_t(a)] < 1;
    }
    for (int g = 0; g < T.ng; ++g) {
        bool o, b; s.E += ng_pen(T, g, cnt, pp, o, b);
        s.odd += o; s.bad += !o && b;
    }
    return s;
}

struct Wire { std::vector<std::pair<int, int>> ent; int u = -1, v = -1; std::vector<int> ngs; };

// pairs: 4-sided patches that join the 3/5 ones as pair candidates (wires end there too), or null
bool build_tables(const CountProblem& P, Tab& T, const std::vector<char>* pairs = nullptr) {
    T = Tab{};
    T.P = &P; T.na = P.na; T.nreg = int(P.sides.size());
    T.sym = !P.atw.empty();
    T.pair_p = std::max(P.pair_price, 0.0); T.pair_w = P.pair_w;
    T.ngid.assign(size_t(T.nreg), -1);
    for (int r = 0; r < T.nreg; ++r) {
        const size_t n = P.sides[size_t(r)].size();
        if (n == 3 || n == 5 || (n == 4 && pairs && (*pairs)[size_t(r)])) { T.ngid[size_t(r)] = T.ng++; T.ngreg.push_back(r); }
    }
    T.side.assign(size_t(T.na), {-1, -1});
    for (int r = 0; r < T.nreg; ++r)
        for (size_t i = 0; i < P.sides[size_t(r)].size(); ++i)
            for (int a : P.sides[size_t(r)][i]) {
                const auto& rg = P.regs[size_t(a)];
                if (rg[0] == rg[1]) { std::printf("   [gpu-counts] arc %d has patch %d on both sides: not handled\n", a, r); return false; }
                T.side[size_t(a)][rg[0] == r ? 0 : 1] = int(i);
            }
    for (int a = 0; a < T.na; ++a) {
        const auto& rg = P.regs[size_t(a)];
        for (int k = 0; k < 2; ++k) {
            const size_t n = P.sides[size_t(rg[size_t(k)])].size();
            if (T.side[size_t(a)][size_t(k)] < 0 || (n != 3 && n != 4 && n != 5)) {
                std::printf("   [gpu-counts] arc %d isn't on a usable patch: not handled\n", a); return false;
            }
        }
    }
    // charge nodes: one per 3/5 patch, or per mirror orbit
    std::vector<int> node_of_reg(size_t(T.nreg), -1);
    T.orb.assign(size_t(T.ng), -1);
    for (int g = 0; g < T.ng; ++g) {
        const int r = T.ngreg[size_t(g)];
        int rep = r;
        if (T.sym) {
            const int tr = P.rt[size_t(r)];
            if (tr < 0 || T.ngid[size_t(tr)] < 0) { std::printf("   [gpu-counts] patch %d has no mirror twin: not handled\n", r); return false; }
            rep = std::min(r, tr);
        }
        if (node_of_reg[size_t(rep)] < 0) node_of_reg[size_t(rep)] = T.no++;
        T.orb[size_t(g)] = node_of_reg[size_t(rep)];
    }
    if (T.sym) for (int a = 0; a < T.na; ++a) if (P.atw[size_t(a)] < 0) { std::printf("   [gpu-counts] arc %d has no mirror twin: not handled\n", a); return false; }
    return true;
}

// every wire: from each 3/5 patch's arcs, straight across quads (every branch where a side holds several
// arcs, up to kBranch per start) to the next 3/5 patch; then rings of quads no wire crossed
void build_wires(const Tab& T, std::vector<Wire>& W, int& nodes, std::vector<std::vector<std::pair<int, int>>>& adj) {
    const CountProblem& P = *T.P;
    const int na = T.na;
    auto enter_k = [&](int e, int from) { return P.regs[size_t(e)][0] == from ? 1 : 0; };
    const int kBranch = 4, kLen = std::max(64, 2 * na);
    std::vector<std::vector<int>> raw;
    std::vector<char> covered(size_t(na), 0), onpath(size_t(2 * na), 0);
    struct Fr { int a, k, i; };
    for (int g = 0; g < T.ng; ++g) {
        const int A = T.ngreg[size_t(g)];
        for (const auto& sd : P.sides[size_t(A)]) for (int e0 : sd) {
            int paths = 0;
            std::vector<int> path{e0};
            std::vector<Fr> st{{e0, enter_k(e0, A), 0}};
            onpath[size_t(2 * e0 + st[0].k)] = 1;
            while (!st.empty()) {
                const size_t top = st.size() - 1;
                const int a = st[top].a, k = st[top].k, B = P.regs[size_t(a)][size_t(k)];
                bool pop = false;
                if (T.ngid[size_t(B)] >= 0) {
                    raw.push_back(path); ++paths;
                    for (int x : path) covered[size_t(x)] = 1;
                    pop = true;
                } else if (paths >= kBranch || int(path.size()) >= kLen) {
                    pop = true;
                } else {
                    const auto& opp = P.sides[size_t(B)][size_t((T.side[size_t(a)][size_t(k)] + 2) % 4)];
                    if (st[top].i >= int(opp.size())) pop = true;
                    else {
                        const int e = opp[size_t(st[top].i++)], k2 = enter_k(e, B);
                        if (!onpath[size_t(2 * e + k2)]) { onpath[size_t(2 * e + k2)] = 1; path.push_back(e); st.push_back({e, k2, 0}); }
                    }
                }
                if (pop) { onpath[size_t(2 * a + k)] = 0; path.pop_back(); st.pop_back(); }
            }
        }
    }
    // An arc no wire crossed: on a closed strip of quads (round a limb, say), or past the branch cap. Search
    // every branch from it both ways: to a 3/5 patch each way (a wire through it), or back into itself (a ring).
    auto half = [&](int a0, int k0, std::vector<int>& out) -> int {   // 1 = reached a 3/5, 2 = ring, 0 = neither
        std::vector<int> path;
        std::vector<Fr> st{{a0, k0, 0}};
        std::vector<char> seen(size_t(2 * na), 0);
        seen[size_t(2 * a0 + k0)] = 1;
        int found = 0;
        while (!st.empty() && !found) {
            const size_t top = st.size() - 1;
            const int a = st[top].a, k = st[top].k, B = P.regs[size_t(a)][size_t(k)];
            if (T.ngid[size_t(B)] >= 0) { found = 1; break; }
            const auto& opp = P.sides[size_t(B)][size_t((T.side[size_t(a)][size_t(k)] + 2) % 4)];
            if (st[top].i >= int(opp.size()) || int(path.size()) >= kLen) {
                if (!path.empty()) path.pop_back();
                st.pop_back(); continue;
            }
            const int e = opp[size_t(st[top].i++)], k2 = enter_k(e, B);
            if (e == a0 && k2 == k0) { found = 2; break; }
            if (seen[size_t(2 * e + k2)]) continue;
            seen[size_t(2 * e + k2)] = 1; path.push_back(e); st.push_back({e, k2, 0});
        }
        out = path;
        return found;
    };
    int rings = 0, extra = 0;
    for (int a0 = 0; a0 < na; ++a0) {
        if (covered[size_t(a0)]) continue;
        std::vector<int> h0, h1;
        const int f0 = half(a0, 0, h0);
        std::vector<int> path;
        if (f0 == 2) { path.push_back(a0); path.insert(path.end(), h0.begin(), h0.end()); ++rings; }
        else if (f0 == 1 && half(a0, 1, h1) == 1) {
            path.assign(h1.rbegin(), h1.rend()); path.push_back(a0); path.insert(path.end(), h0.begin(), h0.end()); ++extra;
        } else continue;
        raw.push_back(path);
        for (int x : path) covered[size_t(x)] = 1;
    }
    // Still on no wire: a ring the other way round. One way a branch can reach a 3/5 patch while the other
    // closes on itself; needing a 3/5 both ways left dinohead's three arcs on no wire, so its whole count went
    // to HiGHS (R128 m0, 18 s; 2026-12-03). A pass of its own, after the rest: taken in the loop above, these
    // rings came first and changed the wires of layouts that never needed them.
    for (int a0 = 0; a0 < na; ++a0) {
        if (covered[size_t(a0)]) continue;
        std::vector<int> h1;
        if (half(a0, 1, h1) != 2) continue;
        std::vector<int> path{a0};
        path.insert(path.end(), h1.begin(), h1.end()); ++rings;
        raw.push_back(path);
        for (int x : path) covered[size_t(x)] = 1;
    }
    // merge repeats, add the mirror image, drop duplicates; parity flips per charge node
    std::map<std::vector<std::pair<int, int>>, int> seen;
    nodes = T.no + (T.sym ? 1 : 0);
    adj.assign(size_t(nodes), {});
    std::vector<int> par(size_t(T.ng), 0);
    for (const auto& p : raw) {
        std::map<int, int> m;
        for (int a : p) m[a] += 1;
        std::vector<std::pair<int, int>> ent(m.begin(), m.end());
        if (T.sym) {
            std::map<int, int> mm;
            for (const auto& e : ent) mm[P.atw[size_t(e.first)]] += e.second;
            std::vector<std::pair<int, int>> ment(mm.begin(), mm.end());
            if (ment != ent) { for (const auto& e : ment) m[e.first] += e.second; ent.assign(m.begin(), m.end()); }
        }
        if (seen.count(ent)) continue;
        seen[ent] = int(W.size());
        Wire w; w.ent = ent;
        std::vector<int> touched;
        for (const auto& e : ent)
            for (int k = 0; k < 2; ++k) {
                const int g = T.ngid[size_t(P.regs[size_t(e.first)][size_t(k)])];
                if (g < 0) continue;
                if (std::find(touched.begin(), touched.end(), g) == touched.end()) { touched.push_back(g); par[size_t(g)] = 0; }
                par[size_t(g)] ^= e.second & 1;
            }
        std::vector<int> F;
        for (int g : touched) if (par[size_t(g)] && std::find(F.begin(), F.end(), T.orb[size_t(g)]) == F.end()) F.push_back(T.orb[size_t(g)]);
        if (F.size() == 1 && T.sym) { w.u = F[0]; w.v = T.no; }
        else if (F.size() == 2) { w.u = F[0]; w.v = F[1]; }
        w.ngs = touched;
        if (w.u >= 0) {
            adj[size_t(w.u)].push_back({int(W.size()), w.v});
            adj[size_t(w.v)].push_back({int(W.size()), w.u});
        }
        W.push_back(std::move(w));
    }
    int nlink = 0, nneutral = 0, bare = 0;
    for (const auto& w : W) (w.u >= 0 ? nlink : nneutral) += 1;
    {
        std::vector<char> hit(size_t(na), 0);
        for (const auto& w : W) for (const auto& e : w.ent) hit[size_t(e.first)] = 1;
        for (int a = 0; a < na; ++a) bare += !hit[size_t(a)];
        if (bare) std::printf("   [gpu-counts] %d arcs on no wire\n", bare);
    }
    std::printf("   [gpu-counts] %zu wires (%d link two charge nodes, %d flip none; %d rings, %d for arcs the cap missed) from %zu walks; %d nodes\n",
                W.size(), nlink, nneutral, rings, extra, raw.size(), nodes);
}

void apply(const Tab& T, const Wire& w, int sg, std::vector<int>& cnt) {
    (void)T;
    for (const auto& e : w.ent) cnt[size_t(e.first)] += sg * e.second;
}
// the move's price on the arcs alone; huge when an arc would drop below 1
double wire_len_cost(const Tab& T, const Wire& w, int sg, const std::vector<int>& cnt) {
    double c = 0;
    for (const auto& e : w.ent) {
        const int n0 = cnt[size_t(e.first)], n1 = n0 + sg * e.second;
        if (n1 < 1) return 1e30;
        c += arc_cost(T, e.first, n1, Pen{}) - arc_cost(T, e.first, n0, Pen{});
    }
    return c;
}

// the move's price on its arcs and on its 3/5 patches' spoke misses (odd borders not priced)
double wire_cost_spk(const Tab& T, const Wire& w, int sg, std::vector<int>& cnt, double pspk) {
    const double c = wire_len_cost(T, w, sg, cnt);
    if (c >= 1e29) return c;
    const Pen pp{0.0, pspk, 0.0};
    double before = 0, after = 0; bool o, b;
    for (int g : w.ngs) before += ng_pen(T, g, cnt, pp, o, b);
    apply(T, w, sg, cnt);
    for (int g : w.ngs) after += ng_pen(T, g, cnt, pp, o, b);
    apply(T, w, -sg, cnt);
    return c + after - before;
}

double env_d(const char* k, double d) { const char* v = std::getenv(k); return v ? std::atof(v) : d; }

// ---- decimals -------------------------------------------------------------------------------------------
// The counts as decimals: x = x0 + sum_w y_w * wire_w with y real, so facing sides of every quad stay equal
// whatever y is. Length price w (x - t)^2 (the chords pw() run above d^2, so this is a floor for the whole-number
// price), arcs >= 1 and spoke rules as steep walls mu * miss^2, mu raised until they hold. Every term is a bowl,
// so the bottom is THE bottom and L-BFGS walks to it in a few hundred steps. Rounding y then gives whole counts
// with every quad still even; parity and what rounding broke are stages 2-3's job. On the GPU this would be
// slower: ~1400 numbers, and each step depends on the last (dispatch overhead per step > the step itself).
struct Dec {
    const Tab& T; const std::vector<Wire>& W; const std::vector<double>& x0;
    double mu = 1, mx = 1, ms = 1, eps = 1e-6;          // wall height, arc floor, spoke floor, ridge on y
    double ratio = 0;                                   // longest / shortest spoke held to (0: the rule's own)
    double pe = env_d("CHISEL_CG_PAIR_EPS", 0.25);      // a pair candidate's |d|, eased this wide
    const std::vector<char>* fixed = nullptr;           // wires already snapped (baked into x0; y stays 0)
    mutable std::vector<double> x, gx;
    double fg(const std::vector<double>& y, std::vector<double>& gy, double* len = nullptr) const {
        const CountProblem& P = *T.P;
        const int na = T.na;
        x = x0; gx.assign(size_t(na), 0.0);
        for (size_t w = 0; w < W.size(); ++w) if (y[w] != 0.0) for (const auto& e : W[w].ent) x[size_t(e.first)] += y[w] * e.second;
        double f = 0, L = 0;
        for (int a = 0; a < na; ++a) {
            const double d = x[size_t(a)] - P.t[size_t(a)], wa = P.w[size_t(a)];
            if (P.lin) {                                  // Huber, 0.5 wide: |d| without the kink
                const double ad = std::fabs(d), h = ad <= 0.5 ? d * d : ad - 0.25;
                L += wa * h; gx[size_t(a)] += wa * (ad <= 0.5 ? 2.0 * d : (d > 0 ? 1.0 : -1.0));
            } else { L += wa * d * d; gx[size_t(a)] += 2.0 * wa * d; }
            const double m = mx - x[size_t(a)];
            if (m > 0) { f += mu * m * m; gx[size_t(a)] -= 2.0 * mu * m; }
        }
        f += L;
        for (int g = 0; g < T.ng; ++g) {
            const auto& sides = P.sides[size_t(T.ngreg[size_t(g)])];
            const int n = int(sides.size());
            double S[5] = {0, 0, 0, 0, 0}, Th = 0, sp[5], gsp[5] = {0, 0, 0, 0, 0}, gS[5] = {0, 0, 0, 0, 0};
            for (int i = 0; i < n; ++i) { for (int a : sides[size_t(i)]) S[i] += x[size_t(a)]; Th += 0.5 * S[i]; }
            if (n == 4) {       // a pair candidate: what its facing sides differ by, at the per-cell price. |d|, eased
                // round 0 (no kink for the line search): squared, the price spread the difference thin over every
                // patch on the row, and rounding left the pair wherever the scraps summed up (wolfie 1013 vs 958)
                const double d[2] = {S[0] - S[2], S[1] - S[3]};
                for (int k = 0; k < 2; ++k) {
                    const double r = std::sqrt(d[k] * d[k] + pe * pe);
                    f += T.pair_w * (r - pe);
                    for (int a : sides[size_t(k)]) gx[size_t(a)] += T.pair_w * d[k] / r;
                    for (int a : sides[size_t(k + 2)]) gx[size_t(a)] -= T.pair_w * d[k] / r;
                }
                continue;
            }
            for (int k = 0; k < n; ++k) sp[k] = n == 3 ? Th - S[k] : Th - S[(k + 2) % 5] - S[(k + 3) % 5];
            for (int k = 0; k < n; ++k) {
                const double m = ms - sp[k];
                if (m > 0) { f += mu * m * m; gsp[k] -= 2.0 * mu * m; }
                const double rt = ratio > 0 ? ratio : P.spoke_ratio;
                for (int j = 0; j < n; ++j) {
                    const double r = sp[j] - rt * sp[k];
                    if (j != k && r > 0) { f += mu * r * r; gsp[j] += 2.0 * mu * r; gsp[k] -= 2.0 * mu * r * rt; }
                }
            }
            for (int k = 0; k < n; ++k) for (int i = 0; i < n; ++i) {
                const bool in = n == 3 ? i == k : (i == (k + 2) % 5 || i == (k + 3) % 5);
                gS[i] += gsp[k] * (0.5 - (in ? 1.0 : 0.0));
            }
            for (int i = 0; i < n; ++i) for (int a : sides[size_t(i)]) gx[size_t(a)] += gS[i];
        }
        gy.assign(W.size(), 0.0);
        for (size_t w = 0; w < W.size(); ++w) {
            f += eps * y[w] * y[w];
            if (fixed && (*fixed)[w]) continue;         // snapped: its slope is 0 (most of them, late in a snap)
            double s = 2.0 * eps * y[w];
            for (const auto& e : W[w].ent) s += e.second * gx[size_t(e.first)];
            gy[w] = s;
        }
        if (len) *len = L;
        return f;
    }
};
// L-BFGS (8 pairs) with Armijo backtracking; stops when a step gains < 1e-9 relative, 5 times running.
// Dot products add in four interleaved lanes: one running sum waits ~4 cycles on every add, and ~16 of them a
// step were half the decimals' time (chameleon, 2026-12-03). The pairs live in a fixed ring, no allocation a step.
template <class FG> int lbfgs(std::vector<double>& y, const FG& fg, int max_it) {
    const size_t n = y.size();
    constexpr int M = 8;
    std::vector<double> Sr(size_t(M) * n), Yr(size_t(M) * n), rho(M), al(M), g, g1, d(n), y1(n), st(n), yt(n);
    int head = 0, m = 0;                                // pair i (0 = oldest) sits in ring slot (head + i) % M
    auto slot = [&](int i) { return (head + i) % M; };
    auto dot = [&](const double* a, const double* b) {
        double t0 = 0, t1 = 0, t2 = 0, t3 = 0;
        size_t k = 0;
        for (; k + 4 <= n; k += 4) { t0 += a[k] * b[k]; t1 += a[k + 1] * b[k + 1]; t2 += a[k + 2] * b[k + 2]; t3 += a[k + 3] * b[k + 3]; }
        for (; k < n; ++k) t0 += a[k] * b[k];
        return (t0 + t1) + (t2 + t3);
    };
    double f = fg(y, g);
    int it = 0, flat = 0;
    for (; it < max_it && flat < 5; ++it) {
        patch_layout::yield_point();
        d = g;
        for (int i = m - 1; i >= 0; --i) {
            const int q = slot(i);
            const double* Si = &Sr[size_t(q) * n]; const double* Yi = &Yr[size_t(q) * n];
            al[size_t(i)] = rho[size_t(q)] * dot(Si, d.data());
            for (size_t k = 0; k < n; ++k) d[k] -= al[size_t(i)] * Yi[k];
        }
        double gam = 1.0;
        if (m) {
            const double* Sl = &Sr[size_t(slot(m - 1)) * n]; const double* Yl = &Yr[size_t(slot(m - 1)) * n];
            gam = dot(Sl, Yl) / std::max(dot(Yl, Yl), 1e-300);
        } else { double gi = 0; for (double v : g) gi = std::max(gi, std::fabs(v)); gam = gi > 0 ? 1.0 / gi : 1.0; }
        for (double& v : d) v *= gam;
        for (int i = 0; i < m; ++i) {
            const int q = slot(i);
            const double* Si = &Sr[size_t(q) * n];
            const double b = rho[size_t(q)] * dot(&Yr[size_t(q) * n], d.data());
            for (size_t k = 0; k < n; ++k) d[k] += (al[size_t(i)] - b) * Si[k];
        }
        for (double& v : d) v = -v;
        double gd = dot(g.data(), d.data());
        if (!(gd < 0)) { m = 0; for (size_t k = 0; k < n; ++k) d[k] = -g[k]; gd = -dot(g.data(), g.data()); if (gd == 0) break; }
        double step = 1, f1 = 0;
        int ls = 0;
        for (; ls < 40; ++ls) {
            for (size_t k = 0; k < n; ++k) y1[k] = y[k] + step * d[k];
            f1 = fg(y1, g1);
            if (f1 <= f + 1e-4 * step * gd) break;
            step *= 0.5;
        }
        if (ls == 40) break;
        for (size_t k = 0; k < n; ++k) { st[k] = y1[k] - y[k]; yt[k] = g1[k] - g[k]; }
        const double sy = dot(st.data(), yt.data());
        if (sy > 1e-12) {                               // a new newest pair; the oldest goes when the ring is full
            if (m == M) head = (head + 1) % M; else ++m;
            const int q = slot(m - 1);
            std::copy(st.begin(), st.end(), Sr.begin() + std::ptrdiff_t(size_t(q) * n));
            std::copy(yt.begin(), yt.end(), Yr.begin() + std::ptrdiff_t(size_t(q) * n));
            rho[size_t(q)] = 1.0 / sy;
        }
        flat = f - f1 < 1e-9 * std::max(1.0, std::fabs(f)) ? flat + 1 : 0;
        y.swap(y1); g.swap(g1); f = f1;
    }
    return it;
}
// the decimal answer from x0: y (wire amounts) and its length price. mx / ms: floors the arcs / spokes are held
// to (above 1, so the snap keeps them >= 1 more often); the walls rise 10x a stage from mu0 until they hold
int decimal(Dec& D, double mu0, std::vector<double>& y, double& len, double& miss) {
    int its = 0;
    std::vector<double> gy;
    for (double mu = mu0; mu <= 1e5; mu *= 10.0) {
        D.mu = mu;
        its += lbfgs(y, [&](const std::vector<double>& v, std::vector<double>& gv) { return D.fg(v, gv); }, 3000);
        double L = 0;
        const double f = D.fg(y, gy, &L);
        len = L; miss = f - L;                          // what the walls still charge (+ the ridge, ~0)
        if (mu >= 1e3 && miss < 1e-3 * std::max(1.0, L)) break;
    }
    return its;
}
// Whole wire amounts from the decimal ones. Rounding all ~1400 at once stacks errors where many wires cross one
// arc; instead fix the half closest to whole, re-solve the rest around them, again, until none is left.
std::vector<int> snap(Dec& D, std::vector<double> y, int& passes, int& its) {
    const size_t nw = y.size();
    std::vector<double> base = D.x0;
    std::vector<char> fix(nw, 0);
    Dec E{D.T, D.W, base};
    E.mx = D.mx; E.ms = D.ms; E.ratio = D.ratio; E.fixed = &fix; E.pe = D.pe;
    passes = 0; its = 0;
    for (size_t left = nw; left > 0; ++passes) {
        patch_layout::yield_point();
        std::vector<std::pair<double, size_t>> fr;
        for (size_t w = 0; w < nw; ++w) if (!fix[w]) fr.push_back({std::fabs(y[w] - std::round(y[w])), w});
        std::sort(fr.begin(), fr.end());
        const size_t take = left <= 8 ? left : std::max<size_t>(1, left / 2);
        for (size_t i = 0; i < take; ++i) {
            const size_t w = fr[i].second;
            const double r = std::round(y[w]);
            if (r != 0.0) for (const auto& e : D.W[w].ent) base[size_t(e.first)] += r * e.second;
            fix[w] = 1; y[w] = 0.0;
        }
        left -= take;
        if (left) { double L, m; its += decimal(E, 1e3, y, L, m); }
    }
    std::vector<int> x(base.size());
    for (size_t a = 0; a < base.size(); ++a) x[a] = int(std::lround(base[a]));
    return x;
}

struct Gpu {
    gpu::Buffer probI, probF, cnt, best, rep, sides, params, wcost, dist, pred, flag, out, list;
    gpu::ComputePipeline swarm, charges, brute;
    gpu::BindGroup bg_swarm, bg_charges, bg_brute;
    void release() {
        gpu::release_bind_group(bg_swarm); gpu::release_bind_group(bg_charges); gpu::release_bind_group(bg_brute);
        gpu::release_compute_pipeline(swarm); gpu::release_compute_pipeline(charges); gpu::release_compute_pipeline(brute);
        for (gpu::Buffer* b : {&probI, &probF, &cnt, &best, &rep, &sides, &params, &wcost, &dist, &pred, &flag, &out, &list})
            if (b->size) gpu::release_buffer(*b);
    }
};

void dispatch(gpu::ComputePipeline& p, gpu::BindGroup& bg, uint32_t threads) {
    gpu::ComputeBatch b = gpu::begin_compute(g_dev);
    gpu::dispatch_1d(b, p, bg, (threads + 63u) / 64u);
    gpu::end_compute_pass(b);
    gpu::submit(b);
    // each dispatch its own GPU job: GL otherwise queues a few hundred of them as one, which ran past the
    // kernel's 5 s job limit (xe "Timedout job", 2026-12-03) and would freeze the desktop for as long
    gpu::flush(g_dev);
    patch_layout::yield_point();   // web: the frame gets its turn between GPU jobs once the slice is spent
}

} // namespace

void attach(const gpu::Device& dev) { g_dev = dev; g_on = true; }

#ifdef CHISEL_LAYOUT_GPU_APP
namespace {
GLFWwindow* g_ctx = nullptr;     // made once, kept: its context outlives every layout
bool g_ctx_tried = false;
std::mutex g_ctx_mu;             // held from app_begin() to app_end()
}
bool app_context() {
    if (g_ctx || g_ctx_tried) return g_ctx != nullptr;
    g_ctx_tried = true;
    glfwDefaultWindowHints();    // not the app window's (X11 class, debug context ...)
    glfwWindowHint(GLFW_CLIENT_API, GLFW_OPENGL_API);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 4);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 3);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
    glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
    g_ctx = glfwCreateWindow(64, 64, "chisel-layout", nullptr, nullptr);   // the app's context stays current
    glfwDefaultWindowHints();
    if (!g_ctx) std::printf("[patch-layout] no GL 4.3 context for the GPU stages: CPU only\n");
    return g_ctx != nullptr;
}
bool app_begin() {
    if (!g_ctx) return false;
    g_ctx_mu.lock();
    glfwMakeContextCurrent(g_ctx);
    attach(gpu::gl_device());    // the device limits are the app's: same GPU
    return true;
}
void app_end() {
    glFinish();
    glfwMakeContextCurrent(nullptr);
    g_on = false;
    g_ctx_mu.unlock();
}
#endif

bool solve_counts(const CountProblem& P, std::vector<int>& cnt_out) {
    if (!g_on) return false;
    using Clock = std::chrono::steady_clock;
    const auto t0 = Clock::now();
    auto secs = [&]() { return std::chrono::duration<double>(Clock::now() - t0).count(); };
    Tab T;
    if (!build_tables(P, T)) return false;
    std::vector<Wire> W;
    std::vector<std::vector<std::pair<int, int>>> adj;
    int nodes = 0;
    build_wires(T, W, nodes, adj);
    if (W.empty()) return false;
    // An arc no wire reaches can never change. When a quad row loops back into its own patch (shark, quad 176;
    // wolfie's fur flap, 2026-12-03), even facing sides force it to 0 cells: only a 3/5 pair in a patch on that row
    // gets an answer. Likewise a start from HiGHS whose pairs left facing sides uneven. In the last-resort round
    // (pairs allowed) the 4-sided patches those rows run through, and the uneven ones, join the 3/5 patches as pair
    // candidates, in mirror pairs: wires end there, and ng_pen prices a candidate's unequal facing sides as HiGHS
    // does. Off a mirror-line patch: one pair there can't be its own mirror image.
    auto stuck = [&](std::vector<int>& bare, std::vector<int>& uneq) {
        bare.clear(); uneq.clear();
        std::vector<char> hit(static_cast<size_t>(T.na), 0);
        for (const auto& w : W) for (const auto& e : w.ent) hit[size_t(e.first)] = 1;
        for (int a = 0; a < T.na; ++a) if (!hit[size_t(a)]) bare.push_back(a);
        if (int(P.start.size()) == T.na)
            for (int r = 0; r < T.nreg; ++r) {
                const auto& sides = P.sides[size_t(r)];
                if (sides.size() != 4 || T.ngid[size_t(r)] >= 0) continue;
                long S[4] = {0, 0, 0, 0};
                for (int i = 0; i < 4; ++i) for (int a : sides[size_t(i)]) S[i] += P.start[size_t(a)];
                if (S[0] != S[2] || S[1] != S[3]) uneq.push_back(r);
            }
    };
    std::vector<int> bare, uneq;
    stuck(bare, uneq);
    int npair = 0;
    // Lopsided rings (2026-12-05): a closed strip of quads with no 3/5 patch on it carries one row count all the way
    // round. Where it runs 0.1 wide in one place and 0.6 in another (goggs' brow: wanted 6..37 rows, got 12 everywhere)
    // every quad is crushed or stretched 3:1 and no cut can help: only a 3/5 pair gives the row count an end. So when
    // pairs are allowed, the 4-sided patches on a ring whose wanted rows vary more than kRingRatio join as candidates.
    std::vector<int> lop_rings;
    if (P.pair_price >= 0 && int(P.pair_ok.size()) == T.nreg) {
        double kRingRatio = 2.5;
        if (const char* e = std::getenv("CHISEL_RING_RATIO")) kRingRatio = std::atof(e);
        for (int wi = 0; wi < int(W.size()) && kRingRatio > 0; ++wi) {
            if (W[size_t(wi)].u >= 0 || !W[size_t(wi)].ngs.empty()) continue;      // links charges / touches a 3/5: not a ring
            double lo = 1e300, hi = 0;
            for (const auto& e : W[size_t(wi)].ent) { lo = std::min(lo, P.t[size_t(e.first)]); hi = std::max(hi, P.t[size_t(e.first)]); }
            if (hi > kRingRatio * std::max(lo, 1.0)) lop_rings.push_back(wi);
        }
    }
    if ((!bare.empty() || !uneq.empty() || !lop_rings.empty()) && P.pair_price >= 0 && int(P.pair_ok.size()) == T.nreg) {
        std::vector<char> cand(static_cast<size_t>(T.nreg), 0);
        auto ok = [&](int r) { return r >= 0 && P.pair_ok[size_t(r)] && (!T.sym || (P.rt[size_t(r)] != r && P.rt[size_t(r)] >= 0 && P.pair_ok[size_t(P.rt[size_t(r)])])); };
        auto take = [&](int r) { if (ok(r) && !cand[size_t(r)]) { cand[size_t(r)] = 1; if (T.sym) cand[size_t(P.rt[size_t(r)])] = 1; } };
        for (int r : uneq) take(r);
        for (int wi : lop_rings)
            for (const auto& e : W[size_t(wi)].ent)
                for (int k = 0; k < 2; ++k) take(P.regs[size_t(e.first)][size_t(k)]);
        if (!lop_rings.empty()) std::printf("   [gpu-counts] %zu lopsided ring(s): their quads may take 3/5 pairs\n", lop_rings.size());
        for (int a0 : bare) {                           // the rows through it, both ways, every branch, nearest first
            std::vector<std::pair<int, int>> qu{{a0, 0}, {a0, 1}};
            std::vector<char> seen(size_t(2 * T.na), 0);
            seen[size_t(2 * a0)] = seen[size_t(2 * a0 + 1)] = 1;
            for (size_t h = 0; h < qu.size() && h < 256; ++h) {
                const int a = qu[h].first, k = qu[h].second, B = P.regs[size_t(a)][size_t(k)];
                if (T.ngid[size_t(B)] >= 0) continue;   // a 3/5 patch: the row ends
                take(B);
                for (int e : P.sides[size_t(B)][size_t((T.side[size_t(a)][size_t(k)] + 2) % 4)]) {
                    const int k2 = P.regs[size_t(e)][0] == B ? 1 : 0;
                    if (!seen[size_t(2 * e + k2)]) { seen[size_t(2 * e + k2)] = 1; qu.push_back({e, k2}); }
                }
            }
        }
        for (char c : cand) npair += c;
        if (npair) {
            if (!build_tables(P, T, &cand)) return false;
            W.clear(); adj.clear();
            build_wires(T, W, nodes, adj);
            std::printf("   [gpu-counts] 3/5 pairs allowed: %d candidate patches on the rows of %zu stranded arcs and %zu uneven quads\n",
                        npair, bare.size(), uneq.size());
            stuck(bare, uneq);
        }
    }
    if (!bare.empty() || !uneq.empty()) {
        std::printf("   [gpu-counts] %zu arcs no wire reaches, %zu quads left uneven by the start: needs 3/5 pairs, not tried\n", bare.size(), uneq.size());
        return false;
    }
    const int na = T.na, nw = int(W.size());

    // ---- pack the problem for the kernels -------------------------------------------------------
    Params pr{};
    std::vector<uint32_t> I;
    pr.off_arc_ng = uint32_t(I.size());
    for (int a = 0; a < na; ++a) for (int k = 0; k < 2; ++k) {
        const int g = T.ngid[size_t(P.regs[size_t(a)][size_t(k)])];
        I.push_back(g < 0 ? NONE : uint32_t(g));
    }
    pr.off_arc_side = uint32_t(I.size());
    for (int a = 0; a < na; ++a) for (int k = 0; k < 2; ++k) I.push_back(uint32_t(T.side[size_t(a)][size_t(k)]));
    // per 3/5 patch, 8 words: its side count n (3 or 5), n + 1 offsets into ngarcs, and (word 7) its first
    // side-total slot: the swarm keeps every side's cell total per copy, slot-major (count_swarm)
    std::vector<uint32_t> ngside(size_t(8 * T.ng), 0), ngarcs;
    std::vector<std::vector<uint32_t>> arc_slots(static_cast<size_t>(na));      // the side totals each arc is part of (once per listing)
    uint32_t nslot = 0;
    for (int g = 0; g < T.ng; ++g) {
        const auto& sides = P.sides[size_t(T.ngreg[size_t(g)])];
        ngside[size_t(8 * g)] = uint32_t(sides.size());
        ngside[size_t(8 * g) + 7] = nslot;
        for (size_t i = 0; i < sides.size(); ++i) {
            ngside[size_t(8 * g) + 1 + i] = uint32_t(ngarcs.size());
            for (int a : sides[i]) { ngarcs.push_back(uint32_t(a)); arc_slots[size_t(a)].push_back(nslot + uint32_t(i)); }
        }
        ngside[size_t(8 * g) + 1 + sides.size()] = uint32_t(ngarcs.size());
        nslot += uint32_t(sides.size());
    }
    pr.off_ng_side = uint32_t(I.size()); I.insert(I.end(), ngside.begin(), ngside.end());
    pr.off_ng_arcs = uint32_t(I.size()); I.insert(I.end(), ngarcs.begin(), ngarcs.end());
    std::vector<uint32_t> woff{0}, went, wngoff{0}, wng, wuv;
    for (const auto& w : W) {
        for (const auto& e : w.ent) { went.push_back(uint32_t(e.first)); went.push_back(uint32_t(e.second)); }
        woff.push_back(uint32_t(went.size() / 2));
        for (int g : w.ngs) wng.push_back(uint32_t(g));
        wngoff.push_back(uint32_t(wng.size()));
        wuv.push_back(w.u < 0 ? NONE : uint32_t(w.u)); wuv.push_back(w.v < 0 ? NONE : uint32_t(w.v));
    }
    pr.off_w_off = uint32_t(I.size()); I.insert(I.end(), woff.begin(), woff.end());
    pr.off_w_ent = uint32_t(I.size()); I.insert(I.end(), went.begin(), went.end());
    pr.off_w_ng_off = uint32_t(I.size()); I.insert(I.end(), wngoff.begin(), wngoff.end());
    pr.off_w_ng = uint32_t(I.size()); I.insert(I.end(), wng.begin(), wng.end());
    pr.off_w_uv = uint32_t(I.size()); I.insert(I.end(), wuv.begin(), wuv.end());
    {   // per wire, what one of it adds to each side total (nw + 1 offsets, then (slot, amount) pairs): the exact
        // integer sums the kernel used to re-add from the counts, twice a move
        std::vector<uint32_t> toff{0}, tl;
        std::map<uint32_t, int> k;
        for (const auto& w : W) {
            k.clear();
            for (const auto& e : w.ent) for (uint32_t sl : arc_slots[size_t(e.first)]) k[sl] += e.second;
            for (const auto& kv : k) if (kv.second) { tl.push_back(kv.first); tl.push_back(uint32_t(kv.second)); }
            toff.push_back(uint32_t(tl.size() / 2));
        }
        pr.off_w_touch = uint32_t(I.size()); I.insert(I.end(), toff.begin(), toff.end()); I.insert(I.end(), tl.begin(), tl.end());
    }
    std::vector<uint32_t> aoff{0}, alist;
    int maxdeg = 0;
    for (const auto& l : adj) {
        for (const auto& e : l) { alist.push_back(uint32_t(e.first)); alist.push_back(uint32_t(e.second)); }
        aoff.push_back(uint32_t(alist.size() / 2));
        maxdeg = std::max(maxdeg, int(l.size()));
    }
    pr.off_adj_off = uint32_t(I.size()); I.insert(I.end(), aoff.begin(), aoff.end());
    pr.off_adj = uint32_t(I.size()); I.insert(I.end(), alist.begin(), alist.end());
    pr.off_adj_own = uint32_t(I.size());
    for (size_t v = 0; v < adj.size(); ++v) for (size_t i = 0; i < adj[v].size(); ++i) I.push_back(uint32_t(v));
    const uint32_t nadj = uint32_t(alist.size() / 2);
    I.push_back(0);
    std::vector<float> F;
    for (int a = 0; a < na; ++a) { F.push_back(float(P.t[size_t(a)])); F.push_back(float(P.w[size_t(a)])); }
    pr.na = uint32_t(na); pr.ng = uint32_t(T.ng); pr.nw = uint32_t(nw);
    pr.no = uint32_t(nodes);                 // worms start at any node, ground (mirrored) included
    pr.ratio = float(P.spoke_ratio); pr.lin = P.lin ? 1u : 0u;
    pr.worm_max = 8; pr.maxdeg = uint32_t(maxdeg);
    pr.pair_p = float(T.pair_p); pr.pair_w = float(T.pair_w);

    // 4096 copies x 200 moves a round: the GPU sat mostly idle at 2048 (one chain of memory reads per copy), so twice
    // the copies cost ~1.3x the time; same total moves, each copy swapping rungs twice as often (2026-12-03)
    const int R = std::max(64, int(env_d("CHISEL_CG_REPS", 4096)) / 64 * 64);
    Gpu G;
    G.probI = gpu::create_buffer(g_dev, I.data(), I.size() * 4, gpu::Usage::Storage);
    G.probF = gpu::create_buffer(g_dev, F.data(), F.size() * 4, gpu::Usage::Storage);
    G.cnt   = gpu::create_buffer(g_dev, nullptr, uint64_t(R) * uint64_t(na) * 4, gpu::Usage::Storage | gpu::Usage::CopySrc);
    G.best  = gpu::create_buffer(g_dev, nullptr, uint64_t(R) * uint64_t(na) * 4, gpu::Usage::Storage | gpu::Usage::CopySrc);
    G.rep   = gpu::create_buffer(g_dev, nullptr, uint64_t(R) * kRep * 4, gpu::Usage::Storage | gpu::Usage::CopySrc);
    G.sides = gpu::create_buffer(g_dev, nullptr, uint64_t(R) * uint64_t(std::max(nslot, 1u)) * 4, gpu::Usage::Storage);
    G.params = gpu::create_buffer(g_dev, nullptr, sizeof(Params), gpu::Usage::Uniform);
    {
        gpu::BindEntry le[] = {{40, gpu::Bind::StorageRead, G.probI.size}, {41, gpu::Bind::StorageRead, G.probF.size},
                               {42, gpu::Bind::StorageReadWrite, G.cnt.size}, {43, gpu::Bind::StorageReadWrite, G.best.size},
                               {44, gpu::Bind::StorageReadWrite, G.rep.size}, {45, gpu::Bind::StorageReadWrite, G.sides.size},
                               {63, gpu::Bind::Uniform, sizeof(Params)}};
        G.swarm = gpu::create_compute_pipeline(g_dev, gpu::embedded_shader("count_swarm"), le, 7);
        gpu::BindBufferEntry be[] = {{40, &G.probI, G.probI.size}, {41, &G.probF, G.probF.size}, {42, &G.cnt, G.cnt.size},
                                     {43, &G.best, G.best.size}, {44, &G.rep, G.rep.size}, {45, &G.sides, G.sides.size},
                                     {63, &G.params, sizeof(Params)}};
        if (G.swarm.handle) G.bg_swarm = gpu::create_bind_group(g_dev, G.swarm, be, 7);
    }
    if (!G.swarm.handle) { std::printf("   [gpu-counts] count_swarm didn't compile\n"); G.release(); return false; }
    const uint32_t per = uint32_t(std::max(maxdeg, 1)) * 4u, brute_threads = std::max(nadj, 1u) * per;
    {
        G.out = gpu::create_buffer(g_dev, nullptr, uint64_t(brute_threads) * 16, gpu::Usage::Storage | gpu::Usage::CopySrc);
        // the short list: a sixteenth of the table (descents see ~2.5k on a 606k chameleon, of 757k)
        G.list = gpu::create_buffer(g_dev, nullptr, 4 + uint64_t(brute_threads / 16 + 64) * 20, gpu::Usage::Storage | gpu::Usage::CopySrc);
        gpu::BindEntry le[] = {{40, gpu::Bind::StorageRead, G.probI.size}, {41, gpu::Bind::StorageRead, G.probF.size},
                               {42, gpu::Bind::StorageReadWrite, G.cnt.size}, {49, gpu::Bind::StorageReadWrite, G.out.size},
                               {50, gpu::Bind::StorageReadWrite, G.list.size}, {63, gpu::Bind::Uniform, sizeof(Params)}};
        G.brute = gpu::create_compute_pipeline(g_dev, gpu::embedded_shader("count_brute"), le, 6);
        if (!G.brute.handle) { std::printf("   [gpu-counts] count_brute didn't compile\n"); G.release(); return false; }
        gpu::BindBufferEntry be[] = {{40, &G.probI, G.probI.size}, {41, &G.probF, G.probF.size}, {42, &G.cnt, G.cnt.size},
                                     {49, &G.out, G.out.size}, {50, &G.list, G.list.size}, {63, &G.params, sizeof(Params)}};
        G.bg_brute = gpu::create_bind_group(g_dev, G.brute, be, 6);
    }
    auto set_params = [&]() { gpu::write_buffer(g_dev, G.params, 0, &pr, sizeof(Params)); };

    // Bellman-Ford over the charge nodes (count_charges): one row per source (its node, starting price),
    // each wire at its cheaper sign's price; dist / pred come back per (source, node)
    const int N = nodes, Cmax = std::max(nodes, 2 * maxdeg + 2);
    std::vector<float> wc(static_cast<size_t>(nw)), dist;
    std::vector<int> wsg(static_cast<size_t>(nw), 1);
    std::vector<uint32_t> pred;
    {
        G.wcost = gpu::create_buffer(g_dev, nullptr, size_t(nw) * 4, gpu::Usage::Storage);
        G.dist = gpu::create_buffer(g_dev, nullptr, size_t(Cmax) * size_t(N) * 4, gpu::Usage::Storage | gpu::Usage::CopySrc);
        G.pred = gpu::create_buffer(g_dev, nullptr, size_t(Cmax) * size_t(N) * 4, gpu::Usage::Storage | gpu::Usage::CopySrc);
        uint32_t zero = 0;
        G.flag = gpu::create_buffer(g_dev, &zero, 4, gpu::Usage::Storage | gpu::Usage::CopySrc);
        gpu::BindEntry le[] = {{40, gpu::Bind::StorageRead, G.probI.size}, {45, gpu::Bind::StorageRead, G.wcost.size},
                               {46, gpu::Bind::StorageReadWrite, G.dist.size}, {47, gpu::Bind::StorageReadWrite, G.pred.size},
                               {48, gpu::Bind::StorageReadWrite, 4}, {63, gpu::Bind::Uniform, sizeof(Params)}};
        G.charges = gpu::create_compute_pipeline(g_dev, gpu::embedded_shader("count_charges"), le, 6);
        if (!G.charges.handle) { std::printf("   [gpu-counts] count_charges didn't compile\n"); G.release(); return false; }
        gpu::BindBufferEntry be[] = {{40, &G.probI, G.probI.size}, {45, &G.wcost, G.wcost.size}, {46, &G.dist, G.dist.size},
                                     {47, &G.pred, G.pred.size}, {48, &G.flag, 4}, {63, &G.params, sizeof(Params)}};
        G.bg_charges = gpu::create_bind_group(g_dev, G.charges, be, 6);
    }
    std::vector<int> x(size_t(na), 0);
    auto price_wires = [&](double pspk) {
        for (int w = 0; w < nw; ++w) {
            const double cp = wire_cost_spk(T, W[size_t(w)], 1, x, pspk), cm = wire_cost_spk(T, W[size_t(w)], -1, x, pspk);
            wsg[size_t(w)] = cp <= cm ? 1 : -1;
            wc[size_t(w)] = float(std::min(1e20, std::max(std::min(cp, cm), 0.0) + 0.01));
        }
        gpu::write_buffer(g_dev, G.wcost, 0, wc.data(), wc.size() * 4);
    };
    auto bf = [&](const std::vector<std::pair<int, float>>& src) {
        const int C = int(src.size());
        dist.assign(size_t(C) * size_t(N), 3.0e38f);
        pred.assign(size_t(C) * size_t(N), NONE);
        for (int c = 0; c < C; ++c) dist[size_t(c) * size_t(N) + size_t(src[size_t(c)].first)] = src[size_t(c)].second;
        gpu::write_buffer(g_dev, G.dist, 0, dist.data(), dist.size() * 4);
        gpu::write_buffer(g_dev, G.pred, 0, pred.data(), pred.size() * 4);
        pr.nsrc = uint32_t(C); pr.nnode = uint32_t(N);
        gpu::write_buffer(g_dev, G.params, 0, &pr, sizeof(Params));
        uint32_t zero = 0;
        int it = 0;
        for (; it < 4 * N + 8; ++it) {
            dispatch(G.charges, G.bg_charges, uint32_t(C * N));
            if (it % 8 == 7) {
                uint32_t fl = 0; gpu::read_buffer(g_dev, G.flag, 0, 4, &fl);
                if (!fl) break;
                gpu::write_buffer(g_dev, G.flag, 0, &zero, 4);
            }
        }
        gpu::read_buffer(g_dev, G.dist, 0, dist.size() * 4, dist.data());
        gpu::read_buffer(g_dev, G.pred, 0, pred.size() * 4, pred.data());
        return it;
    };
    // the wires from source c's node back to node v (cheaper sign each); false if v isn't reachable
    auto path_to = [&](int c, int from, int v, std::vector<std::pair<int, int>>& out) {
        for (int guard = 0; v != from; ++guard) {
            const uint32_t pj = pred[size_t(c) * size_t(N) + size_t(v)];
            if (pj == NONE || guard > 4 * N) return false;
            const int w = int(alist[2 * size_t(pj)]);
            out.push_back({w, wsg[size_t(w)]});
            v = int(alist[2 * size_t(pj) + 1]);
        }
        return true;
    };
    const bool warm = int(P.start.size()) == na;
    if (warm) x = P.start;
    uint32_t seed = 1;
    std::vector<uint32_t> rep(size_t(R) * kRep);
    auto fbits = [](float f) { uint32_t u; std::memcpy(&u, &f, 4); return u; };
    auto bitsf = [](uint32_t u) { float f; std::memcpy(&f, &u, 4); return f; };
    // every replica starts from x at its rung of the temperature ladder
    // alt: every odd replica starts from it instead (alt_keep: it's valid), so two starts race inside one swarm
    auto start_swarm = [&](const Pen& pp, double tlo, double thi, bool keep_x, const std::vector<int>* alt = nullptr, bool alt_keep = false) {
        std::vector<int> all(size_t(R) * size_t(na));
        for (int r = 0; r < R; ++r) {
            const std::vector<int>& v = alt && (r & 1) ? *alt : x;
            std::copy(v.begin(), v.end(), all.begin() + ptrdiff_t(size_t(r) * size_t(na)));
        }
        gpu::write_buffer(g_dev, G.cnt, 0, all.data(), all.size() * 4);
        gpu::write_buffer(g_dev, G.best, 0, all.data(), all.size() * 4);
        const Stat s0 = energy(T, x, pp), s1 = alt ? energy(T, *alt, pp) : s0;
        for (int r = 0; r < R; ++r) {
            const bool odd = alt && (r & 1);
            const Stat& s = odd ? s1 : s0;
            const bool keep = odd ? alt_keep : keep_x;
            uint32_t* q = &rep[size_t(r) * kRep];
            std::fill(q, q + kRep, 0u);
            q[0] = fbits(float(s.E));
            q[1] = fbits(keep ? float(s.E) : 3.0e38f);
            q[2] = fbits(float(tlo * std::pow(thi / tlo, R > 1 ? double(r) / double(R - 1) : 0.0)));
            q[3] = 0x9E3779B9u * uint32_t(r + 1) ^ 0x85EBCA6Bu;
            q[4] = uint32_t(s.odd); q[5] = uint32_t(s.bad); q[6] = uint32_t(s.low);
            q[8] = keep ? 1u : 0u;
        }
        gpu::write_buffer(g_dev, G.rep, 0, rep.data(), rep.size() * 4);
    };
    // the replica whose best is lowest; false if none found one
    auto take_best = [&](std::vector<int>& out) {
        gpu::read_buffer(g_dev, G.rep, 0, rep.size() * 4, rep.data());
        int br = -1; float be = 3.0e38f;
        for (int r = 0; r < R; ++r) if (rep[size_t(r) * kRep + 8] && bitsf(rep[size_t(r) * kRep + 1]) < be) { be = bitsf(rep[size_t(r) * kRep + 1]); br = r; }
        if (br < 0) return false;
        out.resize(size_t(na));
        gpu::read_buffer(g_dev, G.best, uint64_t(br) * uint64_t(na) * 4, uint64_t(na) * 4, out.data());
        return true;
    };
    const int moves = int(env_d("CHISEL_CG_MOVES", 200));

    if (warm) {
        const Stat s = energy(T, x, Pen{});
        int uneq = 0;       // 4-sided patches whose facing sides differ: no wire move can mend those
        for (const auto& sides : P.sides) {
            if (sides.size() != 4) continue;
            long S[4] = {0, 0, 0, 0};
            for (int i = 0; i < 4; ++i) for (int a : sides[size_t(i)]) S[i] += x[size_t(a)];
            uneq += S[0] != S[2] || S[1] != S[3];
        }
        std::printf("   [gpu-counts] 0 start: length cost %.1f, %d odd-bordered, %d past a spoke rule, %d arcs < 1, %d quads uneven\n",
                    s.len, s.odd, s.bad, s.low, uneq);
    }
    // ---- 1 decimals (below, once descent exists) or grow: the swarm from nothing, P/Q ramped ----------
    const bool use_dec = env_d("CHISEL_CG_DECIMAL", 1) != 0;
    auto grow = [&]() -> bool {
        const auto ts = Clock::now();
        std::fill(x.begin(), x.end(), 0);
        // spoke price ramps from P0 to P1 as it cools: early on the swarm finds the cheap lengths, by the end
        // the shapes that keep the spoke rules (odd borders stay free: stage 2's job)
        const Pen pp{0.0, env_d("CHISEL_CG_GROW_P", 0.5), 20.0};
        const double P1 = env_d("CHISEL_CG_GROW_P1", 5.0);
        const double Q1 = env_d("CHISEL_CG_GROW_Q1", 20.0), QK = env_d("CHISEL_CG_GROW_QK", 2.0);   // odd-border price ramp: Q1 f^QK
        pr.Q = float(pp.Q); pr.Pspk = float(pp.Pspk); pr.Lp = float(pp.Lp);
        pr.mode = 0; pr.moves = uint32_t(moves); pr.nrep = uint32_t(R); pr.flags = kRoundBest; pr.lo_hard = 0; pr.worm_p = 0;
        start_swarm(pp, 0.05, 1.0, false);
        const double scale = std::max(1.0, double(nw) / 300.0);       // more wires, more rounds
        const int D = int(env_d("CHISEL_CG_GROW_D", 100) * scale);
        const double T0 = env_d("CHISEL_CG_GROW_T0", 8.0), T1 = env_d("CHISEL_CG_GROW_T1", 0.02);
        for (int d = 0; d < D; ++d) {
            const double f = D > 1 ? double(d) / double(D - 1) : 1.0;
            pr.tscale = float(T0 * std::pow(T1 / T0, f));
            pr.kbits = f < 0.5 ? 4u : f < 0.8 ? 2u : 1u;
            pr.Pspk = float(pp.Pspk * std::pow(std::max(P1, pp.Pspk) / pp.Pspk, f));
            pr.Q = float(Q1 * std::pow(f, QK));
            pr.seed = seed++;
            set_params();
            dispatch(G.swarm, G.bg_swarm, uint32_t(R));
        }
        if (!take_best(x)) {
            float me = 3e38f; uint32_t ml = NONE, macc = 0;
            for (int r = 0; r < R; ++r) { me = std::min(me, bitsf(rep[size_t(r) * kRep])); ml = std::min(ml, rep[size_t(r) * kRep + 6]); macc = std::max(macc, rep[size_t(r) * kRep + 7]); }
            std::printf("   [gpu-counts] grow found nothing (lowest price %.1f, fewest arcs < 1: %u, most moves taken %u)\n", me, ml, macc);
            return false;
        }
        const Stat s = energy(T, x, Pen{});
        std::printf("   [gpu-counts] 1 grow: length cost %.1f, %d odd-bordered, %d past a spoke rule, %.2f s\n",
                    s.len, s.odd, s.bad, std::chrono::duration<double>(Clock::now() - ts).count());
        return true;
    };
    if (!warm && !use_dec && !grow()) { G.release(); return false; }

    // ---- 2 charges ---------------------------------------------------------------------------------
    auto charges = [&]() {
        const auto ts = Clock::now();
        std::vector<int> charged;                                   // charge nodes now odd
        std::vector<char> isch(size_t(nodes), 0);
        for (int g = 0; g < T.ng; ++g) {
            bool o, b; ng_pen(T, g, x, Pen{}, o, b);
            if (o && !isch[size_t(T.orb[size_t(g)])]) { isch[size_t(T.orb[size_t(g)])] = 1; charged.push_back(T.orb[size_t(g)]); }
        }
        if (!charged.empty()) {
            const int C = int(charged.size());
            price_wires(env_d("CHISEL_CG_CHARGE_P", 0.0));
            std::vector<std::pair<int, float>> src;
            for (int c : charged) src.push_back({c, 0.0f});
            const int it = bf(src);
            // pair them: greedy by price, then swap partners while it gets cheaper. Ground (mirrored) takes any.
            const int GND = T.sym ? T.no : -1;
            auto D = [&](int i, int j) -> double {      // i, j: indices into charged; j = -1: ground
                const int node = j < 0 ? GND : charged[size_t(j)];
                if (node < 0) return 1e30;
                const float d = dist[size_t(i) * size_t(N) + size_t(node)];
                return d >= 1e30f ? 1e30 : double(d);
            };
            std::vector<int> mate(size_t(C), -2);       // -2 unmatched, -1 ground
            {
                std::vector<std::tuple<double, int, int>> cand;
                for (int i = 0; i < C; ++i) {
                    for (int j = i + 1; j < C; ++j) cand.emplace_back(std::min(D(i, j), D(j, i)), i, j);
                    if (GND >= 0) cand.emplace_back(D(i, -1), i, -1);
                }
                std::sort(cand.begin(), cand.end());
                for (const auto& c : cand) {
                    const int i = std::get<1>(c), j = std::get<2>(c);
                    if (std::get<0>(c) >= 1e29 || mate[size_t(i)] != -2 || (j >= 0 && mate[size_t(j)] != -2)) continue;
                    mate[size_t(i)] = j; if (j >= 0) mate[size_t(j)] = i;
                }
                auto pd = [&](int i, int j) -> double {     // price of pairing i with j (-1 = ground)
                    if (i < 0 && j < 0) return 0.0;
                    if (i < 0) return D(j, -1);
                    if (j < 0) return D(i, -1);
                    return std::min(D(i, j), D(j, i));
                };
                auto set = [&](int i, int j) { if (i >= 0) mate[size_t(i)] = j; if (j >= 0) mate[size_t(j)] = i; };
                for (int round = 0; round < 50; ++round) {   // 2-opt: swap partners between two pairs while it pays
                    bool any = false;
                    for (int a = 0; a < C; ++a) for (int c = a + 1; c < C; ++c) {
                        const int b = mate[size_t(a)], d = mate[size_t(c)];
                        if (b == -2 || d == -2 || b == c) continue;
                        const double cur = pd(a, b) + pd(c, d), o1 = pd(a, c) + pd(b, d), o2 = pd(a, d) + pd(b, c);
                        if (o1 < cur - 1e-6 && o1 <= o2) { set(a, c); set(b, d); any = true; }
                        else if (o2 < cur - 1e-6) { set(a, d); set(b, c); any = true; }
                    }
                    if (!any) break;
                }
            }
            // apply each pair's chain (from the lower end's search, back along pred)
            int chains = 0, wires_used = 0, unmatched = 0;
            for (int i = 0; i < C; ++i) {
                const int j = mate[size_t(i)];
                if (j == -2) { ++unmatched; continue; }
                if (j >= 0 && j < i) continue;
                int src = i, dst = j < 0 ? GND : charged[size_t(j)];
                if (j >= 0 && D(j, i) < D(i, j)) { src = j; dst = charged[size_t(i)]; }
                (void)GND;
                std::vector<std::pair<int, int>> ch;
                if (!path_to(src, charged[size_t(src)], dst, ch)) continue;
                for (const auto& e : ch) apply(T, W[size_t(e.first)], e.second, x);
                wires_used += int(ch.size()); ++chains;
            }
            const Stat s = energy(T, x, Pen{});
            std::printf("   [gpu-counts] 2 charges: %d odd nodes, Bellman-Ford %d rounds, %d chains (%d wires), %d unpaired;"
                        " now length cost %.1f, %d odd-bordered, %d past a spoke rule, %.2f s\n",
                        C, it, chains, wires_used, unmatched, s.len, s.odd, s.bad, std::chrono::duration<double>(Clock::now() - ts).count());
        }
    };

    // ---- 3 descent: every closed chain of 2-3 wires through every node, priced at once on the GPU; the CPU
    // applies the best ones that share no arc or 3/5 patch, and goes again until nothing pays ------------
    const Pen hard{env_d("CHISEL_CG_Q", 1e4), env_d("CHISEL_CG_P", 50.0), 1e6};
    std::vector<uint32_t> ob(size_t(brute_threads) * 4), lb;
    auto chain_of = [&](size_t i, std::vector<std::pair<int, int>>& ch) {
        ch.clear();
        for (int k = 1; k <= 3; ++k) {
            const uint32_t c = ob[4 * i + size_t(k)];
            if (c == NONE) continue;
            ch.push_back({int(alist[2 * size_t(c & 0x7FFFFFFFu)]), (c >> 31) ? 1 : -1});
        }
    };
    // firm: once there is a fully valid answer, nothing trades a spoke miss for length
    const Pen firm{1e4, env_d("CHISEL_CG_FIRM_P", 1e3), 1e6};
    auto descent = [&](const char* tag, const Pen& hard) {
        const auto ts = Clock::now();
        pr.Q = float(hard.Q); pr.Pspk = float(hard.Pspk); pr.Lp = float(hard.Lp);
        pr.node_t = NONE; pr.nsrc = nadj;
        set_params();
        int rounds = 0, taken = 0;
        std::vector<char> au(static_cast<size_t>(na)), gu(static_cast<size_t>(T.ng));
        std::vector<std::pair<int, int>> ch;
        for (; rounds < int(env_d("CHISEL_CG_DESC_ROUNDS", 200)); ++rounds) {
            const uint32_t zero = 0;
            gpu::write_buffer(g_dev, G.cnt, 0, x.data(), size_t(na) * 4);
            gpu::write_buffer(g_dev, G.list, 0, &zero, 4);
            dispatch(G.brute, G.bg_brute, brute_threads);
            // the chains that pay, off the short list; the whole table only if they overflowed it. Either way the
            // same set, sorted by (price, invocation), so the order doesn't depend on which way they came
            std::vector<std::pair<float, size_t>> cand;
            uint32_t nl = 0;
            gpu::read_buffer(g_dev, G.list, 0, 4, &nl);
            if (uint64_t(nl) * 20 + 4 <= G.list.size) {
                lb.resize(size_t(nl) * 5);
                if (nl) gpu::read_buffer(g_dev, G.list, 4, size_t(nl) * 20, lb.data());
                for (size_t k = 0; k < nl; ++k) {
                    const size_t i = lb[5 * k];
                    for (int w = 0; w < 4; ++w) ob[4 * i + size_t(w)] = lb[5 * k + 1 + size_t(w)];
                    cand.push_back({bitsf(lb[5 * k + 1]), i});
                }
            } else {
                gpu::read_buffer(g_dev, G.out, 0, ob.size() * 4, ob.data());
                for (size_t i = 0; i < brute_threads; ++i) { const float d = bitsf(ob[4 * i]); if (d < -1e-3f) cand.push_back({d, i}); }
            }
            if (cand.empty()) break;
            std::sort(cand.begin(), cand.end());
            std::fill(au.begin(), au.end(), 0); std::fill(gu.begin(), gu.end(), 0);
            int n = 0;
            for (const auto& c : cand) {
                chain_of(c.second, ch);
                bool clash = false;
                for (const auto& e : ch) {
                    for (const auto& en : W[size_t(e.first)].ent) clash |= au[size_t(en.first)] != 0;
                    for (int g : W[size_t(e.first)].ngs) clash |= gu[size_t(g)] != 0;
                }
                if (clash) continue;
                // price it again on the CPU (the GPU's sum is in floats)
                std::vector<int> arcs_t, ngs_t;
                for (const auto& e : ch) {
                    for (const auto& en : W[size_t(e.first)].ent) arcs_t.push_back(en.first);
                    for (int g : W[size_t(e.first)].ngs) ngs_t.push_back(g);
                }
                std::sort(arcs_t.begin(), arcs_t.end()); arcs_t.erase(std::unique(arcs_t.begin(), arcs_t.end()), arcs_t.end());
                std::sort(ngs_t.begin(), ngs_t.end()); ngs_t.erase(std::unique(ngs_t.begin(), ngs_t.end()), ngs_t.end());
                auto local = [&]() {
                    double e = 0; bool o, b;
                    for (int a : arcs_t) e += arc_cost(T, a, x[size_t(a)], hard);
                    for (int g : ngs_t) e += ng_pen(T, g, x, hard, o, b);
                    return e;
                };
                const double e0 = local();
                for (const auto& e : ch) apply(T, W[size_t(e.first)], e.second, x);
                bool low = false;
                for (int a : arcs_t) low |= x[size_t(a)] < 1;
                if (low || local() >= e0 - 1e-6) { for (auto it = ch.rbegin(); it != ch.rend(); ++it) apply(T, W[size_t(it->first)], -it->second, x); continue; }
                for (int a : arcs_t) au[size_t(a)] = 1;
                for (int g : ngs_t) gu[size_t(g)] = 1;
                ++n;
            }
            taken += n;
            if (!n) break;
        }
        const Stat s = energy(T, x, Pen{});
        std::printf("   [gpu-counts] %s: %d rounds, %d chains; length cost %.1f, %d odd-bordered, %d past a spoke rule, %.2f s\n",
                    tag, rounds, taken, s.len, s.odd, s.bad, std::chrono::duration<double>(Clock::now() - ts).count());
    };
    // ---- mend: a 3/5 patch still breaking its spoke rules gets the cheapest closed loop out of it and back:
    // for every first wire (and sign), Bellman-Ford on the GPU from where it lands; every closing wire priced
    // on top; the best few loops priced exactly on the CPU, the best one that pays taken ----------------------
    auto mend = [&](const char* tag, const Pen& hard) {
        const auto ts = Clock::now();
        const double pspk = env_d("CHISEL_CG_MEND_P", 5.0);
        std::vector<int> broken;
        for (int g = 0; g < T.ng; ++g) {
            bool o, b; ng_pen(T, g, x, Pen{}, o, b);
            if (b && std::find(broken.begin(), broken.end(), T.orb[size_t(g)]) == broken.end()) broken.push_back(T.orb[size_t(g)]);
        }
        int fixed = 0;
        for (int t : broken) {
            bool still = false;
            for (int g = 0; g < T.ng; ++g) if (T.orb[size_t(g)] == t) { bool o, b; ng_pen(T, g, x, Pen{}, o, b); still |= b; }
            if (!still) continue;
            price_wires(pspk);
            std::vector<std::pair<int, float>> src;
            std::vector<std::pair<int, int>> first;                 // (wire, sign) per source
            for (const auto& e : adj[size_t(t)])
                for (int sg : {1, -1}) {
                    const double c = wire_cost_spk(T, W[size_t(e.first)], sg, x, pspk);
                    if (c >= 1e29 || int(src.size()) >= Cmax) continue;
                    src.push_back({e.second, float(std::max(c, 0.0) + 0.01)});
                    first.push_back({e.first, sg});
                }
            if (src.empty()) continue;
            bf(src);
            std::vector<std::tuple<double, int, int, int, int>> cand;    // (price, source, closing wire, sign, its far node)
            for (int c = 0; c < int(src.size()); ++c)
                for (const auto& e : adj[size_t(t)]) {
                    const float d = dist[size_t(c) * size_t(N) + size_t(e.second)];
                    if (d >= 1e29f) continue;
                    for (int sg : {1, -1}) {
                        const double cc = wire_cost_spk(T, W[size_t(e.first)], sg, x, pspk);
                        if (cc < 1e29) cand.emplace_back(double(d) + std::max(cc, 0.0), c, e.first, sg, e.second);
                    }
                }
            // keep the loops whose two ends ease t itself (the middle doesn't touch it), cheapest first
            std::vector<int> tg;
            for (int g = 0; g < T.ng; ++g) if (T.orb[size_t(g)] == t) tg.push_back(g);
            auto t_miss = [&]() { double m = 0; bool o, b; for (int g : tg) m += ng_pen(T, g, x, Pen{0.0, 1.0, 0.0}, o, b); return m; };
            const double m0 = t_miss();
            std::vector<std::tuple<double, int, int, int, int>> keep;
            for (const auto& c : cand) {
                const auto& f1 = first[size_t(std::get<1>(c))];
                apply(T, W[size_t(f1.first)], f1.second, x); apply(T, W[size_t(std::get<2>(c))], std::get<3>(c), x);
                const double m1 = t_miss();
                apply(T, W[size_t(std::get<2>(c))], -std::get<3>(c), x); apply(T, W[size_t(f1.first)], -f1.second, x);
                if (m1 < m0 - 1e-9) keep.push_back(c);
            }
            cand.swap(keep);
            std::sort(cand.begin(), cand.end());
            const double e0 = energy(T, x, hard).E;
            double bestd = -1e-6; std::vector<std::pair<int, int>> bestch;
            for (size_t i = 0; i < cand.size() && i < 64; ++i) {
                const int c = std::get<1>(cand[i]);
                std::vector<std::pair<int, int>> ch{first[size_t(c)]};
                if (!path_to(c, src[size_t(c)].first, std::get<4>(cand[i]), ch)) continue;
                ch.push_back({std::get<2>(cand[i]), std::get<3>(cand[i])});
                bool low = false;
                for (const auto& e : ch) apply(T, W[size_t(e.first)], e.second, x);
                for (int a = 0; a < na && !low; ++a) low = x[size_t(a)] < 1;
                const double d = low ? 1e30 : energy(T, x, hard).E - e0;
                for (auto it = ch.rbegin(); it != ch.rend(); ++it) apply(T, W[size_t(it->first)], -it->second, x);
                if (d < bestd) { bestd = d; bestch = ch; }
            }
            if (bestch.empty()) continue;
            for (const auto& e : bestch) apply(T, W[size_t(e.first)], e.second, x);
            ++fixed;
        }
        const Stat s = energy(T, x, Pen{});
        std::printf("   [gpu-counts] %s: %zu broken nodes, %d loops taken; length cost %.1f, %d odd-bordered, %d past a spoke rule, %.2f s\n",
                    tag, broken.size(), fixed, s.len, s.odd, s.bad, std::chrono::duration<double>(Clock::now() - ts).count());
        return fixed;
    };
    auto valid = [&]() { const Stat q = energy(T, x, Pen{}); return q.odd == 0 && q.bad == 0 && q.low == 0; };
    // mend one loop per broken patch per pass, priced firm (a loop that eases a spoke rule pays at any length)
    auto mend_all = [&](const char* tag) {
        for (int k = 0; k < int(env_d("CHISEL_CG_MEND_ROUNDS", 30)) && !valid(); ++k) if (!mend(tag, firm)) break;
        if (valid()) descent(tag, firm);
    };
    // parallel tempering from x (kept as the best if it's already valid): D rounds, ladder tlo..thi
    auto polish = [&](const char* tag, int D, double tlo, double thi, const std::vector<int>* alt = nullptr, bool alt_keep = false) {
        const auto ts = Clock::now();
        const Pen pp{env_d("CHISEL_CG_PQ", 60.0), env_d("CHISEL_CG_PP", 30.0), 1e4};
        pr.Q = float(pp.Q); pr.Pspk = float(pp.Pspk); pr.Lp = float(pp.Lp);
        pr.mode = 1; pr.moves = uint32_t(moves); pr.nrep = uint32_t(R); pr.flags = kNeedEven | kNeedSpokes; pr.lo_hard = 1;
        pr.worm_p = float(env_d("CHISEL_CG_WORM", 0.6)); pr.tscale = 1.0f; pr.kbits = 1;
        start_swarm(pp, tlo, thi, valid(), alt, alt_keep);
        int swaps = 0;
        for (int d = 0; d < D; ++d) {
            pr.seed = seed++;
            set_params();
            dispatch(G.swarm, G.bg_swarm, uint32_t(R));
            // replica exchange between neighbouring rungs
            gpu::read_buffer(g_dev, G.rep, 0, rep.size() * 4, rep.data());
            std::vector<int> ord(static_cast<size_t>(R));
            for (int r = 0; r < R; ++r) ord[size_t(r)] = r;
            std::sort(ord.begin(), ord.end(), [&](int a, int b) { return bitsf(rep[size_t(a) * kRep + 2]) < bitsf(rep[size_t(b) * kRep + 2]); });
            uint32_t h = 0x12345u + uint32_t(d) * 7919u;
            for (int i = (d & 1); i + 1 < R; i += 2) {
                uint32_t* A = &rep[size_t(ord[size_t(i)]) * kRep];
                uint32_t* B = &rep[size_t(ord[size_t(i + 1)]) * kRep];
                const double Ea = bitsf(A[0]), Eb = bitsf(B[0]), Ta = bitsf(A[2]), Tb = bitsf(B[2]);
                const double lg = (Ea - Eb) * (1.0 / Ta - 1.0 / Tb);
                h = h * 1664525u + 1013904223u;
                if (lg >= 0 || double(h >> 8) / 16777216.0 < std::exp(lg)) { std::swap(A[2], B[2]); ++swaps; }
            }
            gpu::write_buffer(g_dev, G.rep, 0, rep.data(), rep.size() * 4);
        }
        std::vector<int> xb;
        if (take_best(xb)) x = xb;
        const Stat s = energy(T, x, Pen{});
        std::printf("   [gpu-counts] %s: length cost %.1f, %d odd-bordered, %d past a spoke rule (%d rung swaps), %.2f s\n",
                    tag, s.len, s.odd, s.bad, swaps, std::chrono::duration<double>(Clock::now() - ts).count());
    };
    const double scale = std::max(1.0, double(nw) / 300.0);

    // ---- pair hops (3/5 pair candidates only): a pair sits where rounding left it, and nothing above carries it
    // along its row: a cell at a time leaves a second pair midway, at a second price. A hop carries a patch's whole
    // difference along one wire at once (applied as often as it takes); every patch a pair reaches that way within
    // 8 hops is priced, and the cheapest kept (wolfie: HiGHS had one 3 patches further along its row, its answer
    // 5% cheaper, 2026-12-03)
    std::vector<std::vector<int>> ng_wires(static_cast<size_t>(T.ng));
    for (int w = 0; w < nw; ++w)
        for (int g : W[size_t(w)].ngs)
            if (std::find(ng_wires[size_t(g)].begin(), ng_wires[size_t(g)].end(), w) == ng_wires[size_t(g)].end()) ng_wires[size_t(g)].push_back(w);
    auto facing = [&](int g, const std::vector<int>& c, long d[2]) {     // false: not 4-sided
        const auto& sides = P.sides[size_t(T.ngreg[size_t(g)])];
        if (sides.size() != 4) return false;
        long S[4] = {0, 0, 0, 0};
        for (int i = 0; i < 4; ++i) for (int a : sides[size_t(i)]) S[i] += c[size_t(a)];
        d[0] = S[0] - S[2]; d[1] = S[1] - S[3];
        return true;
    };
    auto hop_pairs = [&](const char* tag, const Pen& pp) {
        if (!npair) return 0;
        const auto ts = Clock::now();
        int hops = 0;
        // a search state: the wires taken (wire, times; sorted: the key), the patches the difference sits in
        struct St { std::vector<int> x; double E; std::vector<std::pair<int, int>> took; std::vector<int> act; int depth; };
        std::vector<int> nu;
        auto local = [&](const std::vector<int>& c, int w) {
            double e = 0; bool o, b;
            for (const auto& en : W[size_t(w)].ent) e += arc_cost(T, en.first, c[size_t(en.first)], pp);
            nu = W[size_t(w)].ngs;
            std::sort(nu.begin(), nu.end()); nu.erase(std::unique(nu.begin(), nu.end()), nu.end());
            for (int h : nu) e += ng_pen(T, h, c, pp, o, b);
            return e;
        };
        const int cap = int(env_d("CHISEL_CG_HOP_STATES", 2000));
        for (int round = 0; round < 8; ++round) {
            bool any = false;
            for (int g0 = 0; g0 < T.ng; ++g0) {
                long d0[2];
                if (!facing(g0, x, d0) || (!d0[0] && !d0[1])) continue;
                bool lower = true;                      // wires carry the mirror half: its twin hops along
                for (int g = 0; g < g0 && lower; ++g) lower = T.orb[size_t(g)] != T.orb[size_t(g0)];
                if (!lower) continue;
                const double e0 = energy(T, x, pp).E;
                double best = e0 - 1e-6;
                std::vector<int> bx;
                std::set<std::vector<std::pair<int, int>>> seen;
                std::vector<St> qu;
                qu.push_back({x, e0, {}, {g0}, 0});
                for (size_t h = 0; h < qu.size() && int(qu.size()) < cap; ++h) {
                    if (qu[h].depth >= 6) continue;
                    for (size_t ai = 0; ai < qu[h].act.size(); ++ai) {
                        const int g = qu[h].act[ai], r = T.ngreg[size_t(g)];
                        long d[2];
                        if (!facing(g, qu[h].x, d) || (!d[0] && !d[1])) continue;
                        for (int w : ng_wires[size_t(g)]) {
                            long D[4] = {0, 0, 0, 0};           // its sides' change, the wire taken once
                            for (const auto& e : W[size_t(w)].ent)
                                for (int k = 0; k < 2; ++k)
                                    if (P.regs[size_t(e.first)][size_t(k)] == r) D[T.side[size_t(e.first)][size_t(k)]] += e.second;
                            for (int ax = 0; ax < 2; ++ax) {
                                const long dd = D[ax] - D[ax + 2];
                                if (!dd || !d[ax] || d[ax] % dd) continue;
                                const int m = int(-d[ax] / dd);
                                std::vector<std::pair<int, int>> took = qu[h].took;
                                auto it = std::lower_bound(took.begin(), took.end(), std::make_pair(w, INT_MIN));
                                if (it != took.end() && it->first == w) { it->second += m; if (!it->second) took.erase(it); }
                                else took.insert(it, {w, m});
                                if (!seen.insert(took).second) continue;
                                std::vector<int> y = qu[h].x;
                                const double l0 = local(y, w);
                                bool low = false;
                                for (const auto& e : W[size_t(w)].ent) { y[size_t(e.first)] += m * e.second; low |= y[size_t(e.first)] < 1; }
                                if (low) continue;
                                const double E = qu[h].E + local(y, w) - l0;
                                if (E < best) { best = E; bx = y; }
                                std::vector<int> act;           // where the difference sits now
                                for (int k : qu[h].act) { long dk[2]; if (facing(k, y, dk) && (dk[0] || dk[1])) act.push_back(k); }
                                for (int k : nu) {
                                    long dk[2];
                                    if (facing(k, y, dk) && (dk[0] || dk[1]) && std::find(act.begin(), act.end(), k) == act.end()) act.push_back(k);
                                }
                                qu.push_back({std::move(y), E, std::move(took), std::move(act), qu[h].depth + 1});
                            }
                        }
                    }
                }
                if (!bx.empty()) {
                    const double eb = energy(T, bx, pp).E;          // the running sum is in steps: check it whole
                    if (eb < e0 - 1e-6) { x.swap(bx); ++hops; any = true; }
                }
            }
            if (!any) break;
        }
        if (hops) {
            const Stat s = energy(T, x, Pen{});
            std::printf("   [gpu-counts] %s: %d pair hops; length cost %.1f, %d odd-bordered, %d past a spoke rule, %.2f s\n",
                        tag, hops, s.len, s.odd, s.bad, std::chrono::duration<double>(Clock::now() - ts).count());
        }
        return hops;
    };
    auto settle = [&]() {
        charges();
        descent("3 descent", Pen{1e4, env_d("CHISEL_CG_P", 50.0), 1e6});
        mend_all("3 mend");
        if (hop_pairs("3 hops", valid() ? firm : Pen{1e4, env_d("CHISEL_CG_P", 50.0), 1e6})) mend_all("3 mend");
    };
    std::vector<int> alt;           // the runner-up start, raced inside the polish
    if (use_dec) {
        // Decimals from here (warm: last round's answer, cold: nothing), snapped, at four spoke floors: 2 leaves
        // rounding and the parity chains room (settled every patch on the chameleon, where 1.5 left 3 for the
        // polish, which can fail), 1.5 bends small heads less (dinohead round 1: 383 vs 411); 1.75 and 1.25 are
        // two more draws, as pairing and repair turn near-identical snaps into starts 10% apart (meathead 584 vs
        // 676, 2026-12-03). A warm round's own answer races too: the size fit rescales every count, which local
        // moves alone can't follow. Each start is settled; the cheapest that keeps every rule leads the polish, the
        // runner-up starts every other copy in it.
        const auto ts = Clock::now();
        const std::vector<double> x0(x.begin(), x.end());
        const Pen race{1e4, env_d("CHISEL_CG_P", 50.0), 1e6};      // descent's spoke rate: a miss costs the polish ~15
        struct Start { bool bad; double e; std::vector<int> x; };     // bad: a rule still broken
        std::vector<Start> starts;
        auto enter = [&](const char* what) {
            settle();
            const double e = energy(T, x, race).E;
            std::printf("   [gpu-counts] 3 start %s: %.1f%s\n", what, e, valid() ? "" : " (a rule still broken)");
            starts.push_back({!valid(), e, x});
        };
        if (warm) enter("last round's answer");
        Dec F{T, W, x0};                                            // floors at exactly 1: the bound
        std::vector<double> y(size_t(nw), 0.0);
        double flen = 0, fmiss = 0;
        const int fits = decimal(F, 1.0, y, flen, fmiss);
        std::printf("   [gpu-counts] 1 decimals: floor %.1f (d^2, spokes >= 1; no whole-number answer costs less), %d steps, %.2f s\n",
                    flen, fits, std::chrono::duration<double>(Clock::now() - ts).count());
        // Every spoke floor starts from the floor's answer, each on its own thread (the problem is convex: the start
        // only sets how far a solve has to go); only the settling, on the GPU, takes them in turn. One after the
        // other, each starting from the last, two floors were 1.2 s a round on the chameleon (2026-12-03).
        struct Run { double ms; std::vector<int> x; double len = 0, miss = 0, secs = 0; int its = 0, passes = 0, sits = 0; };
        std::vector<Run> runs;
        for (const auto& kv : {std::make_pair("CHISEL_CG_DEC_MS", 2.0), std::make_pair("CHISEL_CG_DEC_MS2", 1.5),
                               std::make_pair("CHISEL_CG_DEC_MS3", 1.75), std::make_pair("CHISEL_CG_DEC_MS4", 1.25)}) {
            const double ms = env_d(kv.first, kv.second);
            if (ms > 0) { runs.emplace_back(); runs.back().ms = ms; }
        }
        if (runs.empty()) { runs.emplace_back(); runs.back().ms = 2.0; }
        auto solve = [&](Run& rn) {
            const auto t1 = Clock::now();
            Dec D{T, W, x0};
            // the ratio rule gets the same room: rounding tipped thin 5-sided patches one cell past 10x (41 vs 4,
            // chameleon), which no repair loop could undo without breaking a neighbour
            D.mx = env_d("CHISEL_CG_DEC_MX", 1.25); D.ms = rn.ms; D.ratio = env_d("CHISEL_CG_DEC_RATIO", 0.8 * P.spoke_ratio);
            std::vector<double> yr = y;
            rn.its = decimal(D, 1e2, yr, rn.len, rn.miss);
            rn.x = snap(D, yr, rn.passes, rn.sits);
            rn.secs = std::chrono::duration<double>(Clock::now() - t1).count();
        };
#ifdef __EMSCRIPTEN__
        for (size_t k = 0; k < runs.size(); ++k) { solve(runs[k]); patch_layout::yield_point(); }   // no threads on the web
#else
        std::vector<std::thread> more;
        for (size_t k = 1; k < runs.size(); ++k) more.emplace_back([&, k] { solve(runs[k]); });
        solve(runs[0]);
#endif
        for (size_t k = 0; k < runs.size(); ++k) {
#ifndef __EMSCRIPTEN__
            if (k >= 1) more[k - 1].join();
#endif
            const Run& rn = runs[k];
            x = rn.x;
            const Stat sd = energy(T, x, Pen{});
            std::printf("   [gpu-counts] 1 decimals, spokes >= %.2g: %.1f (walls left %.2g), %d steps; snapped in %d passes (%d steps):"
                        " length cost %.1f, %d odd-bordered, %d past a spoke rule, %d arcs < 1, %.2f s\n",
                        rn.ms, rn.len, rn.miss, rn.its, rn.passes, rn.sits, sd.len, sd.odd, sd.bad, sd.low, rn.secs);
            char what[48]; std::snprintf(what, sizeof what, "decimals %.2g", rn.ms);
            enter(what);
        }
        // a start that settled every rule leads even when one that didn't is cheaper: a broken leader sends the
        // round to grow (3 s on the chameleon), which four starts made likely (2026-12-03)
        std::stable_sort(starts.begin(), starts.end(), [](const Start& p, const Start& q) { return p.bad != q.bad ? q.bad : p.e < q.e; });
        x = starts[0].x;
        if (starts.size() > 1) alt = starts[1].x;
        if (!warm && !valid()) {     // no decimal start settled: grow one the old way, it joins the race
            if (grow()) {
                settle();
                if (valid()) alt = starts[0].x;
                else x = starts[0].x;
            } else x = starts[0].x;
        }
    } else settle();
    // ---- 4 polish: parallel tempering from there, then descent once more ---------------------------
    // from the decimals a third of the polish and half the cycles lose < 0.5% (chameleon 3580 -> 3592, 12.2 ->
    // 6.0 s a round); grow's rougher start needs the full length
    // A tiny problem (a dyntopo stroke's piece: ~10 wires) is settled by the decimals and descent; the polish and
    // cycles below are ~25 GPU round trips that moved its cost by nothing (2026-12-14 lays: 26.4 -> 26.4) and were
    // most of its 0.17 s, paid again for every size-fit round of every piece. Whole-mesh layouts have hundreds.
    const bool tiny = nw < 64;
    const int PD = int(env_d("CHISEL_CG_POLISH_D", tiny ? 0 : use_dec ? 10 : 30) * scale);
    if (PD > 0) {
        bool alt_ok = false;
        if (!alt.empty()) { const Stat q = energy(T, alt, Pen{}); alt_ok = q.odd == 0 && q.bad == 0 && q.low == 0; }
        polish("4 polish", PD, env_d("CHISEL_CG_TLO", 0.01), env_d("CHISEL_CG_THI", 3.0), alt.empty() ? nullptr : &alt, alt_ok);
        descent("5 descent", valid() ? firm : Pen{1e4, env_d("CHISEL_CG_P", 50.0), 1e6});
    }
    mend_all("6 mend");
    // ---- 7 cycles: short cold polish from the best so far, descent, keep it if it's lower ----------
    {
        const int K = int(env_d("CHISEL_CG_CYCLES", tiny ? 0 : use_dec ? 2 : 4));
        const int CD = int(env_d("CHISEL_CG_CYCLE_D", 8) * scale);
        for (int k = 0; k < K && valid(); ++k) {
            const std::vector<int> keep = x;
            const double e0 = energy(T, x, Pen{}).E;            // length, and the pairs' price if any
            polish("7 cycle", CD, env_d("CHISEL_CG_CTLO", 0.01), env_d("CHISEL_CG_CTHI", 0.5));
            descent("7 descent", firm);
            if (!valid() || energy(T, x, Pen{}).E > e0) x = keep;
        }
    }
    G.release();
    const Stat s = energy(T, x, Pen{});
    std::printf("   [gpu-counts] done in %.2f s: length cost %.1f, %d odd-bordered, %d past a spoke rule, %d arcs < 1\n",
                secs(), s.len, s.odd, s.bad, s.low);
    if (s.odd || s.bad || s.low) return false;
    cnt_out = x;
    return true;
}

// ---- loop searches ---------------------------------------------------------------------------------
// The trace's loops round: from each seed (a field node), the shortest closed loop back to it, all at once. CPU:
// one Dijkstra per seed over the whole field graph, ~60 of them, 3.1 s on the chameleon on 8 threads (the web
// build has one). GPU: every search's work list in one pile (path_relax), nearest-first in delta-wide bands
// (path_args moves the band, no trip to the CPU), pruned at each search's best loop so far as Dijkstra stops
// there; once settled, the predecessor links are read back off the exact float sums (path_pred) and each loop is
// walked home on the GPU (path_walk). Floats, not doubles: two loops within ~1e-6 of each other can come out the
// other way round, which is a different but equally short loop.
namespace {
struct PathParams {
    uint32_t nn, nl, K, cap, off_start, off_dst, off_mid, off_w, off_blk, off_src, off_srcn, off_cl, maxlen;
    float delta;
    uint32_t mode, pad0;
};
static_assert(sizeof(PathParams) == 64, "std140 block");
}

bool trace_loops(const patch_layout::LoopGraph& g, const std::vector<int>& starts, std::vector<std::vector<int>>& loops) {
    using Clock = std::chrono::steady_clock;
    const auto t0 = Clock::now();
    loops.assign(starts.size(), {});
    if (!g_on || starts.empty() || g.nn <= 0 || g.nl <= 0) return false;
    const uint32_t nn = uint32_t(g.nn), nl = uint32_t(g.nl);
    const uint64_t lim = gpu::device_limits().max_storage_binding_size;
    constexpr uint32_t kMaxLen = 1u << 16;
    // searches per batch: dist and the stamps are K x nn words each; K x nl must fit a u32 (path_pred's index)
    const uint64_t per = uint64_t(nn) * 4;
    uint32_t Kmax = uint32_t(std::min<uint64_t>({uint64_t(starts.size()), lim / per, (uint64_t(env_d("CHISEL_PATHS_MB", 1536)) << 20) / (2 * per),
                                                  0xFFFFFFFFull / std::max<uint64_t>(nl, nn)}));
    if (Kmax == 0) { std::printf("   [loops] GPU: one search's arrays don't fit a buffer (%llu MB)\n", (unsigned long long)(lim >> 20)); return false; }
    // the graph, packed: starts, ends, middles, weights, blocked bits, link starts; then per batch the seeds and
    // their closing links (written per batch at the tail)
    std::vector<uint32_t> G;
    PathParams pp{};
    pp.nn = nn; pp.nl = nl; pp.maxlen = kMaxLen;
    int maxdeg = 0;
    for (uint32_t n = 0; n < nn; ++n) maxdeg = std::max(maxdeg, g.start[n + 1] - g.start[n]);
    if (maxdeg > 15) { std::printf("   [loops] GPU: a node with %d links (path_relax gathers <= 16 pushes a thread)\n", maxdeg); return false; }
    pp.off_start = uint32_t(G.size()); for (uint32_t n = 0; n <= nn; ++n) G.push_back(uint32_t(g.start[n]));
    pp.off_dst = uint32_t(G.size()); for (uint32_t e = 0; e < nl; ++e) G.push_back(uint32_t(g.dst[e]));
    patch_layout::yield_point();   // web: packing a 3.6M-link graph ran ~200 ms in one go (chameleon)
    pp.off_mid = uint32_t(G.size()); for (uint32_t e = 0; e < nl; ++e) G.push_back(g.mid[e] < 0 ? NONE : uint32_t(g.mid[e]));
    patch_layout::yield_point();
    double wsum = 0;
    pp.off_w = uint32_t(G.size());
    for (uint32_t e = 0; e < nl; ++e) { const float w = float(g.w[e]); uint32_t b; std::memcpy(&b, &w, 4); G.push_back(b); wsum += g.w[e]; }
    pp.off_blk = uint32_t(G.size());
    G.resize(G.size() + (nn + 31) / 32, 0u);
    for (uint32_t n = 0; n < nn; ++n) if (g.blocked[n]) G[pp.off_blk + n / 32] |= 1u << (n % 32);
    patch_layout::yield_point();
    pp.off_src = uint32_t(G.size()); for (uint32_t e = 0; e < nl; ++e) G.push_back(uint32_t(g.src[e]));
    patch_layout::yield_point();
    const uint32_t tail = uint32_t(G.size());
    // closing links into each seed, found once
    std::vector<int> seed_of(nn, -1);
    for (size_t j = 0; j < starts.size(); ++j) seed_of[size_t(starts[j])] = int(j);
    std::vector<std::vector<uint32_t>> closing(starts.size());
    for (uint32_t e = 0; e < nl; ++e) { const int j = seed_of[size_t(g.dst[e])]; if (j >= 0) closing[size_t(j)].push_back(e); }
    if (uint64_t(tail) * 4 + 4 * 4096 > lim) { std::printf("   [loops] GPU: the graph doesn't fit a buffer (%llu MB)\n", (unsigned long long)(lim >> 20)); return false; }
    // mean link weight x 4: the band. Narrower = closer to Dijkstra's order (fewer nodes passed on twice), more rounds
    pp.delta = float(env_d("CHISEL_PATHS_DELTA", 4.0) * wsum / double(nl));

    const uint32_t K0 = std::min<uint32_t>(Kmax, uint32_t(starts.size()));
    const uint32_t cap = uint32_t(std::min<uint64_t>({uint64_t(K0) * nn, uint64_t(1) << 23, lim / 8}));
    gpu::Buffer Bg = gpu::create_buffer(g_dev, nullptr, (uint64_t(tail) + 2 * K0 + 2 + 4096) * 4, gpu::Usage::Storage);
    gpu::write_buffer(g_dev, Bg, 0, G.data(), uint64_t(tail) * 4);
    patch_layout::yield_point();
    gpu::Buffer Bd = gpu::create_buffer(g_dev, nullptr, uint64_t(K0) * per, gpu::Usage::Storage | gpu::Usage::CopySrc);
    gpu::Buffer Bq = gpu::create_buffer(g_dev, nullptr, uint64_t(K0) * per, gpu::Usage::Storage | gpu::Usage::CopySrc);
    gpu::Buffer Bf = gpu::create_buffer(g_dev, nullptr, uint64_t(cap) * 8, gpu::Usage::Storage);
    gpu::Buffer Bs = gpu::create_buffer(g_dev, nullptr, (8 + uint64_t(K0)) * 4, gpu::Usage::Storage | gpu::Usage::CopySrc);
    gpu::Buffer Ba = gpu::create_buffer(g_dev, nullptr, 16, gpu::Usage::Storage | gpu::Usage::Indirect);
    gpu::Buffer Bo = gpu::create_buffer(g_dev, nullptr, uint64_t(K0) * (kMaxLen + 1) * 4, gpu::Usage::Storage | gpu::Usage::CopySrc);
    gpu::Buffer Bu[2];
    for (auto& b : Bu) b = gpu::create_buffer(g_dev, nullptr, sizeof(PathParams), gpu::Usage::Uniform);
    using gpu::Bind;
    const auto SR = Bind::StorageRead, SW = Bind::StorageReadWrite, UB = Bind::Uniform;
    const uint64_t PS = sizeof(PathParams);
    gpu::BindEntry l_in[] = {{40, SR, Bg.size}, {41, SW, Bd.size}, {42, SW, Bq.size}, {63, UB, PS}};
    gpu::BindEntry l_rx[] = {{40, SR, Bg.size}, {41, SW, Bd.size}, {42, SW, Bq.size}, {43, SW, Bf.size}, {44, SW, Bs.size}, {63, UB, PS}};
    gpu::BindEntry l_ar[] = {{44, SW, Bs.size}, {45, SW, Ba.size}, {63, UB, PS}};
    gpu::BindEntry l_pr[] = {{40, SR, Bg.size}, {41, SR, Bd.size}, {42, SW, Bq.size}, {63, UB, PS}};
    gpu::BindEntry l_wk[] = {{40, SR, Bg.size}, {41, SR, Bd.size}, {42, SR, Bq.size}, {44, SR, Bs.size}, {46, SW, Bo.size}, {63, UB, PS}};
    gpu::ComputePipeline k_in = gpu::create_compute_pipeline(g_dev, gpu::embedded_shader("path_init"), l_in, 4);
    patch_layout::yield_point();
    gpu::ComputePipeline k_rx = gpu::create_compute_pipeline(g_dev, gpu::embedded_shader("path_relax"), l_rx, 6);
    patch_layout::yield_point();
    gpu::ComputePipeline k_ar = gpu::create_compute_pipeline(g_dev, gpu::embedded_shader("path_args"), l_ar, 3);
    gpu::ComputePipeline k_pr = gpu::create_compute_pipeline(g_dev, gpu::embedded_shader("path_pred"), l_pr, 4);
    gpu::ComputePipeline k_wk = gpu::create_compute_pipeline(g_dev, gpu::embedded_shader("path_walk"), l_wk, 6);
    gpu::BindGroup g_in[2]{}, g_rx{}, g_ar{}, g_pr{}, g_wk{};
    const bool built = k_in.handle && k_rx.handle && k_ar.handle && k_pr.handle && k_wk.handle;
    if (built) {
        for (int m = 0; m < 2; ++m) {
            gpu::BindBufferEntry e[] = {{40, &Bg, Bg.size}, {41, &Bd, Bd.size}, {42, &Bq, Bq.size}, {63, &Bu[m], PS}};
            g_in[m] = gpu::create_bind_group(g_dev, k_in, e, 4);
        }
        gpu::BindBufferEntry e_rx[] = {{40, &Bg, Bg.size}, {41, &Bd, Bd.size}, {42, &Bq, Bq.size}, {43, &Bf, Bf.size}, {44, &Bs, Bs.size}, {63, &Bu[0], PS}};
        gpu::BindBufferEntry e_ar[] = {{44, &Bs, Bs.size}, {45, &Ba, Ba.size}, {63, &Bu[0], PS}};
        gpu::BindBufferEntry e_pr[] = {{40, &Bg, Bg.size}, {41, &Bd, Bd.size}, {42, &Bq, Bq.size}, {63, &Bu[0], PS}};
        gpu::BindBufferEntry e_wk[] = {{40, &Bg, Bg.size}, {41, &Bd, Bd.size}, {42, &Bq, Bq.size}, {44, &Bs, Bs.size}, {46, &Bo, Bo.size}, {63, &Bu[0], PS}};
        g_rx = gpu::create_bind_group(g_dev, k_rx, e_rx, 6);
        g_ar = gpu::create_bind_group(g_dev, k_ar, e_ar, 3);
        g_pr = gpu::create_bind_group(g_dev, k_pr, e_pr, 4);
        g_wk = gpu::create_bind_group(g_dev, k_wk, e_wk, 6);
    } else std::printf("   [loops] GPU: a path kernel didn't compile\n");
    const uint32_t maxg = std::min<uint32_t>(65535u, gpu::device_limits().max_workgroups_per_dim);
    auto groups = [&](uint64_t n, uint32_t wg) { return uint32_t(std::max<uint64_t>(1, std::min<uint64_t>((n + wg - 1) / wg, maxg))); };
    auto one = [&](gpu::ComputePipeline& k, gpu::BindGroup& b, uint32_t gx) {
        gpu::ComputeBatch cb = gpu::begin_compute(g_dev);
        gpu::dispatch(cb, k, b, gx);
        gpu::end_compute_pass(cb); gpu::submit(cb); gpu::flush(g_dev);
    };
    bool ok = built;
    uint64_t rounds_all = 0;
    const int chunk = 32, max_rounds = int(env_d("CHISEL_PATHS_ROUNDS", 200000));
    for (size_t b0 = 0; ok && b0 < starts.size(); b0 += K0) {
        const uint32_t K = uint32_t(std::min<size_t>(K0, starts.size() - b0));
        // this batch's seeds and closing links, at the tail of the graph buffer
        std::vector<uint32_t> T;
        pp.K = K; pp.cap = cap;
        pp.off_srcn = tail; for (uint32_t k = 0; k < K; ++k) T.push_back(uint32_t(starts[b0 + k]));
        pp.off_cl = tail + K;
        std::vector<uint32_t> off{0}, cl;
        for (uint32_t k = 0; k < K; ++k) { for (uint32_t e : closing[b0 + k]) cl.push_back(e); off.push_back(uint32_t(cl.size())); }
        T.insert(T.end(), off.begin(), off.end()); T.insert(T.end(), cl.begin(), cl.end());
        if ((uint64_t(tail) + T.size()) * 4 > Bg.size) { ok = false; break; }
        gpu::write_buffer(g_dev, Bg, uint64_t(tail) * 4, T.data(), T.size() * 4);
        for (uint32_t m = 0; m < 2; ++m) { PathParams q = pp; q.mode = m; gpu::write_buffer(g_dev, Bu[m], 0, &q, PS); }
        one(k_in, g_in[0], groups(uint64_t(K) * nn, 256));
        // the seeds are the first work list; threshold = one band
        std::vector<uint32_t> f0(K);
        for (uint32_t k = 0; k < K; ++k) f0[k] = k * nn + uint32_t(starts[b0 + k]);
        gpu::write_buffer(g_dev, Bf, 0, f0.data(), uint64_t(K) * 4);
        std::vector<uint32_t> st(8 + K, 0);
        const uint32_t INF = 0x7F800000u;
        st[0] = 0; st[1] = K; st[2] = cap; st[3] = 0; st[4] = 0; st[5] = 0;
        std::memcpy(&st[6], &pp.delta, 4); st[7] = INF;
        for (uint32_t k = 0; k < K; ++k) st[8 + k] = INF;
        gpu::write_buffer(g_dev, Bs, 0, st.data(), st.size() * 4);
        const uint32_t a0[4] = {groups(K, 256), 1, 1, 0};
        gpu::write_buffer(g_dev, Ba, 0, a0, 16);
        int r = 0;
        for (; r < max_rounds; r += chunk) {
            gpu::ComputeBatch cb = gpu::begin_compute(g_dev);
            for (int i = 0; i < chunk; ++i) {
                gpu::dispatch_indirect(cb, k_rx, g_rx, Ba, 0);
                gpu::dispatch(cb, k_ar, g_ar, 1);
            }
            gpu::end_compute_pass(cb); gpu::submit(cb); gpu::flush(g_dev);
            uint32_t s6[6];
            gpu::read_buffer(g_dev, Bs, 0, 24, s6);
            if (s6[5]) { std::printf("   [loops] GPU: the work list overflowed (%u entries)\n", cap); ok = false; break; }
            if (s6[1] == 0) break;
        }
        if (!ok) break;
        if (r >= max_rounds) { std::printf("   [loops] GPU: no end after %d rounds\n", r); ok = false; break; }
        rounds_all += uint64_t(r + chunk);
        one(k_in, g_in[1], groups(uint64_t(K) * nn, 256));              // predecessors = none
        one(k_pr, g_pr, groups(uint64_t(K) * nl, 256));
        one(k_wk, g_wk, groups(K, 64));
        std::vector<uint32_t> cnt(K);
        gpu::read_buffer(g_dev, Bo, uint64_t(K) * kMaxLen * 4, uint64_t(K) * 4, cnt.data());
        for (uint32_t k = 0; k < K; ++k) {
            if (!cnt[k]) continue;
            std::vector<uint32_t> L(cnt[k]);
            gpu::read_buffer(g_dev, Bo, uint64_t(k) * kMaxLen * 4, uint64_t(cnt[k]) * 4, L.data());
            std::vector<int>& out = loops[b0 + k];
            for (uint32_t i = cnt[k] - 1; i >= 1; --i) out.push_back(int(L[i]));   // walked backwards
            out.push_back(int(L[0]));                                                 // the closing link last
        }
    }
    for (auto& b : g_in) gpu::release_bind_group(b);
    gpu::release_bind_group(g_rx); gpu::release_bind_group(g_ar); gpu::release_bind_group(g_pr); gpu::release_bind_group(g_wk);
    for (gpu::ComputePipeline* k : {&k_in, &k_rx, &k_ar, &k_pr, &k_wk}) if (k->handle) gpu::release_compute_pipeline(*k);
    for (gpu::Buffer* B : {&Bg, &Bd, &Bq, &Bf, &Bs, &Ba, &Bo, &Bu[0], &Bu[1]}) if (B->size) gpu::release_buffer(*B);
    int found = 0;
    for (const auto& l : loops) found += !l.empty();
    std::printf("   [loops] GPU: %zu searches in %zu batch(es), ~%llu rounds, %d loops, %.2f s\n", starts.size(),
                (starts.size() + K0 - 1) / K0, (unsigned long long)rounds_all, found, std::chrono::duration<double>(Clock::now() - t0).count());
    return ok;
}

// ---- cross field ------------------------------------------------------------------------------------
// Conjugate gradient in floats (field_spmv / field_step / field_sum / field_dir: the scalars stay on the GPU,
// the CPU only looks at |r| every few steps), inside a refinement loop in doubles on the CPU: r = b - A x
// exactly, the GPU solves A d = r to ~5 digits, x += d. Two or three rounds reach the CPU solve's 1e-10.
// Floats alone would do for the layout (singularities identical down to 1e-5 on chameleon / meathead /
// shark, one moves at 1e-4, 2026-12-03); the rounds keep the answer the CPU's.
namespace {
struct FieldParams { uint32_t nf, ng, mode, pad0; };   // std140: the block of the four field_* kernels
}

bool solve_field(const patch_layout::FieldSystem& A, const std::vector<std::complex<double>>& b,
                 std::vector<std::complex<double>>& x, double tol, int& its) {
    using cplx = std::complex<double>;
    using Clock = std::chrono::steady_clock;
    its = 0;
    const int nf = A.nf;
    if (!g_on || nf <= 0 || int(b.size()) != nf || int(A.nbr.size()) != 3 * nf) return false;
    const auto t0 = Clock::now();
    const uint32_t ng = (uint32_t(nf) + 255u) / 256u;
    auto Ax = [&](const std::vector<cplx>& v, std::vector<cplx>& out) {      // the matrix, in doubles
        out.resize(size_t(nf));
        for (int f = 0; f < nf; ++f) {
            cplx sm = A.diag[size_t(f)] * v[size_t(f)];
            for (int k = 0; k < 3; ++k) sm -= A.coef[3 * size_t(f) + size_t(k)] * v[size_t(A.nbr[3 * size_t(f) + size_t(k)])];
            out[size_t(f)] = sm;
        }
    };
    auto norm2 = [](const std::vector<cplx>& v) { double t = 0; for (const cplx& c : v) t += std::norm(c); return std::sqrt(t); };

    // the system, in floats
    std::vector<float> cf(6 * size_t(nf)), dg(static_cast<size_t>(nf));
    std::vector<uint32_t> nb(3 * size_t(nf));
    for (size_t h = 0; h < 3 * size_t(nf); ++h) {
        nb[h] = uint32_t(A.nbr[h]);
        cf[2 * h] = float(A.coef[h].real()); cf[2 * h + 1] = float(A.coef[h].imag());
    }
    for (int f = 0; f < nf; ++f) dg[size_t(f)] = float(A.diag[size_t(f)]);
    const uint64_t vb = uint64_t(nf) * 8;
    gpu::Buffer Bn = gpu::create_buffer(g_dev, nb.data(), nb.size() * 4, gpu::Usage::Storage);
    gpu::Buffer Bc = gpu::create_buffer(g_dev, cf.data(), cf.size() * 4, gpu::Usage::Storage);
    gpu::Buffer Bd = gpu::create_buffer(g_dev, dg.data(), dg.size() * 4, gpu::Usage::Storage);
    gpu::Buffer Bx = gpu::create_buffer(g_dev, nullptr, vb, gpu::Usage::Storage | gpu::Usage::CopySrc);
    gpu::Buffer Br = gpu::create_buffer(g_dev, nullptr, vb, gpu::Usage::Storage);
    gpu::Buffer Bz = gpu::create_buffer(g_dev, nullptr, vb, gpu::Usage::Storage);
    gpu::Buffer Bp = gpu::create_buffer(g_dev, nullptr, vb, gpu::Usage::Storage);
    gpu::Buffer Ba = gpu::create_buffer(g_dev, nullptr, vb, gpu::Usage::Storage);
    gpu::Buffer Bs = gpu::create_buffer(g_dev, nullptr, uint64_t(ng) * 8, gpu::Usage::Storage);
    gpu::Buffer Bk = gpu::create_buffer(g_dev, nullptr, 32, gpu::Usage::Storage | gpu::Usage::CopySrc);
    gpu::Buffer Bu[3];
    for (uint32_t m = 0; m < 3; ++m) {
        const FieldParams fp{uint32_t(nf), ng, m, 0};
        Bu[m] = gpu::create_buffer(g_dev, &fp, sizeof fp, gpu::Usage::Uniform);
    }
    using gpu::Bind;
    const auto SR = Bind::StorageRead, SW = Bind::StorageReadWrite;
    gpu::BindEntry l_mv[] = {{50, SR, Bn.size}, {51, SR, Bc.size}, {52, SR, Bd.size}, {56, SR, vb}, {57, SW, vb}, {58, SW, Bs.size}, {63, Bind::Uniform, sizeof(FieldParams)}};
    gpu::BindEntry l_st[] = {{52, SR, Bd.size}, {53, SW, vb}, {54, SW, vb}, {55, SW, vb}, {56, SR, vb}, {57, SR, vb}, {58, SW, Bs.size}, {59, SR, 32}, {63, Bind::Uniform, sizeof(FieldParams)}};
    gpu::BindEntry l_dr[] = {{55, SR, vb}, {56, SW, vb}, {59, SR, 32}, {63, Bind::Uniform, sizeof(FieldParams)}};
    gpu::BindEntry l_sm[] = {{58, SR, Bs.size}, {59, SW, 32}, {63, Bind::Uniform, sizeof(FieldParams)}};
    gpu::ComputePipeline k_mv = gpu::create_compute_pipeline(g_dev, gpu::embedded_shader("field_spmv"), l_mv, 7);
    gpu::ComputePipeline k_st = gpu::create_compute_pipeline(g_dev, gpu::embedded_shader("field_step"), l_st, 9);
    gpu::ComputePipeline k_dr = gpu::create_compute_pipeline(g_dev, gpu::embedded_shader("field_dir"), l_dr, 4);
    gpu::ComputePipeline k_sm = gpu::create_compute_pipeline(g_dev, gpu::embedded_shader("field_sum"), l_sm, 3);
    gpu::BindGroup g_mv{}, g_st{}, g_dr{}, g_sm[3]{};
    const bool built = k_mv.handle && k_st.handle && k_dr.handle && k_sm.handle;
    if (built) {
        gpu::BindBufferEntry e_mv[] = {{50, &Bn, Bn.size}, {51, &Bc, Bc.size}, {52, &Bd, Bd.size}, {56, &Bp, vb}, {57, &Ba, vb}, {58, &Bs, Bs.size}, {63, &Bu[0], sizeof(FieldParams)}};
        gpu::BindBufferEntry e_st[] = {{52, &Bd, Bd.size}, {53, &Bx, vb}, {54, &Br, vb}, {55, &Bz, vb}, {56, &Bp, vb}, {57, &Ba, vb}, {58, &Bs, Bs.size}, {59, &Bk, 32}, {63, &Bu[0], sizeof(FieldParams)}};
        gpu::BindBufferEntry e_dr[] = {{55, &Bz, vb}, {56, &Bp, vb}, {59, &Bk, 32}, {63, &Bu[0], sizeof(FieldParams)}};
        g_mv = gpu::create_bind_group(g_dev, k_mv, e_mv, 7);
        g_st = gpu::create_bind_group(g_dev, k_st, e_st, 9);
        g_dr = gpu::create_bind_group(g_dev, k_dr, e_dr, 4);
        for (int m = 0; m < 3; ++m) {
            gpu::BindBufferEntry e_sm[] = {{58, &Bs, Bs.size}, {59, &Bk, 32}, {63, &Bu[m], sizeof(FieldParams)}};
            g_sm[m] = gpu::create_bind_group(g_dev, k_sm, e_sm, 3);
        }
    }
    auto run = [&](gpu::ComputePipeline& k, gpu::BindGroup& g, uint32_t groups) {
        gpu::ComputeBatch cb = gpu::begin_compute(g_dev);
        gpu::dispatch_1d(cb, k, g, groups);
        gpu::end_compute_pass(cb);
        gpu::submit(cb);
        gpu::flush(g_dev);
    };
    const double inner = env_d("CHISEL_FIELD_INNER", 1e-5);
    const int max_inner = int(env_d("CHISEL_FIELD_MAX_STEPS", 4000)), check = 16;
    x.assign(size_t(nf), cplx(0, 0));
    const double bn = norm2(b);
    double rel = bn > 0 ? 1.0 : 0.0;
    int rounds = 0;
    bool ok = built;
    if (!built) std::printf("   [field] GPU: a field kernel didn't compile\n");
    std::vector<cplx> r = b, Axv;
    std::vector<float> rf(2 * size_t(nf)), df(2 * size_t(nf));
    const std::vector<float> zero(2 * size_t(nf), 0.0f);
    while (ok && rel > tol && rounds < 6) {
        ++rounds;
        // A d = r / |r| from d = 0, in floats
        const double rn = norm2(r);
        for (int f = 0; f < nf; ++f) { rf[2 * size_t(f)] = float(r[size_t(f)].real() / rn); rf[2 * size_t(f) + 1] = float(r[size_t(f)].imag() / rn); }
        gpu::write_buffer(g_dev, Br, 0, rf.data(), vb);
        gpu::write_buffer(g_dev, Bx, 0, zero.data(), vb);
        gpu::write_buffer(g_dev, Bp, 0, zero.data(), vb);
        const float sc0[8] = {0, 0, 0, 0, 0, 0, 0, 0};
        gpu::write_buffer(g_dev, Bk, 0, sc0, 32);
        run(k_st, g_st, ng);            // al = 0: z = r / diag, r.z
        run(k_sm, g_sm[2], 1);
        run(k_dr, g_dr, ng);            // be = 0: p = z
        int k = 0;
        for (; k < max_inner; ++k) {
            run(k_mv, g_mv, ng);
            run(k_sm, g_sm[0], 1);
            run(k_st, g_st, ng);
            run(k_sm, g_sm[1], 1);
            if ((k + 1) % check == 0) {
                float sc[8];
                gpu::read_buffer(g_dev, Bk, 0, 32, sc);
                if (!(sc[3] >= 0.0f)) { ok = false; break; }                    // NaN: give up
                if (std::sqrt(double(sc[3])) < inner) { ++k; break; }
            }
            run(k_dr, g_dr, ng);
        }
        its += k;
        if (!ok) break;
        gpu::read_buffer(g_dev, Bx, 0, vb, df.data());
        for (int f = 0; f < nf; ++f) x[size_t(f)] += rn * cplx(df[2 * size_t(f)], df[2 * size_t(f) + 1]);
        Ax(x, Axv);
        for (int f = 0; f < nf; ++f) r[size_t(f)] = b[size_t(f)] - Axv[size_t(f)];
        const double rel2 = norm2(r) / bn;
        if (rel2 > 0.5 * rel) { rel = rel2; break; }                             // floats ran out: stop refining
        rel = rel2;
    }
    gpu::release_bind_group(g_mv); gpu::release_bind_group(g_st); gpu::release_bind_group(g_dr);
    for (auto& g : g_sm) gpu::release_bind_group(g);
    for (gpu::ComputePipeline* k : {&k_mv, &k_st, &k_dr, &k_sm}) if (k->handle) gpu::release_compute_pipeline(*k);
    for (gpu::Buffer* B : {&Bn, &Bc, &Bd, &Bx, &Br, &Bz, &Bp, &Ba, &Bs, &Bk, &Bu[0], &Bu[1], &Bu[2]}) if (B->size) gpu::release_buffer(*B);
    std::printf("   [field] GPU: %d steps in %d rounds, residual %.1e, %.2f s\n", its, rounds, rel,
                std::chrono::duration<double>(Clock::now() - t0).count());
    // the layout only needs ~1e-5 (see above); past 1e-6 it's the CPU's job
    return ok && rel < std::max(tol, 1e-6);
}

// ---- fill relax ---------------------------------------------------------------------------------------
// fill()'s relax rounds (patch_layout.cpp) on the GPU, in floats: fill_relax.wgsl/.comp, three dispatches a round
// (quads' centres and areas, the free points' walk, the mirror twins), points ping-ponged between two buffers.
// The sculpt and the point graph go up once, the points come back once at the end. A few rounds per submit:
// each is a few ms, and GL would otherwise queue all 900 dispatches as one job (xe's 5 s limit, see dispatch()).
namespace {
struct RelaxParams {
    uint32_t nx, nq, mode, flags;
    uint32_t off_fn, off_fadj, off_tw, off_ftw;
    uint32_t off_nb, off_vqo, off_vq, off_q;
    uint32_t off_flag, off_twin, pad0, pad1;
    float    area_w, stepw, pad2, pad3;
};
static_assert(sizeof(RelaxParams) == 80, "std140 block");
}

bool relax(const patch_layout::RelaxProblem& R, std::vector<double>& X, std::vector<int>& pf, std::vector<double>& pb) {
    using Clock = std::chrono::steady_clock;
    const size_t nx = pf.size(), nq = R.quads.size() / 4, nv = R.V.size() / 3, nf = R.F.size() / 3;
    if (!g_on || nx == 0 || nq == 0 || R.rounds <= 0 || X.size() != 3 * nx || pb.size() != 3 * nx ||
        R.nb_off.size() != nx + 1 || R.vq_off.size() != nx + 1 || R.free_.size() != nx ||
        R.fn.size() != 3 * nf || R.fadj.size() != 3 * nf || (!R.twin.empty() && R.twin.size() != nx)) return false;
    const auto t0 = Clock::now();
    auto u32 = [](int v) { return v < 0 ? NONE : uint32_t(v); };
    RelaxParams rp{};
    rp.nx = uint32_t(nx); rp.nq = uint32_t(nq);
    rp.area_w = float(R.area_w); rp.stepw = float(R.step);
    // the sculpt: floats (corners, face normals), ints (triangles, across, corner twin, face twin)
    std::vector<float> sf(R.V);
    rp.off_fn = uint32_t(sf.size());
    sf.insert(sf.end(), R.fn.begin(), R.fn.end());
    std::vector<uint32_t> si;
    si.reserve(6 * nf + nv + nf);
    for (int v : R.F) si.push_back(u32(v));
    rp.off_fadj = uint32_t(si.size());
    for (int v : R.fadj) si.push_back(u32(v));
    const bool mir = R.tw.size() == nv && R.ftw.size() == nf;
    rp.off_tw = uint32_t(si.size());
    if (mir) for (int v : R.tw) si.push_back(u32(v));
    rp.off_ftw = uint32_t(si.size());
    if (mir) for (int v : R.ftw) si.push_back(u32(v));
    si.push_back(0);                                   // never an empty buffer
    rp.flags = mir ? 1u : 0u;
    // the points' graph
    std::vector<uint32_t> G;
    G.reserve(2 * (nx + 1) + R.nb.size() + R.vq.size() + R.quads.size() + 2 * nx);
    for (int v : R.nb_off) G.push_back(uint32_t(v));
    rp.off_nb = uint32_t(G.size());
    for (int v : R.nb) G.push_back(uint32_t(v));
    rp.off_vqo = uint32_t(G.size());
    for (int v : R.vq_off) G.push_back(uint32_t(v));
    rp.off_vq = uint32_t(G.size());
    for (int v : R.vq) G.push_back(uint32_t(v));
    rp.off_q = uint32_t(G.size());
    for (int v : R.quads) G.push_back(uint32_t(v));
    rp.off_flag = uint32_t(G.size());
    for (unsigned char c : R.free_) G.push_back(c ? 1u : 0u);
    rp.off_twin = uint32_t(G.size());
    const bool twins = !R.twin.empty();
    if (twins) for (int v : R.twin) G.push_back(u32(v));
    // the points: (x, y, z, face) and (w0, w1, w2, 0), floats as bits
    std::vector<uint32_t> pts(8 * nx);
    for (size_t i = 0; i < nx; ++i) {
        if (pf[i] < 0 || size_t(pf[i]) >= nf) return false;
        const float x[3] = {float(X[3 * i]), float(X[3 * i + 1]), float(X[3 * i + 2])};
        const float b[3] = {float(pb[3 * i]), float(pb[3 * i + 1]), float(pb[3 * i + 2])};
        std::memcpy(&pts[8 * i], x, 12); pts[8 * i + 3] = uint32_t(pf[i]);
        std::memcpy(&pts[8 * i + 4], b, 12); pts[8 * i + 7] = 0;
    }
    const uint64_t cap = gpu::device_limits().max_storage_binding_size;
    const uint64_t pbytes = uint64_t(pts.size()) * 4, qbytes = uint64_t(nq) * 16;
    if (uint64_t(sf.size()) * 4 > cap || uint64_t(si.size()) * 4 > cap || uint64_t(G.size()) * 4 > cap || pbytes > cap) {
        std::printf("   [relax] GPU: past the %llu MB a buffer: the CPU relaxes\n", (unsigned long long)(cap >> 20));
        return false;
    }
    gpu::Buffer Bsf = gpu::create_buffer(g_dev, sf.data(), uint64_t(sf.size()) * 4, gpu::Usage::Storage);
    gpu::Buffer Bsi = gpu::create_buffer(g_dev, si.data(), uint64_t(si.size()) * 4, gpu::Usage::Storage);
    gpu::Buffer Bg = gpu::create_buffer(g_dev, G.data(), uint64_t(G.size()) * 4, gpu::Usage::Storage);
    gpu::Buffer Bp[2] = {gpu::create_buffer(g_dev, pts.data(), pbytes, gpu::Usage::Storage | gpu::Usage::CopySrc),
                         gpu::create_buffer(g_dev, pts.data(), pbytes, gpu::Usage::Storage | gpu::Usage::CopySrc)};
    gpu::Buffer Bq = gpu::create_buffer(g_dev, nullptr, qbytes, gpu::Usage::Storage);
    gpu::Buffer Bu[3];
    for (uint32_t m = 0; m < 3; ++m) {
        RelaxParams pm = rp; pm.mode = m;
        Bu[m] = gpu::create_buffer(g_dev, &pm, sizeof pm, gpu::Usage::Uniform);
    }
    using gpu::Bind;
    const auto SR = Bind::StorageRead, SW = Bind::StorageReadWrite;
    gpu::BindEntry lay[] = {{40, SR, Bsf.size}, {41, SR, Bsi.size}, {42, SR, Bg.size}, {43, SR, pbytes}, {44, SW, pbytes},
                            {45, SW, qbytes}, {63, Bind::Uniform, sizeof(RelaxParams)}};
    gpu::ComputePipeline k = gpu::create_compute_pipeline(g_dev, gpu::embedded_shader("fill_relax"), lay, 7);
    gpu::BindGroup bg[3][2]{};                         // [mode][0: points 0 -> 1, 1: points 1 -> 0]
    if (k.handle)
        for (int m = 0; m < 3; ++m)
            for (int dir = 0; dir < 2; ++dir) {
                gpu::BindBufferEntry e[] = {{40, &Bsf, Bsf.size}, {41, &Bsi, Bsi.size}, {42, &Bg, Bg.size}, {43, &Bp[dir], pbytes},
                                            {44, &Bp[1 - dir], pbytes}, {45, &Bq, qbytes}, {63, &Bu[m], sizeof(RelaxParams)}};
                bg[m][dir] = gpu::create_bind_group(g_dev, k, e, 7);
            }
    bool ok = k.handle != 0;
    if (!ok) std::printf("   [relax] GPU: fill_relax didn't compile\n");
    const auto t_up = Clock::now();
    int cur = 0, ran = 0;                              // the buffer holding the points now; rounds done
    const int per = std::max(1, int(env_d("CHISEL_RELAX_BATCH", 8)));
    const uint32_t gq = (uint32_t(nq) + 63u) / 64u, gx = (uint32_t(nx) + 63u) / 64u;
    // R.more: past R.rounds, looked at every `chunk` rounds: settled = 19 of 20 points moved less than kSettled
    // quads in the last one (the slow drift goes on for 100 000s of rounds, the shapes stop gaining at about that).
    // The clock is only there for slow cards.
    const double kSettled = env_d("CHISEL_RELAX_SETTLED", 1.0), kMaxSecs = env_d("CHISEL_RELAX_SECS", 6.0);
    const int chunk = 1000;
    int end = R.rounds;
    double moved = -1;
    std::vector<uint32_t> last;
    std::vector<float> dist;
    for (int it = 0; ok; ) {
        if (it >= end) {
            const int left = R.rounds + R.more - it;
            if (left <= 0) break;
            std::vector<uint32_t> now(pts.size());
            gpu::read_buffer(g_dev, Bp[cur], 0, pbytes, now.data());
            auto at = [](const std::vector<uint32_t>& p, size_t i, float* x) { std::memcpy(x, &p[8 * i], 12); };
            auto gap = [&](const float* a, const float* b) { return std::sqrt((a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1]) + (a[2] - b[2]) * (a[2] - b[2])); };
            if (!last.empty()) {
                double edge = 0;
                for (size_t q = 0; q < nq; ++q) { float a[3], b[3]; at(now, size_t(R.quads[4 * q]), a); at(now, size_t(R.quads[4 * q + 1]), b); edge += gap(a, b); }
                edge /= double(nq);
                dist.clear();
                for (size_t i = 0; i < nx; ++i) if (R.free_[i]) { float a[3], b[3]; at(now, i, a); at(last, i, b); dist.push_back(gap(a, b)); }
                if (dist.empty()) break;
                std::nth_element(dist.begin(), dist.begin() + long(dist.size() * 19 / 20), dist.end());
                moved = edge > 0 ? dist[dist.size() * 19 / 20] / edge : 0;
                if (std::getenv("CHISEL_RELAX_TRACE")) {
                    std::vector<float> d2 = dist; std::nth_element(d2.begin(), d2.begin() + long(d2.size() / 2), d2.end());
                    std::printf("   [relax] %d rounds: moved median %.4f, p95 %.4f, max %.3f of an edge\n", it, d2[d2.size() / 2] / edge, moved,
                                *std::max_element(dist.begin(), dist.end()) / edge);
                }
                if (!(moved >= kSettled)) break;
            }
            if (std::chrono::duration<double>(Clock::now() - t_up).count() > kMaxSecs) break;
            last.swap(now);
            end = it + std::min(chunk, left);
        }
        gpu::ComputeBatch cb = gpu::begin_compute(g_dev);
        for (int r = 0; r < per && it < end; ++r, ++it, ++ran) {
            gpu::dispatch_1d(cb, k, bg[0][cur], gq);
            gpu::dispatch_1d(cb, k, bg[1][cur], gx); cur = 1 - cur;
            if (twins) { gpu::dispatch_1d(cb, k, bg[2][cur], gx); cur = 1 - cur; }
        }
        gpu::end_compute_pass(cb);
        gpu::submit(cb);
        gpu::flush(g_dev);
    }
    if (ok) gpu::read_buffer(g_dev, Bp[cur], 0, pbytes, pts.data());
    const auto t_run = Clock::now();
    for (auto& row : bg) for (auto& g : row) gpu::release_bind_group(g);
    if (k.handle) gpu::release_compute_pipeline(k);
    for (gpu::Buffer* B : {&Bsf, &Bsi, &Bg, &Bp[0], &Bp[1], &Bq, &Bu[0], &Bu[1], &Bu[2]}) if (B->size) gpu::release_buffer(*B);
    if (!ok) return false;
    // back to doubles; any point off a face or not finite = something went wrong: the CPU relaxes from the start
    std::vector<double> Xo(3 * nx), bo(3 * nx);
    std::vector<int> fo(nx);
    for (size_t i = 0; i < nx; ++i) {
        float x[3], b[3];
        std::memcpy(x, &pts[8 * i], 12); std::memcpy(b, &pts[8 * i + 4], 12);
        const uint32_t f = pts[8 * i + 3];
        if (f >= nf) { std::printf("   [relax] GPU: point %zu came back off the sculpt\n", i); return false; }
        for (int c = 0; c < 3; ++c) {
            if (!std::isfinite(x[c]) || !std::isfinite(b[c])) { std::printf("   [relax] GPU: point %zu came back not a number\n", i); return false; }
            Xo[3 * i + size_t(c)] = x[c]; bo[3 * i + size_t(c)] = b[c];
        }
        fo[i] = int(f);
    }
    X.swap(Xo); pb.swap(bo); pf.swap(fo);
    std::printf("   [relax] GPU: %d rounds, %zu points, %zu quads%s%s: upload %.2f s, rounds %.2f s\n", ran, nx, nq,
                twins ? ", twins" : "", !R.more ? "" : moved >= 0 && moved < kSettled ? ", settled" : ", stopped at the limit", std::chrono::duration<double>(t_up - t0).count(), std::chrono::duration<double>(t_run - t_up).count());
    return true;
}

} // namespace layout_gpu
