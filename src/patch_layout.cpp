// Quad flow patch layout — C++ port of flowshading/layout.py (post-graph stages) and
// chords.py. Function names follow the prototype so the two can be read side by side;
// numbers are checked against it on the smiley (flowshading/m3-highs/stages.py).
// Doubles throughout: the prototype is float64 and the solver sees the same costs.
#include "patch_layout.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <functional>
#include <limits>
#include <map>
#include <numeric>
#include <queue>
#include <set>
#include <sstream>
#include <tuple>
#include <unordered_map>
#include <unordered_set>
#include <utility>

#include <condition_variable>
#include <mutex>
#ifndef __EMSCRIPTEN__
#include <thread>
#endif

#ifdef CHISEL_HAS_HIGHS
#include "Highs.h"
#endif

namespace patch_layout {
namespace {

constexpr double kPi  = 3.14159265358979323846;
constexpr double kInf = std::numeric_limits<double>::infinity();

// ---- small maths --------------------------------------------------------------------
struct V3 {
    double x = 0, y = 0, z = 0;
    double& operator[](int i) { return i == 0 ? x : (i == 1 ? y : z); }
    double operator[](int i) const { return i == 0 ? x : (i == 1 ? y : z); }
};
inline V3 operator+(V3 a, V3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
inline V3 operator-(V3 a, V3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline V3 operator*(V3 a, double s) { return {a.x * s, a.y * s, a.z * s}; }
inline V3 operator*(double s, V3 a) { return {a.x * s, a.y * s, a.z * s}; }
inline double dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline V3 cross(V3 a, V3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
inline double norm(V3 a) { return std::sqrt(dot(a, a)); }
inline V3 mirror(V3 a) { return {-a.x, a.y, a.z}; }

inline uint64_t ekey(int u, int v) {
    if (u > v) std::swap(u, v);
    return (uint64_t(uint32_t(u)) << 32) | uint32_t(v);
}
inline uint64_t dkey(int u, int v) { return (uint64_t(uint32_t(u)) << 32) | uint32_t(v); }

double median(std::vector<double> v) {
    if (v.empty()) return 0.0;
    size_t n = v.size(), m = n / 2;
    std::nth_element(v.begin(), v.begin() + m, v.end());
    double hi = v[m];
    if (n % 2) return hi;
    double lo = *std::max_element(v.begin(), v.begin() + m);
    return 0.5 * (lo + hi);
}

// np.interp on one coordinate track (xp ascending).
V3 interp(double t, const std::vector<double>& d, const std::vector<V3>& P) {
    if (t <= d.front()) return P.front();
    if (t >= d.back()) return P.back();
    size_t k = size_t(std::upper_bound(d.begin(), d.end(), t) - d.begin()) - 1;
    double dx = d[k + 1] - d[k];
    if (dx <= 0) return P[k];
    return P[k] + (P[k + 1] - P[k]) * ((t - d[k]) / dx);
}
std::vector<double> cumlen(const std::vector<V3>& P) {
    std::vector<double> d(P.size(), 0.0);
    for (size_t i = 1; i < P.size(); ++i) d[i] = d[i - 1] + norm(P[i] - P[i - 1]);
    return d;
}

// ---- threads (serial on the web: no pthreads there) -----------------------------------
template <class Fn> void par_for(int n, Fn fn) {
#ifdef __EMSCRIPTEN__
    fn(0, n);
#else
    unsigned nt = std::min(std::max(1u, std::thread::hardware_concurrency()), 16u);
    if (n < 2048 || nt <= 1) { fn(0, n); return; }
    std::vector<std::thread> pool;
    int chunk = (n + int(nt) - 1) / int(nt);
    for (unsigned t = 0; t < nt; ++t) {
        int a = int(t) * chunk, b = std::min(n, a + chunk);
        if (a >= b) break;
        pool.emplace_back([=, &fn]() { fn(a, b); });
    }
    for (auto& th : pool) th.join();
#endif
}

// ---- nearest point (scipy cKDTree stand-in) -------------------------------------------
struct KdTree {
    const V3* P = nullptr;
    std::vector<int> id;
    struct Nd { int lo, hi, axis, l, r; double split; };
    std::vector<Nd> nd;
    void build(const V3* pts, int n) {
        P = pts; id.resize(size_t(n)); std::iota(id.begin(), id.end(), 0);
        nd.clear(); nd.reserve(size_t(n / 4 + 4));
        if (n) mk(0, n);
    }
    int mk(int lo, int hi) {
        int me = int(nd.size());
        nd.push_back({lo, hi, -1, -1, -1, 0.0});
        if (hi - lo <= 8) return me;
        V3 mn{kInf, kInf, kInf}, mx{-kInf, -kInf, -kInf};
        for (int i = lo; i < hi; ++i)
            for (int a = 0; a < 3; ++a) { double v = P[id[size_t(i)]][a]; mn[a] = std::min(mn[a], v); mx[a] = std::max(mx[a], v); }
        int ax = 0;
        for (int a = 1; a < 3; ++a) if (mx[a] - mn[a] > mx[ax] - mn[ax]) ax = a;
        int mid = (lo + hi) / 2;
        std::nth_element(id.begin() + lo, id.begin() + mid, id.begin() + hi,
                         [&](int a, int b) { return P[a][ax] < P[b][ax]; });
        double split = P[id[size_t(mid)]][ax];
        int l = mk(lo, mid), r = mk(mid, hi);
        nd[size_t(me)].axis = ax; nd[size_t(me)].l = l; nd[size_t(me)].r = r; nd[size_t(me)].split = split;
        return me;
    }
    void q(int k, const V3& x, int& best, double& bd) const {
        const Nd& n = nd[size_t(k)];
        if (n.axis < 0) {
            for (int i = n.lo; i < n.hi; ++i) {
                int p = id[size_t(i)]; V3 d = P[p] - x; double dd = dot(d, d);
                if (dd < bd || (dd == bd && p < best)) { bd = dd; best = p; }
            }
            return;
        }
        double diff = x[n.axis] - n.split;
        int first = diff < 0 ? n.l : n.r, second = diff < 0 ? n.r : n.l;
        q(first, x, best, bd);
        if (diff * diff <= bd) q(second, x, best, bd);
    }
    int nearest(const V3& x, double* dist = nullptr) const {
        int best = -1; double bd = kInf;
        if (!nd.empty()) q(0, x, best, bd);
        if (dist) *dist = std::sqrt(bd);
        return best;
    }
};

// ---- the solver ---------------------------------------------------------------------
// Rows are given sparse; duplicate columns are summed and zeros dropped, like the
// prototype's dense rows going through csr_matrix.
struct Milp {
    mutable bool out_of_time = false;   // the last solve stopped at its time limit with no answer at all
    std::vector<double> c, lb, ub;
    std::vector<char>   integ;
    std::vector<double> rlo, rhi, val;
    std::vector<int>    start{0}, idx;
    int var(double cost, double l, double u, bool integer) {
        c.push_back(cost); lb.push_back(l); ub.push_back(u); integ.push_back(integer ? 1 : 0);
        return int(c.size()) - 1;
    }
    void row(std::vector<std::pair<int, double>> co, double lo, double hi) {
        std::sort(co.begin(), co.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
        for (size_t i = 0; i < co.size();) {
            size_t j = i; double s = 0;
            while (j < co.size() && co[j].first == co[i].first) s += co[j++].second;
            if (s != 0.0) { idx.push_back(co[i].first); val.push_back(s); }
            i = j;
        }
        start.push_back(int(idx.size())); rlo.push_back(lo); rhi.push_back(hi);
    }
    int nrows() const { return int(rlo.size()); }
    // true when a feasible answer came back (optimal or best found within the limit)
    // hint: (column, value) pairs of a known answer (the last size-fit round's counts); the solver
    // completes it and starts from there
    // Big count problems: several solver copies with different random seeds race, handing each other their
    // answers. On the chameleon (684 patches) whether one copy found ANY answer in 60 s was a coin toss per seed
    // (3 of 6 found none, 2026-12-02), and one that did then spent the rest of its minute proving that answer
    // without changing it. Copy 0 runs alone first: a solve done within kRaceAfter is exactly as before.
    static constexpr double kRaceAfter = 5.0;
    bool solve(std::vector<double>& x, double gap, double time_limit,
               const std::vector<std::pair<int, double>>* hint = nullptr) const {
#ifdef CHISEL_HAS_HIGHS
        HighsLp lp;
        int n = int(c.size()), m = nrows();
        lp.num_col_ = n; lp.num_row_ = m; lp.sense_ = ObjSense::kMinimize;
        lp.col_cost_ = c; lp.col_lower_ = lb; lp.col_upper_ = ub;
        lp.integrality_.resize(size_t(n));
        for (int i = 0; i < n; ++i) lp.integrality_[size_t(i)] = integ[size_t(i)] ? HighsVarType::kInteger : HighsVarType::kContinuous;
        lp.row_lower_ = rlo; lp.row_upper_ = rhi;
        lp.a_matrix_.format_ = MatrixFormat::kRowwise;
        lp.a_matrix_.num_col_ = n; lp.a_matrix_.num_row_ = m;
        lp.a_matrix_.start_.assign(start.begin(), start.end());   // NOT push_back: it starts as {0}
        lp.a_matrix_.index_.assign(idx.begin(), idx.end());
        lp.a_matrix_.value_ = val;
        using Clock = std::chrono::steady_clock;
        auto since = [](Clock::time_point t) { return std::chrono::duration<double>(Clock::now() - t).count(); };
        struct Race {
            std::mutex mx; std::condition_variable cv;
            std::vector<double> best_x; double best_obj = 1e300; int best_copy = -1; unsigned ver = 0;
            Clock::time_point t0 = Clock::now(), t_best = Clock::now();
            double t_first = -1;    // when the race found its first answer (a start handed in doesn't count)
            std::atomic<bool> stop{false};
            int done = 0; bool proven = false, infeasible = false;
            bool own = false;   // an answer the race found, better than the start it was handed
        } R;
        // A warm solve's start (last round's counts, made for another cell size) is completed here once: the
        // arcs pinned, the rest is then a formality. Its score is the bar: only a better answer starts the
        // "no better answer for a while" clock, else the race stopped on the start itself and the size-fit
        // round changed nothing (chameleon, 2026-12-02).
        std::vector<double> start_x;
        if (hint && !hint->empty()) {
            HighsLp l0 = lp;
            for (const auto& e : *hint) { l0.col_lower_[size_t(e.first)] = e.second; l0.col_upper_[size_t(e.first)] = e.second; }
            Highs h0;
            h0.setOptionValue("output_flag", false); h0.setOptionValue("threads", 1); h0.setOptionValue("time_limit", 10.0);
            if (h0.passModel(l0) != HighsStatus::kError) {
                h0.run();
                if (h0.getInfo().primal_solution_status == kSolutionStatusFeasible) {
                    start_x = h0.getSolution().col_value; R.best_x = start_x; R.best_obj = h0.getInfo().objective_function_value;
                }
            }
        }
        struct Copy {
            int seed = 0; Race* R = nullptr; unsigned seen = 0; double my_best = 1e300;
            bool ok = false; std::vector<double> x; double obj = 1e300, dual = -1e300;
            HighsModelStatus st = HighsModelStatus::kNotset;
        };
        auto run_copy = [&](Copy& C) {
            Highs hs;
            hs.setOptionValue("output_flag", false);
            hs.setOptionValue("threads", 1);
            hs.setOptionValue("time_limit", std::max(1.0, time_limit - since(R.t0)));
            hs.setOptionValue("mip_rel_gap", gap);
            if (C.seed) hs.setOptionValue("random_seed", C.seed);
            if (hs.passModel(lp) != HighsStatus::kError) {
                hs.setCallback([](int type, const std::string&, const HighsCallbackOutput* out, HighsCallbackInput* in, void* ud) {
                    Copy& c_ = *static_cast<Copy*>(ud); Race& r = *c_.R;
                    if (type == kCallbackMipInterrupt) { if (r.stop.load()) in->user_interrupt = true; return; }
                    std::lock_guard<std::mutex> lk(r.mx);
                    if (type == kCallbackMipImprovingSolution) {
                        c_.my_best = std::min(c_.my_best, out->objective_function_value);
                        if (out->objective_function_value < r.best_obj - 1e-9 * std::max(1.0, std::fabs(r.best_obj)) && !out->mip_solution.empty()) {
                            r.best_obj = out->objective_function_value; r.best_x = out->mip_solution; r.best_copy = c_.seed;
                            c_.seen = ++r.ver; r.t_best = Clock::now(); r.own = true;
                            if (r.t_first < 0) r.t_first = std::chrono::duration<double>(r.t_best - r.t0).count();
                        }
                    } else if (type == kCallbackMipUserSolution) {          // another copy did better: take its answer
                        if (r.ver != c_.seen && r.best_obj < c_.my_best && !r.best_x.empty()) {
                            in->user_solution = r.best_x; in->user_has_solution = true; c_.my_best = r.best_obj;
                        }
                        c_.seen = r.ver;
                    }
                }, &C);
                hs.startCallback(kCallbackMipInterrupt); hs.startCallback(kCallbackMipImprovingSolution); hs.startCallback(kCallbackMipUserSolution);
                if (!start_x.empty()) { HighsSolution sol; sol.col_value = start_x; sol.value_valid = true; hs.setSolution(sol); }
                hs.run();
                C.st = hs.getModelStatus();
                C.ok = hs.getInfo().primal_solution_status == kSolutionStatusFeasible;
                if (C.ok) { C.x = hs.getSolution().col_value; C.obj = hs.getInfo().objective_function_value; C.dual = hs.getInfo().mip_dual_bound; }
            }
            std::lock_guard<std::mutex> lk(R.mx);
            ++R.done;
            if (C.st == HighsModelStatus::kOptimal) R.proven = true;     // within the gap: nobody needs to search on
            if (C.st == HighsModelStatus::kInfeasible) R.infeasible = true;
            R.cv.notify_all();
        };
        int P = 1;
        std::vector<Copy> copies(8);
        for (int k = 0; k < 8; ++k) { copies[size_t(k)].seed = k; copies[size_t(k)].R = &R; }
#ifndef __EMSCRIPTEN__
        const int hw = int(std::max(1u, std::thread::hardware_concurrency()));
        const int maxP = std::max(1, std::min(8, hw / 3));
        std::vector<std::thread> th;
        th.emplace_back(run_copy, std::ref(copies[0]));
        {
            std::unique_lock<std::mutex> lk(R.mx);
            R.cv.wait_for(lk, std::chrono::duration<double>(kRaceAfter), [&] { return R.done > 0; });
            if (R.done == 0 && maxP > 1)
                for (P = 1; P < maxP; ++P) th.emplace_back(run_copy, std::ref(copies[size_t(P)]));
            // stop everyone once one copy is within the gap, the problem has no answer, or the best answer
            // has stood for a while (half the time it took to find, at least 8 s)
            while (R.done < P) {
                R.cv.wait_for(lk, std::chrono::milliseconds(200));
                const double stall = std::max(8.0, 0.5 * std::chrono::duration<double>(R.t_best - R.t0).count());
                if (R.proven || R.infeasible || (R.own && P > 1 && since(R.t_best) > stall)) R.stop = true;
            }
        }
        for (auto& t : th) t.join();
#else
        run_copy(copies[0]);
#endif
        int w = -1; double dual = -1e300;
        for (int k = 0; k < P; ++k) {
            const Copy& C = copies[size_t(k)];
            if (C.ok) dual = std::max(dual, C.dual);
            if (C.ok && (w < 0 || C.obj < copies[size_t(w)].obj - 1e-9 * std::max(1.0, std::fabs(C.obj)))) w = k;
        }
        bool any_time = false;
        for (int k = 0; k < P; ++k) any_time |= copies[size_t(k)].st == HighsModelStatus::kTimeLimit || copies[size_t(k)].st == HighsModelStatus::kInterrupt;
        out_of_time = w < 0 && any_time && !R.infeasible;
        if (out_of_time) std::printf("   [counts] solver hit its %.0f s limit without any answer%s\n", time_limit, P > 1 ? " (any copy)" : "");
        if (w < 0) return false;
        const Copy& W = copies[size_t(w)];
        const double gap_now = W.obj != 0 ? std::max(0.0, (W.obj - dual) / std::fabs(W.obj)) : 0.0;
        char first[32];
        if (!start_x.empty()) std::snprintf(first, sizeof first, "handed in");
        else if (R.t_first >= 0) std::snprintf(first, sizeof first, "%.1f s", R.t_first);
        else std::snprintf(first, sizeof first, "none");
        if (P > 1)
            std::printf("   [counts] %d solver copies raced: best answer from copy %d, stopped at %.1f s (gap %.2g%%; first answer %s)\n",
                        P, R.best_copy >= 0 ? R.best_copy : w, since(R.t0), 100.0 * gap_now, first);
        else if (W.st == HighsModelStatus::kTimeLimit)
            std::printf("   [counts] solver hit its %.0f s limit: best answer found so far kept (gap %.2g%%)\n",
                        time_limit, 100.0 * gap_now);
        x = W.x;
        return true;
#else
        (void)x; (void)gap; (void)time_limit; (void)hint;
        return false;
#endif
    }
};

// dynamic share-out for uneven jobs (one patch each); serial on the web
template <class Fn> void par_each(int n, Fn fn) {
#ifdef __EMSCRIPTEN__
    for (int i = 0; i < n; ++i) fn(i);
#else
    unsigned nt = std::min(std::max(1u, std::thread::hardware_concurrency()), 16u);
    std::atomic<int> next{0};
    auto work = [&]() { for (int i; (i = next++) < n;) fn(i); };
    if (nt <= 1 || n < 2) { work(); return; }
    std::vector<std::thread> pool;
    for (unsigned t = 0; t < nt; ++t) pool.emplace_back(work);
    for (auto& th : pool) th.join();
#endif
}

// A point held on the sculpt itself: a triangle and barycentric weights, not a free 3D position.
struct SP { int f = -1; double b[3] = {0, 0, 0}; };

// ---- the sculpt ---------------------------------------------------------------------
struct Surf {
    std::vector<V3> V, N;
    std::vector<std::array<int, 3>> F;
    std::unordered_map<uint64_t, std::array<int, 2>> ed;    // faces per edge, ascending
    std::vector<int> vf_start, vf;                            // vertex -> faces, ascending
    std::vector<int> tw;                                      // mirror twin per vertex (empty: not mirrored)
    std::unordered_map<uint64_t, int> face_of;               // sorted corner triple -> face
    std::vector<double> farea;
    std::vector<V3> fn;                                       // unit face normals
    std::vector<std::array<int, 3>> fadj;                     // face across the edge opposite corner k (-1: none)
    std::vector<int> ftw;                                     // mirror twin per face (empty: not mirrored)
    double area = 0;
    KdTree tree;

    void init(const Graph& g) {
        size_t nv = g.V.size() / 3, nf = g.F.size() / 3;
        V.resize(nv); F.resize(nf);
        for (size_t i = 0; i < nv; ++i) V[i] = {g.V[3 * i], g.V[3 * i + 1], g.V[3 * i + 2]};
        for (size_t i = 0; i < nf; ++i) F[i] = {g.F[3 * i], g.F[3 * i + 1], g.F[3 * i + 2]};
        N.assign(nv, V3{}); farea.resize(nf);
        for (size_t f = 0; f < nf; ++f) {
            const auto& t = F[f];
            V3 fn = cross(V[size_t(t[1])] - V[size_t(t[0])], V[size_t(t[2])] - V[size_t(t[0])]);
            farea[f] = 0.5 * norm(fn); area += farea[f];
            for (int k = 0; k < 3; ++k) N[size_t(t[size_t(k)])] = N[size_t(t[size_t(k)])] + fn;
        }
        for (auto& n : N) n = n * (1.0 / (norm(n) + 1e-30));
        ed.reserve(nf * 2);
        for (size_t f = 0; f < nf; ++f)
            for (int i = 0; i < 3; ++i) {
                uint64_t k = ekey(F[f][size_t(i)], F[f][size_t((i + 1) % 3)]);
                auto it = ed.find(k);
                if (it == ed.end()) ed.emplace(k, std::array<int, 2>{int(f), -1});
                else if (it->second[1] < 0) it->second[1] = int(f);
            }
        vf_start.assign(nv + 1, 0);
        for (const auto& t : F) for (int v : t) vf_start[size_t(v) + 1]++;
        for (size_t i = 0; i < nv; ++i) vf_start[i + 1] += vf_start[i];
        vf.resize(size_t(vf_start[nv]));
        std::vector<int> fill(vf_start.begin(), vf_start.end() - 1);
        for (size_t f = 0; f < nf; ++f) for (int v : F[f]) vf[size_t(fill[size_t(v)]++)] = int(f);
        tree.build(V.data(), int(nv));
        std::vector<int> tw_(nv); std::vector<double> dd(nv);
        par_for(int(nv), [&](int a, int b) { for (int i = a; i < b; ++i) tw_[size_t(i)] = tree.nearest(mirror(V[size_t(i)]), &dd[size_t(i)]); });
        double dmax = nv ? *std::max_element(dd.begin(), dd.end()) : 1.0;
        if (dmax < 1e-3) tw = tw_;
        face_of.reserve(nf);
        for (size_t f = 0; f < nf; ++f) face_of[tri_key(F[f][0], F[f][1], F[f][2])] = int(f);
        // these two only read the maps, one face each: all cores
        fn.resize(nf); fadj.assign(nf, {-1, -1, -1});
        par_for(int(nf), [&](int a, int b) {
            for (size_t f = size_t(a); f < size_t(b); ++f) {
                const auto& t = F[f];
                V3 c = cross(V[size_t(t[1])] - V[size_t(t[0])], V[size_t(t[2])] - V[size_t(t[0])]);
                fn[f] = c * (1.0 / (norm(c) + 1e-30));
                for (int k = 0; k < 3; ++k) {
                    const auto& e = ed.at(ekey(t[size_t((k + 1) % 3)], t[size_t((k + 2) % 3)]));
                    fadj[f][size_t(k)] = e[0] == int(f) ? e[1] : e[0];
                }
            }
        });
        if (!tw.empty()) {
            ftw.assign(nf, -1);
            par_for(int(nf), [&](int a, int b) {
                for (size_t f = size_t(a); f < size_t(b); ++f) {
                    const auto& t = F[f];
                    auto it = face_of.find(tri_key(tw[size_t(t[0])], tw[size_t(t[1])], tw[size_t(t[2])]));
                    if (it != face_of.end()) ftw[f] = it->second;
                }
            });
        }
    }
    V3 at(const SP& p) const {
        const auto& t = F[size_t(p.f)];
        return V[size_t(t[0])] * p.b[0] + V[size_t(t[1])] * p.b[1] + V[size_t(t[2])] * p.b[2];
    }
    // barycentric weights of x (taken into the triangle's plane)
    void bary(int f, const V3& x, double b[3]) const {
        const auto& t = F[size_t(f)];
        const V3 a = V[size_t(t[0])], v0 = V[size_t(t[1])] - a, v1 = V[size_t(t[2])] - a, v2 = x - a;
        double d00 = dot(v0, v0), d01 = dot(v0, v1), d11 = dot(v1, v1), d20 = dot(v2, v0), d21 = dot(v2, v1);
        double den = d00 * d11 - d01 * d01;
        if (!(den > 1e-300)) { b[0] = 1; b[1] = b[2] = 0; return; }
        b[1] = (d11 * d20 - d01 * d21) / den; b[2] = (d00 * d21 - d01 * d20) / den; b[0] = 1 - b[1] - b[2];
    }
    static void clamp_bary(double b[3]) {
        double s = 0;
        for (int k = 0; k < 3; ++k) { b[k] = std::max(0.0, b[k]); s += b[k]; }
        if (s > 0) for (int k = 0; k < 3; ++k) b[k] /= s;
        else { b[0] = 1; b[1] = b[2] = 0; }
    }
    SP at_vertex(int v) const {
        SP p; p.f = vf[size_t(vf_start[size_t(v)])];
        for (int k = 0; k < 3; ++k) p.b[k] = F[size_t(p.f)][size_t(k)] == v ? 1.0 : 0.0;
        return p;
    }
    // closest point on the triangles round seed and its ring, as a surface point
    SP locate(const V3& x, int seed) const {
        SP best; double bd = kInf; V3 bc;
        auto tri = [&](int f) {
            const auto& t = F[size_t(f)];
            V3 c = closest_on_tri(x, V[size_t(t[0])], V[size_t(t[1])], V[size_t(t[2])]);
            V3 d = c - x; double dd = dot(d, d);
            if (dd < bd) { bd = dd; best.f = f; bc = c; }
        };
        for (int k = vf_start[size_t(seed)]; k < vf_start[size_t(seed) + 1]; ++k) {
            int f = vf[size_t(k)]; tri(f);
            for (int v : F[size_t(f)])
                if (v != seed) for (int m = vf_start[size_t(v)]; m < vf_start[size_t(v) + 1]; ++m) tri(vf[size_t(m)]);
        }
        if (best.f >= 0) { bary(best.f, bc, best.b); clamp_bary(best.b); }
        return best;
    }
    SP locate_exact(const V3& x) const { return locate(x, tree.nearest(x)); }
    // the same spot on the other half (mirrored sculpts are exact copies, triangle for triangle)
    bool mirror_sp(const SP& p, SP& out) const {
        if (ftw.empty() || p.f < 0) return false;
        int g = ftw[size_t(p.f)];
        if (g < 0) return false;
        SP o; o.f = g; int hit = 0;
        for (int k = 0; k < 3; ++k) {
            int m = tw[size_t(F[size_t(p.f)][size_t(k)])];
            for (int j = 0; j < 3; ++j) if (F[size_t(g)][size_t(j)] == m) { o.b[j] = p.b[k]; hit |= 1 << j; }
        }
        if (hit != 7) return false;
        out = o; return true;
    }
    // Moves p by d along the sculpt: straight across each triangle, unfolded over every edge it
    // crosses. A point can't leave the surface or jump a gap to a nearer wall, which snapping to
    // the nearest surface point does in a pocket (the walls are nearer to the rim than the floor).
    SP walk(SP p, V3 d) const {
        if (p.f < 0) return p;
        d = d - fn[size_t(p.f)] * dot(d, fn[size_t(p.f)]);
        int came = -1;                                    // corner opposite the edge we came in over
        for (int step = 0; step < 256; ++step) {
            const auto& t = F[size_t(p.f)];
            double q[3]; bary(p.f, at(p) + d, q);
            if (came >= 0 && q[came] < 0) {               // running along the entry edge: rounding, not a way back
                q[came] = 0; double s = q[0] + q[1] + q[2];
                if (s > 0) for (double& w : q) w /= s;
            }
            if (q[0] >= 0 && q[1] >= 0 && q[2] >= 0) { std::copy(q, q + 3, p.b); return p; }
            int k = -1; double tmin = kInf;               // first weight to reach 0: leave over the edge opposite it
            for (int i = 0; i < 3; ++i)
                if (q[i] < 0) { double tt = p.b[i] / (p.b[i] - q[i]); if (tt < tmin) { tmin = tt; k = i; } }
            tmin = std::min(1.0, std::max(0.0, tmin));
            double e[3];
            for (int i = 0; i < 3; ++i) e[i] = p.b[i] + tmin * (q[i] - p.b[i]);
            e[k] = 0; clamp_bary(e);
            int g = fadj[size_t(p.f)][size_t(k)];
            if (g < 0) { std::copy(e, e + 3, p.b); return p; }   // open border: stop on it
            const int a = t[size_t((k + 1) % 3)], c = t[size_t((k + 2) % 3)];
            const V3 r = d * (1 - tmin);
            V3 eh = V[size_t(c)] - V[size_t(a)]; eh = eh * (1.0 / (norm(eh) + 1e-30));
            auto perp = [&](V3 w) { w = w - eh * dot(w, eh); return w * (1.0 / (norm(w) + 1e-30)); };
            const V3 out_f = perp(V[size_t(a)] - V[size_t(t[size_t(k)])]);
            const auto& tg = F[size_t(g)];
            int ia = -1, ic = -1, io = -1;
            for (int j = 0; j < 3; ++j) { if (tg[size_t(j)] == a) ia = j; else if (tg[size_t(j)] == c) ic = j; else io = j; }
            if (ia < 0 || ic < 0 || io < 0) { std::copy(e, e + 3, p.b); return p; }
            const V3 in_g = perp(V[size_t(tg[size_t(io)])] - V[size_t(a)]);
            d = eh * dot(r, eh) + in_g * dot(r, out_f);
            p.f = g; p.b[ia] = e[(k + 1) % 3]; p.b[ic] = e[(k + 2) % 3]; p.b[io] = 0;
            came = io;
        }
        clamp_bary(p.b);
        return p;
    }
    static uint64_t tri_key(int a, int b, int c) {
        int s[3] = {a, b, c}; std::sort(s, s + 3);
        return (uint64_t(uint32_t(s[0])) << 42) ^ (uint64_t(uint32_t(s[1])) << 21) ^ uint64_t(uint32_t(s[2]));
    }
    V3 project(const V3& x) const {
        int i = tree.nearest(x); const V3& n = N[size_t(i)];
        return x - n * dot(x - V[size_t(i)], n);
    }
    // The true closest point on the triangles round the nearest vertex and its ring. project()
    // flattens onto one tangent plane, which on a sharp rim misses by a third of a cell; fine
    // for the relax rounds (re-projected every round), not for points placed once.
    V3 project_exact(const V3& x) const {
        int i = tree.nearest(x);
        V3 best = x; double bd = kInf;
        auto tri = [&](int f) {
            const auto& t = F[size_t(f)];
            V3 c = closest_on_tri(x, V[size_t(t[0])], V[size_t(t[1])], V[size_t(t[2])]);
            V3 d = c - x; double dd = dot(d, d);
            if (dd < bd) { bd = dd; best = c; }
        };
        for (int k = vf_start[size_t(i)]; k < vf_start[size_t(i) + 1]; ++k) {
            int f = vf[size_t(k)]; tri(f);
            for (int v : F[size_t(f)])
                if (v != i) for (int m = vf_start[size_t(v)]; m < vf_start[size_t(v) + 1]; ++m) tri(vf[size_t(m)]);
        }
        return best;
    }
    // closest point on triangle abc (Ericson, Real-Time Collision Detection 5.1.5)
    static V3 closest_on_tri(const V3& p, const V3& a, const V3& b, const V3& c) {
        V3 ab = b - a, ac = c - a, ap = p - a;
        double d1 = dot(ab, ap), d2 = dot(ac, ap);
        if (d1 <= 0 && d2 <= 0) return a;
        V3 bp = p - b; double d3 = dot(ab, bp), d4 = dot(ac, bp);
        if (d3 >= 0 && d4 <= d3) return b;
        double vc = d1 * d4 - d3 * d2;
        if (vc <= 0 && d1 >= 0 && d3 <= 0) return a + ab * (d1 / (d1 - d3));
        V3 cp = p - c; double d5 = dot(ab, cp), d6 = dot(ac, cp);
        if (d6 >= 0 && d5 <= d6) return c;
        double vb = d5 * d2 - d1 * d6;
        if (vb <= 0 && d2 >= 0 && d6 <= 0) return a + ac * (d2 / (d2 - d6));
        double va = d3 * d6 - d5 * d4;
        if (va <= 0 && (d4 - d3) >= 0 && (d5 - d6) >= 0) return b + (c - b) * ((d4 - d3) / ((d4 - d3) + (d5 - d6)));
        double den = 1.0 / (va + vb + vc);
        return a + ab * (vb * den) + ac * (vc * den);
    }
};

// ---- the layout graph ---------------------------------------------------------------
struct Arc {
    std::vector<int> path;
    bool landmark = false;
    int regs[2] = {0, 0};
    std::vector<V3> P;
    double len = 0;
};
struct Sector {
    int node = 0, reg = 0;
    int out_a = 0, out_e = 0, in_a = 0, in_e = 0;
    double ang = 0;
    int u_out = 0, u_in = 0;
    int k = 2;                      // 1 = corner, 2 = runs straight
};
using Side = std::vector<std::pair<int, bool>>;   // (arc, walked reversed)

struct Quant {
    std::vector<int> order;                        // regions in patch order
    std::vector<std::vector<Side>> sides;          // per region
    std::vector<int> cnt;                          // cells per arc
    std::map<int, std::vector<int>> spokes;        // 3-/5-sided regions
};

struct Layout {
    const Surf& S;
    std::vector<V3> lm;
    KdTree lm_tree;
    std::vector<Arc> arcs;
    std::unordered_map<uint64_t, int> aedge;
    int nreg = 0;
    std::vector<int> reg;
    std::vector<uint64_t> reg_keys;                // the arc edges reg was labelled with, sorted
    std::vector<char> onarc;
    std::vector<int> nodes;
    std::vector<Sector> sec;
    std::unordered_map<int, std::vector<int>> node_sec;
    std::vector<int> by_in;                        // 2 * arc + end -> sector entering there
    std::vector<int> loop_order;                   // regions by first appearance in sector order
    std::vector<std::vector<std::vector<int>>> loops;
    std::vector<double> boost, roundness;
    std::set<int> ngon_ok, banned;
    std::vector<int> mismatched, split_poles;
    bool   self_sym_pairs = true;
    double spoke_ratio = 10.0;
    int    gen = 0;                                // bumped by every refresh (graph building caches)
    std::set<int> diag_skip;                       // DIAG (temporary): regions whose cell rules quantize leaves out
    // soft_w > 0: facing sides (and a 3-/5-sided region's spoke sums) may miss by whole cells
    // at soft_w per cell, so a layout with no exact answer still scores; soft_miss = cells
    // missed per region in the last soft solve
    double soft_w = 0.0;
    std::vector<double> soft_miss;

    explicit Layout(const Surf& s) : S(s) {}

    std::vector<double> region_area() const {
        std::vector<double> ra(size_t(nreg), 0.0);
        for (size_t f = 0; f < S.F.size(); ++f) ra[size_t(reg[f])] += S.farea[f];
        return ra;
    }

    V3 arc_dir(int i, int end, int v, double reach = 0.07) const {
        std::vector<V3> P = arcs[size_t(i)].P;
        if (end == 1) std::reverse(P.begin(), P.end());
        std::vector<double> d = cumlen(P);
        double x = std::min(reach, 0.5 * d.back());
        int k = int(std::lower_bound(d.begin(), d.end(), x) - d.begin());
        k = std::min(int(P.size()) - 1, std::max(1, k));
        V3 t = P[size_t(k)] - P[0]; const V3& n = S.N[size_t(v)];
        t = t - n * dot(t, n);
        return t * (1.0 / (norm(t) + 1e-30));
    }

    // regions, smoothed arc shapes, nodes, the sectors round each node, loops
    void refresh() {
        ++gen;
        const size_t nf = S.F.size();
        aedge.clear();
        for (size_t i = 0; i < arcs.size(); ++i) {
            const auto& p = arcs[i].path;
            for (size_t k = 0; k + 1 < p.size(); ++k) aedge[ekey(p[k], p[k + 1])] = int(i);
        }
        // faces joined across every non-arc edge; labelled in order of their first face. The labels depend on
        // the set of arc edges alone, so when that hasn't changed (arcs only split at a point: enough_nodes'
        // 20 splits re-labelled 1.2M faces each, 1.9 s on a 606k chameleon, 2026-12-03) they stand.
        std::vector<uint64_t> keys; keys.reserve(aedge.size());
        for (const auto& kv : aedge) keys.push_back(kv.first);
        std::sort(keys.begin(), keys.end());
        if (keys != reg_keys || reg.size() != nf) {
            reg_keys.swap(keys);
            std::vector<int> par(nf); std::iota(par.begin(), par.end(), 0);
            std::function<int(int)> find = [&](int x) {
                while (par[size_t(x)] != x) { par[size_t(x)] = par[size_t(par[size_t(x)])]; x = par[size_t(x)]; }
                return x;
            };
            for (const auto& kv : S.ed) {
                if (kv.second[1] < 0 || aedge.count(kv.first)) continue;
                int a = find(kv.second[0]), b = find(kv.second[1]);
                if (a != b) par[size_t(std::max(a, b))] = std::min(a, b);
            }
            reg.assign(nf, -1); std::vector<int> lab(nf, -1); nreg = 0;
            for (size_t f = 0; f < nf; ++f) {
                int r = find(int(f));
                if (lab[size_t(r)] < 0) lab[size_t(r)] = nreg++;
                reg[f] = lab[size_t(r)];
            }
        }
        onarc.assign(S.V.size(), 0);
        for (auto& a : arcs) {
            const auto& p = a.path;
            for (int v : p) onarc[size_t(v)] = 1;
            const auto& fs = S.ed.at(ekey(p[0], p[1]));
            a.regs[0] = reg[size_t(fs[0])]; a.regs[1] = fs[1] >= 0 ? reg[size_t(fs[1])] : a.regs[0];
            std::vector<V3> P(p.size());
            for (size_t k = 0; k < p.size(); ++k) P[k] = S.V[size_t(p[k])];
            auto smooth = [&](int rounds) {
                std::vector<V3> T(P.size());
                for (int it = 0; it < rounds; ++it) {
                    for (size_t k = 1; k + 1 < P.size(); ++k) T[k] = 0.25 * P[k - 1] + 0.5 * P[k] + 0.25 * P[k + 1];
                    for (size_t k = 1; k + 1 < P.size(); ++k) P[k] = T[k];
                }
            };
            smooth(40);
            if (a.landmark && !lm.empty()) {
                // a landmark border takes the shape of the true line, not of the mesh edges beside it
                auto snap = [&](double lim) {
                    for (size_t k = 1; k + 1 < P.size(); ++k) {
                        double d; int i = lm_tree.nearest(P[k], &d);
                        if (d < lim) P[k] = lm[size_t(i)];
                    }
                };
                snap(0.02); smooth(3); snap(0.006);
            }
            a.P = P; a.len = cumlen(P).back();
        }
        std::set<int> ns;
        for (const auto& a : arcs) { ns.insert(a.path.front()); ns.insert(a.path.back()); }
        nodes.assign(ns.begin(), ns.end());
        // sectors: walk each node's face fan counter-clockwise, split at arc edges
        struct H { int u, a, e; };
        std::unordered_map<int, std::vector<H>> hl;
        for (size_t i = 0; i < arcs.size(); ++i) {
            const auto& p = arcs[i].path;
            hl[p.front()].push_back({p[1], int(i), 0});
            hl[p.back()].push_back({p[p.size() - 2], int(i), 1});
        }
        sec.clear(); node_sec.clear();
        for (int v : nodes) {
            std::vector<std::array<int, 3>> nxt;           // (a, b, face): face (v, a, b) ccw
            for (int i = S.vf_start[size_t(v)]; i < S.vf_start[size_t(v) + 1]; ++i) {
                int fi = S.vf[size_t(i)]; const auto& t = S.F[size_t(fi)];
                int k = t[0] == v ? 0 : (t[1] == v ? 1 : 2);
                nxt.push_back({t[size_t((k + 1) % 3)], t[size_t((k + 2) % 3)], fi});
            }
            auto nx = [&](int u) -> const std::array<int, 3>* {
                for (const auto& q : nxt) if (q[0] == u) return &q;
                return nullptr;
            };
            const auto& hv = hl[v];
            auto half = [&](int u) -> const H* {         // later entries win, like the dict
                const H* r = nullptr;
                for (const auto& h : hv) if (h.u == u) r = &h;
                return r;
            };
            std::vector<int> order; int u = hv[0].u;
            for (size_t it = 0; it < nxt.size() + 1; ++it) {
                if (half(u)) order.push_back(u);
                const auto* q = nx(u);
                if (!q) break;                            // open fan (mesh border): stop
                u = (*q)[1];
                if (u == hv[0].u) break;
            }
            for (size_t q = 0; q < order.size(); ++q) {
                int u0 = order[q], u1 = order[(q + 1) % order.size()];
                const H* h0 = half(u0); const H* h1 = half(u1);
                V3 d0 = arc_dir(h0->a, h0->e, v), d1 = arc_dir(h1->a, h1->e, v);
                const V3& n = S.N[size_t(v)];
                double ang = std::atan2(dot(cross(d0, d1), n), dot(d0, d1)) * 180.0 / kPi;
                ang = std::fmod(ang, 360.0); if (ang < 0) ang += 360.0;
                if (order.size() == 1) ang = 360.0;
                Sector s;
                s.node = v; s.reg = reg[size_t((*nx(u0))[2])];
                s.out_a = h0->a; s.out_e = h0->e; s.in_a = h1->a; s.in_e = h1->e;
                s.ang = ang; s.u_out = u0; s.u_in = u1;
                node_sec[v].push_back(int(sec.size())); sec.push_back(s);
            }
        }
        by_in.assign(arcs.size() * 2, -1);
        for (size_t i = 0; i < sec.size(); ++i) by_in[size_t(2 * sec[i].in_a + sec[i].in_e)] = int(i);
        // loops: per region, its border loops as sector ids in walking order (region on the left)
        loops.assign(size_t(nreg), {}); loop_order.clear();
        std::vector<char> seen(sec.size(), 0);
        for (size_t i0 = 0; i0 < sec.size(); ++i0) {
            if (seen[i0]) continue;
            std::vector<int> loop; int i = int(i0);
            while (i >= 0 && !seen[size_t(i)]) {
                seen[size_t(i)] = 1; loop.push_back(i);
                const Sector& s = sec[size_t(i)];
                i = by_in[size_t(2 * s.out_a + (1 - s.out_e))];
            }
            int r = sec[i0].reg;
            if (loops[size_t(r)].empty()) loop_order.push_back(r);
            loops[size_t(r)].push_back(loop);
        }
    }

    void split_arc_at(int v) {
        for (size_t i = 0; i < arcs.size(); ++i) {
            auto& p = arcs[i].path;
            auto it = std::find(p.begin() + 1, p.end() - 1, v);
            if (p.size() < 3 || it == p.end() - 1) continue;
            Arc na; na.path.assign(it, p.end()); na.landmark = arcs[i].landmark;
            p.erase(it + 1, p.end());
            arcs.push_back(na);
            return;
        }
    }

    int merge_small(double min_area) {
        int n = 0;
        for (int it = 0; it < 50; ++it) {
            std::vector<double> ra = region_area();
            std::vector<int> ord(static_cast<size_t>(nreg)); std::iota(ord.begin(), ord.end(), 0);
            std::sort(ord.begin(), ord.end(), [&](int a, int b) { return ra[size_t(a)] < ra[size_t(b)]; });
            bool done = false;
            for (int r : ord) {
                if (ra[size_t(r)] >= min_area) break;
                std::map<int, double> share;
                for (const auto& a : arcs) {
                    if ((a.regs[0] == r || a.regs[1] == r) && a.regs[0] != a.regs[1] && !a.landmark)
                        share[a.regs[0] == r ? a.regs[1] : a.regs[0]] += a.len;
                }
                if (share.empty()) continue;
                int nb = -1; double bs = -1;
                for (const auto& kv : share) {              // ascending q: ties keep the smaller one
                    double s = std::nearbyint(kv.second * 1e6) / 1e6;
                    if (s > bs) { bs = s; nb = kv.first; }
                }
                std::vector<Arc> keep;
                for (auto& a : arcs) {
                    bool pair_ = (a.regs[0] == r && a.regs[1] == nb) || (a.regs[0] == nb && a.regs[1] == r);
                    if (!pair_) keep.push_back(a);
                }
                arcs.swap(keep); refresh(); ++n; done = true; break;
            }
            if (!done) break;
        }
        return n;
    }

    int enough_nodes() {
        int n = 0;
        for (int it = 0; it < 20; ++it) {
            int bad = -1;
            for (int r = 0; r < nreg && bad < 0; ++r) {
                size_t c = 0;
                for (const auto& l : loops[size_t(r)]) c += l.size();
                if (c < 4) bad = r;
            }
            if (bad < 0) break;
            int best = -1;
            for (const auto& l : loops[size_t(bad)])
                for (int i : l) {
                    int a = sec[size_t(i)].out_a;
                    if (best < 0 || arcs[size_t(a)].len > arcs[size_t(best)].len) best = a;
                }
            if (best < 0) return -1;          // a region with no border at all (a separate shell): nothing to lay
            const auto& A = arcs[size_t(best)];
            std::vector<double> d = cumlen(A.P);
            int k = int(std::lower_bound(d.begin(), d.end(), 0.5 * d.back()) - d.begin());
            k = std::max(1, std::min(int(A.path.size()) - 2, k));
            // mirrored: the twin region gets the twin node, or a layout half the mirror rows can't fit
            // (hippo, 2026-12-02: one unpaired node and the mirrored cell count had no answer); an arc
            // crossing the mirror line is split on it
            int v = A.path[size_t(k)], vt = -1;
            if (!S.tw.empty()) {
                int ks = -1;
                for (int j = 1; j + 1 < int(A.path.size()); ++j)
                    if (S.tw[size_t(A.path[size_t(j)])] == A.path[size_t(j)] && (ks < 0 || std::abs(j - k) < std::abs(ks - k))) ks = j;
                if (ks >= 0) v = A.path[size_t(ks)]; else vt = S.tw[size_t(v)];
            }
            split_arc_at(v); if (vt >= 0 && vt != v) { split_arc_at(vt); ++n; }
            refresh(); ++n;
        }
        return n;
    }

    // A wire of mirror-line patches (each crosses x = 0, four-sided, its two rungs across the line facing each
    // other) gives every rung one row count. When the rungs want very different counts (dinohead R128,
    // 2026-12-03: 2.6 to 73 cells round a ring of them, all made 16) the snout squeezes and the skull stretches,
    // and neither count solver can help: they only choose counts. A pole on the mirror line ends the wire: the
    // patch beside a wide rung takes that rung's midline point as a fifth corner, so the rung on its other side
    // may be narrower. Its spokes then need wide - narrow >= 2, narrow >= 2 and its long sides over half the
    // difference, all within spoke_ratio: breaks go only where the wanted counts already allow that. A ring needs
    // two (one where it narrows, one where it widens), a chain one; more while a piece still spans > span_max.
    // Returns the poles put on the line (0: nothing spans more than span_max).
    int break_midline_wires(double h, double span_max) {
        if (S.tw.empty()) return 0;
        Quant q;
        if (!patches(q)) return 0;
        const std::vector<int> atw = arc_twin_map(), rt = region_twins();
        const std::vector<double> tgt = arc_targets(h);
        auto arcset = [](const Side& sd) { std::set<int> as; for (const auto& e : sd) as.insert(e.first); return as; };
        auto self_side = [&](const Side& sd) {
            const std::set<int> as = arcset(sd);
            for (int a : as) if (atw[size_t(a)] < 0 || !as.count(atw[size_t(a)])) return false;
            return true;
        };
        auto side_t = [&](const Side& sd) { double t = 0; for (const auto& e : sd) t += tgt[size_t(e.first)]; return t; };
        // the point where a rung side crosses x = 0: (vertex, true) inside an arc, to split there; (node, false)
        // where two twin arcs meet; (-1, _) none
        auto mid_spot = [&](const Side& sd) -> std::pair<int, bool> {
            const size_t n = sd.size();
            if (n & 1) {
                const int a = sd[n / 2].first;
                if (atw[size_t(a)] != a) return {-1, false};
                const auto& p = arcs[size_t(a)].path;
                int best = -1;
                for (int j = 1; j + 1 < int(p.size()); ++j)
                    if (S.tw[size_t(p[size_t(j)])] == p[size_t(j)] &&
                        (best < 0 || std::abs(2 * j - int(p.size()) + 1) < std::abs(2 * best - int(p.size()) + 1))) best = j;
                return {best < 0 ? -1 : p[size_t(best)], true};
            }
            const auto& e = sd[n / 2 - 1];
            const auto& p = arcs[size_t(e.first)].path;
            const int v = e.second ? p.front() : p.back();
            return {S.tw[size_t(v)] == v ? v : -1, false};
        };
        struct Strip { int r, s[2]; int nb[2] = {-1, -1}, nbs[2] = {-1, -1}; };   // rung sides; across each: strip, its side
        std::vector<Strip> st; std::vector<int> strip_of(size_t(nreg), -1);
        for (int r : q.order) {
            const auto& sides = q.sides[size_t(r)];
            if (sides.size() != 4 || rt[size_t(r)] != r) continue;
            for (int i = 0; i < 2; ++i)
                if (self_side(sides[size_t(i)]) && self_side(sides[size_t(i + 2)])) {
                    strip_of[size_t(r)] = int(st.size()); st.push_back({r, {i, i + 2}}); break;
                }
        }
        for (auto& P : st)
            for (int j = 0; j < 2; ++j) {
                const Side& sd = q.sides[size_t(P.r)][size_t(P.s[j])];
                int r2 = -1; bool one = true;
                for (const auto& e : sd) {
                    const auto& A = arcs[size_t(e.first)];
                    const int o = A.regs[0] == P.r ? A.regs[1] : A.regs[0];
                    if (r2 >= 0 && o != r2) one = false;
                    r2 = o;
                }
                if (!one || r2 < 0 || r2 == P.r || strip_of[size_t(r2)] < 0) continue;
                const Strip& Q = st[size_t(strip_of[size_t(r2)])];
                for (int j2 = 0; j2 < 2; ++j2)
                    if (arcset(q.sides[size_t(r2)][size_t(Q.s[j2])]) == arcset(sd)) { P.nb[j] = strip_of[size_t(r2)]; P.nbs[j] = j2; }
            }
        // walk each wire: patches in order, rungs between them (chain: m patches, m + 1 rungs; ring: m and m)
        std::vector<char> seen(st.size(), 0);
        struct Put { int node; bool split; int reg; };
        std::vector<Put> puts;
        int wires = 0; double wlo = kInf, whi = 0;
        for (int pass = 0; pass < 2; ++pass)                 // chains from their open ends first, then rings
            for (size_t k0 = 0; k0 < st.size(); ++k0) {
                if (seen[k0]) continue;
                int jin = -1;
                if (pass == 0) { for (int j = 0; j < 2; ++j) if (st[k0].nb[j] < 0) jin = j; if (jin < 0) continue; }
                else jin = 0;
                std::vector<int> pk, pin;                    // strips, the side each is entered by
                for (int k = int(k0), j = jin; k >= 0 && !seen[size_t(k)];) {
                    seen[size_t(k)] = 1; pk.push_back(k); pin.push_back(j);
                    const int jo = 1 - j, nk = st[size_t(k)].nb[jo];
                    j = nk >= 0 ? st[size_t(k)].nbs[jo] : -1;
                    k = nk;
                }
                const bool ring = pass == 1;
                const int m = int(pk.size());
                const int nr = ring ? m : m + 1;
                std::vector<const Side*> rung(static_cast<size_t>(nr));
                for (int i = 0; i < m; ++i) rung[size_t(i)] = &q.sides[size_t(st[size_t(pk[size_t(i)])].r)][size_t(st[size_t(pk[size_t(i)])].s[pin[size_t(i)]])];
                if (!ring) rung[size_t(m)] = &q.sides[size_t(st[size_t(pk[size_t(m - 1)])].r)][size_t(st[size_t(pk[size_t(m - 1)])].s[1 - pin[size_t(m - 1)]])];
                std::vector<double> L(static_cast<size_t>(nr));
                double lo = kInf, hi = 0;
                for (int i = 0; i < nr; ++i) {
                    const double t = std::max(side_t(*rung[size_t(i)]), 0.5);
                    L[size_t(i)] = std::log(t); lo = std::min(lo, t); hi = std::max(hi, t);
                }
                if (hi < span_max * lo || m < (ring ? 2 : 1)) continue;
                ++wires; wlo = std::min(wlo, lo); whi = std::max(whi, hi);
                // patch b sits between rung b and rung b + 1 (mod nr on a ring); pieces = runs of rungs between breaks
                auto pieces = [&](const std::vector<int>& B) {
                    std::vector<std::vector<int>> out;
                    if (!ring) {
                        int a = 0;
                        for (int b : B) { out.emplace_back(); for (int i = a; i <= b; ++i) out.back().push_back(i); a = b + 1; }
                        out.emplace_back(); for (int i = a; i < nr; ++i) out.back().push_back(i);
                    } else {
                        for (size_t z = 0; z < B.size(); ++z) {
                            const int a = B[z] + 1, e = B[(z + 1) % B.size()] + (z + 1 == B.size() ? nr : 0);
                            out.emplace_back(); for (int i = a; i <= e; ++i) out.back().push_back(i % nr);
                        }
                    }
                    return out;
                };
                // Cost of breaks B (sorted): how far each rung's wanted count is from its piece's count, in logs, plus
                // a price per pole. A piece's count starts at its rungs' geometric mean; a break's 5-sided patch then
                // holds the two counts beside it apart by at least 2 cells and s / 11 spokes, at most 2 (s - 1) (s =
                // its long sides' wanted count), so a steep jump over a short patch is squeezed, as the count solve
                // would. kInf when that can't settle within the spokes rule or the wide rung has no midline point.
                auto score = [&](const std::vector<int>& B, std::vector<Put>* out) {
                    if (ring ? B.size() < 2 : B.empty()) {
                        double g = 0; for (double l : L) g += l;
                        g /= double(nr);
                        double c = 0; for (double l : L) c += (l - g) * (l - g);
                        return c;
                    }
                    const auto pc = pieces(B);
                    const int np = int(pc.size());
                    std::vector<int> piece_of(static_cast<size_t>(nr), -1);
                    std::vector<double> cz(static_cast<size_t>(np)), nz(static_cast<size_t>(np));
                    for (int z = 0; z < np; ++z) {
                        double g = 0;
                        for (int i : pc[size_t(z)]) { piece_of[size_t(i)] = z; g += L[size_t(i)]; }
                        nz[size_t(z)] = double(pc[size_t(z)].size()); cz[size_t(z)] = std::exp(g / nz[size_t(z)]);
                    }
                    struct Br { int za, zb; double s; };
                    std::vector<Br> br;
                    for (int b : B) {
                        const Strip& P = st[size_t(pk[size_t(b)])];
                        const auto& sides = q.sides[size_t(P.r)];
                        const int s0 = (P.s[0] + 1) % 4;
                        br.push_back({piece_of[size_t(b)], piece_of[size_t((b + 1) % nr)],
                                      0.5 * (side_t(sides[size_t(s0)]) + side_t(sides[size_t((s0 + 2) % 4)]))});
                        if (2.0 * (br.back().s - 1.0) < 2.0 * std::max(1.0, br.back().s / 11.0)) return kInf;
                    }
                    for (int it = 0; it < 200; ++it) {
                        double moved = 0;
                        for (const auto& x : br) {
                            const int w = cz[size_t(x.za)] >= cz[size_t(x.zb)] ? x.za : x.zb, n = w == x.za ? x.zb : x.za;
                            const double diff = cz[size_t(w)] - cz[size_t(n)];
                            const double lo = 2.0 * std::max(1.0, x.s / 11.0), hi = 2.0 * (x.s - 1.0);
                            const double fix = diff > hi ? diff - hi : (diff < lo ? diff - lo : 0.0);   // > 0: pull together
                            if (fix == 0.0) continue;
                            const double tw = nz[size_t(w)] + nz[size_t(n)];
                            cz[size_t(w)] -= fix * nz[size_t(n)] / tw; cz[size_t(n)] += fix * nz[size_t(w)] / tw;
                            moved = std::max(moved, std::fabs(fix));
                        }
                        if (moved < 1e-3) break;
                    }
                    double c = 0;
                    for (int i = 0; i < nr; ++i) {
                        const double cc = cz[size_t(piece_of[size_t(i)])];
                        if (!(cc >= 2.0)) return kInf;
                        const double e = L[size_t(i)] - std::log(cc);
                        c += e * e;
                    }
                    std::vector<int> wides;   // two breaks on one rung would leave its midline point with 2 edges
                    for (size_t z = 0; z < B.size(); ++z) {
                        const auto& x = br[z];
                        const double cw = std::max(cz[size_t(x.za)], cz[size_t(x.zb)]), cn = std::min(cz[size_t(x.za)], cz[size_t(x.zb)]);
                        const double d = 0.5 * (cw - cn), n2 = 0.5 * cn, ms = x.s - d;
                        const double mn = std::min(d, std::min(n2, ms)), mx = std::max(d, std::max(n2, ms));
                        if (mn < 0.95 || mx > 1.05 * spoke_ratio * mn) return kInf;
                        const int b = B[z], wide = cz[size_t(x.za)] >= cz[size_t(x.zb)] ? b : (b + 1) % nr;
                        if (std::find(wides.begin(), wides.end(), wide) != wides.end()) return kInf;
                        wides.push_back(wide);
                        const auto sp = mid_spot(*rung[size_t(wide)]);
                        if (sp.first < 0) return kInf;
                        if (out) out->push_back({sp.first, sp.second, st[size_t(pk[size_t(b)])].r});
                    }
                    return c + 1.0 * double(B.size());       // a pole pair's price, in the same log units
                };
                // every set of up to 4 breaks (3 or 2 on long wires), the cheapest wins
                const double c0 = score({}, nullptr);
                double c = kInf; std::vector<int> B, cur;
                long budget = 300000;
                std::function<void(int, int)> pick = [&](int from, int left) {
                    if (budget <= 0) return;
                    if (!cur.empty() && (!ring || cur.size() >= 2)) {
                        --budget;
                        const double v = score(cur, nullptr);
                        if (v < c) { c = v; B = cur; }
                    }
                    if (left == 0) return;
                    for (int b = from; b < m; ++b) { cur.push_back(b); pick(b + 1, left - 1); cur.pop_back(); }
                };
                int kmax = 4;
                auto choose = [](int n, int k) { double v = 1; for (int i = 0; i < k; ++i) v = v * double(n - i) / double(i + 1); return v; };
                while (kmax > 2 && choose(m, kmax) > 250000.0) --kmax;
                pick(0, kmax);
                if (!(c < 0.7 * c0)) B.clear();
                if (B.empty() || !(c < kInf)) continue;
                score(B, &puts);
            }
        if (puts.empty()) {
            if (wires) std::printf("[midline] %d wire(s) along the mirror line want rungs %.0f..%.0f cells: no pole fits\n", wires, wlo, whi);
            return 0;
        }
        // split where needed, then keep every sector's corner choice: sectors are found again by (node, way out)
        std::unordered_map<uint64_t, int> kk;
        for (const auto& sc : sec) kk[dkey(sc.node, sc.u_out)] = sc.k;
        for (const auto& pt : puts) if (pt.split) split_arc_at(pt.node);
        refresh();
        for (auto& sc : sec) { auto it = kk.find(dkey(sc.node, sc.u_out)); sc.k = it != kk.end() ? it->second : 2; }
        int put = 0;
        for (const auto& pt : puts)
            for (int i : node_sec[pt.node])
                if (sec[size_t(i)].reg == pt.reg && sec[size_t(i)].k != 1) { sec[size_t(i)].k = 1; ngon_ok.insert(pt.reg); ++put; }
        std::printf("[midline] %d wire(s) along the mirror line want rungs %.0f..%.0f cells: %d pole(s) put on the line\n",
                    wires, wlo, whi, put);
        return put;
    }

    // wanted cells per arc: length over cell size, raised next to bowls and bumps
    std::vector<double> arc_targets(double h) const {
        std::vector<double> ra = region_area(), per(size_t(nreg), 0.0), f(static_cast<size_t>(nreg));
        for (const auto& a : arcs) { per[size_t(a.regs[0])] += a.len; per[size_t(a.regs[1])] += a.len; }
        for (int r = 0; r < nreg; ++r) {
            f[size_t(r)] = std::min(2.0, std::max(1.0, 4.0 * std::sqrt(ra[size_t(r)]) / std::max(per[size_t(r)], 1e-9)));
            if (boost.size() == size_t(nreg)) f[size_t(r)] *= boost[size_t(r)];
        }
        std::vector<double> t(arcs.size());
        for (size_t i = 0; i < arcs.size(); ++i)
            t[i] = arcs[i].len / h * 0.5 * (f[size_t(arcs[i].regs[0])] + f[size_t(arcs[i].regs[1])]);
        return t;
    }

    std::unordered_map<uint64_t, int> arc_firsts() const {
        std::unordered_map<uint64_t, int> first;
        for (size_t i = 0; i < arcs.size(); ++i) {
            const auto& p = arcs[i].path;
            first[dkey(p[0], p[1])] = int(i); first[dkey(p.back(), p[p.size() - 2])] = int(i);
        }
        return first;
    }
    // arc -> mirror twin arc (itself on the mirror line); -1 = none
    std::vector<int> arc_twin_map() const {
        std::vector<int> out(arcs.size(), -1);
        if (S.tw.empty()) return out;
        auto first = arc_firsts();
        for (size_t i = 0; i < arcs.size(); ++i) {
            const auto& p = arcs[i].path;
            auto it = first.find(dkey(S.tw[size_t(p[0])], S.tw[size_t(p[1])]));
            if (it != first.end()) out[i] = it->second;
        }
        return out;
    }
    // region -> mirror twin region (itself across x = 0); -1 = none
    std::vector<int> region_twins() const {
        std::vector<int> out(size_t(nreg), -1), firstf(size_t(nreg), -1);
        if (S.tw.empty()) return out;
        for (size_t f = 0; f < S.F.size(); ++f) if (firstf[size_t(reg[f])] < 0) firstf[size_t(reg[f])] = int(f);
        for (int r = 0; r < nreg; ++r) {
            const auto& t = S.F[size_t(firstf[size_t(r)])];
            auto it = S.face_of.find(Surf::tri_key(S.tw[size_t(t[0])], S.tw[size_t(t[1])], S.tw[size_t(t[2])]));
            if (it != S.face_of.end()) out[size_t(r)] = reg[size_t(it->second)];
        }
        return out;
    }
    // sector -> mirror twin sector; -1 = none
    std::vector<int> sector_twins() const {
        std::vector<int> out(sec.size(), -1);
        if (S.tw.empty()) return out;
        std::unordered_map<uint64_t, int> byout;
        for (size_t i = 0; i < sec.size(); ++i) byout[dkey(sec[i].node, sec[i].u_out)] = int(i);
        for (size_t i = 0; i < sec.size(); ++i) {
            auto it = byout.find(dkey(S.tw[size_t(sec[i].node)], S.tw[size_t(sec[i].u_in)]));
            if (it != byout.end()) out[i] = it->second;
        }
        return out;
    }

    // each region as its 3-5 sides, each a list of (arc, reversed) in walking order
    bool patches(Quant& q) const {
        q.order.clear(); q.sides.assign(size_t(nreg), {});
        for (int r : loop_order) {
            const auto& ll = loops[size_t(r)];
            if (ll.size() != 1) { std::printf("region %d: still has a hole\n", r); return false; }
            std::vector<int> loop = ll[0];
            int nk = 0, st = -1;
            for (size_t i = 0; i < loop.size(); ++i)
                if (sec[size_t(loop[i])].k == 1) { ++nk; if (st < 0) st = int(i); }
            if (nk < 3 || nk > 5) { std::printf("region %d: unusable corners (%d)\n", r, nk); return false; }
            std::rotate(loop.begin(), loop.begin() + st, loop.end());
            std::vector<Side> sides;
            for (int i : loop) {
                const Sector& s = sec[size_t(i)];
                if (s.k == 1) sides.emplace_back();
                sides.back().push_back({s.out_a, s.out_e == 1});
            }
            q.sides[size_t(r)] = sides; q.order.push_back(r);
        }
        return true;
    }

    // whole cell counts per arc (and spokes of 3-/5-sided regions); pair_price < 0: facing
    // sides of a four-sided region equal, else they may differ at that price
    int    len_mode = 0;                           // quantize length term, see there
    double mip_gap  = 1e-4;                        // quantize: stop when this close to the best possible
    double mip_time = 60.0;                        // quantize: seconds the solve may take (best found so far kept)
    std::vector<int> warm_cnt;                     // quantize: the last answer's counts, a start for the next
    CountSolver count_solver = nullptr;            // quantize: tried before HiGHS (layout_gpu.cpp)
    RelaxSolver relax_solver = nullptr;            // fill: the relax rounds there first (layout_gpu.cpp)
    double mis_w_fill = 0.3;                       // price per cell of a facing-sides miss (pairs)
    // Round 1 has no earlier answer to start from, and finding any answer at all is its slow part: the spokes
    // of 3-/5-sided patches must be whole, i.e. each such patch's border even, and that parity puzzle took 8 of
    // 10.7 s on goggs R180 (2026-12-02). start_relay: solve with fractional spokes first (fast), re-solve the
    // real rules with every count held within 1 (then 2) of that, and hand the result to the full solve as its
    // start. The full solve still proves its gap, so the answer is as good as before: R180 round 1 4.1 s.
    bool start_relay = false;
    int  relay_stage = 0, relay_win = 1;           // 1 = spokes fractional, 2 = counts held within relay_win of warm_cnt
    static constexpr double kPairLastResort = 50.0;    // price of a 3/5 pair when nothing else fits
    // Row counts from count_solver (the GPU swarm), checked here against every rule before they're used; on any
    // miss the HiGHS solve runs as before. Its answer scores by the same cost, printed so the two compare.
    // pair_price >= 0 (the last-resort round): 4-sided patches may take a 3/5 pair, as in the HiGHS model below
    bool counts_elsewhere(double h, bool sym, const std::vector<double>& tgt, Quant& q, double pair_price, double mis_w) {
        (void)h;
        const auto t0 = std::chrono::steady_clock::now();
        const int na = int(arcs.size());
        CountProblem P;
        P.na = na; P.t = tgt; P.lin = false; P.spoke_ratio = spoke_ratio;
        P.w.resize(size_t(na));
        for (int a = 0; a < na; ++a) P.w[size_t(a)] = len_mode == 2 ? 1.0 / std::max(tgt[size_t(a)], 1.0) : 1.0;
        P.regs.resize(size_t(na));
        for (int a = 0; a < na; ++a) P.regs[size_t(a)] = {arcs[size_t(a)].regs[0], arcs[size_t(a)].regs[1]};
        P.sides.assign(size_t(nreg), {});
        for (int r : q.order) for (const auto& sd : q.sides[size_t(r)]) {
            P.sides[size_t(r)].emplace_back();
            for (const auto& e : sd) P.sides[size_t(r)].back().push_back(e.first);
        }
        if (sym && !S.tw.empty()) { P.atw = arc_twin_map(); P.rt = region_twins(); }
        if (int(warm_cnt.size()) == na) P.start = warm_cnt;
        if (pair_price >= 0) {
            const std::vector<int> rt_ = region_twins();
            P.pair_price = pair_price; P.pair_w = mis_w;
            P.pair_ok.assign(size_t(nreg), 0);
            for (int r : q.order)
                P.pair_ok[size_t(r)] = q.sides[size_t(r)].size() == 4 && !banned.count(r) && !(!rt_.empty() && rt_[size_t(r)] == r && !self_sym_pairs);
        }
        std::vector<int> cnt;
        if (!count_solver(P, cnt) || int(cnt.size()) != na) {
            std::printf("   [counts] GPU swarm gave no answer: HiGHS solves it\n");
            return false;
        }
        // every rule, as the HiGHS model has it
        int bad = 0, b_low = 0, b_twin = 0, b_quad = 0, b_odd = 0, b_spoke = 0;
        for (int a = 0; a < na; ++a) b_low += cnt[size_t(a)] < 1;
        if (!P.atw.empty()) for (int a = 0; a < na; ++a) b_twin += P.atw[size_t(a)] >= 0 && cnt[size_t(a)] != cnt[size_t(P.atw[size_t(a)])];
        bad = b_low + b_twin;
        std::map<int, std::vector<int>> spokes;
        std::vector<int> pairs; double pair_cost = 0;
        for (int r : q.order) {
            const auto& sides = q.sides[size_t(r)];
            const int n = int(sides.size());
            std::vector<long> Sd(size_t(n), 0); long T = 0;
            for (int i = 0; i < n; ++i) { for (const auto& e : sides[size_t(i)]) Sd[size_t(i)] += cnt[size_t(e.first)]; T += Sd[size_t(i)]; }
            if (n == 4) {
                if (Sd[0] != Sd[2] || Sd[1] != Sd[3]) {
                    // a 3/5 pair: allowed here, border even, every side over the difference (the HiGHS rows)
                    const long ad = std::labs(Sd[0] - Sd[2]) + std::labs(Sd[1] - Sd[3]);
                    const long mn = std::min(std::min(Sd[0], Sd[1]), std::min(Sd[2], Sd[3]));
                    if (pair_price >= 0 && P.pair_ok[size_t(r)] && !(T & 1) && mn >= ad + 1) { pairs.push_back(r); pair_cost += pair_price + mis_w * double(ad); }
                    else { ++bad; ++b_quad; }
                }
                continue;
            }
            if (T & 1) { ++bad; ++b_odd; continue; }
            T /= 2;
            std::vector<int> sp(static_cast<size_t>(n));
            for (int i = 0; i < n; ++i)
                sp[size_t(i)] = int(n == 3 ? T - Sd[size_t(i)] : T - Sd[size_t((i + 2) % 5)] - Sd[size_t((i + 3) % 5)]);
            const int lo = *std::min_element(sp.begin(), sp.end()), hi = *std::max_element(sp.begin(), sp.end());
            if (lo < 1 || double(hi) > spoke_ratio * double(lo)) { ++bad; ++b_spoke; continue; }
            // spokes[i] sits between sides i-1 and i+1 (side_i = s_{i-1} + s_{i+1}), as the HiGHS model's
            spokes[r] = sp;
        }
        if (bad) {
            std::printf("   [counts] GPU swarm's answer breaks %d rules (arcs < 1 %d, twins %d, quads %d, odd %d, spokes %d): HiGHS solves it\n",
                        bad, b_low, b_twin, b_quad, b_odd, b_spoke);
            return false;
        }
        static const double B[] = {0, 1, 2, 3, 5, 8, 13, 20};
        double score = 0;
        for (int a = 0; a < na; ++a) {
            const double d = std::fabs(cnt[size_t(a)] - tgt[size_t(a)]);
            double c = 400.0 + 50.0 * (d - 20.0);
            for (int i = 0; i < 7; ++i) if (d <= B[i + 1]) { c = B[i] * B[i] + (B[i] + B[i + 1]) * (d - B[i]); break; }
            score += P.w[size_t(a)] * c;
        }
        if (!pairs.empty()) {
            std::printf("   [counts] GPU swarm: %zu patches took a 3/5 pair (price %.1f):", pairs.size(), pair_cost);
            for (size_t i = 0; i < pairs.size() && i < 8; ++i) std::printf(" %d", pairs[i]);
            std::printf("%s\n", pairs.size() > 8 ? " ..." : "");
        }
        score += pair_cost;
        std::printf("   [counts] GPU swarm: score %.1f, %.1f s\n", score,
                    std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count());
        q.cnt = cnt;
        warm_cnt = cnt;
        q.spokes = spokes;
        mismatched = pairs;
        soft_miss.assign(size_t(nreg), 0.0);
        return true;
    }
    // regions (the lower of each twin pair) whose sides don't map onto their mirror twin's: corners or nodes
    // placed one-sided
    std::vector<int> twin_mismatch(const Quant& q) {
        const std::vector<int> atw = arc_twin_map(), rt_ = region_twins();
        std::vector<int> odd;
        auto sides_as = [&](int r, bool map) {
            std::vector<std::vector<int>> o_;
            for (const auto& sd : q.sides[size_t(r)]) { std::vector<int> v; for (const auto& e : sd) v.push_back(map ? atw[size_t(e.first)] : e.first); std::sort(v.begin(), v.end()); o_.push_back(v); }
            std::sort(o_.begin(), o_.end()); return o_;
        };
        for (int r : q.order) if (rt_[size_t(r)] >= r && sides_as(r, true) != sides_as(rt_[size_t(r)], false)) odd.push_back(r);
        return odd;
    }
    bool quantize(double h, bool sym, double pair_price, Quant& q, double mis_w = -1.0) {
        if (mis_w < 0) mis_w = mis_w_fill;
        if (start_relay && relay_stage == 0 && warm_cnt.size() != arcs.size()) {
            const double g = mip_gap;
            relay_stage = 1; bool ok = quantize(h, sym, pair_price, q, mis_w);
            if (ok) {
                relay_stage = 2; mip_gap = std::max(g, 0.05);       // only a start: the full solve below closes the gap
                for (relay_win = 1; relay_win <= 2; ++relay_win) if ((ok = quantize(h, sym, pair_price, q, mis_w))) break;
                mip_gap = g; relay_win = 1;
            }
            relay_stage = 0;
            if (!ok) warm_cnt.clear();                               // no start: the full solve searches as before
        }
        if (!patches(q)) return false;
        const int na = int(arcs.size());
        std::vector<double> tgt = arc_targets(h);
        // A region whose sides don't map onto its twin's leaves no mirrored answer: HiGHS proves that in a blink
        // (below), the GPU swarm only after its whole schedule (~14 s a size-fit round on a 606k-vert chameleon,
        // 2026-12-03). So the swarm sits that try out, and takes the unmirrored one the fallback below makes.
        const std::vector<int> odd_twins = sym && !S.tw.empty() ? twin_mismatch(q) : std::vector<int>{};
        if (count_solver && odd_twins.empty() && relay_stage == 0 && diag_skip.empty() && len_mode != 0 &&
            counts_elsewhere(h, sym, tgt, q, pair_price, mis_w)) return true;
        Milp M;
        for (int a = 0; a < na; ++a) {                                          // n_a
            if (relay_stage == 2 && int(warm_cnt.size()) == na) M.var(0.0, std::max(1, warm_cnt[size_t(a)] - relay_win), warm_cnt[size_t(a)] + relay_win, true);
            else M.var(0.0, 1, kInf, true);
        }
        // length term per arc: len_mode 0 = |n - t|, 1 = (n - t)^2 (paper), 2 = (n - t)^2 / t (a short side
        // off by 2 cells costs more than a long one). Squared spreads a chain's error over many arcs; the
        // L1 term let a few arcs take it all (cell sizes 0.2x..3x the median on the orc, 2026-12-02).
        for (int a = 0; a < na; ++a) M.var(len_mode == 0 ? 1.0 : 0.0, 0, kInf, false);   // |n - t| (len_mode 0)
        std::map<int, int> qoff;
        for (int r : q.order) {
            size_t n = q.sides[size_t(r)].size();
            if (n == 4) continue;
            qoff[r] = int(M.c.size());
            for (size_t i = 0; i < n; ++i) M.var(0.0, 1, kInf, relay_stage != 1);   // spokes
        }
        std::vector<int> rt;
        if (pair_price >= 0) rt = region_twins();
        std::map<int, int> moff;
        const double BIG = 400.0;
        for (int r : q.order) {
            if (pair_price < 0 || q.sides[size_t(r)].size() != 4 || banned.count(r)) continue;
            if (!rt.empty() && rt[size_t(r)] == r && !self_sym_pairs) continue;
            int o = int(M.c.size()); moff[r] = o;
            M.var(pair_price, 0, 1, true);                                       // m: pair taken
            for (int k = 0; k < 4; ++k) M.var(0.0, 0, 0, false);                 // unused slots
            M.var(0.0, -BIG, kInf, true);                                        // k: parity
            M.var(mis_w, 0, kInf, false); M.var(mis_w, 0, kInf, false);          // u1, u2 >= |d|
            M.var(0.0, 0, kInf, false);                                          // spare
        }
        using Co = std::vector<std::pair<int, double>>;
        std::vector<std::pair<int, int>> soft_vars;     // (region, slack var)
        auto side_co = [&](const Side& sd, double s) { Co c; for (const auto& e : sd) c.push_back({e.first, s}); return c; };
        auto cat = [](Co a, const Co& b) { a.insert(a.end(), b.begin(), b.end()); return a; };
        for (int r : q.order) {
            if (diag_skip.count(r)) continue;
            const auto& sides = q.sides[size_t(r)];
            size_t n = sides.size();
            if (n == 4) {
                Co D[2];
                for (int k = 0; k < 2; ++k) D[k] = cat(side_co(sides[size_t(k)], 1), side_co(sides[size_t(k + 2)], -1));
                auto it = moff.find(r);
                if (it == moff.end()) {
                    for (int k = 0; k < 2; ++k) {
                        std::map<int, double> s; for (auto& e : D[k]) s[e.first] += e.second;
                        bool any = false; for (auto& e : s) any |= e.second != 0.0;
                        if (!any) continue;
                        if (soft_w > 0) {
                            int sp = M.var(soft_w, 0, kInf, false), sn = M.var(soft_w, 0, kInf, false);
                            soft_vars.push_back({r, sp}); soft_vars.push_back({r, sn});
                            M.row(cat(D[k], {{sp, -1}, {sn, 1}}), 0, 0);
                        } else M.row(D[k], 0, 0);
                    }
                    continue;
                }
                int o = it->second, m_ = o, k_ = o + 5, u[2] = {o + 6, o + 7};
                auto neg = [](Co c) { for (auto& e : c) e.second = -e.second; return c; };
                for (int k = 0; k < 2; ++k) {
                    M.row(cat(D[k], {{m_, -BIG}}), -kInf, 0); M.row(cat(neg(D[k]), {{m_, -BIG}}), -kInf, 0);    // d = 0 unless m
                    M.row(cat(D[k], {{u[k], -1}}), -kInf, 0); M.row(cat(neg(D[k]), {{u[k], -1}}), -kInf, 0);    // u >= |d|
                }
                M.row(cat(cat(D[0], D[1]), {{k_, -2}}), 0, 0);                                                 // d1 + d2 even
                for (const auto& sd : sides)                    // turning rows need room: mismatch below every side
                    M.row(cat(side_co(sd, -1), {{u[0], 1}, {u[1], 1}, {m_, BIG}}), -kInf, BIG - 1);
            } else {
                int o = qoff[r];
                for (size_t i = 0; i < n; ++i) {
                    Co c = cat(side_co(sides[i], 1), {{o + int((i + n - 1) % n), -1}, {o + int((i + 1) % n), -1}});
                    if (soft_w > 0) {
                        int sp = M.var(soft_w, 0, kInf, false), sn = M.var(soft_w, 0, kInf, false);
                        soft_vars.push_back({r, sp}); soft_vars.push_back({r, sn});
                        c.push_back({sp, -1}); c.push_back({sn, 1});
                    }
                    M.row(c, 0, 0);
                }
            }
        }
        for (const auto& kv : qoff) {
            size_t n = q.sides[size_t(kv.first)].size();
            for (size_t i = 0; i < n; ++i)
                for (size_t j = 0; j < n; ++j)
                    if (i != j) M.row({{kv.second + int(i), spoke_ratio}, {kv.second + int(j), -1}}, 0, kInf);
        }
        for (int a = 0; a < na; ++a) {
            if (len_mode == 0) {
                M.row({{a, 1}, {na + a, -1}}, -kInf, tgt[size_t(a)]);
                M.row({{a, -1}, {na + a, -1}}, -kInf, -tgt[size_t(a)]);
                continue;
            }
            // d^2 through breakpoints 0 1 2 3 5 8 13 20 (exact there; slope 50 beyond, the old 20..30 chord), as stepped segments:
            // n - t = sum(up) - sum(down), each segment priced by its slope; convex, so the solve fills them in
            // order. Same cost as chord rows (max of chords) but columns, not 16 rows per arc: 23 s -> ? s a solve
            // on the orc (2026-12-02).
            static const int B[] = {0, 1, 2, 3, 5, 8, 13, 20};
            const double wa = len_mode == 2 ? 1.0 / std::max(tgt[size_t(a)], 1.0) : 1.0;
            Co row{{a, 1.0}};
            for (size_t b = 0; b < sizeof B / sizeof B[0]; ++b) {
                const bool last = b + 1 == sizeof B / sizeof B[0];
                const double w = last ? kInf : double(B[b + 1] - B[b]);
                const double slope = double(B[b] + (last ? 30 : B[b + 1]));
                const int up = M.var(wa * slope, 0, w, false), dn = M.var(wa * slope, 0, w, false);
                row.push_back({up, -1.0}); row.push_back({dn, 1.0});
            }
            M.row(row, tgt[size_t(a)], tgt[size_t(a)]);
        }
        if (sym && !S.tw.empty()) {
            std::vector<int> atw = arc_twin_map();
            for (int a = 0; a < na; ++a) if (atw[size_t(a)] > a) M.row({{a, 1}, {atw[size_t(a)], -1}}, 0, 0);
            // a 3-/5-sided region that is its own mirror image: mirrored spokes equal
            std::vector<int> rt_ = region_twins();
            for (const auto& kv : qoff) {
                int r = kv.first; if (rt_[size_t(r)] != r) continue;
                const auto& sides = q.sides[size_t(r)];
                std::unordered_map<int, int> side_of;
                for (size_t i = 0; i < sides.size(); ++i) for (const auto& e : sides[i]) side_of[e.first] = int(i);
                for (size_t i = 0; i < sides.size(); ++i) {
                    auto it = side_of.find(atw[size_t(sides[i][0].first)]);
                    if (it != side_of.end() && it->second > int(i))
                        M.row({{kv.second + int(i), 1}, {kv.second + it->second, -1}}, 0, 0);
                }
            }
        }
        std::vector<double> x;
        std::vector<std::pair<int, double>> hint;
        if (int(warm_cnt.size()) == na) for (int a = 0; a < na; ++a) hint.push_back({a, double(warm_cnt[size_t(a)])});
        if (!M.solve(x, mip_gap, mip_time, &hint)) {
            if (!diag_skip.empty() || relay_stage) return false;
            // out of time is not "no answer": the fallbacks below would each run out of time too (chameleon at
            // R320, 2026-12-02: 4 x 60 s and the plain merge kept)
            if (M.out_of_time) { std::printf("cell counts: no answer in time\n"); return false; }
            if (sym && !S.tw.empty()) {
                // say why: a region whose sides don't map onto its twin's (corners or nodes placed one-sided)
                const std::vector<int>& odd = odd_twins; const std::vector<int> rt_ = region_twins();
                if (!odd.empty() || pair_price >= 0) {
                    std::printf("cell counts: no mirrored answer, solving unmirrored (%zu regions don't mirror their twin's sides:", odd.size());
                    for (size_t i = 0; i < odd.size() && i < 6; ++i) std::printf(" %d/%d", odd[i], rt_[size_t(odd[i])]);
                    std::printf(")\n");
                    return quantize(h, false, pair_price, q, mis_w);
                }
            }
            // facing sides can't all match (a corner one node off: sharkface's fin-tip ring, 2026-12-02): let a
            // 4-sided patch take a 3/5 pole pair where it must, priced so it's only where it must
            if (pair_price < 0) {
                std::printf("cell counts: facing sides can't all match, allowing 3/5 pairs\n");
                const bool ok = quantize(h, sym, kPairLastResort, q, mis_w);
                if (ok) std::printf("cell counts: %zu patches took a 3/5 pair\n", mismatched.size());
                return ok;
            }
            std::printf("cell count solve failed\n"); return false;
        }
        q.cnt.resize(size_t(na));
        for (int a = 0; a < na; ++a) q.cnt[size_t(a)] = int(std::lround(x[size_t(a)]));
        // the next solve's start (the size-fit round after this one); daac568 lost this line, and every round
        // after the first searched cold again: meathead round 2 16 s -> 2.6 s with it (2026-12-03)
        if (relay_stage == 0) warm_cnt = q.cnt;
        q.spokes.clear();
        for (const auto& kv : qoff) {
            std::vector<int> s;
            for (size_t i = 0; i < q.sides[size_t(kv.first)].size(); ++i) s.push_back(int(std::lround(x[size_t(kv.second) + i])));
            q.spokes[kv.first] = s;
        }
        mismatched.clear();
        for (const auto& kv : moff) if (x[size_t(kv.second)] > 0.5) mismatched.push_back(kv.first);
        soft_miss.assign(size_t(nreg), 0.0);
        for (const auto& sv : soft_vars) soft_miss[size_t(sv.first)] += std::round(x[size_t(sv.second)]);
        return true;
    }

    // ---- corners: which sectors are corners (1 quad) and which run straight (2) ------
    bool solve_corners_fast(double pole_price, bool sym, double h, double mid_price, double round_min,
                            double round_max, double short_price) {
        const int ns = int(sec.size()), nn = int(nodes.size());
        std::vector<int> regs;
        for (int r = 0; r < nreg; ++r) if (!loops[size_t(r)].empty()) regs.push_back(r);
        const int nr = int(regs.size());
        std::map<int, int> rix; for (int q = 0; q < nr; ++q) rix[regs[size_t(q)]] = q;
        std::vector<double> tgt = arc_targets(h);
        struct Short { int p, n; double price; };
        std::vector<Short> shorts;
        for (int r : loop_order) {
            const auto& ll = loops[size_t(r)];
            if (ll.size() != 1) { std::printf("region %d still has a hole\n", r); return false; }
            const auto& loop = ll[0];
            for (size_t t = 0; t < loop.size(); ++t) {
                int p = loop[t], n_ = loop[(t + 1) % loop.size()];
                int a = sec[size_t(p)].out_a;
                if (p != n_ && tgt[size_t(a)] < 2.0) shorts.push_back({p, n_, short_price * (2.0 - tgt[size_t(a)])});
            }
        }
        Milp M;
        const int ox = 0, op = ns, oz = ns + nn, oy = ns + nn + 3 * nr;
        for (int i = 0; i < ns; ++i) {
            double a = sec[size_t(i)].ang;
            M.var(((a - 90.0) / 90.0) * ((a - 90.0) / 90.0) - ((a - 180.0) / 90.0) * ((a - 180.0) / 90.0), 0, 1, true);
        }
        for (int i = 0; i < nn; ++i) M.var(pole_price, 0, 1, true);
        std::vector<double> ra = region_area(), per(size_t(nreg), 0.0);
        for (const auto& a : arcs) { per[size_t(a.regs[0])] += a.len; per[size_t(a.regs[1])] += a.len; }
        roundness.assign(size_t(nreg), 0.0);
        for (int r = 0; r < nreg; ++r) roundness[size_t(r)] = 4.0 * std::sqrt(ra[size_t(r)]) / std::max(per[size_t(r)], 1e-9);
        ngon_ok.clear();
        for (int q = 0; q < nr; ++q) {
            int r = regs[size_t(q)];
            bool ok = !(roundness[size_t(r)] < round_min || roundness[size_t(r)] > round_max || ra[size_t(r)] < 16 * h * h);
            M.var(mid_price, 0, ok ? 1 : 0, true); M.var(0.0, 0, 1, true); M.var(mid_price, 0, ok ? 1 : 0, true);
            if (ok) ngon_ok.insert(r);
        }
        for (const auto& s : shorts) M.var(s.price, 0, 1, true);
        for (int r : loop_order) {
            int q = rix[r];
            M.row({{oz + 3 * q, 1}, {oz + 3 * q + 1, 1}, {oz + 3 * q + 2, 1}}, 1, 1);
            std::vector<std::pair<int, double>> co;
            for (int i : loops[size_t(r)][0]) co.push_back({ox + i, 1});
            for (int t = 0; t < 3; ++t) co.push_back({oz + 3 * q + t, -double(3 + t)});
            M.row(co, 0, 0);
        }
        for (int qn = 0; qn < nn; ++qn) {
            const auto& ss = node_sec[nodes[size_t(qn)]];
            double base = 2.0 * double(ss.size());
            std::vector<std::pair<int, double>> c1, c2;
            for (int i : ss) { c1.push_back({ox + i, -1}); c2.push_back({ox + i, 1}); }
            c1.push_back({op + qn, -12}); c2.push_back({op + qn, -12});
            M.row(c1, -kInf, 4 - base); M.row(c2, -kInf, base - 4);
        }
        for (size_t j = 0; j < shorts.size(); ++j)
            M.row({{oy + int(j), 1}, {ox + shorts[j].p, -1}, {ox + shorts[j].n, -1}}, -1, kInf);
        if (sym && !S.tw.empty()) {
            std::vector<int> tw = sector_twins();
            for (int i = 0; i < ns; ++i) if (tw[size_t(i)] > i) M.row({{ox + i, 1}, {ox + tw[size_t(i)], -1}}, 0, 0);
        }
        std::vector<double> x;
        if (!M.solve(x, 0.02, 60.0)) { std::printf("corner solve failed\n"); return false; }
        for (int i = 0; i < ns; ++i) sec[size_t(i)].k = x[size_t(ox + i)] > 0.5 ? 1 : 2;
        return true;
    }

    double strain(int i) const {
        double a = sec[size_t(i)].ang;
        double d = sec[size_t(i)].k == 1 ? (a - 90.0) / 90.0 : (a - 180.0) / 90.0;
        return d * d;
    }
    int corners_of(int r) const {
        int n = 0; for (int i : loops[size_t(r)][0]) n += sec[size_t(i)].k == 1; return n;
    }
    int node_poles() const {
        int n = 0;
        for (int v : nodes) { int s = 0; for (int i : node_sec.at(v)) s += sec[size_t(i)].k; n += s != 4; }
        return n;
    }

    // local search: slide a corner (and its twin) along its region's border, keep it when the
    // whole layout scores better by the real cell counts
    // pair_price: used only when the starting layout has no answer with every patch's facing
    // sides equal (then nothing scores and the repair can't move): layouts are scored with
    // 3/5 pairs allowed instead, each pair counted as its two poles.
    double improve_corners(double h, double pole_price, double len_w, int max_eval, bool sym, double mid_price,
                           double pair_price = -1.0) {
        auto t0 = std::chrono::steady_clock::now();
        std::vector<double> tgt = arc_targets(h);
        std::vector<int> twin;
        if (sym && !S.tw.empty()) twin = sector_twins();
        std::vector<double> dev(arcs.size(), 0.0);
        double use_pp = -1.0, miss = 0.0;
        // scores layout L (this one, or a worker's copy that differs only in which sectors are corners)
        auto score_on = [&](Layout& L, std::vector<double>& dv, double& ms) -> double {
            Quant q;
            if (!L.quantize(h, sym, use_pp, q)) return kInf;
            ms = 0; for (double m : L.soft_miss) ms += m;
            dv.resize(L.arcs.size());
            double mis = 0;
            for (size_t a = 0; a < L.arcs.size(); ++a) { dv[a] = std::fabs(q.cnt[a] - tgt[a]); mis += dv[a]; }
            double poles = L.node_poles();
            int odd = 0; for (int r : L.loop_order) odd += L.corners_of(r) != 4;
            poles += mid_price * odd / std::max(pole_price, 1e-9);
            if (use_pp > 0) poles += 2.0 * double(L.mismatched.size());
            double st = 0; for (int i = 0; i < int(L.sec.size()); ++i) st += L.strain(i);
            return st + pole_price * poles + len_w * mis + L.soft_w * ms;
        };
        auto score = [&](std::vector<double>& dv) -> double { return score_on(*this, dv, miss); };
        double best = score(dev); int n_eval = 1, n_mov = 0;
        if (best == kInf && pair_price > 0) {         // slow: scores with 3/5 pairs (kept for comparison)
            std::printf("corner repair: no answer with equal facing sides, scoring with 3/5 pairs allowed\n");
            use_pp = pair_price; best = score(dev); n_eval++;
        }
        if (best == kInf) {
            // No answer with every patch's facing sides equal: let sides miss at a steep price per
            // cell, so the repair has something to push down. Layouts with an exact answer never
            // get here and score as before.
            soft_w = 10.0; best = score(dev); n_eval++;
            std::printf("corner repair: no answer with equal facing sides; soft sides, %g cells off\n", miss);
        }
        std::vector<double> rsoft = soft_miss;
        double mis0 = 0; for (double d : dev) mis0 += d;
        std::printf("corner repair: start score %.2f, misfit %.1f\n", best, mis0); std::fflush(stdout);
        std::vector<int> sec_reg(sec.size(), -1);
        for (int r : loop_order) for (int i : loops[size_t(r)][0]) sec_reg[size_t(i)] = r;
        // workers: copies of this layout, each scores one candidate move at a time
#ifdef __EMSCRIPTEN__
        const int nw = 1;
#else
        const int nw = int(std::min(std::max(1u, std::thread::hardware_concurrency()), 16u));
#endif
        std::vector<Layout> W(size_t(nw), *this);
        using Move = std::vector<std::pair<int, int>>;
        auto moves = [&](int r) {
            const auto& loop = loops[size_t(r)][0]; int m = int(loop.size());
            std::vector<Move> out;
            bool ng = ngon_ok.count(r) > 0;
            for (int t = 0; t < m; ++t) {
                int i = loop[size_t(t)];
                if (sec[size_t(i)].k != 1) continue;
                for (int d : {-1, 1, -2, 2}) {
                    int j = loop[size_t(((t + d) % m + m) % m)];
                    if (sec[size_t(j)].k != 1 && j != i) out.push_back({{i, 2}, {j, 1}});
                }
                if (ng) out.push_back({{i, 2}});
            }
            if (ng) for (int i : loop) if (sec[size_t(i)].k != 1) out.push_back({{i, 1}});
            return out;
        };
        auto valid = [&](const std::set<int>& touched) {
            for (int r : touched) {
                int nk = corners_of(r);
                if (nk != 4 && !(ngon_ok.count(r) && (nk == 3 || nk == 5))) return false;
            }
            return true;
        };
        bool improved = true;
        while (improved && n_eval < max_eval) {
            improved = false;
            // regions ranked by how badly their sides miss their targets (ties: first seen)
            std::vector<std::pair<int, double>> rmis; std::map<int, size_t> at;
            for (size_t ai = 0; ai < arcs.size(); ++ai)
                for (int r : arcs[ai].regs) {
                    auto it = at.find(r);
                    if (it == at.end()) { at[r] = rmis.size(); rmis.push_back({r, dev[ai]}); }
                    else rmis[it->second].second += dev[ai];
                }
            if (soft_w > 0)                                // missed sides first
                for (auto& rm : rmis) if (size_t(rm.first) < rsoft.size()) rm.second += 1000.0 * rsoft[size_t(rm.first)];
            std::stable_sort(rmis.begin(), rmis.end(), [](const auto& a, const auto& b) { return a.second > b.second; });
            for (const auto& rm : rmis) {
                if (rm.second < 1.0 || improved) break;
                // the region's valid moves, each with its twin's
                std::vector<Move> cands;
                for (Move mv : moves(rm.first)) {
                    for (size_t q = 0, n0 = mv.size(); q < n0; ++q) {
                        int x = mv[q].first;
                        if (twin.empty() || twin[size_t(x)] < 0 || twin[size_t(x)] == x) continue;
                        bool there = false; for (const auto& e : mv) there |= e.first == twin[size_t(x)];
                        if (!there) mv.push_back({twin[size_t(x)], mv[q].second});
                    }
                    Move old; for (const auto& e : mv) old.push_back({e.first, sec[size_t(e.first)].k});
                    for (const auto& e : mv) sec[size_t(e.first)].k = e.second;
                    std::set<int> touched; for (const auto& e : mv) touched.insert(sec_reg[size_t(e.first)]);
                    bool ok = valid(touched);
                    for (const auto& e : old) sec[size_t(e.first)].k = e.second;
                    if (ok) cands.push_back(mv);
                }
                // scored a batch at a time on the workers; the first improving move in order wins,
                // the same pick a one-by-one search makes
                for (size_t c0 = 0; c0 < cands.size() && !improved; c0 += size_t(nw)) {
                    const size_t c1 = std::min(cands.size(), c0 + size_t(nw));
                    std::vector<double> scs(c1 - c0, kInf), mss(c1 - c0, 0.0);
                    std::vector<std::vector<double>> dvs(c1 - c0), sms(c1 - c0);
                    auto job = [&](size_t w) {
                        Layout& L = W[w];
                        for (size_t i = 0; i < sec.size(); ++i) L.sec[i].k = sec[i].k;
                        L.soft_w = soft_w;
                        for (const auto& e : cands[c0 + w]) L.sec[size_t(e.first)].k = e.second;
                        scs[w] = score_on(L, dvs[w], mss[w]);
                        sms[w] = L.soft_miss;
                    };
#ifdef __EMSCRIPTEN__
                    for (size_t w = 0; w < c1 - c0; ++w) job(w);
#else
                    std::vector<std::thread> pool;
                    for (size_t w = 0; w < c1 - c0; ++w) pool.emplace_back(job, w);
                    for (auto& th : pool) th.join();
#endif
                    n_eval += int(c1 - c0);
                    size_t hit = c1 - c0;
                    for (size_t w = 0; w < c1 - c0; ++w) if (scs[w] < best - 1e-6) { hit = w; break; }
                    if (hit == c1 - c0) continue;
                    for (const auto& e : cands[c0 + hit]) sec[size_t(e.first)].k = e.second;
                    double sc = scs[hit]; std::vector<double> dv = dvs[hit];
                    miss = mss[hit]; soft_miss = sms[hit];
                    {
                        best = sc; dev = dv; rsoft = soft_miss; improved = true; ++n_mov;
                        if (soft_w > 0 && miss == 0) {      // exact again: back to the faster hard scoring
                            soft_w = 0.0; rsoft.assign(rsoft.size(), 0.0);
                            std::vector<double> d2; double b2 = score(d2); ++n_eval;
                            if (b2 < kInf) { best = b2; dev = d2; std::printf("corner repair: facing sides all fit after %d moves\n", n_mov); }
                            else soft_w = 10.0;
                        }
                    }
                }
            }
        }
        double mis = 0; for (double d : dev) mis += d;
        double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        double left = 0; for (double m : rsoft) left += m;
        if (soft_w > 0) std::printf("corner repair: %g cells still off between facing sides (3/5 pairs take them)\n", left);
        soft_w = 0.0;
        std::printf("corner repair: %d moves, %d layouts scored, score %.2f, misfit %.1f, %.1f s\n", n_mov, n_eval, best, mis, secs);
        return best;
    }
};

// ---- chords.py: fill a four-sided patch with any side counts (sum even) ----------------
namespace chords {

struct V2 { double x, y; };
inline V2 operator+(V2 a, V2 b) { return {a.x + b.x, a.y + b.y}; }
inline V2 operator-(V2 a, V2 b) { return {a.x - b.x, a.y - b.y}; }
inline V2 operator*(V2 a, double s) { return {a.x * s, a.y * s}; }

const V2 CORNERS[4] = {{0, 0}, {1, 0}, {1, 1}, {0, 1}};
const V2 INWARD[4]  = {{0, 1}, {-1, 0}, {0, -1}, {1, 0}};

using N4 = std::array<int, 4>;
using Slot = std::pair<int, int>;                  // (side, slot)
using Chord = std::pair<Slot, Slot>;

struct Fill {
    std::vector<V2> UV;
    std::vector<std::array<int, 4>> Q;
    std::map<std::pair<int, int>, int> bnd;        // (side, index along side) -> point
    std::vector<int> val;
};

V2 slot_point(const N4& n, int k, int i) {
    V2 a = CORNERS[k], b = CORNERS[(k + 1) % 4];
    return a + (b - a) * ((i + 0.5) / n[size_t(k)]);
}

bool chord_plan(const N4& n, const N4& turn, const N4& offs, std::vector<Chord>& chords) {
    std::vector<std::set<int>> used(4);
    chords.clear();
    for (int k = 0; k < 4; ++k) {
        int t = turn[size_t(k)]; if (!t) continue;
        int k1 = (k + 1) % 4;
        for (int j = 0; j < t; ++j) {
            int sa = n[size_t(k)] - 1 - offs[size_t(k)] - j, sb = offs[size_t(k)] + j;
            if (sa < 0 || sb >= n[size_t(k1)] || used[size_t(k)].count(sa) || used[size_t(k1)].count(sb)) return false;
            used[size_t(k)].insert(sa); used[size_t(k1)].insert(sb);
            chords.push_back({{k, sa}, {k1, sb}});
        }
    }
    for (int k = 0; k < 2; ++k) {
        int k2 = k + 2;
        std::vector<int> a, b;
        for (int i = 0; i < n[size_t(k)]; ++i) if (!used[size_t(k)].count(i)) a.push_back(i);
        for (int i = 0; i < n[size_t(k2)]; ++i) if (!used[size_t(k2)].count(i)) b.push_back(i);
        std::reverse(b.begin(), b.end());                           // opposite side runs the other way
        if (a.size() != b.size()) return false;
        for (size_t i = 0; i < a.size(); ++i) chords.push_back({{k, a[i]}, {k2, b[i]}});
    }
    return true;
}

bool seg_x(V2 p, V2 q, V2 r, V2 s, double& t, double& u) {
    V2 d1 = q - p, d2 = s - r; double den = d1.x * d2.y - d1.y * d2.x;
    if (std::fabs(den) < 1e-14) return false;
    V2 w = r - p;
    t = (w.x * d2.y - w.y * d2.x) / den; u = (w.x * d1.y - w.y * d1.x) / den;
    return 1e-9 < t && t < 1 - 1e-9 && 1e-9 < u && u < 1 - 1e-9;
}

// opposite sides: straight; adjacent: an L, straight in from each slot, square to its side
std::vector<V2> chord_line(const N4& n, Slot a, Slot b) {
    V2 p = slot_point(n, a.first, a.second), q = slot_point(n, b.first, b.second);
    if (((a.first - b.first) % 2 + 2) % 2 == 0) return {p, q};
    V2 da = INWARD[a.first], db = INWARD[b.first], r = q - p;
    double det = da.x * (-db.y) - (-db.x) * da.y;               // [da, -db] s = r
    double s_ = (r.x * (-db.y) - (-db.x) * r.y) / det;
    return {p, p + da * s_, q};
}

// quad mesh dual to the chord arrangement; false if invalid
bool build(const N4& n, const std::vector<Chord>& chords, Fill& out) {
    const int m = int(chords.size());
    std::vector<std::vector<V2>> P(static_cast<size_t>(m));
    for (int i = 0; i < m; ++i) P[size_t(i)] = chord_line(n, chords[size_t(i)].first, chords[size_t(i)].second);
    std::vector<V2> X;
    std::vector<std::vector<std::pair<double, int>>> on(static_cast<size_t>(m));
    for (int i = 0; i < m; ++i)
        for (int j = i + 1; j < m; ++j)
            for (size_t si = 0; si + 1 < P[size_t(i)].size(); ++si)
                for (size_t sj = 0; sj + 1 < P[size_t(j)].size(); ++sj) {
                    double t, u;
                    if (!seg_x(P[size_t(i)][si], P[size_t(i)][si + 1], P[size_t(j)][sj], P[size_t(j)][sj + 1], t, u)) continue;
                    V2 pt = P[size_t(i)][si] + (P[size_t(i)][si + 1] - P[size_t(i)][si]) * t;
                    int c = int(X.size()); X.push_back(pt);
                    on[size_t(i)].push_back({double(si) + t, c}); on[size_t(j)].push_back({double(sj) + u, c});
                }
    for (const auto& o : on) if (o.empty()) return false;          // a chord crossing nothing
    std::vector<V2> nodes = X;
    std::map<std::pair<int, int>, int> bnode;
    for (int k = 0; k < 4; ++k)
        for (int i = 0; i < n[size_t(k)]; ++i) {
            V2 a = CORNERS[k], b = CORNERS[(k + 1) % 4];
            bnode[{k, i}] = int(nodes.size()); nodes.push_back(a + (b - a) * (double(i) / n[size_t(k)]));
        }
    std::map<std::pair<int, int>, int> slot_end;
    std::vector<std::array<int, 2>> endn(static_cast<size_t>(m));
    for (int ci = 0; ci < m; ++ci) {
        Slot e[2] = {chords[size_t(ci)].first, chords[size_t(ci)].second};
        for (int s = 0; s < 2; ++s) {
            endn[size_t(ci)][size_t(s)] = int(nodes.size());
            slot_end[e[s]] = int(nodes.size());
            nodes.push_back(slot_point(n, e[s].first, e[s].second));
        }
    }
    for (int ci = 0; ci < m; ++ci)
        for (size_t k = 1; k + 1 < P[size_t(ci)].size(); ++k) {
            on[size_t(ci)].push_back({double(k), int(nodes.size())}); nodes.push_back(P[size_t(ci)][k]);
        }
    std::vector<std::vector<int>> adj(nodes.size());
    auto link = [&](int a, int b) { adj[size_t(a)].push_back(b); adj[size_t(b)].push_back(a); };
    for (int ci = 0; ci < m; ++ci) {
        auto o = on[size_t(ci)]; std::sort(o.begin(), o.end());
        std::vector<int> seq{endn[size_t(ci)][0]};
        for (const auto& e : o) seq.push_back(e.second);
        seq.push_back(endn[size_t(ci)][1]);
        for (size_t i = 0; i + 1 < seq.size(); ++i) link(seq[i], seq[i + 1]);
    }
    std::vector<int> ring;
    for (int k = 0; k < 4; ++k)
        for (int i = 0; i < n[size_t(k)]; ++i) {
            ring.push_back(bnode[{k, i}]);
            auto it = slot_end.find({k, i});
            if (it == slot_end.end()) return false;
            ring.push_back(it->second);
        }
    for (size_t i = 0; i < ring.size(); ++i) link(ring[i], ring[(i + 1) % ring.size()]);
    // faces by walking: at each node turn to the next edge clockwise from the one we came in on
    const size_t nn = nodes.size();
    std::vector<int> off(nn + 1, 0);
    std::vector<std::vector<int>> order(nn);
    for (size_t v = 0; v < nn; ++v) {
        std::vector<std::pair<double, int>> a;
        for (int w : adj[v]) { V2 d = nodes[size_t(w)] - nodes[v]; a.push_back({std::atan2(d.y, d.x), w}); }
        std::stable_sort(a.begin(), a.end(), [](const auto& p, const auto& q) { return p.first < q.first; });
        for (const auto& e : a) order[v].push_back(e.second);
        off[v + 1] = off[v] + int(order[v].size());
    }
    auto he = [&](int a, int b) {
        const auto& o = order[size_t(a)];
        for (size_t i = 0; i < o.size(); ++i) if (o[i] == b) return off[size_t(a)] + int(i);
        return -1;
    };
    std::vector<int> face_of(static_cast<size_t>(off[nn]), -1);
    std::vector<std::vector<int>> faces;
    for (size_t v = 0; v < nn; ++v)
        for (int w : order[v]) {
            if (face_of[size_t(he(int(v), w))] >= 0) continue;
            std::vector<int> f; int a = int(v), b = w;
            while (true) {
                int h = he(a, b);
                if (face_of[size_t(h)] >= 0) break;
                face_of[size_t(h)] = int(faces.size()); f.push_back(a);
                const auto& o = order[size_t(b)];
                int i = 0; while (o[size_t(i)] != a) ++i;
                int nb = o[size_t((i - 1 + int(o.size())) % int(o.size()))];
                a = b; b = nb;
            }
            faces.push_back(f);
        }
    int outer = 0; double amin = kInf;
    for (size_t fi = 0; fi < faces.size(); ++fi) {
        const auto& f = faces[fi]; double ar = 0;
        for (size_t i = 0; i < f.size(); ++i) {
            V2 p = nodes[size_t(f[i])], q = nodes[size_t(f[(i + 1) % f.size()])];
            ar += p.x * q.y - q.x * p.y;
        }
        ar *= 0.5;
        if (ar < amin) { amin = ar; outer = int(fi); }
    }
    std::vector<int> fid(faces.size(), -1); int nf = 0;
    for (size_t fi = 0; fi < faces.size(); ++fi) if (int(fi) != outer) fid[fi] = nf++;
    out.UV.assign(size_t(nf), V2{0, 0});
    for (size_t fi = 0; fi < faces.size(); ++fi) {
        if (fid[fi] < 0) continue;
        V2 s{0, 0}; for (int v : faces[fi]) s = s + nodes[size_t(v)];
        out.UV[size_t(fid[fi])] = s * (1.0 / double(faces[fi].size()));
    }
    out.Q.clear();
    for (size_t c = 0; c < X.size(); ++c) {
        const auto& o = order[c];
        if (o.size() != 4) return false;
        std::array<int, 4> q;
        for (int k = 0; k < 4; ++k) {
            int f = face_of[size_t(he(int(c), o[size_t(k)]))];
            if (f < 0 || fid[size_t(f)] < 0) return false;
            q[size_t(k)] = fid[size_t(f)];
        }
        out.Q.push_back(q);
    }
    out.bnd.clear();
    for (const auto& kv : bnode) {
        int b = kv.second; std::set<int> fs;
        for (int w : adj[size_t(b)]) { int h = he(b, w); if (h >= 0 && face_of[size_t(h)] >= 0) fs.insert(face_of[size_t(h)]); }
        fs.erase(outer);
        if (fs.size() != 1) return false;
        out.bnd[kv.first] = fid[size_t(*fs.begin())];
    }
    for (int k = 0; k < 4; ++k) out.bnd[{k, n[size_t(k)]}] = out.bnd[{(k + 1) % 4, 0}];
    for (auto& q : out.Q) {                                         // counter-clockwise in the square
        V2 e1 = out.UV[size_t(q[1])] - out.UV[size_t(q[0])], e2 = out.UV[size_t(q[2])] - out.UV[size_t(q[0])];
        if (e1.x * e2.y - e1.y * e2.x < 0) std::reverse(q.begin(), q.end());
    }
    std::set<std::pair<int, int>> es;
    for (const auto& q : out.Q)
        for (int k = 0; k < 4; ++k) { int a = q[size_t(k)], b = q[size_t((k + 1) % 4)]; es.insert({std::min(a, b), std::max(a, b)}); }
    out.val.assign(out.UV.size(), 0);
    for (const auto& e : es) { out.val[size_t(e.first)]++; out.val[size_t(e.second)]++; }
    return true;
}

// (bad border points, interior pole weight, how far poles sit from the middle)
std::tuple<int, int, double> score(const Fill& f) {
    std::vector<char> isb(f.UV.size(), 0), corner(f.UV.size(), 0);
    for (const auto& kv : f.bnd) { isb[size_t(kv.second)] = 1; if (kv.first.second == 0) corner[size_t(kv.second)] = 1; }
    int bad = 0, pw = 0; double spread = 0;
    for (size_t v = 0; v < f.UV.size(); ++v) {
        int val = f.val[v];
        if (corner[v] && val != 2) ++bad;
        if (isb[v] && !corner[v] && val != 3) ++bad;
        if (val != 4 && !isb[v]) {
            pw += (val - 4) * (val - 4);
            spread += std::max(std::fabs(f.UV[v].x - 0.5), std::fabs(f.UV[v].y - 0.5));
        }
    }
    return {bad, pw, spread};
}

// turning-chord counts that leave the straight chords balanced, fewest first
std::vector<N4> turn_options(const N4& n) {
    int d1 = n[0] - n[2], d2 = n[1] - n[3];
    if ((d1 + d2) % 2) return {};
    int D = std::abs(d1) + std::abs(d2) + 1;
    std::vector<std::tuple<int, int, N4>> out;
    for (int t0 = 0; t0 < D; ++t0)
        for (int t1 = 0; t1 < D; ++t1) {
            N4 t{t0, t1, t0 - (d1 + d2) / 2, t1 + (d1 - d2) / 2};
            if (*std::min_element(t.begin(), t.end()) < 0) continue;
            bool ok = true;
            for (int k = 0; k < 4; ++k) if (n[size_t(k)] - t[size_t(k)] - t[size_t((k + 3) % 4)] < 0) ok = false;
            if (!ok) continue;
            int nz = 0, sum = 0; for (int x : t) { nz += x != 0; sum += x; }
            out.push_back({nz, sum, t});
        }
    std::sort(out.begin(), out.end());
    std::vector<N4> r; for (const auto& e : out) r.push_back(std::get<2>(e));
    return r;
}

struct Best { bool ok = false; Fill fill; N4 turn{}, offs{}; };

// best chord fill for side counts n; sym = mirrored corner map of a self-mirrored patch (or -1s)
const Best& fill_patch(const N4& n, const N4& sym, bool has_sym, int max_turn_sets = 3, int steps = 11) {
    static std::map<std::pair<N4, N4>, Best> cache;
    N4 skey = has_sym ? sym : N4{-1, -1, -1, -1};
    auto key = std::make_pair(n, skey);
    auto it = cache.find(key);
    if (it != cache.end()) return it->second;
    Best& best = cache[key];
    if ((n[0] + n[1] + n[2] + n[3]) % 2 || *std::min_element(n.begin(), n.end()) < 1) return best;
    std::vector<N4> tsets;
    if (n[0] == n[2] && n[1] == n[3]) tsets = {N4{0, 0, 0, 0}};
    else tsets = turn_options(n);
    if (has_sym) {
        std::vector<N4> f;
        for (const auto& t : tsets) {
            bool ok = true; for (int k = 0; k < 4; ++k) if (t[size_t(k)] != t[size_t(sym[size_t(k)])]) ok = false;
            if (ok) f.push_back(t);
        }
        tsets = f;
    }
    if (int(tsets.size()) > max_turn_sets) tsets.resize(size_t(max_turn_sets));
    std::tuple<int, int, double> bs{0, 0, 0.0};
    for (const auto& t : tsets) {
        int lim[4] = {0, 0, 0, 0};
        for (int k = 0; k < 4; ++k) if (t[size_t(k)]) lim[k] = std::max(1, std::min(n[size_t(k)], n[size_t((k + 1) % 4)]) - t[size_t(k)]);
        std::set<N4> tried;
        for (int s = 0; s < steps; ++s) {
            double f = s == steps - 1 ? 1.0 : s * (1.0 / (steps - 1));      // np.linspace
            N4 offs{0, 0, 0, 0};
            for (int k = 0; k < 4; ++k)
                if (t[size_t(k)]) offs[size_t(k)] = int(std::min<double>(lim[k], std::max(1.0, std::nearbyint(f * lim[k]))));
            if (!tried.insert(offs).second) continue;
            std::vector<Chord> ch;
            if (!chord_plan(n, t, offs, ch)) continue;
            Fill fl;
            if (!build(n, ch, fl)) continue;
            auto sc = score(fl);
            if (!best.ok || sc < bs) { bs = sc; best.ok = true; best.fill = fl; best.turn = t; best.offs = offs; }
        }
    }
    return best;
}

} // namespace chords

// ---- fill + relax -------------------------------------------------------------------
struct Filled {
    std::vector<V3> X;
    std::vector<std::array<int, 4>> Q;
    std::vector<int> qpatch;
    std::vector<int> cnt;
};

// One patch's own sculpt triangles flattened onto its fill domain (unit square, or a regular
// n-gon for 3/5 sides), so a fill point given in domain coordinates lands on the true surface,
// pocket walls and floor included. The fill used to blend the borders in 3D and snap to the
// nearest surface point; over a pocket the nearest point is the rim (goggs nostrils, 2026-12-02).
// Mean-value weights: always positive, so the flattening can't fold on a convex domain.
struct Chart {
    using V2 = chords::V2;
    bool ok = false;
    int iters = 0;
    double stretch0 = 0, stretch1 = 0;             // area-weighted stretch before / after the stretch rounds
    std::vector<int> tris;                         // sculpt faces
    std::vector<std::array<int, 3>> lt;            // their corners, local
    std::vector<V2> uv;                            // per local vertex
    double x0 = 0, y0 = 0, cs = 1; int gn = 1;     // bucket grid over the domain
    std::vector<int> bstart, bid;

    // border: (sculpt vertex, domain point) round the patch; false when the patch isn't a disc
    // bounded by exactly that loop (then the caller keeps the old placement)
    bool build(const Surf& S, const std::vector<int>& faces, const std::vector<std::pair<int, V2>>& border) {
        tris = faces;
        std::unordered_map<int, int> loc; loc.reserve(faces.size());
        std::vector<int> gv; std::vector<int> nfaces;
        lt.resize(faces.size());
        for (size_t i = 0; i < faces.size(); ++i)
            for (int k = 0; k < 3; ++k) {
                int v = S.F[size_t(faces[i])][size_t(k)];
                auto it = loc.find(v);
                if (it == loc.end()) { it = loc.emplace(v, int(gv.size())).first; gv.push_back(v); nfaces.push_back(0); }
                lt[i][size_t(k)] = it->second; nfaces[size_t(it->second)]++;
            }
        const size_t n = gv.size();
        uv.assign(n, V2{0, 0});
        std::vector<char> fixed(n, 0);
        V2 cen{0, 0};
        for (const auto& b : border) {
            auto it = loc.find(b.first);
            if (it == loc.end()) return false;
            int i = it->second;
            if (fixed[size_t(i)]) {
                V2 d = uv[size_t(i)] - b.second;
                if (d.x * d.x + d.y * d.y > 1e-18) return false;   // the loop passes here twice
                continue;
            }
            fixed[size_t(i)] = 1; uv[size_t(i)] = b.second;
        }
        size_t nfix = 0;
        for (size_t i = 0; i < n; ++i) if (fixed[i]) { cen = cen + uv[i]; ++nfix; }
        if (nfix < 3) return false;
        cen = cen * (1.0 / double(nfix));
        // a vertex off the loop must have all its triangles in the patch (else there's another border)
        for (size_t i = 0; i < n; ++i)
            if (!fixed[i] && nfaces[i] != S.vf_start[size_t(gv[i]) + 1] - S.vf_start[size_t(gv[i])]) return false;
        // Neighbour weights, flat, one entry per neighbour: each of an edge's two triangles adds its share, merged
        // here, so a solve round reads every neighbour once and in one run of memory (was a list per vertex with
        // each neighbour in it twice). iw: 1 / the vertex's weight total (0: it can't move).
        std::vector<int> nbo(n + 1, 0), nbi, at;
        std::vector<double> nbw, iw(n, 0.0);
        for (const auto& t : lt)
            for (int c = 0; c < 3; ++c) if (!fixed[size_t(t[size_t(c)])]) nbo[size_t(t[size_t(c)]) + 1] += 2;
        for (size_t i = 0; i < n; ++i) nbo[i + 1] += nbo[i];
        nbi.assign(size_t(nbo[n]), -1); nbw.assign(size_t(nbo[n]), 0.0); at.assign(nbo.begin(), nbo.end() - 1);
        auto add = [&](int i, int j, double w) {
            for (int k = nbo[size_t(i)]; k < at[size_t(i)]; ++k) if (nbi[size_t(k)] == j) { nbw[size_t(k)] += w; return; }
            nbi[size_t(at[size_t(i)])] = j; nbw[size_t(at[size_t(i)])] = w; at[size_t(i)]++;
        };
        for (const auto& t : lt)
            for (int c = 0; c < 3; ++c) {
                int i = t[size_t(c)], j = t[size_t((c + 1) % 3)], k = t[size_t((c + 2) % 3)];
                if (fixed[size_t(i)]) continue;
                const V3 P = S.V[size_t(gv[size_t(i)])];
                V3 a = S.V[size_t(gv[size_t(j)])] - P, b = S.V[size_t(gv[size_t(k)])] - P;
                double la = norm(a), lb = norm(b);
                if (!(la > 0 && lb > 0)) continue;
                double den = la * lb + dot(a, b), th = den > 1e-300 ? norm(cross(a, b)) / den : 1e6;   // tan(angle / 2)
                th = std::min(th, 1e6);
                add(i, j, th / la); add(i, k, th / lb);
            }
        {
            int o = 0;
            for (size_t i = 0; i < n; ++i) {
                const int a = nbo[i], b = at[i];
                nbo[i] = o;
                for (int k = a; k < b; ++k) { nbi[size_t(o)] = nbi[size_t(k)]; nbw[size_t(o)] = nbw[size_t(k)]; ++o; }
            }
            nbo[n] = o; nbi.resize(size_t(o)); nbw.resize(size_t(o));
        }
        auto totals = [&]() {
            for (size_t i = 0; i < n; ++i) {
                double w = 0;
                for (int k = nbo[i]; k < nbo[i + 1]; ++k) w += nbw[size_t(k)];
                iw[i] = w > 0 ? 1.0 / w : 0.0;
            }
        };
        totals();
        std::vector<int> inner;
        for (size_t i = 0; i < n; ++i) if (!fixed[i]) { inner.push_back(int(i)); uv[i] = cen; }
        // SOR; the factor is the textbook best for a grid this many points across
        std::vector<V2> start;
        // The factor backs off in small steps and the calmer one is kept for the stretch rounds: halving its excess
        // threw 1.97 down to 1.48, and every stretch round blew up from 1.97 again first (one 15k-point patch on a
        // 606k chameleon ran 13k rounds, 3 s a fill; small steps settle in ~3k, 2026-12-03).
        double om_keep = 0;
        auto solve = [&]() {
            const double D = std::max(2.0, std::sqrt(double(inner.size())) * 1.5);
            double om = 2.0 / (1.0 + std::sin(kPi / D)), last = kInf, best = kInf;
            if (om_keep > 0) om = std::min(om, om_keep);
            start.resize(inner.size());
            for (size_t k = 0; k < inner.size(); ++k) start[k] = uv[size_t(inner[k])];
            for (int it = 0; it < 20000; ++it, ++iters) {
                double md = 0;
                for (int i : inner) {
                    const double w = iw[size_t(i)];
                    if (!(w > 0)) continue;
                    double sx = 0, sy = 0;
                    for (int k = nbo[size_t(i)], k1 = nbo[size_t(i) + 1]; k < k1; ++k) {
                        const V2& u = uv[size_t(nbi[size_t(k)])];
                        sx += u.x * nbw[size_t(k)]; sy += u.y * nbw[size_t(k)];
                    }
                    V2& x = uv[size_t(i)];
                    const double dx = sx * w - x.x, dy = sy * w - x.y;
                    x.x += dx * om; x.y += dy * om;
                    md = std::max(md, std::fabs(dx) + std::fabs(dy));
                }
                if (md < 1e-9) break;
                // Blowing up: the weights aren't symmetric, so the factor can be too much for them, and the
                // steps then grow a few % a round, which the jump test below misses (two 15k-point patches on
                // a 606k chameleon ran to 1e118 and inf: 14 s of garbage a fill, 2026-12-03). Start over,
                // calmer; at 1 (plain Gauss-Seidel) positive weights always settle.
                if (!std::isfinite(md) || md > 100.0 * best) {
                    if (om <= 1.0) return false;
                    om = om < 1.05 ? 1.0 : 1.0 + 0.9 * (om - 1.0); om_keep = om;
                    for (size_t k = 0; k < inner.size(); ++k) uv[size_t(inner[k])] = start[k];
                    last = best = kInf;
                    continue;
                }
                best = std::min(best, md);
                if (it > 50 && md > last * 1.5 && om > 1.05) { om = 1.0 + 0.9 * (om - 1.0); om_keep = om; }   // not settling: calmer
                last = md;
            }
            return true;
        };
        if (!inner.empty()) {
            if (!solve()) return false;
            // Stretch rounds (Yoshizawa, Belyaev, Seidel 2004): a pocket flattens into a sliver of the
            // domain, so evenly spaced grid points skip it (goggs R128 nostrils: lids, fill alone).
            // Each round divides the weights towards a vertex by its stretch, giving squeezed parts
            // room, until the stretch stops falling.
            std::vector<double> sv(n), sw(n);
            auto stretch = [&]() {
                double a2 = 0, a3 = 0;
                for (size_t t = 0; t < lt.size(); ++t) {
                    const V2 &p = uv[size_t(lt[t][0])], &q = uv[size_t(lt[t][1])], &r = uv[size_t(lt[t][2])];
                    a2 += 0.5 * std::fabs((q.x - p.x) * (r.y - p.y) - (r.x - p.x) * (q.y - p.y));
                    a3 += S.farea[size_t(tris[t])];
                }
                const double sc = a2 > 0 ? std::sqrt(a3 / a2) : 1.0;   // domain scaled to the patch's true area
                std::fill(sv.begin(), sv.end(), 0.0); std::fill(sw.begin(), sw.end(), 0.0);
                double tot = 0, ta = 0;
                for (size_t t = 0; t < lt.size(); ++t) {
                    const int i0 = lt[t][0], i1 = lt[t][1], i2 = lt[t][2];
                    // a triangle with all three corners on the border (an ear where the border turns)
                    // is set by the border alone and flattens to a sliver: no round can help it, and
                    // its huge stretch would swamp the rest
                    if (fixed[size_t(i0)] && fixed[size_t(i1)] && fixed[size_t(i2)]) continue;
                    const double s1 = uv[size_t(i0)].x * sc, t1 = uv[size_t(i0)].y * sc, s2 = uv[size_t(i1)].x * sc, t2 = uv[size_t(i1)].y * sc,
                                 s3 = uv[size_t(i2)].x * sc, t3 = uv[size_t(i2)].y * sc;
                    const double A = 0.5 * ((s2 - s1) * (t3 - t1) - (s3 - s1) * (t2 - t1));
                    const double a = S.farea[size_t(tris[t])];
                    double st = 1e3;                                    // squashed flat: as stretched as allowed
                    if (std::fabs(A) > 1e-300) {
                        const V3 p1 = S.V[size_t(gv[size_t(i0)])], p2 = S.V[size_t(gv[size_t(i1)])], p3 = S.V[size_t(gv[size_t(i2)])];
                        const V3 Ss = (p1 * (t2 - t3) + p2 * (t3 - t1) + p3 * (t1 - t2)) * (1.0 / (2 * A));
                        const V3 St = (p1 * (s3 - s2) + p2 * (s1 - s3) + p3 * (s2 - s1)) * (1.0 / (2 * A));
                        st = std::min(1e3, std::sqrt(0.5 * (dot(Ss, Ss) + dot(St, St))));
                    }
                    tot += a * st * st; ta += a;
                    for (int v : lt[t]) { sv[size_t(v)] += a * st * st; sw[size_t(v)] += a; }
                }
                for (size_t i = 0; i < n; ++i) sv[i] = sw[i] > 0 ? std::sqrt(sv[i] / sw[i]) : 1.0;
                return ta > 0 ? std::sqrt(tot / ta) : 0.0;
            };
            stretch0 = stretch1 = stretch();
            for (int round = 0; round < 8; ++round) {
                std::vector<V2> keep_uv = uv; std::vector<double> keep_w = nbw, keep_iw = iw;
                for (int i : inner) for (int k = nbo[size_t(i)]; k < nbo[size_t(i) + 1]; ++k) nbw[size_t(k)] /= std::max(1e-3, sv[size_t(nbi[size_t(k)])]);
                totals();
                if (!solve()) { uv = keep_uv; nbw = keep_w; iw = keep_iw; break; }
                double s = stretch();
                if (!(s < stretch1 * 0.995)) { uv = keep_uv; nbw = keep_w; iw = keep_iw; break; }
                stretch1 = s;
            }
        }
        // bucket grid
        double x1 = -kInf, y1 = -kInf; x0 = kInf; y0 = kInf;
        for (const auto& p : uv) { x0 = std::min(x0, p.x); y0 = std::min(y0, p.y); x1 = std::max(x1, p.x); y1 = std::max(y1, p.y); }
        gn = std::max(1, std::min(128, int(std::sqrt(double(lt.size())))));
        cs = std::max(x1 - x0, y1 - y0) / gn + 1e-12;
        auto cell = [&](double x, double y, int& cx, int& cy) {
            cx = std::max(0, std::min(gn - 1, int((x - x0) / cs))); cy = std::max(0, std::min(gn - 1, int((y - y0) / cs)));
        };
        std::vector<std::vector<int>> bk(size_t(gn * gn));
        for (size_t i = 0; i < lt.size(); ++i) {
            double a0 = kInf, a1 = -kInf, b0 = kInf, b1 = -kInf;
            for (int v : lt[i]) { const V2& p = uv[size_t(v)]; a0 = std::min(a0, p.x); a1 = std::max(a1, p.x); b0 = std::min(b0, p.y); b1 = std::max(b1, p.y); }
            int cx0, cy0, cx1, cy1; cell(a0, b0, cx0, cy0); cell(a1, b1, cx1, cy1);
            for (int y = cy0; y <= cy1; ++y) for (int x = cx0; x <= cx1; ++x) bk[size_t(y * gn + x)].push_back(int(i));
        }
        bstart.assign(size_t(gn * gn + 1), 0);
        for (size_t c = 0; c < bk.size(); ++c) bstart[c + 1] = bstart[c] + int(bk[c].size());
        bid.clear(); bid.reserve(size_t(bstart.back()));
        for (const auto& b : bk) bid.insert(bid.end(), b.begin(), b.end());
        ok = true;
        return true;
    }
    // domain point -> surface point (the flattened triangle holding it, its weights on the 3D corners)
    SP eval(V2 p) const {
        int best = -1; double bm = -kInf, bb[3] = {1, 0, 0};
        auto test = [&](int i) {
            const V2 &a = uv[size_t(lt[size_t(i)][0])], &b = uv[size_t(lt[size_t(i)][1])], &c = uv[size_t(lt[size_t(i)][2])];
            V2 v0 = b - a, v1 = c - a, v2 = p - a;
            double den = v0.x * v1.y - v1.x * v0.y;
            if (std::fabs(den) < 1e-300) return;
            double w1 = (v2.x * v1.y - v1.x * v2.y) / den, w2 = (v0.x * v2.y - v2.x * v0.y) / den, w0 = 1 - w1 - w2;
            double m = std::min(w0, std::min(w1, w2));
            if (m > bm) { bm = m; best = i; bb[0] = w0; bb[1] = w1; bb[2] = w2; }
        };
        int cx = std::max(0, std::min(gn - 1, int((p.x - x0) / cs))), cy = std::max(0, std::min(gn - 1, int((p.y - y0) / cs)));
        for (int k = bstart[size_t(cy * gn + cx)]; k < bstart[size_t(cy * gn + cx) + 1]; ++k) test(bid[size_t(k)]);
        if (bm < -1e-9) for (int i = 0; i < int(lt.size()); ++i) test(i);
        SP s; if (best < 0) return s;
        s.f = tris[size_t(best)]; std::copy(bb, bb + 3, s.b); Surf::clamp_bary(s.b);
        return s;
    }
};

std::vector<int> unique_valence(const std::vector<std::array<int, 4>>& Q, size_t nv) {
    std::vector<uint64_t> es; es.reserve(Q.size() * 4);
    for (const auto& q : Q) for (int k = 0; k < 4; ++k) es.push_back(ekey(q[size_t(k)], q[size_t((k + 1) % 4)]));
    std::sort(es.begin(), es.end()); es.erase(std::unique(es.begin(), es.end()), es.end());
    std::vector<int> val(nv, 0);
    for (uint64_t e : es) { val[size_t(e >> 32)]++; val[size_t(e & 0xffffffffu)]++; }
    return val;
}
double quad_area(const std::vector<V3>& X, const std::array<int, 4>& q) {
    const V3 &a = X[size_t(q[0])], &b = X[size_t(q[1])], &c = X[size_t(q[2])], &d = X[size_t(q[3])];
    return 0.5 * (norm(cross(b - a, c - a)) + norm(cross(c - a, d - a)));
}

// Every patch a grid / middle-pole n-gon / row pattern, shared border points welded, then
// relaxed on the sculpt. False when the counts can't be solved.
bool fill(Layout& L, double h, int relax, bool sym, double area_w, double pair_price, Filled& out, bool verbose = true,
          bool relax_all = false) {
    const Surf& S = L.S;
    using V2 = chords::V2;
    // fill domains: the unit square for 4 sides (B[0] bottom, B[1] right, B[2] top, B[3] left, round
    // counter-clockwise, as grid() and the row patterns lay them), a regular n-gon otherwise
    auto dcorner = [](int n, int i) -> V2 {
        i %= n;
        if (n == 4) { static const V2 c4[4] = {{0, 0}, {1, 0}, {1, 1}, {0, 1}}; return c4[i]; }
        double a = 2.0 * kPi * i / n;
        return {std::cos(a), std::sin(a)};
    };
    auto dside = [&](int n, int k, double s) { V2 a = dcorner(n, k), b = dcorner(n, k + 1); return a + (b - a) * s; };
    std::vector<std::vector<int>> regf(size_t(L.nreg));
    for (size_t f = 0; f < S.F.size(); ++f) regf[size_t(L.reg[f])].push_back(int(f));
    for (;;) {                                   // a region with no row pattern gets banned, then retry
        L.mismatched.clear();
        Quant q;
        const auto tq0 = std::chrono::steady_clock::now();
        if (!L.quantize(h, sym, pair_price, q)) return false;
        if (verbose) std::printf("   [fill] cell counts %.1f s\n", std::chrono::duration<double>(std::chrono::steady_clock::now() - tq0).count());
        // every patch flattened onto its domain; a border vertex sits where its share of the side's
        // cells puts it, so border point i of a side lands exactly on domain point i / n
        std::vector<Chart> charts(size_t(L.nreg));
        // biggest first: a giant patch picked up last would leave every other thread idle while it ran
        std::vector<int> big(q.order);
        std::stable_sort(big.begin(), big.end(), [&](int a, int b) { return regf[size_t(a)].size() > regf[size_t(b)].size(); });
        par_each(int(big.size()), [&](int oi) {
            const int r = big[size_t(oi)];
            const auto& sides = q.sides[size_t(r)];
            const int n = int(sides.size());
            if (n < 3) return;
            std::vector<std::pair<int, V2>> border;
            for (int k = 0; k < n; ++k) {
                int nk = 0;
                for (const auto& e : sides[size_t(k)]) nk += q.cnt[size_t(e.first)];
                if (nk <= 0) return;
                int o = 0;
                for (const auto& e : sides[size_t(k)]) {
                    const Arc& a = L.arcs[size_t(e.first)]; const std::vector<double> d = cumlen(a.P);
                    const double len = d.back(); const int c = q.cnt[size_t(e.first)], np = int(a.path.size());
                    for (int p = 0; p < np; ++p) {
                        const int idx = e.second ? np - 1 - p : p;
                        const double t = e.second ? len - d[size_t(idx)] : d[size_t(idx)];
                        border.push_back({a.path[size_t(idx)], dside(n, k, (o + (len > 0 ? c * t / len : 0.0)) / nk)});
                    }
                    o += c;
                }
            }
            charts[size_t(r)].build(S, regf[size_t(r)], border);
        });
        if (verbose) {
            int nok = 0, mx = 0; double w0 = 0, w1 = 0, wa = 0, m0 = 0, m1 = 0;
            for (int r : q.order) {
                const Chart& c = charts[size_t(r)];
                nok += c.ok; mx = std::max(mx, c.iters);
                if (!c.ok) continue;
                double a = 0; for (int f : c.tris) a += S.farea[size_t(f)];
                w0 += a * c.stretch0; w1 += a * c.stretch1; wa += a; m0 = std::max(m0, c.stretch0); m1 = std::max(m1, c.stretch1);
            }
            std::printf("   [fill] patches flattened %d of %zu (most solve rounds %d), stretch %.3f -> %.3f (worst patch %.2f -> %.2f), %.1f s\n",
                        nok, q.order.size(), mx, wa > 0 ? w0 / wa : 0.0, wa > 0 ? w1 / wa : 0.0, m0, m1,
                        std::chrono::duration<double>(std::chrono::steady_clock::now() - tq0).count());
        }
        std::vector<V3> verts; std::vector<int> inner;
        std::vector<SP> sp;                       // each point as a spot on the sculpt (f < 0: not known yet)
        std::vector<V2> dom; std::vector<int> dom_r;   // its domain point in patch dom_r
        auto newv = [&](V3 p) { verts.push_back(p); sp.push_back(SP{}); dom.push_back(V2{0, 0}); dom_r.push_back(-1); return int(verts.size()) - 1; };
        auto newsp = [&](const SP& s) {
            if (s.f < 0) return newv(V3{});
            int id = newv(S.at(s)); sp[size_t(id)] = s; return id;
        };
        auto newdom = [&](const Chart* ch, V2 x, int r) {
            int id = newsp(ch->eval(x)); dom[size_t(id)] = x; dom_r[size_t(id)] = r; return id;
        };
        std::unordered_map<int, int> node_id;
        std::vector<std::vector<int>> arc_ids(L.arcs.size());
        for (size_t ai = 0; ai < L.arcs.size(); ++ai) {
            const Arc& a = L.arcs[ai]; std::vector<double> d = cumlen(a.P);
            int c = q.cnt[ai];
            for (int j = 0; j <= c; ++j) {
                if (j == 0 || j == c) {
                    int v = j == 0 ? a.path.front() : a.path.back();
                    auto it = node_id.find(v);
                    if (it == node_id.end()) it = node_id.emplace(v, newsp(S.at_vertex(v))).first;
                    arc_ids[ai].push_back(it->second);
                } else {
                    // placed once: exact, on the triangles round the path vertex it's beside (not
                    // round the nearest vertex, which in a narrow pocket can be on the far wall)
                    double t = j == c ? d.back() : j * (d.back() / c);
                    size_t k = size_t(std::max<long>(0, long(std::upper_bound(d.begin(), d.end(), t) - d.begin()) - 1));
                    k = std::min(k, d.size() - 1);
                    int seed = k + 1 < d.size() && d[k + 1] - t < t - d[k] ? a.path[k + 1] : a.path[k];
                    SP s = S.locate(interp(t, d, a.P), seed);
                    arc_ids[ai].push_back(s.f >= 0 ? newsp(s) : newv(S.project_exact(interp(t, d, a.P))));
                }
            }
        }
        std::vector<std::array<int, 4>> quads; std::vector<int> qpatch;
        auto grid = [&](const std::vector<int>& bot, const std::vector<int>& right, const std::vector<int>& top,
                        const std::vector<int>& left, int r, const Chart* ch) {
            int n = int(bot.size()) - 1, m = int(left.size()) - 1;
            std::vector<int> G(size_t((m + 1) * (n + 1)), -1);
            auto g = [&](int j, int i) -> int& { return G[size_t(j * (n + 1) + i)]; };
            for (int i = 0; i <= n; ++i) { g(0, i) = bot[size_t(i)]; g(m, i) = top[size_t(i)]; }
            for (int j = 0; j <= m; ++j) { g(j, n) = right[size_t(j)]; g(j, 0) = left[size_t(j)]; }
            if (ch) {
                for (const auto* b : {&bot, &right, &top, &left})
                    for (int id : *b) if (dom_r[size_t(id)] != r) ch = nullptr;
            }
            if (n > 1 && m > 1 && ch) {
                // Coons blend in the flat domain, then read off the sculpt
                const V2 b0 = dom[size_t(bot[0])], b1 = dom[size_t(bot[size_t(n)])];
                const V2 t0 = dom[size_t(top[0])], t1 = dom[size_t(top[size_t(n)])];
                for (int j = 1; j < m; ++j)
                    for (int i = 1; i < n; ++i) {
                        double u = double(i) / n, v = double(j) / m;
                        V2 x = dom[size_t(bot[size_t(i)])] * (1 - v) + dom[size_t(top[size_t(i)])] * v
                             + dom[size_t(left[size_t(j)])] * (1 - u) + dom[size_t(right[size_t(j)])] * u
                             - (b0 * ((1 - u) * (1 - v)) + b1 * (u * (1 - v)) + t0 * ((1 - u) * v) + t1 * (u * v));
                        int id = newdom(ch, x, r); inner.push_back(id); g(j, i) = id;
                    }
            } else if (n > 1 && m > 1) {
                const V3 b0 = verts[size_t(bot[0])], b1 = verts[size_t(bot[size_t(n)])];
                const V3 t0 = verts[size_t(top[0])], t1 = verts[size_t(top[size_t(n)])];
                std::vector<V3> Xi;
                for (int j = 1; j < m; ++j)
                    for (int i = 1; i < n; ++i) {
                        double u = double(i) / n, v = double(j) / m;
                        V3 x = (1 - v) * verts[size_t(bot[size_t(i)])] + v * verts[size_t(top[size_t(i)])]
                             + (1 - u) * verts[size_t(left[size_t(j)])] + u * verts[size_t(right[size_t(j)])]
                             - ((1 - u) * (1 - v) * b0 + u * (1 - v) * b1 + (1 - u) * v * t0 + u * v * t1);
                        Xi.push_back(x);
                    }
                for (int j = 1; j < m; ++j)
                    for (int i = 1; i < n; ++i) {
                        int id = newv(S.project(Xi[size_t((j - 1) * (n - 1) + (i - 1))])); inner.push_back(id); g(j, i) = id;
                    }
            }
            for (int j = 0; j < m; ++j)
                for (int i = 0; i < n; ++i) { quads.push_back({g(j, i), g(j, i + 1), g(j + 1, i + 1), g(j + 1, i)}); qpatch.push_back(r); }
        };
        auto rev = [](std::vector<int> v) { std::reverse(v.begin(), v.end()); return v; };
        auto ngon = [&](const std::vector<std::vector<int>>& B, const std::vector<int>& q_, int r, const Chart* ch) {
            int n = int(B.size());
            std::vector<int> mids(static_cast<size_t>(n));
            V3 c{};
            for (int i = 0; i < n; ++i) { mids[size_t(i)] = B[size_t(i)][size_t(q_[size_t((i + n - 1) % n)])]; c = c + verts[size_t(mids[size_t(i)])]; }
            if (ch) for (int m_ : mids) if (dom_r[size_t(m_)] != r) ch = nullptr;
            // flat: centre = the domain's centre, spokes straight in the domain
            int ctr = ch ? newdom(ch, V2{0, 0}, r) : newv(S.project(c * (1.0 / n)));
            inner.push_back(ctr);
            std::vector<std::vector<int>> spk(static_cast<size_t>(n));
            for (int i = 0; i < n; ++i) {
                std::vector<int> ids{mids[size_t(i)]};
                V3 m0 = verts[size_t(mids[size_t(i)])], cc = verts[size_t(ctr)];
                const V2 d0 = dom[size_t(mids[size_t(i)])], dc = dom[size_t(ctr)];
                for (int t = 1; t < q_[size_t(i)]; ++t) {
                    const double f = double(t) / q_[size_t(i)];
                    ids.push_back(ch ? newdom(ch, d0 + (dc - d0) * f, r) : newv(S.project(m0 + (cc - m0) * f)));
                    inner.push_back(ids.back());
                }
                ids.push_back(ctr); spk[size_t(i)] = ids;
            }
            for (int i = 0; i < n; ++i) {
                int a_i = q_[size_t((i + n - 1) % n)];
                std::vector<int> bot(B[size_t(i)].begin(), B[size_t(i)].begin() + a_i + 1);
                std::vector<int> lf = rev(B[size_t((i + n - 1) % n)]); lf.resize(size_t(q_[size_t(i)] + 1));
                grid(bot, spk[size_t(i)], spk[size_t((i + n - 1) % n)], lf, r, ch);
            }
        };
        std::set<int> mis(L.mismatched.begin(), L.mismatched.end());
        std::map<int, std::pair<std::vector<std::array<int, 4>>, std::set<int>>> done;
        std::vector<int> rt; if (!mis.empty()) rt = L.region_twins();
        L.split_poles.clear();
        bool retry = false;
        for (int r : q.order) {
            const auto& sides = q.sides[size_t(r)];
            std::vector<std::vector<int>> B;
            for (const auto& side : sides) {
                std::vector<int> ids;
                for (const auto& e : side) {
                    std::vector<int> seq = arc_ids[size_t(e.first)];
                    if (e.second) std::reverse(seq.begin(), seq.end());
                    ids.insert(ids.end(), seq.begin() + (ids.empty() ? 0 : 1), seq.end());
                }
                B.push_back(ids);
            }
            int n = int(B.size());
            const Chart* ch = n >= 3 && charts[size_t(r)].ok ? &charts[size_t(r)] : nullptr;
            if (ch)
                for (int k = 0; k < n; ++k) {
                    const auto& b = B[size_t(k)]; const int nk = int(b.size()) - 1;
                    for (int i = 0; i <= nk; ++i) { dom[size_t(b[size_t(i)])] = dside(n, k, double(i) / nk); dom_r[size_t(b[size_t(i)])] = r; }
                }
            if (n == 4 && mis.count(r)) {
                int tw = rt.empty() ? -1 : rt[size_t(r)];
                if (tw >= 0 && done.count(tw) && !S.tw.empty()) {
                    // mirror twin already filled: copy it point for point, reflected
                    const auto& gq = done[tw].first; const auto& gin = done[tw].second;
                    std::set<int> bls; for (const auto& b : B) bls.insert(b.begin(), b.end());
                    std::vector<int> bl(bls.begin(), bls.end()); std::vector<V3> bp;
                    for (int v : bl) bp.push_back(verts[size_t(v)]);
                    KdTree bt; bt.build(bp.data(), int(bp.size()));
                    std::set<int> gs; for (const auto& qq : gq) gs.insert(qq.begin(), qq.end());
                    std::map<int, int> m_;
                    for (int g : gs) {
                        if (gin.count(g)) {
                            SP ms; m_[g] = S.mirror_sp(sp[size_t(g)], ms) ? newsp(ms) : newv(mirror(verts[size_t(g)]));
                            inner.push_back(m_[g]);
                        }
                        else m_[g] = bl[size_t(bt.nearest(mirror(verts[size_t(g)])))];
                    }
                    for (const auto& qq : gq) { quads.push_back({m_[qq[3]], m_[qq[2]], m_[qq[1]], m_[qq[0]]}); qpatch.push_back(r); }
                    L.split_poles.push_back(r); continue;
                }
                chords::N4 cmap{0, 1, 2, 3}; bool has_sym = false;
                if (tw == r && !S.tw.empty()) {
                    // patch is its own mirror image: which side lands on which (by each side's middle point)
                    std::vector<std::pair<int, int>> allb; std::vector<V3> ap;
                    for (int k = 0; k < 4; ++k) for (int v : B[size_t(k)]) { allb.push_back({k, v}); ap.push_back(verts[size_t(v)]); }
                    KdTree bt; bt.build(ap.data(), int(ap.size()));
                    int sig[4];
                    for (int k = 0; k < 4; ++k) sig[k] = allb[size_t(bt.nearest(mirror(verts[size_t(B[size_t(k)][B[size_t(k)].size() / 2])])))].first;
                    int ss[4] = {sig[0], sig[1], sig[2], sig[3]}; std::sort(ss, ss + 4);
                    if (ss[0] == 0 && ss[1] == 1 && ss[2] == 2 && ss[3] == 3) {
                        for (int k = 0; k < 4; ++k) cmap[size_t(k)] = sig[(k + 1) % 4];
                        has_sym = true;
                    }
                }
                chords::N4 cn{int(B[0].size()) - 1, int(B[1].size()) - 1, int(B[2].size()) - 1, int(B[3].size()) - 1};
                const chords::Best& res = chords::fill_patch(cn, cmap, has_sym);
                if (!res.ok) {
                    std::printf("region %d: no row pattern for counts [%d, %d, %d, %d], kept as a plain grid next time\n",
                                r, cn[0], cn[1], cn[2], cn[3]);
                    L.banned.insert(r); retry = true; break;
                }
                const auto& cf = res.fill;
                std::vector<int> loc(cf.UV.size(), -1);
                for (const auto& kv : cf.bnd) loc[size_t(kv.second)] = B[size_t(kv.first.first)][size_t(kv.first.second)];
                auto side_at = [&](int k, double f) {
                    const auto& b = B[size_t(k)]; double x = f * double(b.size() - 1);
                    int i0 = std::max(0, std::min(int(b.size()) - 2, int(std::floor(x)))); double w = x - i0;
                    return (1 - w) * verts[size_t(b[size_t(i0)])] + w * verts[size_t(b[size_t(i0 + 1)])];
                };
                V3 c0 = verts[size_t(B[0][0])], c1 = verts[size_t(B[1][0])], c2 = verts[size_t(B[2][0])], c3 = verts[size_t(B[3][0])];
                std::set<int> gin;
                for (size_t lv = 0; lv < cf.UV.size(); ++lv) {
                    if (loc[lv] >= 0) continue;
                    double u = cf.UV[lv].x, v = cf.UV[lv].y;
                    if (ch) { loc[lv] = newdom(ch, V2{u, v}, r); inner.push_back(loc[lv]); gin.insert(loc[lv]); continue; }
                    V3 X3 = (1 - v) * side_at(0, u) + v * side_at(2, 1 - u) + (1 - u) * side_at(3, 1 - v) + u * side_at(1, v)
                          - ((1 - u) * (1 - v) * c0 + u * (1 - v) * c1 + u * v * c2 + (1 - u) * v * c3);
                    loc[lv] = newv(S.project(X3)); inner.push_back(loc[lv]); gin.insert(loc[lv]);
                }
                std::vector<std::array<int, 4>> gq;
                for (const auto& qq : cf.Q) gq.push_back({loc[size_t(qq[0])], loc[size_t(qq[1])], loc[size_t(qq[2])], loc[size_t(qq[3])]});
                for (const auto& qq : gq) { quads.push_back(qq); qpatch.push_back(r); }
                done[r] = {gq, gin}; L.split_poles.push_back(r);
                continue;
            }
            if (n == 4) { grid(B[0], B[1], rev(B[2]), rev(B[3]), r, ch); continue; }
            ngon(B, q.spokes[r], r, ch);
        }
        if (retry) continue;
        std::vector<V3>& X = verts;
        const size_t nx = X.size();
        // points placed the old way (no flat patch) get a spot on the sculpt too: the nearest one
        par_for(int(nx), [&](int a, int b) {
            for (int i = a; i < b; ++i) {
                if (sp[size_t(i)].f >= 0) continue;
                sp[size_t(i)] = S.locate_exact(X[size_t(i)]);
                if (sp[size_t(i)].f >= 0) X[size_t(i)] = S.at(sp[size_t(i)]);
            }
        });
        // mirror twin of every point, taken while the halves are still exact copies
        std::vector<int> twv;
        if (sym && !S.tw.empty() && !quads.empty()) {
            std::vector<double> el; for (const auto& qq : quads) el.push_back(norm(X[size_t(qq[1])] - X[size_t(qq[0])]));
            double el_ = median(el);
            KdTree xt; xt.build(X.data(), int(nx));
            std::vector<int> im(nx); std::vector<double> dm(nx);
            par_for(int(nx), [&](int a, int b) { for (int i = a; i < b; ++i) im[size_t(i)] = xt.nearest(mirror(X[size_t(i)]), &dm[size_t(i)]); });
            twv.assign(nx, -1); size_t ok = 0;
            for (size_t i = 0; i < nx; ++i)
                if (dm[i] < 0.5 * el_ && im[size_t(im[i])] == int(i)) { twv[i] = im[i]; ++ok; }
            if (verbose) std::printf("   points with an exact mirror twin before relax: %.1f%%\n", 100.0 * double(ok) / double(nx));
        }
        if (verbose) std::printf("   [fill] patches filled %.1f s\n", std::chrono::duration<double>(std::chrono::steady_clock::now() - tq0).count());
        // relax the inside points (border points stay); each move is walked along the sculpt, so a
        // point on a pocket wall stays on it (snapping to the nearest point jumped it to the rim)
        std::vector<int> free_(inner.begin(), inner.end()); std::sort(free_.begin(), free_.end());
        // relax_all (traced layouts, no landmark lines): border points and corners move too, as in the
        // paper's last smoothing; pinned borders kept a density step at every patch border (orc v3:
        // 22.5% of quads over 2:1 vs 0% for Crests)
        if (relax_all) { free_.resize(verts.size()); std::iota(free_.begin(), free_.end(), 0); }
        if (!free_.empty() && relax > 0) {
            const auto tr0 = std::chrono::steady_clock::now();
            std::vector<std::vector<int>> nb(nx);
            for (const auto& qq : quads)
                for (int k = 0; k < 4; ++k) {
                    int a = qq[size_t(k)], b = qq[size_t((k + 1) % 4)];
                    nb[size_t(a)].push_back(b); nb[size_t(b)].push_back(a);
                }
            for (auto& l : nb) { std::sort(l.begin(), l.end()); l.erase(std::unique(l.begin(), l.end()), l.end()); }
            std::vector<std::vector<int>> vq(nx);
            for (size_t qi = 0; qi < quads.size(); ++qi) for (int v : quads[qi]) vq[size_t(v)].push_back(int(qi));
            // the GPU first (the same rounds in floats, layout_gpu.cpp); every point needs its spot for it
            bool gpu_done = false;
            if (L.relax_solver && std::all_of(sp.begin(), sp.end(), [](const SP& p) { return p.f >= 0; })) {
                RelaxProblem R;
                R.V.resize(3 * S.V.size()); R.fn.resize(3 * S.F.size());
                R.F.resize(3 * S.F.size()); R.fadj.resize(3 * S.F.size());
                for (size_t i = 0; i < S.V.size(); ++i) { R.V[3 * i] = float(S.V[i].x); R.V[3 * i + 1] = float(S.V[i].y); R.V[3 * i + 2] = float(S.V[i].z); }
                for (size_t f = 0; f < S.F.size(); ++f)
                    for (int k = 0; k < 3; ++k) {
                        R.F[3 * f + size_t(k)] = S.F[f][size_t(k)]; R.fadj[3 * f + size_t(k)] = S.fadj[f][size_t(k)];
                        R.fn[3 * f + size_t(k)] = float(k == 0 ? S.fn[f].x : k == 1 ? S.fn[f].y : S.fn[f].z);
                    }
                R.tw = S.tw; R.ftw = S.ftw;
                R.quads.reserve(4 * quads.size());
                for (const auto& qq : quads) R.quads.insert(R.quads.end(), qq.begin(), qq.end());
                R.nb_off.assign(nx + 1, 0); R.vq_off.assign(nx + 1, 0);
                for (size_t i = 0; i < nx; ++i) { R.nb_off[i + 1] = R.nb_off[i] + int(nb[i].size()); R.vq_off[i + 1] = R.vq_off[i] + int(vq[i].size()); }
                R.nb.reserve(size_t(R.nb_off[nx])); R.vq.reserve(size_t(R.vq_off[nx]));
                for (size_t i = 0; i < nx; ++i) { R.nb.insert(R.nb.end(), nb[i].begin(), nb[i].end()); R.vq.insert(R.vq.end(), vq[i].begin(), vq[i].end()); }
                R.twin = twv;
                R.free_.assign(nx, 0);
                for (int v : free_) R.free_[size_t(v)] = 1;
                R.rounds = relax; R.area_w = area_w; R.step = 0.6;
                std::vector<double> Xf(3 * nx), pb(3 * nx); std::vector<int> pf(nx);
                for (size_t i = 0; i < nx; ++i) {
                    Xf[3 * i] = X[i].x; Xf[3 * i + 1] = X[i].y; Xf[3 * i + 2] = X[i].z;
                    pf[i] = sp[i].f; for (int k = 0; k < 3; ++k) pb[3 * i + size_t(k)] = sp[i].b[k];
                }
                if (L.relax_solver(R, Xf, pf, pb) && pf.size() == nx) {
                    for (size_t i = 0; i < nx; ++i) {
                        X[i] = {Xf[3 * i], Xf[3 * i + 1], Xf[3 * i + 2]};
                        sp[i].f = pf[i]; for (int k = 0; k < 3; ++k) sp[i].b[k] = pb[3 * i + size_t(k)];
                    }
                    gpu_done = true;
                } else if (verbose) std::printf("   [fill] GPU relax gave up: the CPU relaxes\n");
            }
            std::vector<double> A(quads.size()); std::vector<V3> cq(quads.size()), Xn(free_.size());
            std::vector<SP> spn(free_.size());
            for (int it = 0; it < (gpu_done ? 0 : relax); ++it) {
                par_for(int(quads.size()), [&](int a, int b) {
                    for (int i = a; i < b; ++i) {
                        const auto& qq = quads[size_t(i)];
                        A[size_t(i)] = quad_area(X, qq);
                        cq[size_t(i)] = (X[size_t(qq[0])] + X[size_t(qq[1])] + X[size_t(qq[2])] + X[size_t(qq[3])]) * 0.25;
                    }
                });
                par_for(int(free_.size()), [&](int a, int b) {
                    for (int fi = a; fi < b; ++fi) {
                        int v = free_[size_t(fi)]; const V3 x = X[size_t(v)];
                        const SP& p = sp[size_t(v)];
                        const V3& n = p.f >= 0 ? S.fn[size_t(p.f)] : S.N[size_t(S.tree.nearest(x))];
                        V3 s{}; for (int w : nb[size_t(v)]) s = s + X[size_t(w)];
                        V3 mv = s * (1.0 / double(nb[size_t(v)].size())) - x;
                        if (area_w > 0) {
                            V3 ws{}; double wa = 0;
                            for (int qi : vq[size_t(v)]) { ws = ws + cq[size_t(qi)] * A[size_t(qi)]; wa += A[size_t(qi)]; }
                            mv = (1 - area_w) * mv + area_w * (ws * (1.0 / wa) - x);
                        }
                        mv = mv - n * dot(mv, n);
                        if (p.f >= 0) { spn[size_t(fi)] = S.walk(p, mv * 0.6); Xn[size_t(fi)] = S.at(spn[size_t(fi)]); }
                        else { spn[size_t(fi)] = p; Xn[size_t(fi)] = S.project(x + mv * 0.6); }
                    }
                });
                for (size_t fi = 0; fi < free_.size(); ++fi) { X[size_t(free_[fi])] = Xn[fi]; sp[size_t(free_[fi])] = spn[fi]; }
                if (!twv.empty()) {
                    // twins meet halfway; the second half then takes the first's exact mirror spot
                    std::vector<V3> Y = X;
                    par_for(int(nx), [&](int a, int b) {
                        for (int i = a; i < b; ++i) {
                            const int j = twv[size_t(i)];
                            if (j < i) continue;
                            const V3 avg = (Y[size_t(i)] + mirror(Y[size_t(j)])) * 0.5;
                            if (sp[size_t(i)].f < 0) { X[size_t(i)] = avg; if (j != i) X[size_t(j)] = mirror(avg); continue; }
                            sp[size_t(i)] = S.walk(sp[size_t(i)], avg - Y[size_t(i)]); X[size_t(i)] = S.at(sp[size_t(i)]);
                            if (j == i) continue;
                            SP m;
                            if (S.mirror_sp(sp[size_t(i)], m)) sp[size_t(j)] = m;
                            else if (sp[size_t(j)].f >= 0) sp[size_t(j)] = S.walk(sp[size_t(j)], mirror(X[size_t(i)]) - Y[size_t(j)]);
                            X[size_t(j)] = sp[size_t(j)].f >= 0 ? S.at(sp[size_t(j)]) : mirror(X[size_t(i)]);
                        }
                    });
                }
            }
            if (verbose) std::printf("   [fill] relax %d rounds %.1f s%s\n", relax,
                                     std::chrono::duration<double>(std::chrono::steady_clock::now() - tr0).count(), gpu_done ? " (GPU)" : "");
        }
        // last pass: a point without a spot on the sculpt goes exactly onto it (the rest are on it)
        par_for(int(verts.size()), [&](int a, int b) {
            for (int i = a; i < b; ++i) if (sp[size_t(i)].f < 0) verts[size_t(i)] = S.project_exact(verts[size_t(i)]);
        });
        out.X = std::move(verts); out.Q = std::move(quads); out.qpatch = std::move(qpatch); out.cnt = q.cnt;
        return true;
    }
}


// =====================================================================================
// ---- graph building: layout.py islands .. cross_cuts (build_graph) ----------------------
// The surface is split into islands (calm patches by facing + ridge / valley features),
// the island borders become arcs, then sharp bends, landmark lines, ring cuts and cuts
// across narrow necks are added. Same order and names as the prototype; ties between
// equal-length edge paths may break differently (the prototype's set / heap order), so
// the graph matches the prototype's in substance, not always arc for arc.

using Edges = std::vector<std::array<int, 2>>;

// sorted unique edges (u < v), like find_lines.edges_of
Edges mesh_edges(const Surf& S) {
    std::vector<uint64_t> k; k.reserve(S.ed.size());
    for (const auto& kv : S.ed) k.push_back(kv.first);
    std::sort(k.begin(), k.end());
    Edges E(k.size());
    for (size_t i = 0; i < k.size(); ++i) E[i] = {int(k[i] >> 32), int(uint32_t(k[i]))};
    return E;
}

// labels of the connected pieces of the "same" edges, numbered by their lowest member
// (scipy connected_components order)
std::vector<int> components(size_t n, const Edges& E, const std::function<bool(int, int)>& same, int* count = nullptr) {
    std::vector<int> par(n); std::iota(par.begin(), par.end(), 0);
    auto find = [&](int x) {
        while (par[size_t(x)] != x) { par[size_t(x)] = par[size_t(par[size_t(x)])]; x = par[size_t(x)]; }
        return x;
    };
    for (const auto& e : E) {
        if (!same(e[0], e[1])) continue;
        int a = find(e[0]), b = find(e[1]);
        if (a != b) par[size_t(std::max(a, b))] = std::min(a, b);
    }
    std::vector<int> lab(n, -1), out(n); int nc = 0;
    for (size_t i = 0; i < n; ++i) {
        int r = find(int(i));
        if (lab[size_t(r)] < 0) lab[size_t(r)] = nc++;
        out[i] = lab[size_t(r)];
    }
    if (count) *count = nc;
    return out;
}

// Counter(vals).most_common(1): ties go to the value seen first
int most_common(const std::vector<int>& vals) {
    std::vector<std::pair<int, int>> cnt;                      // (value, count) in first-seen order
    std::unordered_map<int, size_t> at;
    for (int v : vals) {
        auto it = at.find(v);
        if (it == at.end()) { at[v] = cnt.size(); cnt.push_back({v, 1}); }
        else cnt[it->second].second++;
    }
    int best = -1, bc = -1;
    for (const auto& c : cnt) if (c.second > bc) { bc = c.second; best = c.first; }
    return best;
}

template <class T> void smooth_vals(std::vector<T>& X, const Edges& E, int iters) {
    const size_t n = X.size();
    std::vector<double> deg(n, 0.0);
    for (const auto& e : E) { deg[size_t(e[0])] += 1; deg[size_t(e[1])] += 1; }
    std::vector<T> acc;
    for (int it = 0; it < iters; ++it) {
        acc = X;
        for (const auto& e : E) acc[size_t(e[0])] += X[size_t(e[1])];
        for (const auto& e : E) acc[size_t(e[1])] += X[size_t(e[0])];
        for (size_t i = 0; i < n; ++i) X[i] = acc[i] / (deg[i] + 1);
    }
}
struct M3 {
    double m[9] = {0, 0, 0, 0, 0, 0, 0, 0, 0};
    M3& operator+=(const M3& o) { for (int i = 0; i < 9; ++i) m[i] += o.m[i]; return *this; }
    M3 operator/(double s) const { M3 r; for (int i = 0; i < 9; ++i) r.m[i] = m[i] / s; return r; }
};

// eigen pairs of a symmetric 3x3 (cyclic Jacobi); columns of Q are the vectors
void eig_sym3(const double A_[9], double w[3], double Q[9]) {
    double A[9]; std::memcpy(A, A_, sizeof A);
    for (int i = 0; i < 9; ++i) Q[i] = (i % 4 == 0) ? 1.0 : 0.0;
    for (int sweep = 0; sweep < 50; ++sweep) {
        double off = A[1] * A[1] + A[2] * A[2] + A[5] * A[5];
        double scale = A[0] * A[0] + A[4] * A[4] + A[8] * A[8] + 2 * off;
        if (off <= 1e-30 * scale || off == 0) break;
        for (int p = 0; p < 2; ++p)
            for (int q = p + 1; q < 3; ++q) {
                double apq = A[3 * p + q];
                if (apq == 0) continue;
                double app = A[3 * p + p], aqq = A[3 * q + q];
                double th = 0.5 * (aqq - app) / apq;
                double t = (th >= 0 ? 1.0 : -1.0) / (std::fabs(th) + std::sqrt(th * th + 1));
                double c = 1 / std::sqrt(t * t + 1), s = t * c;
                for (int k = 0; k < 3; ++k) {          // A = J^T A J
                    double akp = A[3 * k + p], akq = A[3 * k + q];
                    A[3 * k + p] = c * akp - s * akq; A[3 * k + q] = s * akp + c * akq;
                }
                for (int k = 0; k < 3; ++k) {
                    double apk = A[3 * p + k], aqk = A[3 * q + k];
                    A[3 * p + k] = c * apk - s * aqk; A[3 * q + k] = s * apk + c * aqk;
                }
                for (int k = 0; k < 3; ++k) {
                    double qkp = Q[3 * k + p], qkq = Q[3 * k + q];
                    Q[3 * k + p] = c * qkp - s * qkq; Q[3 * k + q] = s * qkp + c * qkq;
                }
            }
    }
    w[0] = A[0]; w[1] = A[4]; w[2] = A[8];
}

// find_lines.vertex_normals, summed in the prototype's order (corner 0 of every face, then 1, 2)
std::vector<V3> normals_np(const Surf& S) {
    std::vector<V3> fn(S.F.size()), N(S.V.size());
    for (size_t f = 0; f < S.F.size(); ++f) {
        const auto& t = S.F[f];
        fn[f] = cross(S.V[size_t(t[1])] - S.V[size_t(t[0])], S.V[size_t(t[2])] - S.V[size_t(t[0])]);
    }
    for (int k = 0; k < 3; ++k)
        for (size_t f = 0; f < S.F.size(); ++f) N[size_t(S.F[f][size_t(k)])] = N[size_t(S.F[f][size_t(k)])] + fn[f];
    for (auto& n : N) { double l = norm(n) + 1e-30; n = {n.x / l, n.y / l, n.z / l}; }
    return N;
}

// principal curvatures per vertex (find_lines.curvature): only their sum and absolute sum are used
void curvature(const Surf& S, const std::vector<V3>& N, const Edges& E, std::vector<double>& ksum, std::vector<double>& kabs) {
    const size_t n = S.V.size();
    std::vector<V3> U(n), W(n);
    for (size_t i = 0; i < n; ++i) {
        V3 a = std::fabs(N[i].x) < 0.9 ? V3{1, 0, 0} : V3{0, 1, 0};
        V3 u = cross(N[i], a); double l = norm(u); u = {u.x / l, u.y / l, u.z / l};
        U[i] = u; W[i] = cross(N[i], u);
    }
    std::vector<M3> ATA(n); std::vector<V3> ATb(n);
    for (int dir = 0; dir < 2; ++dir)
        for (int row = 0; row < 2; ++row)
            for (const auto& e : E) {
                int i = dir == 0 ? e[0] : e[1], j = dir == 0 ? e[1] : e[0];
                V3 dp = S.V[size_t(j)] - S.V[size_t(i)], dn = N[size_t(j)] - N[size_t(i)];
                double x = dot(dp, U[size_t(i)]), y = dot(dp, W[size_t(i)]);
                double r[3], b;
                if (row == 0) { r[0] = x; r[1] = y; r[2] = 0; b = dot(dn, U[size_t(i)]); }
                else          { r[0] = 0; r[1] = x; r[2] = y; b = dot(dn, W[size_t(i)]); }
                auto& M = ATA[size_t(i)].m;
                for (int p = 0; p < 3; ++p) for (int q = 0; q < 3; ++q) M[3 * p + q] += r[p] * r[q];
                for (int p = 0; p < 3; ++p) ATb[size_t(i)][p] += r[p] * b;
            }
    std::vector<M3> T(n);
    par_for(int(n), [&](int a0, int b0) {
        for (int i = a0; i < b0; ++i) {
            double A[9]; std::memcpy(A, ATA[size_t(i)].m, sizeof A);
            A[0] += 1e-12; A[4] += 1e-12; A[8] += 1e-12;
            double x[3] = {ATb[size_t(i)].x, ATb[size_t(i)].y, ATb[size_t(i)].z};
            int piv[3] = {0, 1, 2};
            for (int c = 0; c < 3; ++c) {                  // LU, partial pivoting
                int p = c;
                for (int r = c + 1; r < 3; ++r) if (std::fabs(A[3 * r + c]) > std::fabs(A[3 * p + c])) p = r;
                if (p != c) { for (int k = 0; k < 3; ++k) std::swap(A[3 * c + k], A[3 * p + k]); std::swap(x[c], x[p]); std::swap(piv[c], piv[p]); }
                for (int r = c + 1; r < 3; ++r) {
                    double f = A[3 * c + c] != 0 ? A[3 * r + c] / A[3 * c + c] : 0.0;
                    for (int k = c; k < 3; ++k) A[3 * r + k] -= f * A[3 * c + k];
                    x[r] -= f * x[c];
                }
            }
            double abc[3];
            for (int r = 2; r >= 0; --r) {
                double s = x[r];
                for (int k = r + 1; k < 3; ++k) s -= A[3 * r + k] * abc[k];
                abc[r] = A[3 * r + r] != 0 ? s / A[3 * r + r] : 0.0;
            }
            const V3& u = U[size_t(i)]; const V3& v = W[size_t(i)];
            for (int p = 0; p < 3; ++p)
                for (int q = 0; q < 3; ++q)
                    T[size_t(i)].m[3 * p + q] = abc[0] * u[p] * u[q] + abc[1] * (u[p] * v[q] + v[p] * u[q]) + abc[2] * v[p] * v[q];
        }
    });
    smooth_vals(T, E, 2);
    ksum.assign(n, 0.0); kabs.assign(n, 0.0);
    par_for(int(n), [&](int a0, int b0) {
        for (int i = a0; i < b0; ++i) {
            const V3& nn = N[size_t(i)];
            double P[9], PT[9], B[9];
            for (int p = 0; p < 3; ++p) for (int q = 0; q < 3; ++q) P[3 * p + q] = (p == q ? 1.0 : 0.0) - nn[p] * nn[q];
            for (int p = 0; p < 3; ++p) for (int q = 0; q < 3; ++q) {
                double s = 0; for (int k = 0; k < 3; ++k) s += P[3 * p + k] * T[size_t(i)].m[3 * k + q];
                PT[3 * p + q] = s;
            }
            for (int p = 0; p < 3; ++p) for (int q = 0; q < 3; ++q) {
                double s = 0; for (int k = 0; k < 3; ++k) s += PT[3 * p + k] * P[3 * k + q];
                B[3 * p + q] = s;
            }
            double Sy[9];
            for (int p = 0; p < 3; ++p) for (int q = 0; q < 3; ++q) Sy[3 * p + q] = 0.5 * (B[3 * p + q] + B[3 * q + p]);
            double w[3], Q[9];
            eig_sym3(Sy, w, Q);
            int drop = 0; double bd = -1;                    // the eigenvector closest to the normal
            for (int c = 0; c < 3; ++c) {
                double al = std::fabs(Q[c] * nn.x + Q[3 + c] * nn.y + Q[6 + c] * nn.z);
                if (al > bd) { bd = al; drop = c; }
            }
            double k1 = w[(drop + 1) % 3], k2 = w[(drop + 2) % 3];
            ksum[size_t(i)] = k1 + k2; kabs[size_t(i)] = std::fabs(k1) + std::fabs(k2);
        }
    });
}

// Per-vertex label: 0..5 = calm surface by facing (+z -z +y -y +x -x), 6+ = feature islands.
std::vector<int> islands(const Surf& S, const Edges& E, int kind_count[3], double kthr = 3.0, int smooth = 6, int minpts = 300, int iters = 12) {
    const size_t n = S.V.size();
    std::vector<V3> N = normals_np(S);
    std::vector<double> ksum, kabs;
    curvature(S, N, E, ksum, kabs);
    double R = 0;
    for (int a = 0; a < 3; ++a) {
        double lo = kInf, hi = -kInf;
        for (const auto& v : S.V) { lo = std::min(lo, v[a]); hi = std::max(hi, v[a]); }
        R = std::max(R, hi - lo);
    }
    R *= 0.5;
    std::vector<double> cv(n), H(n);
    for (size_t i = 0; i < n; ++i) { cv[i] = kabs[i] * R / 2.0; H[i] = -ksum[i] * R / 2.0; }
    smooth_vals(cv, E, smooth); smooth_vals(H, E, smooth);
    std::vector<int> tw(n);                                  // always mirrored here, like the prototype
    par_for(int(n), [&](int a, int b) { for (int i = a; i < b; ++i) tw[size_t(i)] = S.tree.nearest(mirror(S.V[size_t(i)])); });
    {
        std::vector<double> c2 = cv, h2 = H;
        for (size_t i = 0; i < n; ++i) { cv[i] = 0.5 * (c2[i] + c2[size_t(tw[i])]); H[i] = 0.5 * (h2[i] + h2[size_t(tw[i])]); }
    }
    std::vector<int> lab(n);
    for (size_t i = 0; i < n; ++i) lab[i] = cv[i] < kthr ? 0 : (H[i] > 0 ? 1 : 2);
    auto comps = [&]() { return components(n, E, [&](int a, int b) { return lab[size_t(a)] == lab[size_t(b)]; }); };
    std::vector<int> comp = comps();
    {
        std::vector<int> size(n, 0);
        for (int c : comp) size[size_t(c)]++;
        std::vector<char> small(n);
        for (size_t i = 0; i < n; ++i) small[i] = size[size_t(comp[i])] < minpts;
        std::vector<int> mi, mv;
        for (int it = 0; it < 200; ++it) {
            bool any = false; for (char c : small) if (c) { any = true; break; }
            if (!any) break;
            for (int dir = 0; dir < 2; ++dir) {          // gather first, then write (numpy fancy indexing)
                mi.clear(); mv.clear();
                for (const auto& e : E) {
                    int i = dir == 0 ? e[0] : e[1], j = dir == 0 ? e[1] : e[0];
                    if (small[size_t(i)] && !small[size_t(j)]) { mi.push_back(i); mv.push_back(lab[size_t(j)]); }
                }
                for (size_t k = 0; k < mi.size(); ++k) lab[size_t(mi[k])] = mv[k];
                for (int i : mi) small[size_t(i)] = 0;
            }
        }
    }
    {
        std::vector<int> l2 = lab;
        for (size_t i = 0; i < n; ++i) if (!(S.V[i].x >= 0)) lab[i] = l2[size_t(tw[i])];
    }
    kind_count[0] = kind_count[1] = kind_count[2] = 0;
    for (int l : lab) kind_count[l]++;
    comp = comps();
    std::vector<char> calm(n);
    for (size_t i = 0; i < n; ++i) calm[i] = lab[i] == 0;
    // the calm surface grown into six facing patches from their best-facing seeds
    std::vector<std::vector<int>> nb(n);
    for (const auto& e : E) { nb[size_t(e[0])].push_back(e[1]); nb[size_t(e[1])].push_back(e[0]); }
    V3 prox[6] = {{0, 0, 1}, {0, 0, -1}, {0, 1, 0}, {0, -1, 0}, {1, 0, 0}, {-1, 0, 0}};
    std::vector<int> patch(n, -1);
    using HE = std::tuple<double, int, int>;
    for (int it = 0; it < iters; ++it) {
        int seeds[6];
        for (int q = 0; q < 6; ++q) {
            int best = 0; double bs = -kInf;
            for (size_t i = 0; i < n; ++i) {
                double sc = calm[i] ? dot(N[i], prox[q]) : -9.0;
                if (sc > bs) { bs = sc; best = int(i); }
            }
            seeds[q] = best;
        }
        std::fill(patch.begin(), patch.end(), -1);
        std::priority_queue<HE, std::vector<HE>, std::greater<HE>> hp;
        for (int q = 0; q < 6; ++q) {
            int s0 = seeds[q]; patch[size_t(s0)] = q;
            for (int j : nb[size_t(s0)]) if (calm[size_t(j)]) hp.push({1 - dot(N[size_t(j)], prox[q]), j, q});
        }
        while (!hp.empty()) {
            auto [d, j, q] = hp.top(); hp.pop(); (void)d;
            if (patch[size_t(j)] >= 0) continue;
            patch[size_t(j)] = q;
            for (int m : nb[size_t(j)]) if (calm[size_t(m)] && patch[size_t(m)] < 0) hp.push({1 - dot(N[size_t(m)], prox[q]), m, q});
        }
        V3 sum[6];
        for (size_t i = 0; i < n; ++i) if (patch[i] >= 0) sum[patch[i]] = sum[patch[i]] + N[i];
        for (int q = 0; q < 6; ++q) { double l = norm(sum[q]) + 1e-30; prox[q] = {sum[q].x / l, sum[q].y / l, sum[q].z / l}; }
        for (int q = 0; q < 4; ++q) prox[q].x = 0;            // keep the six directions mirrored
        V3 m = 0.5 * (prox[4] + mirror(prox[5]));
        prox[4] = m; prox[5] = mirror(m);
        for (auto& p : prox) { double l = norm(p); p = {p.x / l, p.y / l, p.z / l}; }
    }
    {
        static const int swap_[6] = {0, 1, 2, 3, 5, 4};
        std::vector<int> p2 = patch;
        for (size_t i = 0; i < n; ++i)
            if (!(S.V[i].x >= 0)) { int t = p2[size_t(tw[i])]; patch[i] = t < 0 ? -1 : swap_[t]; }
    }
    std::vector<int> L(n);
    for (size_t i = 0; i < n; ++i) {
        if (calm[i] && patch[i] < 0) patch[i] = 0;
        L[i] = calm[i] ? patch[i] : 6 + comp[i];
    }
    return L;
}

// Everything the graph stages share: mesh adjacency, edge paths, scratch marks.
struct GraphBuilder {
    const Surf& S;
    Edges E;
    std::vector<std::array<int, 3>> epairs;               // (edge key index, face a, face b), prototype dict order
    std::vector<uint64_t> ekeys;
    std::vector<int> gs, gn; std::vector<double> gw;     // weighted adjacency (CSR)
    std::vector<double> dist; std::vector<int> pred, touched;
    std::vector<int> mark; int stamp = 0;
    std::vector<int> mark2; int stamp2 = 0;
    double R = 1;

    explicit GraphBuilder(const Surf& s) : S(s) {
        E = mesh_edges(S);
        const size_t nv = S.V.size();
        gs.assign(nv + 1, 0);
        for (const auto& e : E) { gs[size_t(e[0]) + 1]++; gs[size_t(e[1]) + 1]++; }
        for (size_t i = 0; i < nv; ++i) gs[i + 1] += gs[i];
        gn.resize(size_t(gs[nv])); gw.resize(gn.size());
        std::vector<int> f(gs.begin(), gs.end() - 1);
        for (const auto& e : E) {                           // ascending neighbour order, like csr
            double w = norm(S.V[size_t(e[0])] - S.V[size_t(e[1])]);
            gn[size_t(f[size_t(e[0])])] = e[1]; gw[size_t(f[size_t(e[0])]++)] = w;
        }
        for (const auto& e : E) { gn[size_t(f[size_t(e[1])])] = e[0]; gw[size_t(f[size_t(e[1])]++)] = norm(S.V[size_t(e[0])] - S.V[size_t(e[1])]); }
        for (size_t i = 0; i < nv; ++i) {
            std::vector<std::pair<int, double>> t;
            for (int k = gs[i]; k < gs[i + 1]; ++k) t.push_back({gn[size_t(k)], gw[size_t(k)]});
            std::sort(t.begin(), t.end());
            for (int k = gs[i]; k < gs[i + 1]; ++k) { gn[size_t(k)] = t[size_t(k - gs[i])].first; gw[size_t(k)] = t[size_t(k - gs[i])].second; }
        }
        // interior edges in the order the prototype's edge dict first met them
        std::unordered_map<uint64_t, int> seen; seen.reserve(S.F.size() * 2);
        for (size_t fi = 0; fi < S.F.size(); ++fi)
            for (int i = 0; i < 3; ++i) {
                uint64_t k = ekey(S.F[fi][size_t(i)], S.F[fi][size_t((i + 1) % 3)]);
                if (seen.emplace(k, int(ekeys.size())).second) ekeys.push_back(k);
            }
        for (size_t i = 0; i < ekeys.size(); ++i) {
            const auto& fs = S.ed.at(ekeys[i]);
            if (fs[1] >= 0) epairs.push_back({int(i), fs[0], fs[1]});
        }
        dist.assign(nv, kInf); pred.assign(nv, -1);
        mark.assign(nv, 0); mark2.assign(nv, 0);
        double ext = 0;
        for (int a = 0; a < 3; ++a) {
            double lo = kInf, hi = -kInf;
            for (const auto& v : S.V) { lo = std::min(lo, v[a]); hi = std::max(hi, v[a]); }
            ext = std::max(ext, hi - lo);
        }
        R = 0.5 * ext;
    }
    bool adjacent(int a, int b) const {
        for (int k = gs[size_t(a)]; k < gs[size_t(a) + 1]; ++k) if (gn[size_t(k)] == b) return true;
        return false;
    }
    // Dijkstra from src over edges ok(u, w) allows; nothing further than limit
    template <class Ok> void dijkstra(int src, double limit, Ok ok) {
        for (int v : touched) { dist[size_t(v)] = kInf; pred[size_t(v)] = -1; }
        touched.clear();
        using QE = std::pair<double, int>;
        std::priority_queue<QE, std::vector<QE>, std::greater<QE>> pq;
        dist[size_t(src)] = 0; touched.push_back(src); pq.push({0.0, src});
        while (!pq.empty()) {
            auto [d, u] = pq.top(); pq.pop();
            if (d > dist[size_t(u)]) continue;
            for (int k = gs[size_t(u)]; k < gs[size_t(u) + 1]; ++k) {
                int w = gn[size_t(k)];
                double nd = d + gw[size_t(k)];
                if (nd > limit || nd >= dist[size_t(w)] || !ok(u, w)) continue;
                if (dist[size_t(w)] == kInf) touched.push_back(w);
                dist[size_t(w)] = nd; pred[size_t(w)] = u; pq.push({nd, w});
            }
        }
    }
    std::vector<int> path_to(int src, int t) const {
        std::vector<int> p{t};
        while (p.back() != src && pred[size_t(p.back())] >= 0) p.push_back(pred[size_t(p.back())]);
        std::reverse(p.begin(), p.end());
        return p;
    }

    // ---- label maps ------------------------------------------------------------------
    // layout.face_labels: majority label per face; every label one connected piece, crumbs join a neighbour
    std::vector<int> face_labels(const std::vector<int>& L, int& nreg, int minfaces = 150) const {
        const size_t nf = S.F.size();
        std::vector<int> fl(nf);
        for (size_t f = 0; f < nf; ++f) {
            const auto& t = S.F[f];
            int a = L[size_t(t[0])], b = L[size_t(t[1])], c = L[size_t(t[2])];
            int pk = 0; double bk = kInf;
            for (int k = 0; k < 3; ++k) {          // a face and its mirror image pick the same corner
                const V3& p = S.V[size_t(t[size_t(k)])];
                double key = p.y * 1e3 + p.z + std::fabs(p.x) * 1e-3;
                if (key < bk) { bk = key; pk = k; }
            }
            fl[f] = b == c ? b : ((a == b || a == c) ? a : L[size_t(t[size_t(pk)])]);
        }
        std::vector<int> comp; int nc = 0;
        auto fcomps = [&]() {
            std::vector<int> par(nf); std::iota(par.begin(), par.end(), 0);
            auto find = [&](int x) {
                while (par[size_t(x)] != x) { par[size_t(x)] = par[size_t(par[size_t(x)])]; x = par[size_t(x)]; }
                return x;
            };
            for (const auto& p : epairs) {
                if (fl[size_t(p[1])] != fl[size_t(p[2])]) continue;
                int a = find(p[1]), b = find(p[2]);
                if (a != b) par[size_t(std::max(a, b))] = std::min(a, b);
            }
            std::vector<int> lab(nf, -1); comp.assign(nf, 0); nc = 0;
            for (size_t i = 0; i < nf; ++i) {
                int r = find(int(i));
                if (lab[size_t(r)] < 0) lab[size_t(r)] = nc++;
                comp[i] = lab[size_t(r)];
            }
        };
        for (int it = 0; it < 50; ++it) {
            fcomps();
            std::vector<int> size(size_t(nc), 0);
            for (int c : comp) size[size_t(c)]++;
            bool any = false;
            for (int s : size) if (s < minfaces) { any = true; break; }
            if (!any) break;
            // each crumb takes the label it shares the most border with
            std::map<int, std::vector<int>> vote;
            for (const auto& p : epairs) {
                int x = p[1], y = p[2];
                if (fl[size_t(x)] == fl[size_t(y)]) continue;
                bool sx = size[size_t(comp[size_t(x)])] < minfaces, sy = size[size_t(comp[size_t(y)])] < minfaces;
                if (sx && !sy) vote[comp[size_t(x)]].push_back(fl[size_t(y)]);
                if (sy && !sx) vote[comp[size_t(y)]].push_back(fl[size_t(x)]);
            }
            if (vote.empty()) break;
            std::vector<int> to(size_t(nc), -1);
            for (const auto& kv : vote) to[size_t(kv.first)] = most_common(kv.second);
            for (size_t f = 0; f < nf; ++f) if (to[size_t(comp[f])] >= 0) fl[f] = to[size_t(comp[f])];
        }
        fcomps();
        nreg = nc;
        return comp;
    }

    // Big patches split into round pieces (orc, 2026-12-01). Six facing directions are
    // enough for a compact head; on the orc one "facing front" patch ran from the ear tip
    // round the eye to the jaw (9.5% of the surface, median 1.2%), and no corner pick
    // gives a shape like that equal facing sides: rows fanned 4:1 and the counts overshot
    // by 40%. Any same-label piece over cap (share of the surface) is cut into k pieces
    // grown over the surface from spread seeds (farthest-point picks, a few Lloyd rounds).
    // Mirrored: only the x >= 0 half is cut, the x < 0 half copies its twin's labels, so a
    // piece touching the middle joins its own mirror image into one.
    bool split_big(std::vector<int>& L, double cap, double max_shape) {
        const size_t n = S.V.size();
        std::vector<int> tw = S.tw;
        if (tw.size() != n) {
            tw.resize(n);
            par_for(int(n), [&](int a, int b) { for (int i = a; i < b; ++i) tw[size_t(i)] = S.tree.nearest(mirror(S.V[size_t(i)])); });
        }
        std::vector<double> va(n, 0.0);
        for (size_t f = 0; f < S.F.size(); ++f) for (int k = 0; k < 3; ++k) va[size_t(S.F[f][size_t(k)])] += S.farea[f] / 3.0;
        const double total = S.area, lim = cap * total;
        int nc = 0;
        std::vector<int> comp = components(n, E, [&](int a, int b) { return L[size_t(a)] == L[size_t(b)]; }, &nc);
        std::vector<double> carea(size_t(nc), 0.0);
        std::vector<char> neg(size_t(nc), 0);
        for (size_t i = 0; i < n; ++i) { carea[size_t(comp[i])] += va[i]; if (S.V[i].x < 0) neg[size_t(comp[i])] = 1; }
        int next = 0; for (int l : L) next = std::max(next, l + 1);
        std::vector<int> out = L;
        std::vector<char> cut(size_t(nc), 0);
        std::vector<int> owner(n, -1);                    // piece per vertex (seed index), -1 = not in the set
        std::vector<double> d(n, kInf);
        int pieces_total = 0;
        for (int c = 0; c < nc; ++c) {
            if (carea[size_t(c)] <= lim) continue;
            std::vector<int> mem; double half = 0;
            for (size_t i = 0; i < n; ++i) if (comp[i] == c && S.V[i].x >= 0) { mem.push_back(int(i)); half += va[i]; }
            if (mem.empty()) continue;                    // the x < 0 twin: copied below
            {   // Shape: (longest walk across)^2 / area: a disc ~1.3. Smiley's big patches (17-18%) are
                // round, 1.8-2.1, and lay fine whole (cutting them cost 56 -> 312 poles); every orc
                // patch over 4% scored 2.45-11.5 (the cheek L 5.6). Only big AND out-of-round ones go.
                std::vector<int> all; for (size_t i = 0; i < n; ++i) if (comp[i] == c) all.push_back(int(i));
                std::vector<char> inn(n, 0); for (int v : all) inn[size_t(v)] = 1;
                auto far_from = [&](int src, double& dmax) {
                    for (int v : all) d[size_t(v)] = kInf;
                    using QE = std::pair<double, int>;
                    std::priority_queue<QE, std::vector<QE>, std::greater<QE>> pq;
                    d[size_t(src)] = 0; pq.push({0.0, src}); int best = src; dmax = 0;
                    while (!pq.empty()) {
                        auto [du, u] = pq.top(); pq.pop();
                        if (du > d[size_t(u)]) continue;
                        if (du > dmax) { dmax = du; best = u; }
                        for (int e = gs[size_t(u)]; e < gs[size_t(u) + 1]; ++e) {
                            const int w = gn[size_t(e)];
                            if (!inn[size_t(w)]) continue;
                            const double nd = du + gw[size_t(e)];
                            if (nd < d[size_t(w)]) { d[size_t(w)] = nd; pq.push({nd, w}); }
                        }
                    }
                    return best;
                };
                double D = 0; int a0 = far_from(all[0], D); far_from(a0, D);
                V3 cc; for (int v : all) cc = cc + S.V[size_t(v)]; cc = (1.0 / double(all.size())) * cc;
                const double shp = D * D / carea[size_t(c)];
                if (shp < max_shape) continue;
                std::printf("[split_big] patch %.1f%% at (%+.2f %+.2f %+.2f), walk^2/area %.2f: cut\n", 100 * carea[size_t(c)] / total,
                            cc.x, cc.y, cc.z, shp);
            }
            const bool self = neg[size_t(c)] != 0;        // crosses the middle: pieces there double up
            int k = self ? int(std::ceil(half / (0.7 * lim))) : int(std::ceil(carea[size_t(c)] / lim));
            k = std::max(k, 2);
            std::vector<char> in(n, 0); for (int v : mem) in[size_t(v)] = 1;
            // multi-source Dijkstra inside the piece; owner = nearest seed
            auto grow = [&](const std::vector<int>& seeds) {
                for (int v : mem) { d[size_t(v)] = kInf; owner[size_t(v)] = -1; }
                using QE = std::pair<double, int>;
                std::priority_queue<QE, std::vector<QE>, std::greater<QE>> pq;
                for (size_t s = 0; s < seeds.size(); ++s) { d[size_t(seeds[s])] = 0; owner[size_t(seeds[s])] = int(s); pq.push({0.0, seeds[s]}); }
                while (!pq.empty()) {
                    auto [du, u] = pq.top(); pq.pop();
                    if (du > d[size_t(u)]) continue;
                    for (int e = gs[size_t(u)]; e < gs[size_t(u) + 1]; ++e) {
                        const int w = gn[size_t(e)];
                        if (!in[size_t(w)]) continue;
                        const double nd = du + gw[size_t(e)];
                        if (nd < d[size_t(w)]) { d[size_t(w)] = nd; owner[size_t(w)] = owner[size_t(u)]; pq.push({nd, w}); }
                    }
                }
            };
            std::vector<int> seeds = { mem[0] };
            grow(seeds);                                   // farthest from an arbitrary start = an end
            auto farthest = [&]() { int b = mem[0]; for (int v : mem) if (d[size_t(v)] < kInf && d[size_t(v)] > d[size_t(b)]) b = v; return b; };
            seeds[0] = farthest();
            for (int s = 1; s < k; ++s) { grow(seeds); seeds.push_back(farthest()); }
            for (int it = 0; it < 6; ++it) {               // Lloyd: each seed to the vertex nearest its piece's centre
                grow(seeds);
                std::vector<V3> sum(seeds.size()); std::vector<double> w(seeds.size(), 0.0);
                for (int v : mem) if (owner[size_t(v)] >= 0) { sum[size_t(owner[size_t(v)])] = sum[size_t(owner[size_t(v)])] + va[size_t(v)] * S.V[size_t(v)]; w[size_t(owner[size_t(v)])] += va[size_t(v)]; }
                std::vector<double> bd(seeds.size(), kInf);
                std::vector<int> ns = seeds;
                for (int v : mem) {
                    const int o = owner[size_t(v)]; if (o < 0 || w[size_t(o)] <= 0) continue;
                    const double dd = norm(S.V[size_t(v)] - (1.0 / w[size_t(o)]) * sum[size_t(o)]);
                    if (dd < bd[size_t(o)]) { bd[size_t(o)] = dd; ns[size_t(o)] = v; }
                }
                seeds = ns;
            }
            grow(seeds);
            for (int v : mem) out[size_t(v)] = next + std::max(owner[size_t(v)], 0);
            next += k; pieces_total += k; cut[size_t(c)] = 1;
        }
        if (!pieces_total) return false;
        for (size_t i = 0; i < n; ++i)
            if (S.V[i].x < 0 && cut[size_t(comp[size_t(tw[i])])]) out[i] = out[size_t(tw[i])];
        int ncut = 0; for (char c : cut) ncut += c;
        std::printf("[split_big] %d patch(es) over %.1f%% of the surface and out of round cut into %d pieces (per half)\n", ncut, 100 * cap, pieces_total);
        L.swap(out);
        return true;
    }

    // Layout.__init__: arcs = the borders between regions, walked node to node
    void init_arcs(Layout& C, const std::vector<int>& reg) {
        std::vector<uint64_t> bedge;
        for (const auto& kv : S.ed)
            if (kv.second[1] >= 0 && reg[size_t(kv.second[0])] != reg[size_t(kv.second[1])]) bedge.push_back(kv.first);
        std::sort(bedge.begin(), bedge.end());
        std::unordered_map<int, std::vector<int>> vb;
        for (uint64_t k : bedge) { int u = int(k >> 32), v = int(uint32_t(k)); vb[u].push_back(v); vb[v].push_back(u); }
        std::vector<int> nodes;
        for (auto& kv : vb) { std::sort(kv.second.begin(), kv.second.end()); if (kv.second.size() != 2) nodes.push_back(kv.first); }
        std::sort(nodes.begin(), nodes.end());
        std::unordered_set<int> isnode(nodes.begin(), nodes.end());
        std::unordered_set<uint64_t> used;
        auto walk = [&](int u, int v) {
            std::vector<int> path{u, v}; used.insert(ekey(u, v));
            while (!isnode.count(path.back())) {
                int nx = -1;
                for (int x : vb[path.back()]) if (!used.count(ekey(x, path.back()))) { nx = x; break; }
                if (nx < 0) break;
                used.insert(ekey(nx, path.back())); path.push_back(nx);
            }
            return path;
        };
        C.arcs.clear();
        for (int u : nodes)
            for (int v : vb[u])
                if (!used.count(ekey(u, v))) { Arc a; a.path = walk(u, v); C.arcs.push_back(a); }
        for (uint64_t k : bedge) {
            if (used.count(k)) continue;
            // closed loop: put a node on it (highest point, x >= 0 side; on the mirror line if it crosses)
            std::vector<int> loop = walk(int(k >> 32), int(uint32_t(k)));
            loop.pop_back();
            const double el = 0.012;
            double xmin = kInf;
            for (int v : loop) xmin = std::min(xmin, std::fabs(S.V[size_t(v)].x));
            size_t kk = 0;
            if (xmin < el) {
                double by = -kInf;
                for (size_t i = 0; i < loop.size(); ++i)
                    if (std::fabs(S.V[size_t(loop[i])].x) < el && S.V[size_t(loop[i])].y > by) { by = S.V[size_t(loop[i])].y; kk = i; }
            } else {
                for (size_t i = 1; i < loop.size(); ++i) {
                    const V3 &a = S.V[size_t(loop[i])], &b = S.V[size_t(loop[kk])];
                    if (a.y > b.y || (a.y == b.y && a.x > b.x)) kk = i;
                }
            }
            std::rotate(loop.begin(), loop.begin() + long(kk), loop.end());
            loop.push_back(loop[0]);
            Arc a; a.path = loop; C.arcs.push_back(a);
        }
        C.refresh();
        rv_gen = -1;                                   // a fresh Layout: its gen numbers start over
    }

    // per region: its vertices, cached for one refresh
    std::vector<std::vector<int>> rv; int rv_gen = -1;
    const std::vector<int>& rverts(const Layout& C, int r) {
        if (rv_gen != C.gen) {
            rv.assign(size_t(C.nreg), {});
            for (size_t f = 0; f < S.F.size(); ++f)
                for (int v : S.F[f]) rv[size_t(C.reg[f])].push_back(v);
            for (auto& l : rv) { std::sort(l.begin(), l.end()); l.erase(std::unique(l.begin(), l.end()), l.end()); }
            rv_gen = C.gen;
        }
        return rv[size_t(r)];
    }
    // most common label among a region's vertices (lowest vertex first on ties)
    int region_label(Layout& C, const std::vector<int>& L, int r) {
        std::vector<int> vals;
        for (int v : rverts(C, r)) vals.push_back(L[size_t(v)]);
        return most_common(vals);
    }

    // layout.close_short_arcs
    int close_short_arcs(std::vector<int>& L, const std::vector<int>& reg, double tol) {
        Layout C(S); init_arcs(C, reg);
        int n = 0;
        for (const auto& a : C.arcs) {
            const auto& p = a.path;
            if (a.len > tol || p.front() == p.back()) continue;
            std::set<int> third[2];
            for (int e = 0; e < 2; ++e) {
                int end = e == 0 ? p.front() : p.back();
                for (int i = S.vf_start[size_t(end)]; i < S.vf_start[size_t(end) + 1]; ++i) {
                    int r = C.reg[size_t(S.vf[size_t(i)])];
                    if (r != a.regs[0] && r != a.regs[1]) third[e].insert(r);
                }
            }
            std::vector<int> common;
            for (int r : third[0]) if (third[1].count(r)) common.push_back(r);
            if (common.size() != 1) continue;
            int lab = region_label(C, L, common[0]);
            V3 mid;
            for (int v : p) mid = mid + S.V[size_t(v)];
            mid = mid * (1.0 / double(p.size()));
            double rad = 0.5 * a.len + 0.6 * tol;
            for (size_t i = 0; i < S.V.size(); ++i) if (norm(S.V[i] - mid) < rad) L[i] = lab;
            n++;
        }
        return n;
    }

    // layout.merge_landmark_islands
    int merge_landmark_islands(std::vector<int>& L, const std::vector<std::vector<V3>>& lines) const {
        int n = 0;
        for (const auto& P : lines) {
            std::vector<int> vals;
            for (const auto& q : P) vals.push_back(L[size_t(S.tree.nearest(q))]);
            int lab = most_common(vals);
            if (lab < 6) continue;
            std::set<int> labs;
            for (const auto& e : E) {
                bool a = L[size_t(e[0])] == lab, b = L[size_t(e[1])] == lab;
                if (a != b) labs.insert(a ? L[size_t(e[1])] : L[size_t(e[0])]);
            }
            if (labs.size() == 1 && *labs.begin() >= 6) {
                int to = *labs.begin();
                for (auto& l : L) if (l == lab) l = to;
                n++;
            }
        }
        return n;
    }

    // layout.min_width: no feature island thinner than 2r
    int min_width(std::vector<int>& L, double r) const {
        const size_t n = S.V.size();
        std::vector<char> gone(n, 0);
        std::set<int> labs;
        for (int l : L) if (l >= 6) labs.insert(l);
        for (int lab : labs) {
            std::vector<int> in, out;
            for (size_t i = 0; i < n; ++i) (L[i] == lab ? in : out).push_back(int(i));
            if (in.empty() || out.empty()) continue;
            std::vector<V3> po(out.size()); for (size_t i = 0; i < out.size(); ++i) po[i] = S.V[size_t(out[i])];
            KdTree to; to.build(po.data(), int(po.size()));
            std::vector<V3> core;
            for (int v : in) { double d; to.nearest(S.V[size_t(v)], &d); if (d >= r) core.push_back(S.V[size_t(v)]); }
            if (core.empty()) { for (int v : in) gone[size_t(v)] = 1; continue; }
            KdTree tc; tc.build(core.data(), int(core.size()));
            for (int v : in) { double d; tc.nearest(S.V[size_t(v)], &d); if (!(d <= 1.05 * r)) gone[size_t(v)] = 1; }
        }
        const bool mirrored = !S.tw.empty();
        if (mirrored) { std::vector<char> g2 = gone; for (size_t i = 0; i < n; ++i) if (g2[size_t(S.tw[i])]) gone[i] = 1; }
        std::vector<int> calm;
        int ng = 0;
        for (size_t i = 0; i < n; ++i) { if (L[i] < 6 && !gone[i]) calm.push_back(int(i)); ng += gone[i]; }
        if (ng && !calm.empty()) {
            std::vector<V3> pc(calm.size()); for (size_t i = 0; i < calm.size(); ++i) pc[i] = S.V[size_t(calm[i])];
            KdTree tc; tc.build(pc.data(), int(pc.size()));
            std::vector<int> L0 = L;
            for (size_t i = 0; i < n; ++i) if (gone[i]) L[i] = L0[size_t(calm[size_t(tc.nearest(S.V[i]))])];
            if (mirrored) {                                // the left half copies the right half's answer
                static const int swap_[6] = {0, 1, 2, 3, 5, 4};
                std::vector<int> L1 = L;
                for (size_t i = 0; i < n; ++i)
                    if (gone[i] && S.V[i].x < -1e-9) L[i] = swap_[L1[size_t(S.tw[i])]];
            }
        }
        return ng;
    }

    // layout.enclose: an island mostly wrapped by another feature island gets wrapped completely
    int enclose(std::vector<int>& L, const std::vector<int>& reg, double collar, double share = 0.6) {
        Layout C(S); init_arcs(C, reg);
        std::vector<int> L0 = L, lab_of(size_t(C.nreg));
        for (int r = 0; r < C.nreg; ++r) lab_of[size_t(r)] = region_label(C, L0, r);
        std::vector<std::vector<std::pair<int, double>>> per(size_t(C.nreg));   // insertion order
        auto add = [&](int r, int o, double l) {
            for (auto& q : per[size_t(r)]) if (q.first == o) { q.second += l; return; }
            per[size_t(r)].push_back({o, l});
        };
        for (const auto& a : C.arcs) { add(a.regs[0], a.regs[1], a.len); add(a.regs[1], a.regs[0], a.len); }
        int n = 0;
        for (int r = 0; r < C.nreg; ++r) {
            if (lab_of[size_t(r)] < 6 || per[size_t(r)].size() < 2) continue;
            double tot = 0; int b = -1; double lb = -kInf;
            for (const auto& q : per[size_t(r)]) { tot += q.second; if (q.second > lb) { lb = q.second; b = q.first; } }
            if (lab_of[size_t(b)] < 6 || lb < share * tot) continue;
            std::vector<V3> pts;
            for (const auto& a : C.arcs) {
                bool hasr = a.regs[0] == r || a.regs[1] == r, hasb = a.regs[0] == b || a.regs[1] == b;
                if (hasr && !hasb) for (int v : a.path) pts.push_back(S.V[size_t(v)]);
            }
            if (pts.empty()) continue;
            KdTree tp; tp.build(pts.data(), int(pts.size()));
            ++stamp;
            for (int v : rverts(C, r)) mark[size_t(v)] = stamp;
            for (size_t i = 0; i < S.V.size(); ++i) {
                double d; tp.nearest(S.V[i], &d);
                if (d < collar && mark[i] != stamp) L[i] = lab_of[size_t(b)];
            }
            n++;
        }
        return n;
    }

    // ---- editing the graph -------------------------------------------------------------
    std::vector<std::vector<int>> region_border_verts(const Layout& C, int r) const {
        std::vector<std::vector<int>> out;
        for (const auto& loop : C.loops[size_t(r)]) {
            std::vector<int> vs;
            for (int i : loop) { const auto& p = C.arcs[size_t(C.sec[size_t(i)].out_a)].path; vs.insert(vs.end(), p.begin(), p.end()); }
            std::sort(vs.begin(), vs.end()); vs.erase(std::unique(vs.begin(), vs.end()), vs.end());
            out.push_back(vs);
        }
        return out;
    }
    static bool has(const std::vector<int>& sorted, int v) { return std::binary_search(sorted.begin(), sorted.end(), v); }
    bool is_node(const Layout& C, int v) const { return has(C.nodes, v); }

    // shortest edge path from src through region r's inside to the nearest of targets (sorted)
    std::vector<int> path_in_region(Layout& C, int r, int src, const std::vector<int>& tg) {
        ++stamp;
        for (int v : rverts(C, r)) if (!C.onarc[size_t(v)]) mark[size_t(v)] = stamp;
        mark[size_t(src)] = stamp;
        for (int t : tg) mark[size_t(t)] = stamp;
        ++stamp2;
        for (int t : tg) mark2[size_t(t)] = stamp2;
        mark2[size_t(src)] = stamp2;
        const int st = stamp, st2 = stamp2;
        dijkstra(src, kInf, [&](int u, int w) {
            if (mark[size_t(w)] != st) return false;
            if (mark2[size_t(u)] == st2 && mark2[size_t(w)] == st2) {
                // no travelling along the border; a single inside edge from border to border is fine
                uint64_t k = ekey(u, w);
                if (C.aedge.count(k)) return false;
                const auto& fs = S.ed.at(k);
                if (C.reg[size_t(fs[0])] != r || (fs[1] >= 0 && C.reg[size_t(fs[1])] != r)) return false;
            }
            return true;
        });
        int t = -1; double bd = kInf;
        for (int q : tg) if (dist[size_t(q)] < bd) { bd = dist[size_t(q)]; t = q; }
        if (t < 0) return {};
        return path_to(src, t);
    }
    bool flat_here(const Layout& C, int v, int r, double flat = 130.0) const {
        auto it = C.node_sec.find(v);
        if (it == C.node_sec.end()) return false;
        for (int j : it->second) if (C.sec[size_t(j)].reg == r && C.sec[size_t(j)].ang >= flat) return true;
        return false;
    }
    std::vector<int> node_set_now(const Layout& C) const {
        std::vector<int> ns;
        for (const auto& a : C.arcs) { ns.push_back(a.path.front()); ns.push_back(a.path.back()); }
        std::sort(ns.begin(), ns.end()); ns.erase(std::unique(ns.begin(), ns.end()), ns.end());
        return ns;
    }

    bool add_cut(Layout& C, int r, int src, const std::vector<int>& targets, double snap = 0.0) {
        std::vector<int> path = path_in_region(C, r, src, targets);
        if (path.size() < 2) return false;
        int end = path.back();
        if (snap > 0 && !is_node(C, end)) {    // land on a node close by, if the region runs straight past it
            int best = -1; double bd = kInf;
            for (int v : C.nodes) {
                if (!has(targets, v) || v == src) continue;
                double d = norm(S.V[size_t(v)] - S.V[size_t(end)]);
                if (d < snap && flat_here(C, v, r) && d < bd) { bd = d; best = v; }
            }
            if (best >= 0) {
                std::vector<int> p2 = path_in_region(C, r, src, {best});
                if (p2.size() >= 2) { path = p2; end = best; }
            }
        } else if (is_node(C, end) && !flat_here(C, end, r)) return false;
        for (size_t k = 0; k + 1 < path.size(); ++k) if (C.aedge.count(ekey(path[k], path[k + 1]))) return false;
        for (int v : {src, end}) if (!is_node(C, v)) C.split_arc_at(v);
        { Arc a; a.path = path; C.arcs.push_back(a); }
        if (!S.tw.empty()) {                       // the same cut on the other side, vert for vert
            std::vector<int> mp; for (int v : path) mp.push_back(S.tw[size_t(v)]);
            std::set<int> sp(path.begin(), path.end()), sm(mp.begin(), mp.end());
            std::set<int> pin(path.begin() + 1, path.end() - 1), min_(mp.begin() + 1, mp.end() - 1);
            bool overlap = false;
            for (int v : min_) if (sp.count(v)) overlap = true;
            for (int v : sm) if (pin.count(v)) overlap = true;
            if (!overlap && !C.aedge.count(ekey(mp[0], mp[1])) && sm != sp) {
                std::vector<int> now = node_set_now(C);
                for (int v : {mp.front(), mp.back()}) if (!has(now, v)) C.split_arc_at(v);
                Arc a; a.path = mp; C.arcs.push_back(a);
            }
        }
        C.refresh();
        return true;
    }

    // layout.outline_corners: a node where a border bends sharply
    int outline_corners(Layout& C, double win = 0.05, double sharp = 55.0) {
        int n = 0; const bool sym = !S.tw.empty();
        const size_t na = C.arcs.size();
        for (size_t ai = 0; ai < na; ++ai) {
            const std::vector<V3> P = C.arcs[ai].P;            // shape from the last refresh
            const std::vector<int> p = C.arcs[ai].path;         // path as it is now (may be cut short)
            std::vector<double> d = cumlen(P);
            if (d.back() < 4 * win) continue;
            std::vector<double> ang(P.size(), 0.0);
            for (size_t k = 0; k < P.size(); ++k) {
                if (d[k] < win || d.back() - d[k] < win) continue;
                size_t i0 = size_t(std::lower_bound(d.begin(), d.end(), d[k] - win) - d.begin());
                size_t i1 = std::min(P.size() - 1, size_t(std::lower_bound(d.begin(), d.end(), d[k] + win) - d.begin()));
                V3 t0 = P[k] - P[i0], t1 = P[i1] - P[k];
                double c = dot(t0, t1) / (norm(t0) * norm(t1) + 1e-30);
                ang[k] = std::acos(std::min(1.0, std::max(-1.0, c))) * 180.0 / kPi;
            }
            std::vector<size_t> picks;
            for (;;) {
                size_t k = size_t(std::max_element(ang.begin(), ang.end()) - ang.begin());
                if (ang[k] < sharp) break;
                picks.push_back(k);
                double dk = d[k];
                for (size_t q = 0; q < ang.size(); ++q) if (std::fabs(d[q] - dk) < 2 * win) ang[q] = 0;
            }
            for (size_t k : picks) {
                if (k >= p.size()) continue;
                if (sym && std::fabs(S.V[size_t(p[k])].x) < 0.03) {   // a bend next to the mirror line belongs on it
                    long q = -1; double bx = kInf;
                    for (size_t qq = 1; qq + 1 < p.size() && qq < d.size(); ++qq)
                        if (std::fabs(d[qq] - d[k]) < 0.05 && std::fabs(S.V[size_t(p[qq])].x) < bx) { bx = std::fabs(S.V[size_t(p[qq])].x); q = long(qq); }
                    if (q >= 0 && bx < 1e-6) k = size_t(q);
                }
                if (sym && S.V[size_t(p[k])].x < -1e-6) continue;
                C.split_arc_at(p[k]); n++;
                if (sym && S.tw[size_t(p[k])] != p[k]) { C.split_arc_at(S.tw[size_t(p[k])]); n++; }
            }
        }
        if (n) C.refresh();
        return n;
    }

    // layout.add_line: a landmark line becomes an arc, each end carried on to the nearest border
    int add_line(Layout& C, const std::vector<V3>& P, double snap = 0.08) {
        const bool sym = !S.tw.empty();
        std::vector<int> ids;
        for (const auto& q : P) { int v = S.tree.nearest(q); if (ids.empty() || v != ids.back()) ids.push_back(v); }
        // nearest-vertex ids can repeat non-consecutively; the prototype only drops consecutive repeats
        auto hop = [&](int a, int b) -> std::vector<int> {
            if (adjacent(a, b)) return {a, b};
            dijkstra(a, 0.2, [](int, int) { return true; });
            std::vector<int> p = path_to(a, b);
            if (p.front() == a) return p;
            return {a, b};
        };
        std::vector<int> chain{ids[0]};
        for (size_t k = 1; k < ids.size(); ++k) { auto h = hop(chain.back(), ids[k]); chain.insert(chain.end(), h.begin() + 1, h.end()); }
        {
            std::unordered_map<int, size_t> seen; std::vector<int> out;
            for (int v : chain) {                       // drop any loop the snapping made
                auto it = seen.find(v);
                if (it != seen.end()) {
                    out.resize(it->second + 1); seen.clear();
                    for (size_t k = 0; k < out.size(); ++k) seen[out[k]] = k;
                } else { seen[v] = out.size(); out.push_back(v); }
            }
            chain = out;
        }
        auto X = [&](int v) { return S.V[size_t(v)].x; };
        double xmin = kInf, xmax = -kInf, xsum = 0;
        for (int v : chain) { xmin = std::min(xmin, X(v)); xmax = std::max(xmax, X(v)); xsum += X(v); }
        const bool cross = sym && xmin < -0.02 && xmax > 0.02;
        if (sym && !cross && xsum / double(chain.size()) < 0) return 0;       // the right-hand twin gets mirrored
        if (cross) {                                    // keep the x > 0 part, start it on the mirror line
            if (X(chain.front()) > X(chain.back())) std::reverse(chain.begin(), chain.end());
            size_t k0 = 0;
            for (size_t k = 0; k < chain.size(); ++k) if (X(chain[k]) <= 1e-9) k0 = k;
            std::vector<int> half(chain.begin() + long(k0), chain.end());
            if (std::fabs(X(half[0])) > 1e-9) {
                int a0 = -1; double bd = kInf;
                for (size_t i = 0; i < S.V.size(); ++i)
                    if (std::fabs(S.V[i].x) < 1e-9) { double d = norm(S.V[i] - S.V[size_t(half[0])]); if (d < bd) { bd = d; a0 = int(i); } }
                if (a0 >= 0) { auto h = hop(a0, half[0]); h.pop_back(); half.insert(half.begin(), h.begin(), h.end()); }
            }
            std::vector<int> h2{half[0]};
            for (size_t k = 1; k < half.size(); ++k) if (X(half[k]) > 1e-9) h2.push_back(half[k]);
            chain = h2;
        }
        // keep the longest run that stays off existing borders
        std::vector<int> bestrun, cur;
        auto close_run = [&]() { if (cur.size() > bestrun.size()) bestrun = cur; cur.clear(); };
        for (size_t k = 0; k < chain.size(); ++k) {
            int v = chain[k];
            if (C.onarc[size_t(v)] && !(cross && k == 0)) close_run();
            else cur.push_back(v);
        }
        close_run();
        chain = bestrun;
        if (chain.size() < 4) return 0;
        const int r = C.reg[size_t(S.vf[size_t(S.vf_start[size_t(chain[chain.size() / 2])])])];
        std::vector<int> border;
        for (const auto& b : region_border_verts(C, r)) border.insert(border.end(), b.begin(), b.end());
        std::sort(border.begin(), border.end()); border.erase(std::unique(border.begin(), border.end()), border.end());
        auto extend = [&](int end, const std::vector<int>& block) {
            std::vector<char> keep = C.onarc;
            for (int v : block) C.onarc[size_t(v)] = 1;
            C.onarc[size_t(end)] = 0;
            std::vector<int> p = path_in_region(C, r, end, border);
            if (!p.empty() && !is_node(C, p.back())) {
                int best = -1; double bd = kInf;
                for (int v : C.nodes) {
                    if (!has(border, v)) continue;
                    double d = norm(S.V[size_t(v)] - S.V[size_t(p.back())]);
                    if (d < snap && flat_here(C, v, r) && d < bd) { bd = d; best = v; }
                }
                if (best >= 0) { auto p2 = path_in_region(C, r, end, {best}); if (!p2.empty()) p = p2; }
            }
            C.onarc = keep;
            return p;
        };
        std::vector<int> tail = extend(chain.back(), chain);
        if (tail.empty()) return 0;
        std::vector<int> full = chain; full.insert(full.end(), tail.begin() + 1, tail.end());
        if (cross) {
            std::vector<int> m;
            for (auto it = full.rbegin(); it != full.rend(); ++it) m.push_back(S.tw[size_t(*it)]);
            m.pop_back(); m.insert(m.end(), full.begin(), full.end()); full = m;
        } else {
            std::vector<int> head = extend(chain.front(), full);
            if (head.empty()) return 0;
            std::reverse(head.begin(), head.end()); head.pop_back();
            head.insert(head.end(), full.begin(), full.end()); full = head;
        }
        { std::set<int> u(full.begin(), full.end()); if (u.size() != full.size()) return 0; }
        std::vector<std::vector<int>> paths{full};
        if (sym && !cross) { std::vector<int> m; for (int v : full) m.push_back(S.tw[size_t(v)]); paths.push_back(m); }
        for (const auto& p : paths) {
            for (int v : {p.front(), p.back()}) { auto now = node_set_now(C); if (!has(now, v)) C.split_arc_at(v); }
            Arc a; a.path = p; a.landmark = true; C.arcs.push_back(a);
        }
        C.refresh();
        return int(paths.size());
    }

    // layout.cut_holes: a ring region gets four cuts per hole, along the hole's main axes
    int cut_holes(Layout& C, double snap = 0.1) {
        int ncut = 0;
        std::vector<std::pair<int, std::vector<int>>> jobs;
        for (int r = 0; r < C.nreg; ++r) {
            const auto& lp = C.loops[size_t(r)];
            if (lp.size() < 2) continue;
            auto bv = region_border_verts(C, r);
            std::vector<double> lens;
            for (const auto& loop : lp) { double s = 0; for (int i : loop) s += C.arcs[size_t(C.sec[size_t(i)].out_a)].len; lens.push_back(s); }
            double lmax = *std::max_element(lens.begin(), lens.end());
            for (size_t li = 0; li < bv.size(); ++li) {
                if (lens[li] == lmax) continue;
                const auto& pts = bv[li];
                V3 mean;
                for (int v : pts) mean = mean + S.V[size_t(v)];
                mean = mean * (1.0 / double(pts.size()));
                double Cv[9] = {0};
                for (int v : pts) { V3 x = S.V[size_t(v)] - mean; for (int a = 0; a < 3; ++a) for (int b = 0; b < 3; ++b) Cv[3 * a + b] += x[a] * x[b]; }
                double w[3], Q[9]; eig_sym3(Cv, w, Q);
                int ord[3] = {0, 1, 2};
                std::sort(ord, ord + 3, [&](int a, int b) { return w[a] > w[b]; });
                std::vector<int> other;
                for (size_t q = 0; q < bv.size(); ++q) if (q != li) other.insert(other.end(), bv[q].begin(), bv[q].end());
                std::sort(other.begin(), other.end()); other.erase(std::unique(other.begin(), other.end()), other.end());
                std::vector<int> onloop;
                for (int q : C.nodes) if (has(pts, q)) onloop.push_back(q);
                for (int ax = 0; ax < 2; ++ax) {
                    // the prototype's SVD sign is arbitrary; fix it so the order of the four cuts is stable
                    V3 d{Q[ord[ax]], Q[3 + ord[ax]], Q[6 + ord[ax]]};
                    int big = 0; for (int a = 1; a < 3; ++a) if (std::fabs(d[a]) > std::fabs(d[big])) big = a;
                    if (d[big] < 0) d = d * -1.0;
                    for (int sg = 0; sg < 2; ++sg) {
                        V3 dd = sg ? d * -1.0 : d;
                        int v = -1; double bp = -kInf;
                        for (int q : pts) { double s = dot(S.V[size_t(q)] - mean, dd); if (s > bp) { bp = s; v = q; } }
                        int nv_ = -1; double bd = kInf;               // a bend node close by is the better corner
                        for (int q : onloop) { double dq = norm(S.V[size_t(q)] - S.V[size_t(v)]); if (dq < 0.1 * lens[li] && dq < bd) { bd = dq; nv_ = q; } }
                        if (nv_ >= 0) v = nv_;
                        bool dup = false; for (const auto& j : jobs) if (j.first == v) dup = true;
                        if (!dup) jobs.push_back({v, other});
                    }
                }
            }
        }
        for (const auto& job : jobs) {
            int v = job.first;
            if (!S.tw.empty() && S.V[size_t(v)].x < -1e-6) continue;          // its twin's cut gets mirrored
            std::set<int> rs;
            for (int i = S.vf_start[size_t(v)]; i < S.vf_start[size_t(v) + 1]; ++i) rs.insert(C.reg[size_t(S.vf[size_t(i)])]);
            for (int r2 : rs) {
                auto bvs = region_border_verts(C, r2);
                std::vector<int> all;
                for (const auto& b : bvs) all.insert(all.end(), b.begin(), b.end());
                std::sort(all.begin(), all.end()); all.erase(std::unique(all.begin(), all.end()), all.end());
                std::vector<int> t2;
                for (int q : job.second) if (q != v && has(all, q)) t2.push_back(q);
                if (t2.empty()) continue;
                if (add_cut(C, r2, v, t2, snap)) ncut++;
                break;
            }
        }
        return ncut;
    }

    // layout.cross_cuts: carry a border straight across a narrow region (a band, a neck)
    int cross_cuts(Layout& C, double width, double flat = 130.0, double ratio = 2.2, double snap = 0.08, int maxcuts = 60, double min_area = 1.5) {
        int ncut = 0;
        std::set<std::pair<int, int>> banned;
        auto first_faces = [&]() {
            std::vector<int> ff(size_t(C.nreg), -1);
            for (size_t f = 0; f < S.F.size(); ++f) if (ff[size_t(C.reg[f])] < 0) ff[size_t(C.reg[f])] = int(f);
            return ff;
        };
        for (int round = 0; round < 4 * maxcuts; ++round) {
            if (ncut >= maxcuts) break;
            std::vector<int> rkey = first_faces();       // a region's name that survives re-numbering: its first face
            bool have = false; double bdt = kInf; int bv = -1, br = -1, bt = -1;
            std::set<std::pair<int, int>> tried;
            for (size_t i = 0; i < C.sec.size(); ++i) {
                const Sector& sc = C.sec[i];
                int v = sc.node, r = sc.reg;
                if (sc.ang < flat || tried.count({v, r}) || banned.count({v, rkey[size_t(r)]})) continue;
                if (!S.tw.empty() && S.V[size_t(v)].x < -1e-6) continue;
                if (C.node_sec.at(v).size() < 3 && sc.ang < 215) continue;
                tried.insert({v, r});
                ++stamp;
                for (int q : rverts(C, r)) if (!C.onarc[size_t(q)]) mark[size_t(q)] = stamp;
                mark[size_t(v)] = stamp;
                const int st = stamp;
                dijkstra(v, width, [&](int, int w) { return mark[size_t(w)] == st; });
                std::vector<std::pair<double, int>> cand;
                // the border as walked, per loop
                for (const auto& loop : C.loops[size_t(r)]) {
                    std::vector<int> vs;
                    for (int si : loop) {
                        const Sector& s2 = C.sec[size_t(si)];
                        const auto& p = C.arcs[size_t(s2.out_a)].path;
                        if (s2.out_e == 0) vs.insert(vs.end(), p.begin(), p.end() - 1);
                        else vs.insert(vs.end(), p.rbegin(), p.rend() - 1);
                    }
                    const size_t m = vs.size();
                    std::vector<double> pos(m, 0.0); double tot = 0;
                    for (size_t q = 0; q < m; ++q) {
                        double seg = norm(S.V[size_t(vs[(q + 1) % m])] - S.V[size_t(vs[q])]);
                        pos[q] = tot; tot += seg;
                    }
                    std::vector<size_t> mine;
                    for (size_t q = 0; q < m; ++q) if (vs[q] == v) mine.push_back(q);
                    for (size_t q = 0; q < m; ++q) {
                        int t = vs[q];
                        if (t == v) continue;
                        // t is a border vert: reached through an inside neighbour
                        double dt = kInf;
                        for (int k = gs[size_t(t)]; k < gs[size_t(t) + 1]; ++k) {
                            int nb = gn[size_t(k)];
                            if (dist[size_t(nb)] < kInf && !C.onarc[size_t(nb)]) dt = std::min(dt, dist[size_t(nb)] + gw[size_t(k)]);
                        }
                        if (!(dt <= width)) continue;
                        if (!mine.empty()) {
                            double along = kInf;
                            for (size_t k : mine) { double a = std::fabs(pos[q] - pos[k]); along = std::min(along, std::min(a, tot - a)); }
                            if (along < ratio * dt) continue;
                        }
                        cand.push_back({dt, t});
                    }
                }
                if (!cand.empty() && !S.tw.empty() && std::fabs(S.V[size_t(v)].x) < 1e-6) {   // from the mirror line, stay on it
                    std::vector<std::pair<double, int>> onax;
                    for (const auto& c : cand) if (std::fabs(S.V[size_t(c.second)].x) < 1e-6) onax.push_back(c);
                    if (!onax.empty()) cand = onax;
                }
                if (!cand.empty()) {
                    auto c = *std::min_element(cand.begin(), cand.end());
                    if (!have || c.first < bdt) { have = true; bdt = c.first; bv = v; br = r; bt = c.second; }
                    tried.erase({v, r});
                }
            }
            if (!have) break;
            int t = bt;
            {
                int best = -1; double bd = kInf;
                for (int q : C.nodes) {
                    if (q == bv) continue;
                    double d = norm(S.V[size_t(q)] - S.V[size_t(bt)]);
                    if (d < snap && flat_here(C, q, br) && d < bd) { bd = d; best = q; }
                }
                if (best >= 0) t = best;
            }
            banned.insert({bv, rkey[size_t(br)]});
            std::vector<Arc> keep = C.arcs;
            const size_t nkeep = keep.size();
            if (is_node(C, t) && !flat_here(C, t, br)) continue;      // lands on a corner
            if (add_cut(C, br, bv, {t})) {
                std::vector<double> ra = C.region_area();
                double mn = kInf;
                for (size_t a = nkeep; a < C.arcs.size(); ++a) for (int q : C.arcs[a].regs) mn = std::min(mn, ra[size_t(q)]);
                if (mn < min_area * bdt * bdt) {          // would chop off a crumb: undo
                    C.arcs.clear();
                    for (const auto& a : keep) { Arc b; b.path = a.path; b.landmark = a.landmark; C.arcs.push_back(b); }
                    C.refresh();
                } else ncut++;
            }
        }
        return ncut;
    }
};

void graph_line(const char* tag, const Layout& C) {
    double sq = 0, ls = 0;
    for (const auto& s : C.sec) sq += s.ang * s.ang;
    for (const auto& a : C.arcs) ls += a.len;
    std::printf("[gstage] %s: regions %d arcs %zu nodes %zu sectors %zu | angle sq sum %.2f | arc length sum %.6f\n",
                tag, C.nreg, C.arcs.size(), C.nodes.size(), C.sec.size(), sq, ls);
    std::fflush(stdout);
}

} // namespace

// ---- I/O ----------------------------------------------------------------------------
bool load_graph_text(const std::string& path, Graph& g, std::string& err) {
    std::ifstream f(path);
    if (!f) { err = "can't open " + path; return false; }
    std::string tag; int ver = 0;
    f >> tag >> ver;
    if (tag != "chisel-layout-graph" || ver != 1) { err = "not a layout graph v1"; return false; }
    std::string w; size_t nv = 0, nf = 0, na = 0, nl = 0;
    f >> w >> nv >> w >> nf >> w >> na;
    if (nv * 3 != g.V.size() || nf * 3 != g.F.size()) { err = "graph was made on a different mesh"; return false; }
    g.arcs.resize(na);
    for (auto& a : g.arcs) {
        int lmk = 0; size_t n = 0; f >> lmk >> n;
        a.landmark = lmk != 0; a.path.resize(n);
        for (auto& v : a.path) f >> v;
    }
    f >> w >> nl; g.lm_pts.resize(nl * 3);
    for (auto& x : g.lm_pts) f >> x;
    if (!f) { err = "graph file truncated"; return false; }
    return true;
}

bool load_obj_tris(const std::string& path, std::vector<double>& V, std::vector<int32_t>& F, std::string& err) {
    std::ifstream f(path);
    if (!f) { err = "can't open " + path; return false; }
    std::string line;
    V.clear(); F.clear();
    while (std::getline(f, line)) {
        if (line.size() > 2 && line[0] == 'v' && line[1] == ' ') {
            std::istringstream s(line.substr(2)); double x, y, z; s >> x >> y >> z;
            V.push_back(x); V.push_back(y); V.push_back(z);
        } else if (line.size() > 2 && line[0] == 'f' && line[1] == ' ') {
            std::istringstream s(line.substr(2)); std::string t; std::vector<int> ids;
            while (s >> t) ids.push_back(std::atoi(t.c_str()) - 1);
            for (size_t k = 1; k + 1 < ids.size(); ++k) { F.push_back(ids[0]); F.push_back(ids[k]); F.push_back(ids[k + 1]); }
        }
    }
    return true;
}

bool save_obj_quads(const std::string& path, const Result& r) {
    FILE* f = std::fopen(path.c_str(), "w");
    if (!f) return false;
    for (size_t i = 0; i + 2 < r.X.size(); i += 3) std::fprintf(f, "v %.6f %.6f %.6f\n", r.X[i], r.X[i + 1], r.X[i + 2]);
    for (size_t i = 0; i + 3 < r.Q.size(); i += 4)
        std::fprintf(f, "f %d %d %d %d\n", r.Q[i] + 1, r.Q[i + 1] + 1, r.Q[i + 2] + 1, r.Q[i + 3] + 1);
    std::fclose(f);
    return true;
}

// ---- graph building ---------------------------------------------------------------------
bool build_graph(const std::vector<double>& V, const std::vector<int32_t>& F,
                 const std::vector<std::vector<double>>& lines_in, const GraphOptions& o, Graph& out) {
    auto T0 = std::chrono::steady_clock::now();
    auto secs = [&]() { return std::chrono::duration<double>(std::chrono::steady_clock::now() - T0).count(); };
    Graph g0; g0.V = V; g0.F = F;
    Surf S; S.init(g0);
    if (S.V.empty() || S.F.empty()) return false;
    GraphBuilder B(S);
    const double R = B.R;
    std::vector<std::vector<V3>> lines;
    for (const auto& l : lines_in) {
        std::vector<V3> P;
        for (size_t i = 0; i + 2 < l.size(); i += 3) P.push_back({l[i], l[i + 1], l[i + 2]});
        if (P.size() >= 2) lines.push_back(P);
    }
    auto stage = [&](const std::string& tag, const std::vector<int>& L, int nreg) {
        std::map<int, long long> c; for (int l : L) c[l]++;
        long long sq = 0; for (const auto& kv : c) sq += kv.second * kv.second;
        std::printf("[gstage] %s: labels %zu nreg %d | label hist sq %lld  (%.1f s)\n", tag.c_str(), c.size(), nreg, sq, secs());
        std::fflush(stdout);
        if (!o.dump_prefix.empty()) {
            FILE* f = std::fopen((o.dump_prefix + "-L-" + tag + ".txt").c_str(), "w");
            if (f) { for (int l : L) std::fprintf(f, "%d\n", l); std::fclose(f); }
        }
    };
    int kc[3];
    std::vector<int> L = islands(S, B.E, kc);
    std::printf("[gstage] kind: flat %d ridge %d valley %d  (%.1f s)\n", kc[0], kc[1], kc[2], secs());
    int nreg = 0;
    std::vector<int> reg = B.face_labels(L, nreg); stage("islands", L, nreg);
    for (int i = 0; i < 4; ++i) {
        if (!B.close_short_arcs(L, reg, o.close * R)) break;
        reg = B.face_labels(L, nreg); stage("close" + std::to_string(i), L, nreg);
    }
    if (!lines.empty()) {
        if (B.merge_landmark_islands(L, lines)) reg = B.face_labels(L, nreg);
        stage("lmmerge", L, nreg);
    }
    if (o.min_width > 0) {
        if (B.min_width(L, 0.5 * o.min_width * R)) reg = B.face_labels(L, nreg);
        stage("minwidth", L, nreg);
    }
    if (B.enclose(L, reg, o.collar * R)) reg = B.face_labels(L, nreg);
    stage("enclose", L, nreg);
    if (o.max_region > 0) {
        // Repeat: a piece touching the middle joins its mirror image and can come out at up to
        // twice the cap (orc: the back of the head and neck stayed at 5-8%).
        for (int pass = 0; pass < 3 && B.split_big(L, o.max_region, o.max_shape); ++pass) reg = B.face_labels(L, nreg);
        stage("split", L, nreg);
    }
    Layout C(S);
    B.init_arcs(C, reg); graph_line("complex", C);
    std::printf("[gstage] outline_corners %d\n", B.outline_corners(C)); graph_line("outline", C);
    if (!lines.empty()) {
        for (const auto& P : lines) {
            std::vector<double> d = cumlen(P);
            size_t n = size_t(std::ceil(d.back() / 0.002));
            for (size_t k = 0; k < n; ++k) C.lm.push_back(interp(double(k) * 0.002, d, P));
        }
        if (!S.tw.empty()) { size_t n = C.lm.size(); for (size_t k = 0; k < n; ++k) C.lm.push_back(mirror(C.lm[k])); }
        C.lm_tree.build(C.lm.data(), int(C.lm.size()));
    }
    int nl = 0;
    for (const auto& P : lines) nl += B.add_line(C, P);
    std::printf("[gstage] add_line %d\n", nl); graph_line("lines", C);
    std::printf("[gstage] cut_holes %d\n", B.cut_holes(C)); graph_line("holes", C);
    std::printf("[gstage] cross_cuts %d\n", B.cross_cuts(C, o.width * R)); graph_line("cross", C);
    std::printf("[gstage] graph built in %.1f s\n", secs()); std::fflush(stdout);
    out.V = V; out.F = F; out.arcs.clear(); out.lm_pts.clear();
    for (const auto& a : C.arcs) { Graph::Arc A; A.path.assign(a.path.begin(), a.path.end()); A.landmark = a.landmark; out.arcs.push_back(A); }
    for (const auto& q : C.lm) { out.lm_pts.push_back(q.x); out.lm_pts.push_back(q.y); out.lm_pts.push_back(q.z); }
    return true;
}

bool load_landmark_lines(const std::string& path, std::vector<std::vector<double>>& lines, std::string& err) {
    std::ifstream f(path);
    if (!f) { err = "can't open " + path; return false; }
    lines.clear(); std::vector<double> cur; std::string line;
    while (std::getline(f, line)) {
        size_t h = line.find('#'); if (h != std::string::npos) line.resize(h);
        std::istringstream s(line); std::vector<double> t; double x;
        while (s >> x) t.push_back(x);
        if (t.size() >= 3) { cur.push_back(t[0]); cur.push_back(t[1]); cur.push_back(t[2]); }
        else if (!cur.empty()) { lines.push_back(cur); cur.clear(); }
    }
    if (!cur.empty()) lines.push_back(cur);
    return true;
}

bool save_graph_text(const std::string& path, const Graph& g) {
    FILE* f = std::fopen(path.c_str(), "w");
    if (!f) return false;
    std::fprintf(f, "chisel-layout-graph 1\nverts %zu faces %zu\narcs %zu\n", g.V.size() / 3, g.F.size() / 3, g.arcs.size());
    for (const auto& a : g.arcs) {
        std::fprintf(f, "%d %zu", a.landmark ? 1 : 0, a.path.size());
        for (int v : a.path) std::fprintf(f, " %d", v);
        std::fprintf(f, "\n");
    }
    std::fprintf(f, "lm %zu\n", g.lm_pts.size() / 3);
    for (size_t i = 0; i + 2 < g.lm_pts.size(); i += 3) std::fprintf(f, "%.17g %.17g %.17g\n", g.lm_pts[i], g.lm_pts[i + 1], g.lm_pts[i + 2]);
    std::fclose(f);
    return true;
}

// ---- the whole pipeline ---------------------------------------------------------------
bool build(const Graph& g, const Options& o, Result& out) {
#ifndef CHISEL_HAS_HIGHS
    (void)g; (void)o; (void)out;
    std::printf("[layout] built without HiGHS (CHISEL_WITH_HIGHS=OFF): no patch layout\n");
    return false;
#else
    auto T0 = std::chrono::steady_clock::now();
    auto secs = [&]() { return std::chrono::duration<double>(std::chrono::steady_clock::now() - T0).count(); };
    Surf S; S.init(g);
    Layout C(S);
    C.self_sym_pairs = o.self_sym_pairs; C.spoke_ratio = o.spoke_ratio; C.mis_w_fill = o.mis_w; C.len_mode = o.len_mode; C.mip_gap = o.mip_gap;
    C.start_relay = o.start_relay; C.count_solver = o.count_solver; C.relax_solver = o.relax_solver;
    for (size_t i = 0; i + 2 < g.lm_pts.size(); i += 3) C.lm.push_back({g.lm_pts[i], g.lm_pts[i + 1], g.lm_pts[i + 2]});
    if (!C.lm.empty()) C.lm_tree.build(C.lm.data(), int(C.lm.size()));
    for (const auto& a : g.arcs) { Arc A; A.path.assign(a.path.begin(), a.path.end()); A.landmark = a.landmark; C.arcs.push_back(A); }
    auto graph_line = [&]() {
        double sq = 0, ls = 0;
        for (const auto& s : C.sec) sq += s.ang * s.ang;
        for (const auto& a : C.arcs) ls += a.len;
        int unpaired = 0;          // arcs with no mirror twin: the mirrored cell count can't be met (one is enough)
        if (!S.tw.empty()) for (int t : C.arc_twin_map()) unpaired += t < 0;
        std::printf("[graph] regions %d arcs %zu nodes %zu sectors %zu | angle sq sum %.2f | arc length sum %.6f | twin %s",
                    C.nreg, C.arcs.size(), C.nodes.size(), C.sec.size(), sq, ls, S.tw.empty() ? "no" : "yes");
        if (unpaired) std::printf(", %d arcs WITHOUT a twin", unpaired);
        std::printf("\n");
        std::fflush(stdout);
    };
    C.refresh(); graph_line();
    const bool use_list = !o.corners_file.empty() || !o.corners.empty();   // corners listed as (vert, face)
    const bool given_corners = o.quad_corners || use_list;
    if (o.min_region > 0 && !given_corners) { std::printf("[merge_small] %d\n", C.merge_small(o.min_region * S.area / o.corner_quads)); graph_line(); }
    {
        int en = C.enough_nodes();
        std::printf("[enough_nodes] %d\n", en); graph_line();
        if (en < 0) { std::printf("[layout] a piece of the surface has no layout border (separate shell?): refused\n"); return false; }
    }
    const double h = std::sqrt(S.area / o.quads), hc = std::sqrt(S.area / (o.corner_quads > 0 ? o.corner_quads : o.quads));
    {
        auto tg = C.arc_targets(hc); double s = 0;
        for (double x : tg) s += x;
        std::printf("[targets] hc %.6f sum %.4f min %.4f max %.4f\n", hc, s,
                    *std::min_element(tg.begin(), tg.end()), *std::max_element(tg.begin(), tg.end()));
    }
    double tc = secs();
    if (given_corners) {
        // quad_corners: corner = the sector's region owns one quad at the node (straight = 2, inward = 3+)
        // corners_file: listed (vert, face) pairs; the sector is a corner when its region holds the face
        int inward = 0;
        std::set<std::pair<int, int>> listed;   // (vert, region)
        if (!o.corners_file.empty()) {
            std::ifstream cf(o.corners_file);
            if (!cf) { std::printf("[layout] can't read %s\n", o.corners_file.c_str()); return false; }
            int v = 0, f = 0;
            while (cf >> v >> f) listed.insert({v, C.reg[size_t(f)]});
        }
        for (const auto& vf : o.corners) listed.insert({vf.first, C.reg[size_t(vf.second)]});
        for (auto& sc : C.sec) {
            if (use_list) { sc.k = listed.count({sc.node, sc.reg}) ? 1 : 2; continue; }
            std::set<int> qs;
            for (int i = S.vf_start[size_t(sc.node)]; i < S.vf_start[size_t(sc.node) + 1]; ++i) {
                int f = S.vf[size_t(i)];
                if (C.reg[size_t(f)] == sc.reg) qs.insert(f / 2);
            }
            sc.k = qs.size() == 1 ? 1 : 2;
            inward += qs.size() >= 3;
        }
        std::vector<double> ra = C.region_area(), per(size_t(C.nreg), 0.0);
        for (const auto& a : C.arcs) { per[size_t(a.regs[0])] += a.len; per[size_t(a.regs[1])] += a.len; }
        C.roundness.assign(size_t(C.nreg), 0.0); C.ngon_ok.clear();
        std::map<int, int> types;
        for (int r : C.loop_order) {
            C.roundness[size_t(r)] = 4.0 * std::sqrt(ra[size_t(r)]) / std::max(per[size_t(r)], 1e-9);
            int nk = C.corners_of(r); types[nk]++;
            if (nk == 3 || nk == 5) C.ngon_ok.insert(r);
        }
        std::printf("[quad corners] poles %d, inward corners %d, regions by corners {", C.node_poles(), inward);
        for (const auto& kv : types) std::printf(" %d: %d", kv.first, kv.second);
        std::printf(" }\n"); std::fflush(stdout);
    } else {
    if (!C.solve_corners_fast(o.pole_price, o.sym, hc, o.mid_price, o.round_min, o.round_max, o.short_price)) return false;
    {
        int nc = 0; double st = 0;
        for (int i = 0; i < int(C.sec.size()); ++i) { nc += C.sec[size_t(i)].k == 1; st += C.strain(i); }
        std::vector<int> types; for (int r : C.loop_order) types.push_back(C.corners_of(r));
        std::sort(types.begin(), types.end());
        std::printf("[fast corners] corners %d poles %d strain %.4f types", nc, C.node_poles(), st);
        for (int t : types) std::printf(" %d", t);
        std::printf(" %.2f s\n", secs() - tc); std::fflush(stdout);
    }
    // The pairs fallback (last argument) works but scores ~10x slower: minutes on the merged
    // smiley at R128. Off until the repair gets a time budget / cheaper pair scoring.
    C.improve_corners(hc, o.pole_price, o.len_w, o.max_eval, o.sym, o.mid_price, -1.0);
    }
    if (o.sym && o.midline_span > 0) C.break_midline_wires(h, o.midline_span);
    if (std::getenv("CHISEL_LAYOUT_DIAG")) {          // DIAG (temporary): which region's rules make the counts impossible
        const double ppd = o.pair_price > 0 ? o.pair_price : -1.0;
        for (int r : C.loop_order) {
            C.diag_skip = {r}; Quant q;
            if (!C.quantize(h, false, ppd, q)) continue;
            V3 c; int nf = 0;
            for (size_t f = 0; f < S.F.size(); ++f) if (C.reg[f] == r) { c = c + S.V[size_t(S.F[f][0])]; nf++; }
            c = c * (1.0 / std::max(nf, 1));
            std::printf("[diag] without region %d's rules the counts solve: %d corners, %zu sides, at (%+.2f %+.2f %+.2f)\n",
                        r, C.corners_of(r), q.sides[size_t(r)].size(), c.x, c.y, c.z);
            for (const auto& sd : q.sides[size_t(r)]) {
                std::printf("[diag]    side:");
                for (const auto& e : sd) std::printf(" arc%d(%s, other region %d)", e.first, e.second ? "rev" : "fwd",
                                                     C.arcs[size_t(e.first)].regs[0] == r ? C.arcs[size_t(e.first)].regs[1] : C.arcs[size_t(e.first)].regs[0]);
                std::printf("\n");
            }
        }
        C.diag_skip.clear();
    }
    std::printf("corner solve: %.1f s (fast)\n", secs() - tc);
    {
        std::map<int, int> val; int poles = 0;
        for (int v : C.nodes) { int s = 0; for (int i : C.node_sec.at(v)) s += C.sec[size_t(i)].k; val[s]++; poles += s != 4; }
        std::map<int, int> types; for (int r : C.loop_order) types[C.corners_of(r)]++;
        std::printf("node valences {");
        for (const auto& kv : val) std::printf(" %d: %d", kv.first, kv.second);
        std::printf(" } -> poles %d | regions by corner count {", poles);
        for (const auto& kv : types) std::printf(" %d: %d", kv.first, kv.second);
        std::printf(" }\n"); std::fflush(stdout);
    }
    // size fit: rows by surface, not by outline; quad count corrected in the same loop;
    // the best round wins, not the last (the fit swings, it doesn't settle)
    const double pp = o.pair_price > 0 ? o.pair_price : -1.0;
    C.boost.assign(size_t(C.nreg), 1.0);
    double hh = h, bsc = kInf; bool have_best = false, have_res = false;
    Filled best, res; std::vector<int> best_split; std::set<int> best_banned;
    // Fallback when no round lands within 15% of the quad count: the best score anyway. It used
    // to keep the LAST round: orc 2026-12-01 kept spread 2.01 over 1.26.
    double fsc = kInf; Filled fbest; std::vector<int> f_split; std::set<int> f_banned; bool have_fb = false;
    for (int it = 0; it <= o.fit_sizes; ++it) {
        C.mip_time = it == 0 ? 60.0 : o.fit_time;
        Filled r2;
        if (!fill(C, hh, o.relax, o.sym, o.area_w, pp, r2, true, o.relax_all)) break;
        res = r2; have_res = true;
        const auto& X = res.X; const auto& Q = res.Q;
        std::vector<double> qa(Q.size());
        for (size_t i = 0; i < Q.size(); ++i) qa[i] = quad_area(X, Q[i]);
        double med = median(qa), mean = 0, var = 0, lo = 0, hi = 0;
        for (double a : qa) mean += a;
        mean /= double(qa.size());
        for (double a : qa) { var += (a - mean) * (a - mean); lo += a < 0.5 * med; hi += a > 2 * med; }
        double sd = std::sqrt(var / double(qa.size()));
        lo /= double(qa.size()); hi /= double(qa.size());
        double sc = sd / mean + 2.0 * lo + 2.0 * hi;
        // Poles are priced too (100 x pole share): later rounds even sizes by adding 3/5 pairs,
        // and on the orc that was 118 -> 328 poles, clumped, for spread 0.66 -> 0.49.
        int rpoles = 0; { std::vector<int> vv = unique_valence(Q, X.size()); for (int v : vv) rpoles += v != 4; }
        sc += 100.0 * double(rpoles) / double(std::max<size_t>(Q.size(), 1));
        std::vector<double> rs(size_t(C.nreg), 0.0), rc(size_t(C.nreg), 0.0), ratio(size_t(C.nreg), 0.0);
        for (size_t i = 0; i < Q.size(); ++i) { rs[size_t(res.qpatch[i])] += qa[i]; rc[size_t(res.qpatch[i])] += 1; }
        double rmin = kInf, rmax = -kInf;
        for (int r = 0; r < C.nreg; ++r) {
            ratio[size_t(r)] = rs[size_t(r)] / std::max(rc[size_t(r)], 1.0) / med;
            rmin = std::min(rmin, ratio[size_t(r)]); rmax = std::max(rmax, ratio[size_t(r)]);
        }
        // Count miss is a price, not a gate (orc 2026-12-01: a 4% gate kept spread 0.66 over 0.49 at +6%).
        const double miss = std::fabs(double(Q.size()) / o.quads - 1.0);
        bool ok_n = miss <= 0.15;
        std::printf("size fit %d: spread %.2f, <0.5x %.1f%%, >2x %.1f%%; region cell size vs median %.2f..%.2f; %zu quads, %d poles\n",
                    it, sd / mean, 100 * lo, 100 * hi, rmin, rmax, Q.size(), rpoles);
        if (!S.tw.empty()) {
            KdTree xt; xt.build(X.data(), int(X.size()));
            std::vector<double> el; for (const auto& qq : Q) el.push_back(norm(X[size_t(qq[1])] - X[size_t(qq[0])]));
            double el_ = median(el); std::vector<double> dm(X.size());
            par_for(int(X.size()), [&](int a, int b) { for (int i = a; i < b; ++i) xt.nearest(mirror(X[size_t(i)]), &dm[size_t(i)]); });
            size_t bad = 0; for (double d : dm) bad += d > 0.1 * el_;
            if (bad) std::printf("   MIRROR: %.1f%% of points mirrored\n", 100.0 * (1.0 - double(bad) / double(X.size())));
            else std::printf("   mirror: 100%%\n");
        }
        std::printf("   [%.1f s]\n", secs()); std::fflush(stdout);
        if (ok_n && sc + miss < bsc) { bsc = sc + miss; best = res; have_best = true; best_split = C.split_poles; best_banned = C.banned; }
        const double fs = sc + miss;
        if (!have_best && fs < fsc) { fsc = fs; fbest = res; have_fb = true; f_split = C.split_poles; f_banned = C.banned; }
        for (int r = 0; r < C.nreg; ++r) {
            double f = rc[size_t(r)] > 0 ? ratio[size_t(r)] : 1.0;
            C.boost[size_t(r)] = std::min(4.0, std::max(0.4, C.boost[size_t(r)] * std::pow(std::sqrt(f), 0.8)));
        }
        hh = hh * std::pow(std::sqrt(double(Q.size()) / o.quads), 0.7);
    }
    if (!have_res) return false;
    if (have_best) { res = best; C.split_poles = best_split; C.banned = best_banned; }
    else if (have_fb) {
        std::printf("size fit: no round within 15%% of %d quads, keeping the best score anyway\n", o.quads);
        res = fbest; C.split_poles = f_split; C.banned = f_banned;
    }
    const auto& X = res.X; const auto& Q = res.Q;
    std::vector<double> qa(Q.size()); double mean = 0, var = 0, lo = 0, hi = 0;
    for (size_t i = 0; i < Q.size(); ++i) { qa[i] = quad_area(X, Q[i]); mean += qa[i]; }
    mean /= double(Q.size()); double med = median(qa);
    for (double a : qa) { var += (a - mean) * (a - mean); lo += a < 0.5 * med; hi += a > 2 * med; }
    double spread = std::sqrt(var / double(Q.size())) / mean;
    std::vector<int> val = unique_valence(Q, X.size());
    int poles = 0, p3 = 0, p5 = 0;
    for (int v : val) { poles += v != 4; p3 += v == 3; p5 += v >= 5; }
    std::printf("size fit kept: spread %.2f, <0.5x %.1f%%, >2x %.1f%%, %zu quads\n", spread, 100 * lo / double(Q.size()), 100 * hi / double(Q.size()), Q.size());
    std::printf("patches with unequal facing sides (one 3/5 pair each): %zu; kept plain (no cut fits): %zu\n", C.split_poles.size(), C.banned.size());
    std::printf("total time: %.1f s\n", secs());
    std::printf("mesh: %zu quads, %zu verts, poles %d (3 edges: %d, 5+: %d)\n", Q.size(), X.size(), poles, p3, p5);
    out.X.clear(); for (const auto& x : X) { out.X.push_back(x.x); out.X.push_back(x.y); out.X.push_back(x.z); }
    out.Q.clear(); for (const auto& q : Q) out.Q.insert(out.Q.end(), q.begin(), q.end());
    out.qpatch = res.qpatch; out.poles = poles; out.spread = spread;
    {
        // Doublets: a point held by just two quads that share both its edges (a fill can leave
        // one where a turning row meets a patch side). The two quads fold over the same two
        // corners, so the point goes and they become one quad (a x c y).
        size_t ndb = 0;
        for (int round = 0; round < 8; ++round) {
            const size_t nq0 = out.Q.size() / 4;
            std::vector<std::vector<int>> vq(out.X.size() / 3);
            for (size_t i = 0; i < nq0; ++i) for (int k = 0; k < 4; ++k) vq[size_t(out.Q[4 * i + size_t(k)])].push_back(int(i));
            std::vector<char> gone(nq0, 0), vgone(vq.size(), 0);
            size_t found = 0;
            for (size_t v = 0; v < vq.size(); ++v) {
                if (vq[v].size() != 2) continue;
                int q1 = vq[v][0], q2 = vq[v][1];
                if (gone[size_t(q1)] || gone[size_t(q2)]) continue;
                auto at = [&](int q) { int k = 0; while (out.Q[4 * size_t(q) + size_t(k)] != int(v)) ++k; return k; };
                int k1 = at(q1), k2 = at(q2);
                int a = out.Q[4 * size_t(q1) + size_t((k1 + 1) % 4)], x = out.Q[4 * size_t(q1) + size_t((k1 + 2) % 4)], c = out.Q[4 * size_t(q1) + size_t((k1 + 3) % 4)];
                int c2 = out.Q[4 * size_t(q2) + size_t((k2 + 1) % 4)], y = out.Q[4 * size_t(q2) + size_t((k2 + 2) % 4)], a2 = out.Q[4 * size_t(q2) + size_t((k2 + 3) % 4)];
                if (c2 != c || a2 != a || x == y) continue;          // not a clean doublet: the checks below decide
                out.Q[4 * size_t(q1)] = a; out.Q[4 * size_t(q1) + 1] = x; out.Q[4 * size_t(q1) + 2] = c; out.Q[4 * size_t(q1) + 3] = y;
                gone[size_t(q2)] = 1; vgone[v] = 1; found++;
            }
            if (!found) break;
            ndb += found;
            std::vector<int32_t> Q2; std::vector<int32_t> qp2;
            for (size_t i = 0; i < nq0; ++i) if (!gone[i]) {
                Q2.insert(Q2.end(), out.Q.begin() + long(4 * i), out.Q.begin() + long(4 * i + 4));
                if (i < out.qpatch.size()) qp2.push_back(out.qpatch[i]);
            }
            std::vector<int> remap(vq.size(), -1); std::vector<double> X2;
            for (size_t v = 0; v < vq.size(); ++v) if (!vgone[v]) { remap[v] = int(X2.size() / 3); X2.insert(X2.end(), out.X.begin() + long(3 * v), out.X.begin() + long(3 * v + 3)); }
            for (auto& i : Q2) i = remap[size_t(i)];
            out.Q.swap(Q2); out.X.swap(X2); if (!qp2.empty()) out.qpatch.swap(qp2);
        }
        if (ndb) {
            std::printf("[layout] %zu doublet point(s) dissolved\n", ndb);
            std::vector<int> val(out.X.size() / 3, 0);
            std::set<uint64_t> es;
            for (size_t i = 0; i + 3 < out.Q.size(); i += 4) for (int k = 0; k < 4; ++k) es.insert(ekey(out.Q[i + size_t(k)], out.Q[i + size_t((k + 1) % 4)]));
            for (uint64_t e : es) { val[size_t(e >> 32)]++; val[size_t(uint32_t(e))]++; }
            out.poles = 0; for (int v : val) out.poles += v != 4;
        }
    }
    {
        // A patch that filled wrong can leave the quads open or folded; that must never reach
        // the scene. Every edge must join exactly two quads. A quad wound backwards (seen at a
        // 3/5 pair on the smiley, in the prototype too) is turned round: windings are spread
        // quad to quad from the first, then the whole shell made to face out.
        const size_t nq = out.Q.size() / 4;
        std::unordered_map<uint64_t, std::vector<int>> eq; eq.reserve(nq * 4);
        for (size_t i = 0; i < nq; ++i)
            for (int k = 0; k < 4; ++k) eq[ekey(out.Q[4 * i + size_t(k)], out.Q[4 * i + size_t((k + 1) % 4)])].push_back(int(i));
        size_t bad = 0, badq = 0, badv = 0;
        for (const auto& kv : eq) {
            if (kv.second.size() == 2) continue;
            if (bad < 6) {
                const int a = int(kv.first >> 32), b = int(uint32_t(kv.first));
                const double* P = &out.X[3 * size_t(a)];
                std::printf("[layout]   bad edge %d-%d at (%+.3f %+.3f %+.3f) in %zu quad(s), regions", a, b, P[0], P[1], P[2], kv.second.size());
                for (int q : kv.second) std::printf(" %d", size_t(q) < out.qpatch.size() ? out.qpatch[size_t(q)] : -1);
                std::printf("\n");
            }
            bad++;
        }
        // four different corners; the diagonal the app splits along (0-2) is neither an edge nor
        // shared with another quad (two quads over the same two corners = a fold)
        std::unordered_map<uint64_t, int> diag; diag.reserve(nq);
        for (size_t i = 0; i < nq; ++i) diag[ekey(out.Q[4 * i], out.Q[4 * i + 2])]++;
        // Two quads that touch only at two opposite corners are a fine quad mesh, but split along
        // that same diagonal their tris would stack: the second one splits along its other one.
        for (size_t i = 0; i < nq; ++i) {
            int* c = &out.Q[4 * i];
            uint64_t d0 = ekey(c[0], c[2]), d1 = ekey(c[1], c[3]);
            if (diag[d0] < 2 || eq.count(d1) || diag.count(d1)) continue;
            diag[d0]--; diag[d1]++;
            int t = c[0]; c[0] = c[1]; c[1] = c[2]; c[2] = c[3]; c[3] = t;
        }
        for (size_t i = 0; i < nq; ++i) {
            const int* c = &out.Q[4 * i];
            bool dup = c[0] == c[1] || c[0] == c[2] || c[0] == c[3] || c[1] == c[2] || c[1] == c[3] || c[2] == c[3];
            const bool de = eq.count(ekey(c[0], c[2])) > 0, sd = diag[ekey(c[0], c[2])] > 1;
            if (dup || de || sd) {
                if (badq < 6) {
                    const double* P = &out.X[3 * size_t(c[0])];
                    std::printf("[layout]   bad quad %zu (region %d) at (%+.3f %+.3f %+.3f): %s\n", i, i < out.qpatch.size() ? out.qpatch[i] : -1,
                                P[0], P[1], P[2], dup ? "repeated corner" : de ? "diagonal is an edge" : "diagonal shared with another quad");
                }
                badq++;
            }
        }
        {                                      // the quads round each point make one fan
            std::unordered_map<int, std::vector<std::pair<int, int>>> fan;
            for (size_t i = 0; i < nq; ++i)
                for (int k = 0; k < 4; ++k)
                    fan[out.Q[4 * i + size_t(k)]].push_back({out.Q[4 * i + size_t((k + 1) % 4)], out.Q[4 * i + size_t((k + 3) % 4)]});
            for (const auto& kv : fan) {
                // its ring (the far ends of each quad's two spokes, joined) must be one closed loop
                const auto& f = kv.second;
                std::unordered_map<int, std::vector<int>> ring;
                for (const auto& e : f) { ring[e.first].push_back(e.second); ring[e.second].push_back(e.first); }
                bool ok = ring.size() == f.size();
                for (const auto& r : ring) ok = ok && r.second.size() == 2;
                if (ok) {
                    int start = f[0].first, prev = -1, cur = start; size_t n = 0;
                    do { const auto& nb = ring[cur]; int nx = nb[0] != prev ? nb[0] : nb[1]; prev = cur; cur = nx; ++n; }
                    while (cur != start && n <= f.size());
                    ok = n == f.size();
                }
                badv += !ok;
            }
        }
        if (bad || badq || badv) {
            std::printf("[layout] result not a clean closed surface (%zu bad edges, %zu bad quads, %zu pinched points): refused\n", bad, badq, badv);
            return false;
        }
        auto has_dir = [&](size_t q, int a, int b) {
            for (int k = 0; k < 4; ++k) if (out.Q[4 * q + size_t(k)] == a && out.Q[4 * q + size_t((k + 1) % 4)] == b) return true;
            return false;
        };
        std::vector<signed char> done(nq, 0); size_t flipped = 0;
        for (size_t s0 = 0; s0 < nq; ++s0) {
            if (done[s0]) continue;
            done[s0] = 1; std::vector<size_t> st{s0};
            while (!st.empty()) {
                size_t q = st.back(); st.pop_back();
                for (int k = 0; k < 4; ++k) {
                    int a = out.Q[4 * q + size_t(k)], b = out.Q[4 * q + size_t((k + 1) % 4)];
                    for (int o2 : eq[ekey(a, b)]) {
                        size_t o = size_t(o2);
                        if (o == q || done[o]) continue;
                        if (has_dir(o, a, b)) { std::swap(out.Q[4 * o + 1], out.Q[4 * o + 3]); flipped++; }   // same way round = backwards
                        done[o] = 1; st.push_back(o);
                    }
                }
            }
        }
        double vol = 0;
        for (size_t i = 0; i < nq; ++i) {
            auto P = [&](int k) { size_t v = size_t(out.Q[4 * i + size_t(k)]); return V3{out.X[3 * v], out.X[3 * v + 1], out.X[3 * v + 2]}; };
            vol += dot(P(0), cross(P(1), P(2))) + dot(P(0), cross(P(2), P(3)));
        }
        if (vol < 0) for (size_t i = 0; i < nq; ++i) std::swap(out.Q[4 * i + 1], out.Q[4 * i + 3]);
        if (flipped) std::printf("[layout] %zu quad(s) were wound backwards: turned round\n", flipped);
    }
    return true;
#endif
}

} // namespace patch_layout
