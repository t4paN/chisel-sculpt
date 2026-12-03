#pragma once
// Patch layout on the GPU (layout_gpu.cpp): the row counts (a swarm search instead of the HiGHS solve), the
// cross field's linear solve, the loops round's searches and the fills' relax. attach() once with a device whose
// context is current on the calling thread (GL: this thread for good); solve_counts() is then a
// patch_layout::CountSolver, solve_field() a FieldSolver, trace_loops() a LoopSolver, relax() a RelaxSolver.
#include <complex>
#include <vector>

#include "gpu/gpu.h"
#include "patch_layout.h"

namespace layout_gpu {
void attach(const gpu::Device& dev);
#ifdef CHISEL_LAYOUT_GPU_APP
// The app (native GL): the layout runs on a thread of its own, and a GL context is current on one thread at a
// time, so it borrows a hidden window's context, not shared with the app's (nothing it does can reach the app's
// GL state). app_context() on the main thread (GLFW makes windows there only), once is enough: false = no GPU.
// app_begin() / app_end() on the layout's thread around the work; one thread at a time (a cancelled merge's
// layout can still be running): app_begin() waits for it.
bool app_context();
bool app_begin();
void app_end();
#endif
bool solve_counts(const patch_layout::CountProblem& p, std::vector<int>& cnt);
bool trace_loops(const patch_layout::LoopGraph& g, const std::vector<int>& starts, std::vector<std::vector<int>>& loops);
bool solve_field(const patch_layout::FieldSystem& A, const std::vector<std::complex<double>>& b,
                 std::vector<std::complex<double>>& x, double tol, int& its);
bool relax(const patch_layout::RelaxProblem& R, std::vector<double>& X, std::vector<int>& pf, std::vector<double>& pb);
}
