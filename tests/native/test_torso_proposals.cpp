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

  // A geometric torso patch does not tell us the headward or anterior sign.
  const TorsoAnchorProfile profile{.1,.2,.2,.08,.17,.12};
  const TorsoProposal patch{4,.1,{0,0,2},TorsoAxes{{0,-1,0},{0,0,-1}}};
  const auto anchors=torso_anchor_hypotheses({patch},profile);
  assert(anchors.size()==4);
  bool found_front=false,found_back=false,found_inverted=false;
  for (const auto& h : anchors) {
    assert(h.seed_pixel==4);
    std::size_t count=0;
    for (const auto& x : h.anchors_m) if(x) ++count;
    assert(count==8);
    assert(!h.anchors_m[joint_index(Joint::elbow_left)]);
    assert(!h.anchors_m[joint_index(Joint::head)]);
    const auto mid=*h.anchors_m[joint_index(Joint::spine_mid)];
    const auto l=*h.anchors_m[joint_index(Joint::shoulder_left)];
    const auto r=*h.anchors_m[joint_index(Joint::shoulder_right)];
    assert(std::abs(mid[2]-2.1)<1e-12);
    assert(std::abs(std::hypot(l[0]-r[0],l[1]-r[1],l[2]-r[2])-.34)<1e-12);
    if(h.headward[1]<0 && h.anterior[2]<0) {
      assert(r[0]<l[0]); found_front=true;
    }
    if(h.headward[1]<0 && h.anterior[2]>0) {
      assert(r[0]>l[0]); found_back=true;
    }
    if(h.headward[1]>0) found_inverted=true;
  }
  assert(found_front && found_back && found_inverted);
  auto unknown=patch; unknown.axes.reset();
  assert(torso_anchor_hypotheses({unknown},profile).empty());
  auto grazing=patch; grazing.axes=TorsoAxes{{0,-1,0},{1,0,0}};
  assert(torso_anchor_hypotheses({grazing},profile).empty());
  auto invalid=profile; invalid.hip_half_width_m=0;
  rejected=false;
  try { (void)torso_anchor_hypotheses({patch},invalid); }
  catch(const std::invalid_argument&) { rejected=true; }
  assert(rejected);
}
