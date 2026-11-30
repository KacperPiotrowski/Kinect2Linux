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
  // A tilted visible surface can produce a tilted PCA body axis.
  // The explicitly upright variant keeps the center and levels both
  // shoulder/hip pairs relative to gravity (including a tilted camera).
  const PointM world_up{0,-.8,-.6};
  auto tilted=patch;
  tilted.axes=TorsoAxes{{.6,-.8,0},{0,0,-1}};
  const auto leveled=level_torso_proposals({tilted},world_up);
  assert(leveled.size()==1 && leveled[0].axes);
  assert(std::abs(leveled[0].surface_center_m[2]-2)<1e-12);
  const auto level_anchors=torso_anchor_hypotheses(leveled,profile);
  assert(level_anchors.size()==4);
  for(const auto& h:level_anchors) {
    auto height=[&](Joint j) {
      const auto p=*h.anchors_m[joint_index(j)];
      return p[0]*world_up[0]+p[1]*world_up[1]+p[2]*world_up[2];
    };
    assert(std::abs(height(Joint::shoulder_left)-height(Joint::shoulder_right))<1e-10);
    assert(std::abs(height(Joint::hip_left)-height(Joint::hip_right))<1e-10);
  }
  auto horizontal=patch;
  horizontal.axes=TorsoAxes{{1,0,0},world_up};
  const auto ambiguous=level_torso_proposals({horizontal},world_up);
  assert(!ambiguous[0].axes);
  assert(torso_anchor_hypotheses(ambiguous,profile).empty());
  // A synthetic upright silhouette with a visible upper-leg separation.
  // This tests the geometry, not an actual human hip calibration.
  TorsoAnchorHypothesis upright{};
  upright.headward={0,-1,0}; upright.anterior={0,0,-1}; upright.rightward={-1,0,0};
  upright.anchors_m[joint_index(Joint::spine_base)]=PointM{0,.1,2.08};
  upright.anchors_m[joint_index(Joint::spine_mid)]=PointM{0,-.1,2.08};
  upright.anchors_m[joint_index(Joint::hip_left)]=PointM{.13,.1,2.08};
  upright.anchors_m[joint_index(Joint::hip_right)]=PointM{-.13,.1,2.08};
  Cloud silhouette, merged, low_split;
  for(int y=0;y<40;++y) for(int x=0;x<48;++x) {
    const double h=.525+(y+.5)*.02;
    const double lateral=-.36+(x+.5)*.015;
    if(std::abs(lateral)>.18) continue;
    const PointM sample{lateral,1.1-h,2};
    merged.emplace_back(sample);
    if(y>=16 || std::abs(lateral)>.045) silhouette.emplace_back(sample);
    if(y>=6 || std::abs(lateral)>.045) low_split.emplace_back(sample);
  }
  const auto pelvis=refine_standing_pelvis(silhouette,upright,{0,-1,0},1.1,1.75);
  assert(pelvis && pelvis->leg_split_height_m);
  assert(std::abs(*pelvis->leg_split_height_m-.845)<.021);
  const auto new_base=*pelvis->anchors_m[joint_index(Joint::spine_base)];
  assert(std::abs((1.1-new_base[1])-.935)<.021);
  const auto hip_l=*pelvis->anchors_m[joint_index(Joint::hip_left)];
  const auto hip_r=*pelvis->anchors_m[joint_index(Joint::hip_right)];
  assert(hip_l[0]>0 && hip_r[0]<0);
  assert(std::abs(hip_l[0]-hip_r[0]-.225)<.031);
  // Low visible clothing split cannot be treated as an actual hip.
  // The old fixed offset violates torso/shift bounds; a larger explicit
  // hypothesis remains feasible. No anatomically calibrated claim.
  assert(!refine_standing_pelvis(low_split,upright,{0,-1,0},1.1,1.75));
  const auto low=refine_standing_pelvis(low_split,upright,{0,-1,0},1.1,1.75,.24);
  assert(low && low->leg_split_height_m);
  assert(std::abs(*low->leg_split_height_m-.645)<.021);
  assert(std::abs(1.1-(*low->anchors_m[joint_index(Joint::spine_base)])[1]-.885)<.021);
  assert(!refine_standing_pelvis(merged,upright,{0,-1,0},1.1,1.75));
  assert(!refine_standing_pelvis({},upright,{0,-1,0},1.1,1.75));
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
