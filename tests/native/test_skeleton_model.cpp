#include <array>
#include <cassert>
#include <cmath>
#include <cstddef>
#include <optional>
#include <stdexcept>

#ifdef KINECT2_TEST_MODULES
import kinect2.body;
#else
#include "core/body/skeleton_model.hpp"
#endif

using namespace kinect2::body;
int main() {
  static_assert(joint_count == 25);
  for (std::size_t i = 1; i < joint_count; ++i)
    assert(joint_index(joint_parent(static_cast<Joint>(i))) < i);
  assert(joint_parent(Joint::spine_base) == Joint::spine_base);
  assert(joint_parent(Joint::head) == Joint::neck);
  assert(joint_parent(Joint::elbow_left) == Joint::shoulder_left);
  assert(joint_parent(Joint::elbow_right) == Joint::shoulder_right);
  assert(joint_parent(Joint::knee_left) == Joint::hip_left);
  assert(joint_parent(Joint::knee_right) == Joint::hip_right);
  bool rejected = false;
  try { (void)joint_parent(Joint::count); }
  catch (const std::out_of_range&) { rejected = true; }
  assert(rejected);

  // Synthetic lengths ONLY, not human anthropometric defaults.
  BonePriors priors{};
  priors.fill({.3,.03});
  AnatomicalHypotheses hypotheses;
  for (auto& h : hypotheses) h.push_back({std::nullopt, 0});
  auto absent = choose_anatomical_pose(hypotheses, priors);
  for (const auto& p : absent.positions_m) assert(!p);
  assert(absent.cost == 0);

  const auto shoulder = joint_index(Joint::shoulder_left);
  const auto elbow = joint_index(Joint::elbow_left);
  const auto wrist = joint_index(Joint::wrist_left);
  hypotheses[shoulder] = {{std::array<double,3>{0,0,2},0}};
  hypotheses[elbow] = {{std::array<double,3>{.7,0,2},0},
                       {std::array<double,3>{.3,0,2},1}};
  hypotheses[wrist] = {{std::array<double,3>{.6,0,2},0}};
  auto pose = choose_anatomical_pose(hypotheses, priors);
  assert(pose.hypothesis_indices[elbow] == 1);
  assert(pose.positions_m[elbow] && (*pose.positions_m[elbow])[0] == .3);
  assert(!pose.positions_m[joint_index(Joint::hand_right)]);
  assert(std::abs(pose.cost-1) < 1e-12);

  priors[elbow].length_m = 0;
  rejected = false;
  try { (void)choose_anatomical_pose(hypotheses, priors); }
  catch (const std::invalid_argument&) { rejected = true; }
  assert(rejected);
}
