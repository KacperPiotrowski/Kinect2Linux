#pragma once

#include "core/body/skeleton_model.hpp"

namespace kinect2::body {

struct JointObservation {
  std::array<double, 3> position_m;
  double sigma_m;
};
using JointObservations = std::array<std::optional<JointObservation>, joint_count>;

struct PoseFit {
  std::array<std::optional<std::array<double, 3>>, joint_count> positions_m{};
  double initial_cost = 0;
  double final_cost = 0;
  std::size_t active_joints = 0;
  bool converged = false;
};

// CPU reference: refine supplied, anatomically labeled observations using
// isotropic uncertainty and soft bone constraints. Missing joints remain
// missing; no hidden-joint reconstruction or pose initialization is done.
// Costs are dimensionless. Throws for invalid input or unusable solutions.
PoseFit fit_pose(const JointObservations& observations, const BonePriors& priors,
                 int max_iterations = 50);

} // namespace kinect2::body
