#pragma once

#include "core/body/pose_hypotheses.hpp"

#include <array>
#include <cstddef>
#include <optional>
#include <vector>

namespace kinect2::body {

// Internal parent-first ordering, NOT the Kinect SDK JointType wire values.
enum class Joint : std::size_t {
  spine_base, spine_mid, spine_shoulder, neck, head,
  shoulder_left, elbow_left, wrist_left, hand_left, hand_tip_left, thumb_left,
  shoulder_right, elbow_right, wrist_right, hand_right, hand_tip_right, thumb_right,
  hip_left, knee_left, ankle_left, foot_left,
  hip_right, knee_right, ankle_right, foot_right,
  count
};
inline constexpr std::size_t joint_count = static_cast<std::size_t>(Joint::count);
constexpr std::size_t joint_index(Joint joint) noexcept {
  return static_cast<std::size_t>(joint);
}

struct BonePrior {
  double length_m;
  double sigma_m;
};
using BonePriors = std::array<BonePrior, joint_count>;
using AnatomicalHypotheses = std::array<std::vector<JointHypothesis>, joint_count>;
struct AnatomicalPose {
  std::array<std::optional<std::array<double, 3>>, joint_count> positions_m;
  std::array<std::size_t, joint_count> hypothesis_indices;
  double cost;
};

// Root is its own parent. Throws for an invalid joint ID.
Joint joint_parent(Joint joint);

// The caller supplies person-specific or explicitly chosen initial bone
// priors, indexed by child joint. The root prior is ignored. Every joint
// needs at least one hypothesis, which may be an explicit missing value.
// This selects supplied hypotheses; it does not initialize or track a person.
AnatomicalPose choose_anatomical_pose(
    const AnatomicalHypotheses& hypotheses, const BonePriors& priors);

} // namespace kinect2::body
