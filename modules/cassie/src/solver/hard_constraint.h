#pragma once

// Solver-internal header. Eigen leaks only into solver/* — outside files
// (constraints/, sketch/, curves/, beautifier, GDScript) never see it.

#include <Eigen/Dense>

namespace cassie_solver {

// Abstract base for a "hard" KKT constraint block. Returns the matrix C_i
// (3 rows × 3N cols typically) and the right-hand-side b_i added to the
// equality-constrained system.
class HardConstraintBlock {
public:
	virtual ~HardConstraintBlock() = default;
	virtual void get_blocks(Eigen::MatrixXd &r_C, Eigen::VectorXd &r_b) const = 0;
	virtual int row_count() const = 0;
};

} // namespace cassie_solver
