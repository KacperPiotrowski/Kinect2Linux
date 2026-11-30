#include <array>
#include <cstddef>
#include <optional>
#include <cassert>
#include <cmath>
#include <iostream>
#include <stdexcept>

#ifdef KINECT2_TEST_MODULES
import kinect2.body;
#else
#include "core/body/endpoint_association.hpp"
#endif

using namespace kinect2::body;
using Priors = std::array<EndpointPrior, endpoint_count>;
constexpr auto left = static_cast<std::size_t>(Endpoint::hand_left);
constexpr auto right = static_cast<std::size_t>(Endpoint::hand_right);
Priors empty_priors() {
  Priors p;
  p.fill({std::nullopt, .1, .5, 9});
  return p;
}
int main() {
  auto p = empty_priors();
  // Crossed hands: anatomical left is predicted at positive camera X.
  p[left].predicted_m = EndpointPoint{.2,0,2};
  p[right].predicted_m = EndpointPoint{-.2,0,2};
  auto a = associate_endpoints(p, {{7,{-.2,0,2}}, {8,{.2,0,2}}});
  assert(a.pixels[left] == 8 && a.pixels[right] == 7);
  assert(!a.pixels[0] && a.cost == 27);
  // One observation cannot represent both hands.
  p[right].predicted_m = EndpointPoint{.21,0,2};
  a = associate_endpoints(p, {{8,{.2,0,2}}});
  assert(a.pixels[left] == 8 && !a.pixels[right]);
  // Jointly optimal assignment can override an individually closest point.
  p[left].predicted_m = EndpointPoint{0,0,2};
  p[right].predicted_m = EndpointPoint{.1,0,2};
  a = associate_endpoints(p, {{1,{.04,0,2}}, {2,{-.08,0,2}}});
  assert(a.pixels[left] == 2 && a.pixels[right] == 1);
  // Reject out-of-gate observation; missing is explicit.
  a = associate_endpoints(p, {{3,{1,0,2}}});
  for (const auto& pixel : a.pixels) assert(!pixel);
  // A poor but in-gate observation can still lose to missing.
  p[left].missing_cost = .01;
  p[right].predicted_m.reset();
  a = associate_endpoints(p, {{4,{.2,0,2}}});
  assert(!a.pixels[left]);
  // No initial anatomy means no labels, not guessed left/right.
  a = associate_endpoints(empty_priors(), {{5,{0,0,2}}});
  for (const auto& pixel : a.pixels) assert(!pixel);
  bool rejected = false;
  try { (void)associate_endpoints(p, {{1,{0,0,2}}, {1,{.1,0,2}}}); }
  catch (const std::invalid_argument&) { rejected = true; }
  assert(rejected);
  rejected = false;
  p[left].sigma_m = 0;
  try { (void)associate_endpoints(p, {}); }
  catch (const std::invalid_argument&) { rejected = true; }
  assert(rejected);
  std::cout << "8 endpoint association scenarios passed\n";
}
