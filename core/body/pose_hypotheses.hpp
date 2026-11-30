#pragma once

#include <array>
#include <cmath>
#include <cstddef>
#include <limits>
#include <optional>
#include <stdexcept>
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
inline PoseChoice choose_pose(const std::vector<JointChoices>& joints) {
  if (joints.empty() || joints[0].parent != 0)
    throw std::invalid_argument("invalid pose root");
  std::vector<std::vector<double>> costs(joints.size());
  std::vector<std::vector<std::size_t>> back(joints.size());
  for (std::size_t j = 0; j < joints.size(); ++j) {
    const auto& node = joints[j];
    if (node.hypotheses.empty() || (j && (node.parent >= j ||
        !std::isfinite(node.bone_length_m) || node.bone_length_m <= 0 ||
        !std::isfinite(node.bone_sigma_m) || node.bone_sigma_m <= 0)))
      throw std::invalid_argument("invalid joint choices");
    for (const auto& h : node.hypotheses) {
      if (!std::isfinite(h.observation_cost) || h.observation_cost < 0)
        throw std::invalid_argument("invalid observation cost");
      if (h.position_m)
        for (double v : *h.position_m)
          if (!std::isfinite(v)) throw std::invalid_argument("invalid position");
      costs[j].push_back(h.observation_cost);
    }
  }
  for (std::size_t j = joints.size(); --j > 0;) {
    const auto& node = joints[j];
    const auto p = node.parent;
    back[j].resize(joints[p].hypotheses.size());
    for (std::size_t a = 0; a < costs[p].size(); ++a) {
      double best = std::numeric_limits<double>::infinity();
      const auto& x = joints[p].hypotheses[a].position_m;
      for (std::size_t b = 0; b < costs[j].size(); ++b) {
        double score = costs[j][b];
        const auto& y = node.hypotheses[b].position_m;
        if (x && y) {
          const double d = std::hypot((*x)[0]-(*y)[0], (*x)[1]-(*y)[1], (*x)[2]-(*y)[2]);
          const double r = std::abs(d-node.bone_length_m)/node.bone_sigma_m;
          score += r <= 1 ? 0.5*r*r : r-0.5;
        }
        if (score < best) { best = score; back[j][a] = b; }
      }
      costs[p][a] += best;
    }
  }
  PoseChoice out{{}, std::numeric_limits<double>::infinity()};
  out.indices.resize(joints.size());
  for (std::size_t a = 0; a < costs[0].size(); ++a)
    if (costs[0][a] < out.cost) { out.cost = costs[0][a]; out.indices[0] = a; }
  if (!std::isfinite(out.cost)) throw std::overflow_error("pose cost overflow");
  for (std::size_t j = 1; j < joints.size(); ++j)
    out.indices[j] = back[j][out.indices[joints[j].parent]];
  return out;
}

} // namespace kinect2::body
