#include "core/body/skeleton_model.hpp"

#include <stdexcept>

namespace kinect2::body {
namespace {
constexpr std::array<Joint, joint_count> parents{
  Joint::spine_base, Joint::spine_base, Joint::spine_mid, Joint::spine_shoulder, Joint::neck,
  Joint::spine_shoulder, Joint::shoulder_left, Joint::elbow_left, Joint::wrist_left, Joint::hand_left, Joint::hand_left,
  Joint::spine_shoulder, Joint::shoulder_right, Joint::elbow_right, Joint::wrist_right, Joint::hand_right, Joint::hand_right,
  Joint::spine_base, Joint::hip_left, Joint::knee_left, Joint::ankle_left,
  Joint::spine_base, Joint::hip_right, Joint::knee_right, Joint::ankle_right
};
static_assert(joint_count == 25);
static_assert([] {
  if (parents[0] != Joint::spine_base) return false;
  for (std::size_t i = 1; i < parents.size(); ++i)
    if (joint_index(parents[i]) >= i) return false;
  return true;
}());
} // namespace

Joint joint_parent(Joint joint) {
  return parents.at(joint_index(joint));
}

AnatomicalPose choose_anatomical_pose(
    const AnatomicalHypotheses& hypotheses, const BonePriors& priors) {
  std::vector<JointChoices> choices;
  choices.reserve(joint_count);
  for (std::size_t i = 0; i < joint_count; ++i) {
    choices.push_back({joint_index(parents[i]), priors[i].length_m,
                       priors[i].sigma_m, hypotheses[i]});
  }
  const auto selected = choose_pose(choices);
  AnatomicalPose result{};
  result.cost = selected.cost;
  for (std::size_t i = 0; i < joint_count; ++i) {
    result.hypothesis_indices[i] = selected.indices[i];
    result.positions_m[i] = hypotheses[i][selected.indices[i]].position_m;
  }
  return result;
}

} // namespace kinect2::body
