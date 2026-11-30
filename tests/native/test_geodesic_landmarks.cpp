#include <optional>
#include <vector>
#include <cassert>
#include <cmath>
#include <iostream>
#include <stdexcept>

#ifdef KINECT2_TEST_MODULES
import kinect2.body;
#else
#include "core/body/geodesic_landmarks.hpp"
#endif

using namespace kinect2::body;
int main() {
  // Bent chain: path length exceeds straight-line distance.
  const auto bent = geodesic_landmarks({PointM{0,0,2}, PointM{0.1,0,2},
      std::nullopt, PointM{0.1,0.1,2}}, 2, 2, 0, 0.15);
  assert(std::abs(bent.distance_m[3] - 0.2) < 1e-12);
  assert(!std::isfinite(bent.distance_m[2]));
  assert(bent.extrema.size() == 1 && bent.extrema[0].pixel == 3);
  // Adjacent pixels with a depth discontinuity must not bridge surfaces.
  const auto jump = geodesic_landmarks({PointM{0,0,2}, PointM{0.01,0,3}}, 2, 1, 0, 0.15);
  assert(!std::isfinite(jump.distance_m[1]) && jump.extrema.empty());
  // No diagonal edges or row wrapping.
  const auto diagonal = geodesic_landmarks({std::nullopt, PointM{0,0,2},
      PointM{0.01,0.01,2}, std::nullopt}, 2, 2, 1, 0.15);
  assert(!std::isfinite(diagonal.distance_m[2]));
  // Multiple branches preserve separate unlabeled extremities.
  const auto fork = geodesic_landmarks({std::nullopt, PointM{0,0.1,2}, std::nullopt,
      PointM{-0.1,0,2}, PointM{0,0,2}, PointM{0.1,0,2}}, 3, 2, 4, 0.15);
  assert(fork.extrema.size() == 3);
  assert(fork.extrema[0].pixel == 1 && fork.extrema[1].pixel == 3 && fork.extrema[2].pixel == 5);
  // Reuse a single immutable graph from every valid seed; distances
  // and extrema must match the one-shot query, with no approximations.
  const std::vector<std::optional<PointM>> grid{
    PointM{0,0,2},PointM{.1,0,2},PointM{.2,0,2},
    PointM{0,.1,2},std::nullopt,PointM{.2,.1,2},
    PointM{0,.2,2},PointM{.1,.2,2},PointM{.2,.2,2}};
  const GeodesicGraph graph(grid,3,3,.11);
  for(std::size_t seed=0;seed<grid.size();++seed) {
    if(!grid[seed]) continue;
    const auto once=geodesic_landmarks(grid,3,3,seed,.11);
    const auto reused=graph.query(seed);
    const auto distances=graph.query(seed,false);
    assert(reused.distance_m.size()==once.distance_m.size());
    assert(distances.extrema.empty());
    for(std::size_t j=0;j<grid.size();++j) {
      assert(reused.distance_m[j]==once.distance_m[j]);
      assert(distances.distance_m[j]==once.distance_m[j]);
    }
    assert(reused.extrema.size()==once.extrema.size());
    for(std::size_t j=0;j<once.extrema.size();++j) {
      assert(reused.extrema[j].pixel==once.extrema[j].pixel);
      assert(reused.extrema[j].distance_m==once.extrema[j].distance_m);
    }
  }
  // Reject invalid input rather than silently inventing geometry.
  bool rejected = false;
  try { (void)geodesic_landmarks({PointM{0,0,0}}, 1, 1, 0, 0.15); }
  catch (const std::invalid_argument&) { rejected = true; }
  assert(rejected);
  rejected = false;
  try { (void)geodesic_landmarks({std::nullopt}, 1, 1, 0, 0.15); }
  catch (const std::invalid_argument&) { rejected = true; }
  assert(rejected);
  std::cout << "6 geodesic scenarios passed\n";
}
