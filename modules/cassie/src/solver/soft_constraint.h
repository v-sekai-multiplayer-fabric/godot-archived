#pragma once

// Solver-internal header. Eigen leaks only into solver/* — outside files
// (constraints/, sketch/, curves/, beautifier, GDScript) never see it.

#include <Eigen/Dense>

namespace cassie_solver {

// Abstract base for a "soft" KKT constraint block. Adds a positive
// semidefinite term to the fidelity-energy Hessian (A_grad += A_c) and a
// linear term to the right-hand side (b_top += b_c).
class SoftConstraintBlock {
public:
	virtual ~SoftConstraintBlock() = default;
	virtual void get_blocks(Eigen::MatrixXd &r_A, Eigen::VectorXd &r_b) const = 0;
};

} // namespace cassie_solver
