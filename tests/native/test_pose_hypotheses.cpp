#include <array>
#include <cstddef>
#include <optional>
#include <vector>
#include <cassert>
#include <cmath>
#include <iostream>
#include <stdexcept>

#ifdef KINECT2_TEST_MODULES
import kinect2.body;
#else
#include "core/body/pose_hypotheses.hpp"
#endif

using namespace kinect2::body;
JointHypothesis h(double x, double cost) { return {std::array<double,3>{x,0,2},cost}; }
int main() {
  // Individually preferred elbow at 0.7 m contradicts both adjacent bones.
  auto chain = choose_pose({{0,0,0,{h(0,0)}}, {0,.3,.03,{h(.7,0),h(.3,1)}},
                           {1,.3,.03,{h(.6,0)}}});
  assert((chain.indices == std::vector<std::size_t>{0,1,0}));
  assert(std::abs(chain.cost-1) < 1e-12);
  // Both branches jointly decide which root hypothesis is plausible.
  auto fork = choose_pose({{0,0,0,{h(0,0),h(.3,1)}}, {0,.3,.03,{h(.6,0)}},
                          {0,.3,.03,{h(0,0)}}});
  assert(fork.indices[0] == 1);
  // A missing choice is explicit, never a fabricated position.
  auto missing = choose_pose({{0,0,0,{h(0,0)}}, {0,.3,.03,{h(2,0),{std::nullopt,2}}}});
  assert(missing.indices[1] == 1 && missing.cost == 2);
  // Stable tie order.
  assert(choose_pose({{0,0,0,{h(0,1),h(1,1)}}}).indices[0] == 0);
  bool rejected = false;
  try { (void)choose_pose({{0,0,0,{h(0,0)}}, {1,.3,.03,{h(.3,0)}}}); }
  catch (const std::invalid_argument&) { rejected = true; }
  assert(rejected);
  rejected = false;
  try { (void)choose_pose({{0,0,0,{h(0,-1)}}}); }
  catch (const std::invalid_argument&) { rejected = true; }
  assert(rejected);
  std::cout << "6 pose hypothesis scenarios passed\n";
}
