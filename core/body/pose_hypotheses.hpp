#pragma once

#include <array>
#include <cstddef>
#include <optional>
#include <vector>

namespace kinect2::body {

struct JointHypothesis {
  std::optional<std::array<double, 3>> position_m;
  double observation_cost;
};
struct JointChoices {
  // Root is index 0; each other parent must precede its child.
  std::size_t parent;
  double bone_length_m;
  double bone_sigma_m;
  std::vector<JointHypothesis> hypotheses;
};
struct PoseChoice {
  std::vector<std::size_t> indices;
  double cost;
};

// Exact minimum over the supplied discrete tree hypotheses. Costs are
// dimensionless; bone residual uses Huber loss with transition at 1 sigma.
// A missing hypothesis pays its observation cost but no bone cost. Callers
// must set missing penalties explicitly; this does not infer a hidden joint.
PoseChoice choose_pose(const std::vector<JointChoices>& joints);

} // namespace kinect2::body
