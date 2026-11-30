#include <array>
#include <cassert>
#include <cmath>
#include <optional>
#include <stdexcept>
#include <vector>

#ifdef KINECT2_TEST_MODULES
import kinect2.body;
#else
#include "core/body/pose_initialization.hpp"
#endif

using namespace kinect2::body;
int main() {
  // Synthetic straight chain; values are not anthropometric defaults.
  const std::vector<std::optional<PointM>> points{
    PointM{0,0,2},PointM{.1,0,2},PointM{.2,0,2},PointM{.3,0,2},PointM{.4,0,2}};
  TorsoAnchorHypothesis a{};
  a.seed_pixel=0;
  a.headward={0,-1,0}; a.anterior={0,0,-1}; a.rightward={-1,0,0};
  a.anchors_m[joint_index(Joint::shoulder_left)]=points[0];
  BonePriors bones{}; bones.fill({.1,.02});
  bones[joint_index(Joint::elbow_left)].length_m=.2;
  InitializationOptions o{.11,.02,.055,9,16};
  const auto left=static_cast<std::size_t>(Endpoint::hand_left);
  const auto right=static_cast<std::size_t>(Endpoint::hand_right);
  auto poses=initialize_from_anchors(points,5,1,{a},bones,o);
  assert(poses.size()==1 && poses[0].endpoint_pixels[left]==4);
  assert(std::abs((*poses[0].positions_m[joint_index(Joint::elbow_left)])[0]-.2)<1e-7);
  assert(std::abs((*poses[0].positions_m[joint_index(Joint::wrist_left)])[0]-.3)<1e-7);
  assert(!poses[0].endpoint_pixels[right]);
  assert(!poses[0].positions_m[joint_index(Joint::thumb_left)]);

  // A connected surface detours around the middle of the upper arm.
  // All joint positions are supported, but a straight segment through the
  // gap is not. Keep exact bone lengths and test both objectives.
  const std::vector<std::optional<PointM>> detour{
    PointM{0,0,2},PointM{0,.1,2},PointM{0,.2,2},
    PointM{.1,.2,2},PointM{.2,.2,2},PointM{.2,.1,2},
    PointM{.2,0,2},PointM{.3,0,2},PointM{.4,0,2}};
  auto joint_only=o;
  joint_only.segment_samples=0;
  auto unsupported=initialize_from_anchors(detour,detour.size(),1,{a},bones,joint_only);
  assert(unsupported.size()==1 && unsupported[0].endpoint_pixels[left]==8);
  unsupported=initialize_from_anchors(detour,detour.size(),1,{a},bones,o);
  assert(unsupported.size()==1 && !unsupported[0].endpoint_pixels[left]);
  assert(!unsupported[0].positions_m[joint_index(Joint::elbow_left)]);

  // A different connected branch can supply misleading Euclidean support
  // to a limb whose own surface path detours around an empty region.
  std::vector<std::optional<PointM>> two_branches(18);
  for(std::size_t i=0;i<detour.size();++i) two_branches[i]=detour[i];
  for(std::size_t i=0;i<4;++i) two_branches[9+i]=PointM{.1*i,0,2};
  auto global=initialize_from_anchors(two_branches,9,2,{a},bones,o);
  assert(global.size()==1 && global[0].endpoint_pixels[left]==8);
  auto local=o;
  local.limb_corridor_slack_m=.06;
  auto isolated=initialize_from_anchors(two_branches,9,2,{a},bones,local);
  assert(isolated.size()==1 && isolated[0].endpoint_pixels[left]!=8);
  // A valid straight limb still has local support.
  auto straight=initialize_from_anchors(points,5,1,{a},bones,local);
  assert(straight.size()==1 && straight[0].endpoint_pixels[left]==4);

  // A connected terminal cap moves the endpoint away from an isolated
  // tip and applies only the explicitly requested inward-depth prior.
  auto cap=o;
  // The shortened endpoint implies a bent chain in this synthetic line.
  cap.support_gate_m=.12;
  cap.support_sigma_m=.05;
  cap.terminal_patches[left]={.16,.025};
  auto centered=initialize_from_anchors(points,5,1,{a},bones,cap);
  assert(centered.size()==1 && centered[0].endpoint_pixels[left]==4);
  const auto hand=centered[0].positions_m[joint_index(Joint::hand_left)];
  assert(hand && (*hand)[0]<.4 && (*hand)[0]>.3 && (*hand)[2]>2.);
  // An unrelated disconnected point cannot enter the terminal cap.
  auto extra=points;
  extra.push_back(std::nullopt);
  extra.push_back(PointM{.4,.001,2.});
  auto centered_extra=initialize_from_anchors(extra,7,1,{a},bones,cap);
  const auto hand_extra=centered_extra[0].positions_m[joint_index(Joint::hand_left)];
  assert(hand_extra && std::abs((*hand_extra)[0]-(*hand)[0])<1e-10);
  assert(std::abs((*hand_extra)[2]-(*hand)[2])<1e-10);

  // A measured straight surface is shorter than the nominal long bones.
  // Fixed lengths cannot explain it without bending into empty space.
  auto longer=bones;
  longer[joint_index(Joint::elbow_left)]={.24,.04};
  longer[joint_index(Joint::wrist_left)]={.14,.04};
  std::vector<std::optional<PointM>> dense;
  for(int i=0;i<=40;++i) dense.emplace_back(PointM{i*.01,0,2});
  auto flexible=o;
  flexible.support_gate_m=.035;
  auto fixed=initialize_from_anchors(dense,41,1,{a},longer,flexible);
  assert(fixed.size()==1 && !fixed[0].endpoint_pixels[left]);
  flexible.length_search_sigma=1;
  auto adapted=initialize_from_anchors(dense,41,1,{a},longer,flexible);
  assert(adapted.size()==1 && adapted[0].endpoint_pixels[left]==40);
  assert(std::abs(*adapted[0].bone_lengths_m[joint_index(Joint::elbow_left)]-.2)<1e-7);
  assert(std::abs(*adapted[0].bone_lengths_m[joint_index(Joint::wrist_left)]-.1)<1e-7);
  assert(!adapted[0].bone_lengths_m[joint_index(Joint::wrist_right)]);

  // The same extremum cannot serve both hands, even with equal reach.
  a.anchors_m[joint_index(Joint::shoulder_right)]=points[0];
  bones[joint_index(Joint::elbow_right)].length_m=.2;
  poses=initialize_from_anchors(points,5,1,{a},bones,o);
  assert(bool(poses[0].endpoint_pixels[left]) != bool(poses[0].endpoint_pixels[right]));

  // Disconnected surfaces cannot contribute endpoints to this torso.
  auto disconnected=points; disconnected[2].reset();
  poses=initialize_from_anchors(disconnected,5,1,{a},bones,o);
  assert(!poses[0].endpoint_pixels[left] && !poses[0].endpoint_pixels[right]);

  // Retain tied anatomical orientations, not a fabricated winner.
  auto b=a; b.anterior={0,0,1};
  poses=initialize_from_anchors(points,5,1,{a,b},bones,o);
  assert(poses.size()==2 && poses[0].cost==poses[1].cost);
  assert(poses[0].anterior!=poses[1].anterior);
  assert(initialize_from_anchors(points,5,1,{},bones,o).empty());

  // A thin region supplies no torso proposal to the automatic entry point.
  const TorsoProposalOptions torso{.11,.03,.3,.4,1.5,2};
  const TorsoAnchorProfile profile{.1,.2,.2,.08,.17,.12};
  assert(initialize_pose(points,5,1,torso,profile,bones,o).empty());
  // A deliberately restricted standing-front test must not flip the torso.
  std::vector<std::optional<PointM>> upright;
  for(int i=0;i<11;++i) upright.emplace_back(PointM{0,.0-i*.05,2});
  TorsoAnchorHypothesis standing{};
  standing.seed_pixel=0;
  standing.headward={0,-1,0}; standing.anterior={0,0,-1}; standing.rightward={-1,0,0};
  standing.anchors_m[joint_index(Joint::spine_mid)]=upright[0];
  standing.anchors_m[joint_index(Joint::neck)]=upright[8];
  auto inverted=standing; inverted.headward={0,1,0};
  auto backwards=standing; backwards.anterior={0,0,1};
  o.standing_front=StandingFrontPrior{{0,-1,0},1.0,1.5};
  o.max_edge_m=.11;
  poses=initialize_from_anchors(upright,1,11,{inverted,backwards,standing},bones,o);
  assert(poses.size()==1 && poses[0].endpoint_pixels[0]==10);
  assert(poses[0].headward[1]<0 && poses[0].anterior[2]<0);
  assert(initialize_from_anchors(upright,1,11,{inverted,backwards},bones,o).empty());
  o.standing_front.reset();
  o.bend_samples=0;
  bool rejected=false;
  try { (void)initialize_from_anchors(points,5,1,{a},bones,o); }
  catch(const std::invalid_argument&) { rejected=true; }
  assert(rejected);
}
