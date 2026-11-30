#include <array>
#include <cassert>
#include <cmath>
#include <optional>
#include <stdexcept>

#ifdef KINECT2_TEST_MODULES
import kinect2.body;
#else
#include "core/body/pose_fit.hpp"
#endif

using namespace kinect2::body;
int main() {
  BonePriors priors{};
  // Synthetic test values only; not anthropometric defaults.
  priors.fill({.3,.01});
  JointObservations observations{};
  const auto s = joint_index(Joint::shoulder_left);
  const auto e = joint_index(Joint::elbow_left);
  const auto w = joint_index(Joint::wrist_left);
  auto empty = fit_pose(observations, priors);
  assert(empty.active_joints == 0 && !empty.converged);
  for (const auto& p : empty.positions_m) assert(!p);

  observations[s] = JointObservation{{0,0,2},.01};
  observations[e] = JointObservation{{.42,0,2},.1};
  observations[w] = JointObservation{{.6,0,2},.01};
  auto fit = fit_pose(observations, priors);
  assert(fit.active_joints == 3 && fit.final_cost < fit.initial_cost);
  assert(fit.positions_m[s] && fit.positions_m[e] && fit.positions_m[w]);
  assert(std::abs((*fit.positions_m[e])[0]-.3) < .02);
  assert(std::abs((*fit.positions_m[s])[0]) < .02);
  assert(std::abs((*fit.positions_m[w])[0]-.6) < .02);
  assert(!fit.positions_m[joint_index(Joint::hand_left)]);

  // An isolated observation needs no fabricated parent.
  observations = {};
  observations[w] = JointObservation{{.4,.1,2},.02};
  fit = fit_pose(observations, priors);
  assert(fit.active_joints == 1 && fit.final_cost < 1e-12);
  assert(fit.positions_m[w] == std::optional{observations[w]->position_m});
  assert(!fit.positions_m[e]);

  // A limited iteration budget can produce a usable non-converged result.
  observations[s] = JointObservation{{0,0,2},.01};
  observations[e] = JointObservation{{.5,0,2},.1};
  fit = fit_pose(observations, priors, 1);
  assert(std::isfinite(fit.final_cost) && fit.final_cost <= fit.initial_cost);
  bool rejected = false;
  observations[e]->sigma_m = 0;
  try { (void)fit_pose(observations, priors); }
  catch (const std::invalid_argument&) { rejected = true; }
  assert(rejected);
  observations[e]->sigma_m = .1;
  priors[e].length_m = 0;
  rejected = false;
  try { (void)fit_pose(observations, priors); }
  catch (const std::invalid_argument&) { rejected = true; }
  assert(rejected);
}
