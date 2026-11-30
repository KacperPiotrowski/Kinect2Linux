#include <cassert>
#include <cmath>
#include <cstddef>
#include <optional>
#include <stdexcept>
#include <vector>

#ifdef KINECT2_TEST_MODULES
import kinect2.body;
#else
#include "core/body/torso_proposals.hpp"
#endif

using namespace kinect2::body;
using Cloud = std::vector<std::optional<PointM>>;
Cloud rectangle(std::size_t w,std::size_t h,bool rotate=false) {
  Cloud p(w*h);
  for (std::size_t y=0;y<h;++y)
    for (std::size_t x=0;x<w;++x) {
      const double u=.02*static_cast<double>(x),v=.02*static_cast<double>(y);
      p[y*w+x]=rotate ? PointM{v,u,2} : PointM{u,v,2};
    }
  return p;
}
int main() {
  const TorsoProposalOptions o{.025,.03,.3,.4,1.5,2};
  auto p=rectangle(5,9);
  auto a=propose_torso(p,5,9,o);
  assert(a.size()==1 && a[0].axes);
  assert(a[0].seed_pixel%5==2);
  assert(std::abs(a[0].interior_m-.04)<1e-10);
  assert(std::abs(a[0].surface_center_m[0]-.04)<1e-10);
  assert(std::abs(a[0].surface_center_m[1]-.08)<1e-10);
  assert(std::abs(a[0].axes->long_axis[1])>.999);
  assert(std::abs(a[0].axes->surface_normal[2])>.999);
  // No fixed vertical camera direction.
  a=propose_torso(rectangle(5,9,true),5,9,o);
  assert(a.size()==1 && a[0].axes && std::abs(a[0].axes->long_axis[0])>.999);
  // A square surface does not determine a unique long axis.
  a=propose_torso(rectangle(5,5),5,5,o);
  assert(a.size()==1 && !a[0].axes);
  // Thin and empty regions cannot seed a sufficiently thick patch.
  assert(propose_torso(rectangle(1,9),1,9,o).empty());
  assert(propose_torso(Cloud(45),5,9,o).empty());
  // Two touching image regions at different depths must remain separate.
  p=rectangle(10,9);
  for (std::size_t i=0;i<p.size();++i) if(i%10>=5) (*p[i])[2]=3;
  a=propose_torso(p,10,9,o);
  assert(a.size()==2);
  assert(std::abs(a[0].surface_center_m[2]-a[1].surface_center_m[2])>.99);
  // Invalid parameters.
  auto bad=o; bad.axis_ratio=1;
  bool rejected=false;
  try { (void)propose_torso(p,10,9,bad); }
  catch(const std::invalid_argument&) { rejected=true; }
  assert(rejected);
}
