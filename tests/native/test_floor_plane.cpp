#include <cassert>
#include <cmath>
#include <optional>
#include <vector>
#ifdef KINECT2_TEST_MODULES
import kinect2.body;
#else
#include "core/body/floor_plane.hpp"
#endif
using namespace kinect2::body;
int main() {
  std::vector<std::optional<PointM>> scene;
  // A tilted floor; its normal is (0,-1,.2)/sqrt(1.04).
  for(int x=-20;x<=20;++x) for(int z=10;z<=50;++z)
    scene.emplace_back(PointM{x*.04,1.0+.2*z*.06,z*.06});
  const auto floor_count=scene.size();
  for(int x=-8;x<=8;++x) for(int y=0;y<40;++y)
    scene.emplace_back(PointM{x*.025,1.4-y*.04,2});
  const auto floor=estimate_floor(scene);
  assert(floor);
  assert(floor->inliers>=floor_count);
  assert(std::abs(floor->camera_height_m-1/std::sqrt(1.04))<.01);
  assert(std::abs(floor->signed_height_m({0,1.4,2}))<.01);
  assert(floor->signed_height_m({0,0,2})>1);
  // A large vertical wall is not a floor.
  scene.clear();
  for(int x=-20;x<=20;++x) for(int y=-20;y<=20;++y)
    scene.emplace_back(PointM{x*.04,y*.04,2});
  assert(!estimate_floor(scene));
  assert(!estimate_floor({}));
  // A dominant elevated tabletop must not hide a substantial lower floor.
  scene.clear();
  for(int x=-30;x<=30;++x) for(int z=10;z<=50;++z)
    scene.emplace_back(PointM{x*.04,.4,z*.05});
  for(int x=-15;x<=15;++x) for(int z=10;z<=30;++z)
    scene.emplace_back(PointM{x*.06,1.0,z*.08});
  const auto lower=estimate_floor(scene);
  assert(lower && std::abs(lower->camera_height_m-1.0)<.01);
}
