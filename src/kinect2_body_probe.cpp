// One-frame diagnostic for the existing Body Engine, not a tracker.
#include "core/body/pose_initialization.hpp"
#include "core/body/pose_fit.hpp"
#include "core/body/floor_plane.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <iomanip>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

using namespace kinect2::body;
namespace {
constexpr std::size_t width=512, height=424, count=width*height;
constexpr double edge_m=.045;
constexpr std::array<const char*,joint_count> names{
  "spine_base","spine_mid","spine_shoulder","neck","head",
  "shoulder_left","elbow_left","wrist_left","hand_left","hand_tip_left","thumb_left",
  "shoulder_right","elbow_right","wrist_right","hand_right","hand_tip_right","thumb_right",
  "hip_left","knee_left","ankle_left","foot_left","hip_right","knee_right","ankle_right","foot_right"
};
double number(const char* s) {
  std::size_t end=0;
  const std::string str(s);
  double v=std::stod(str,&end);
  if(end!=str.size() || !std::isfinite(v)) throw std::invalid_argument("invalid numeric argument");
  return v;
}
double distance(const PointM& a,const PointM& b) {
  return std::hypot(a[0]-b[0],a[1]-b[1],a[2]-b[2]);
}
std::vector<std::size_t> largest_component(const std::vector<std::optional<PointM>>& p) {
  std::vector<bool> visited(count);
  std::vector<std::size_t> best;
  for(std::size_t i=0;i<count;++i) {
    if(!p[i] || visited[i]) continue;
    std::vector<std::size_t> queue{i};
    visited[i]=true;
    for(std::size_t q=0;q<queue.size();++q) {
      const auto a=queue[q];
      auto add=[&](std::size_t b) {
        if(p[b] && !visited[b] && distance(*p[a],*p[b])<=edge_m) {
          visited[b]=true; queue.push_back(b);
        }
      };
      if(a%width) add(a-1);
      if(a%width+1<width) add(a+1);
      if(a>=width) add(a-width);
      if(a+width<count) add(a+width);
    }
    if(queue.size()>best.size()) best=std::move(queue);
  }
  return best;
}
void point_json(const std::optional<PointM>& p) {
  if(!p) {std::cout<<"null";return;}
  std::cout<<'['<<(*p)[0]<<','<<(*p)[1]<<','<<(*p)[2]<<']';
}
}
int main(int argc,char** argv) {
  try {
    if(argc!=4 && argc!=5) throw std::invalid_argument("usage: kinect2-body-probe MIN_Z_M MAX_Z_M PERSON_HEIGHT_M [HALF_WIDTH_M] < frame.xyz");
    const double near=number(argv[1]), far=number(argv[2]), stature=number(argv[3]);
    const double half_width=argc==5?number(argv[4]):.65;
    if(near<.45 || far>4.5 || near>=far || stature<.5 || stature>2.5 || half_width<.2 || half_width>2.5)
      throw std::invalid_argument("invalid depth bounds or person height");
    static_assert(std::endian::native==std::endian::little);
    static_assert(sizeof(float)==4 && std::numeric_limits<float>::is_iec559);
    std::vector<float> raw(count*3);
    if(!std::cin.read(reinterpret_cast<char*>(raw.data()),static_cast<std::streamsize>(raw.size()*sizeof(float))) ||
       std::cin.peek()!=std::char_traits<char>::eof())
      throw std::runtime_error("expected exactly one 512x424 float32 XYZ frame");
    std::vector<std::optional<PointM>> scene(count),points(count);
    std::size_t roi=0, floor_removed=0;
    for(std::size_t i=0;i<count;++i) {
      const PointM p{raw[3*i],raw[3*i+1],raw[3*i+2]};
      if(std::isfinite(p[0])&&std::isfinite(p[1])&&std::isfinite(p[2])&&
         p[2]>=.45&&p[2]<=4.5) scene[i]=p;
    }
    const auto start=std::chrono::steady_clock::now();
    const auto floor=estimate_floor(scene);
    for(std::size_t i=0;i<count;++i) {
      if(!scene[i]) continue;
      const auto& p=*scene[i];
      if(p[2]<near || p[2]>far || std::abs(p[0])>half_width) continue;
      ++roi;
      if(floor && floor->signed_height_m(p)<=.045) { ++floor_removed; continue; }
      points[i]=p;
    }
    const auto component=largest_component(points);
    std::vector<std::optional<PointM>> mask(count);
    for(auto i:component) mask[i]=points[i];
    // Explicit, unvalidated diagnostic proportions scaled by supplied stature.
    const double s=stature/1.75;
    const TorsoAnchorProfile profile{.08*s,.20*s,.20*s,.08*s,.18*s,.13*s};
    BonePriors bones{};
    bones.fill({.05*s,.04*s});
    auto length=[&](Joint j,double l){bones[joint_index(j)]={l*s,.04*s};};
    length(Joint::spine_mid,.20); length(Joint::spine_shoulder,.20);
    length(Joint::neck,.08); length(Joint::head,.16);
    for(auto j:{Joint::shoulder_left,Joint::shoulder_right}) length(j,.18);
    for(auto j:{Joint::elbow_left,Joint::elbow_right}) length(j,.29);
    for(auto j:{Joint::wrist_left,Joint::wrist_right}) length(j,.25);
    for(auto j:{Joint::hand_left,Joint::hand_right}) length(j,.09);
    for(auto j:{Joint::hip_left,Joint::hip_right}) length(j,.13);
    for(auto j:{Joint::knee_left,Joint::knee_right}) length(j,.43);
    for(auto j:{Joint::ankle_left,Joint::ankle_right}) length(j,.43);
    for(auto j:{Joint::foot_left,Joint::foot_right}) length(j,.13);
    const TorsoProposalOptions torso{edge_m,.065*s,.25*s,.23*s,1.25,2};
    const InitializationOptions options{edge_m,.065*s,.13*s,9,16};
    // This diagnostic requires visible floor evidence before fitting a skeleton.
    const auto candidates=floor?initialize_pose(mask,width,height,torso,profile,bones,options):std::vector<InitialPoseCandidate>{};
    PoseFit fitted{};
    if(!candidates.empty()) {
      JointObservations obs{};
      for(std::size_t j=0;j<joint_count;++j)
        if(candidates.front().positions_m[j])
          obs[j]=JointObservation{*candidates.front().positions_m[j],.065*s};
      fitted=fit_pose(obs,bones);
    }
    const auto elapsed=std::chrono::duration<double,std::milli>(
        std::chrono::steady_clock::now()-start).count();
    std::cout<<std::setprecision(10)<<"{\"roi_points\":"<<roi
      <<",\"floor_found\":"<<(floor?"true":"false")
      <<",\"floor_inliers\":"<<(floor?floor->inliers:0)
      <<",\"floor_removed\":"<<floor_removed
      <<",\"camera_height_m\":";
    if(floor) std::cout<<floor->camera_height_m; else std::cout<<"null";
    std::cout<<",\"component_points\":"<<component.size()
      <<",\"candidate_count\":"<<candidates.size()<<",\"elapsed_ms\":"<<elapsed
      <<",\"best_cost\":";
    if(candidates.empty()) std::cout<<"null"; else std::cout<<candidates.front().cost;
    std::cout<<",\"second_cost\":";
    if(candidates.size()<2) std::cout<<"null"; else std::cout<<candidates[1].cost;
    std::cout<<",\"fit_cost\":"<<fitted.final_cost<<",\"active_joints\":"<<fitted.active_joints
      <<",\"converged\":"<<(fitted.converged?"true":"false")<<",\"component_pixels\":[";
    for(std::size_t k=0;k<component.size();++k) {
      if(k) std::cout<<',';
      std::cout<<component[k];
    }
    std::cout<<"],\"joints\":[";
    for(std::size_t j=0;j<joint_count;++j) {
      if(j) std::cout<<',';
      std::cout<<"{\"name\":\""<<names[j]<<"\",\"parent\":"
        <<joint_index(joint_parent(static_cast<Joint>(j)))<<",\"position_m\":";
      point_json(fitted.positions_m[j]); std::cout<<'}';
    }
    std::cout<<"]}\n";
  } catch(const std::exception& e) {
    std::cerr<<"body probe: "<<e.what()<<'\n'; return 1;
  }
}
