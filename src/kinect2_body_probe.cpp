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
#include <fstream>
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
    if(argc<4 || argc>7) throw std::invalid_argument("usage: kinect2-body-probe MIN_Z_M MAX_Z_M PERSON_HEIGHT_M [HALF_WIDTH_M [standing-front|standing-front-level|standing-front-sections|general [FLOOR_REFERENCE]]] < frame.xyz");
    const double near=number(argv[1]), far=number(argv[2]), stature=number(argv[3]);
    const double half_width=argc>=5?number(argv[4]):.65;
    const std::string mode=argc>=6?argv[5]:"general";
    if(mode!="general" && mode!="standing-front" && mode!="standing-front-level" && mode!="standing-front-sections") throw std::invalid_argument("invalid diagnostic mode");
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
    auto floor=estimate_floor(scene);
    std::string floor_source=floor?"current":"none";
    if(argc==7) {
      // Explicit stationary-camera reference. The caller must recapture it
      // if the camera is moved. Do not silently override inconsistent planes.
      std::ifstream input(argv[6],std::ios::binary);
      std::vector<float> reference(count*3);
      if(!input.read(reinterpret_cast<char*>(reference.data()),static_cast<std::streamsize>(reference.size()*sizeof(float))) ||
         input.peek()!=std::char_traits<char>::eof())
        throw std::runtime_error("invalid floor reference frame size");
      std::vector<std::optional<PointM>> ref(count);
      for(std::size_t i=0;i<count;++i) {
        const PointM p{reference[3*i],reference[3*i+1],reference[3*i+2]};
        if(std::isfinite(p[0])&&std::isfinite(p[1])&&std::isfinite(p[2])&&p[2]>=.45&&p[2]<=4.5)
          ref[i]=p;
      }
      const auto prior=estimate_floor(ref);
      if(!prior) throw std::runtime_error("no floor found in reference frame");
      if(floor) {
        double dot=0;
        for(std::size_t k=0;k<3;++k) dot+=floor->up[k]*prior->up[k];
        if(dot<.985 || std::abs(floor->camera_height_m-prior->camera_height_m)>.08)
          throw std::runtime_error("current floor differs from reference; recapture after moving camera");
      } else {
        floor=prior;
        floor_source="reference";
      }
    }
    const auto floor_done=std::chrono::steady_clock::now();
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
    const auto segmentation_done=std::chrono::steady_clock::now();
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
    InitializationOptions options{edge_m,.065*s,.13*s,9,16};
    if(floor && mode!="general") {
      options.standing_front=StandingFrontPrior{floor->up,floor->camera_height_m,stature};
      options.limb_corridor_slack_m=.15*s;
      options.length_search_sigma=1.5;
      options.level_standing_torso=mode=="standing-front-level" || mode=="standing-front-sections";
      options.section_standing_pelvis=mode=="standing-front-sections";
      options.length_prior_weight=.25;
      // Diagnostic priors, not measured individual body thickness.
      options.terminal_patches={TerminalPatchPrior{.15*s,.055*s},
          TerminalPatchPrior{.09*s,.018*s},TerminalPatchPrior{.09*s,.018*s},
          TerminalPatchPrior{.10*s,.020*s},TerminalPatchPrior{.10*s,.020*s}};
    }
    // This diagnostic requires visible floor evidence before fitting a skeleton.
    const auto candidates=floor?initialize_pose(mask,width,height,torso,profile,bones,options):std::vector<InitialPoseCandidate>{};
    const auto initialization_done=std::chrono::steady_clock::now();
    PoseFit fitted{};
    if(!candidates.empty()) {
      JointObservations obs{};
      for(std::size_t j=0;j<joint_count;++j)
        if(candidates.front().positions_m[j])
          obs[j]=JointObservation{*candidates.front().positions_m[j],.065*s};
      auto selected_bones=bones;
      // Preserve the long-bone hypotheses during refinement rather than
      // immediately pulling the result back to the original fixed model.
      if(options.length_search_sigma>0) {
        for(auto j:{Joint::elbow_left,Joint::wrist_left,Joint::elbow_right,Joint::wrist_right,
                    Joint::knee_left,Joint::ankle_left,Joint::knee_right,Joint::ankle_right}) {
          const auto i=joint_index(j);
          const auto& l=candidates.front().bone_lengths_m[i];
          if(l && *l>0) selected_bones[i].length_m=*l;
        }
      }
      // Preserve evidence-based pelvis geometry through refinement.
      if(candidates.front().leg_split_height_m) {
        for(auto j:{Joint::spine_mid,Joint::hip_left,Joint::hip_right}) {
          const auto i=joint_index(j);
          const auto& l=candidates.front().bone_lengths_m[i];
          if(l && *l>0) selected_bones[i].length_m=*l;
        }
      }
      fitted=fit_pose(obs,selected_bones);
    }
    const auto end=std::chrono::steady_clock::now();
    const auto ms=[](auto a,auto b){return std::chrono::duration<double,std::milli>(b-a).count();};
    const auto elapsed=ms(start,end);
    std::cout<<std::setprecision(10)<<"{\"roi_points\":"<<roi
      <<",\"floor_found\":"<<(floor?"true":"false")
      <<",\"floor_source\":\""<<floor_source<<"\""
      <<",\"mode\":\""<<mode<<"\""
      <<",\"floor_inliers\":"<<(floor?floor->inliers:0)
      <<",\"floor_removed\":"<<floor_removed
      <<",\"camera_height_m\":";
    if(floor) std::cout<<floor->camera_height_m; else std::cout<<"null";
    std::cout<<",\"floor_up\":";
    if(floor) point_json(floor->up); else std::cout<<"null";
    std::cout<<",\"component_points\":"<<component.size()
      <<",\"segment_samples\":"<<options.segment_samples
      <<",\"limb_corridor_slack_m\":"<<options.limb_corridor_slack_m
      <<",\"terminal_patch_enabled\":"<<(options.terminal_patches[0].radius_m>0?"true":"false")
      <<",\"length_search_sigma\":"<<options.length_search_sigma
      <<",\"level_standing_torso\":"<<(options.level_standing_torso?"true":"false")
      <<",\"candidate_count\":"<<candidates.size()<<",\"elapsed_ms\":"<<elapsed
      <<",\"floor_ms\":"<<ms(start,floor_done)
      <<",\"segmentation_ms\":"<<ms(floor_done,segmentation_done)
      <<",\"initialization_ms\":"<<ms(segmentation_done,initialization_done)
      <<",\"fit_ms\":"<<ms(initialization_done,end)
      <<",\"best_cost\":";
    if(candidates.empty()) std::cout<<"null"; else std::cout<<candidates.front().cost;
    std::cout<<",\"section_standing_pelvis\":"<<(options.section_standing_pelvis?"true":"false")
      <<",\"pelvis_from_sections\":"<<(!candidates.empty() && candidates.front().leg_split_height_m?"true":"false")
      <<",\"leg_split_height_m\":";
    if(!candidates.empty() && candidates.front().leg_split_height_m)
      std::cout<<*candidates.front().leg_split_height_m;
    else std::cout<<"null";
    std::cout<<",\"selected_split_to_hip_m\":";
    if(floor && !candidates.empty() && candidates.front().leg_split_height_m &&
       candidates.front().positions_m[joint_index(Joint::spine_base)])
      std::cout<<floor->signed_height_m(*candidates.front().positions_m[joint_index(Joint::spine_base)])-
          *candidates.front().leg_split_height_m;
    else std::cout<<"null";
    std::cout<<",\"second_cost\":";
    if(candidates.size()<2) std::cout<<"null"; else std::cout<<candidates[1].cost;
    std::cout<<",\"endpoint_pixels\":[";
    for(std::size_t e=0;e<endpoint_count;++e) {
      if(e) std::cout<<',';
      if(!candidates.empty() && candidates.front().endpoint_pixels[e])
        std::cout<<*candidates.front().endpoint_pixels[e];
      else std::cout<<"null";
    }
    std::cout<<"]";
    std::cout<<",\"inferred_bone_lengths_m\":{";
    bool first=true;
    if(!candidates.empty()) for(std::size_t j=1;j<joint_count;++j) {
      const auto& l=candidates.front().bone_lengths_m[j];
      if(!l) continue;
      if(!first) std::cout<<',';
      first=false;
      std::cout<<'"'<<names[j]<<"\":"<<*l;
    }
    std::cout<<"}";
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
      point_json(fitted.positions_m[j]);
      std::cout<<",\"initial_position_m\":";
      if(candidates.empty()) std::cout<<"null"; else point_json(candidates.front().positions_m[j]);
      std::cout<<",\"height_above_floor_m\":";
      if(floor && fitted.positions_m[j]) std::cout<<floor->signed_height_m(*fitted.positions_m[j]);
      else std::cout<<"null";
      std::cout<<'}';
    }
    std::cout<<"]}\n";
  } catch(const std::exception& e) {
    std::cerr<<"body probe: "<<e.what()<<'\n'; return 1;
  }
}
