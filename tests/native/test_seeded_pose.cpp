#include <array>
#include <cassert>
#include <cmath>
#include <optional>
#include <stdexcept>
#include <vector>

#ifdef KINECT2_TEST_MODULES
import kinect2.body;
#else
#include "core/body/seeded_pose.hpp"
#endif

using namespace kinect2::body;

int main() {
  // Synthetic graph only: these are not real human proportions.
  std::vector<std::optional<PointM>> points{
      PointM{0,0,2}, PointM{.02,0,2}, PointM{.04,0,2},
      PointM{.06,0,2}, PointM{.08,0,2}};
  std::array<EndpointPrior, endpoint_count> priors{};
  priors.fill({std::nullopt,.01,.03,9});
  const auto left = static_cast<std::size_t>(Endpoint::hand_left);
  const auto right = static_cast<std::size_t>(Endpoint::hand_right);
  priors[left].predicted_m = PointM{.08,0,2};
  priors[right].predicted_m = PointM{0,0,2};
  const auto l = joint_index(Joint::hand_left);
  const auto r = joint_index(Joint::hand_right);
  const auto w = joint_index(Joint::wrist_left);
  const auto e = joint_index(Joint::elbow_left);
  AnatomicalHypotheses candidates{};
  candidates[w] = {{PointM{.06,0,2},0}};
  candidates[e] = {{PointM{.04,0,2},0}};
  BonePriors bones{};
  bones.fill({.02,.005});
  SeededPoseOptions options{.025,{},50};
  options.observation_sigma_m.fill(.01);

  const auto pose = refine_seeded_pose(points,5,1,2,priors,candidates,bones,options);
  assert(pose.association.pixels[left] == 4 && pose.association.pixels[right] == 0);
  assert(pose.selected.positions_m[l] == points[4]);
  assert(pose.selected.positions_m[r] == points[0]);
  assert(pose.fitted.active_joints == 4);
  assert(pose.fitted.positions_m[l] && pose.fitted.positions_m[r]);
  assert(std::abs((*pose.fitted.positions_m[l])[0]-.08)<1e-8);
  assert(!pose.fitted.positions_m[joint_index(Joint::head)]);

  // A disconnected endpoint cannot enter the fitted skeleton.
  points[3].reset();
  const auto occluded = refine_seeded_pose(points,5,1,2,priors,candidates,bones,options);
  assert(!occluded.association.pixels[left]);
  assert(!occluded.selected.positions_m[l] && !occluded.fitted.positions_m[l]);
  assert(occluded.fitted.positions_m[r]);

  // A surface assignment can be incompatible with the supplied bone model.
  points[3] = PointM{.06,0,2};
  candidates[w] = {{PointM{.4,0,2},0}};
  const auto rejected_match = refine_seeded_pose(points,5,1,2,priors,candidates,bones,options);
  assert(rejected_match.association.pixels[left] == 4);
  assert(!rejected_match.selected.positions_m[l] && !rejected_match.fitted.positions_m[l]);

  // Without anatomical priors, no automatic endpoint identity is invented.
  priors[left].predicted_m.reset();
  priors[right].predicted_m.reset();
  const auto uninitialized = refine_seeded_pose(points,5,1,2,priors,{},bones,options);
  assert(uninitialized.fitted.active_joints == 0);

  bool rejected = false;
  candidates[l] = {{PointM{.08,0,2},0}};
  try { (void)refine_seeded_pose(points,5,1,2,priors,candidates,bones,options); }
  catch (const std::invalid_argument&) { rejected = true; }
  assert(rejected);
}
