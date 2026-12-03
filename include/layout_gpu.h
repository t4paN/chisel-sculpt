#pragma once
// Patch layout on the GPU (layout_gpu.cpp): the row counts (a swarm search instead of the HiGHS solve) and
// the cross field's linear solve. attach() once with a device whose context is current on the calling thread
// (GL: this thread for good); solve_counts() is then a patch_layout::CountSolver, solve_field() a FieldSolver.
#include <complex>
#include <vector>

#include "gpu/gpu.h"
#include "patch_layout.h"

namespace layout_gpu {
void attach(const gpu::Device& dev);
bool solve_counts(const patch_layout::CountProblem& p, std::vector<int>& cnt);
bool trace_loops(const patch_layout::LoopGraph& g, const std::vector<int>& starts, std::vector<std::vector<int>>& loops);
bool solve_field(const patch_layout::FieldSystem& A, const std::vector<std::complex<double>>& b,
                 std::vector<std::complex<double>>& x, double tol, int& its);
}
