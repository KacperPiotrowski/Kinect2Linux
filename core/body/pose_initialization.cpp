#include "core/body/pose_initialization.hpp"

#include <Eigen/Geometry>
#include <boost/geometry.hpp>
#include <boost/geometry/index/rtree.hpp>
#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>
#include <stdexcept>
#include <utility>

namespace kinect2::body {
namespace {
using Vec = Eigen::Vector3d;
Vec vec(const PointM& p) { return {p[0],p[1],p[2]}; }
PointM point(const Vec& p) { return {p.x(),p.y(),p.z()}; }
bool positive(double x) { return std::isfinite(x) && x > 0; }
bool valid(const Vec& p) { return p.allFinite() && p.z() > 0; }

struct Chain {
  Joint root, bend, distal, end;
};
constexpr std::array<Chain,4> chains{{
  {Joint::shoulder_left,Joint::elbow_left,Joint::wrist_left,Joint::hand_left},
  {Joint::shoulder_right,Joint::elbow_right,Joint::wrist_right,Joint::hand_right},
  {Joint::hip_left,Joint::knee_left,Joint::ankle_left,Joint::foot_left},
  {Joint::hip_right,Joint::knee_right,Joint::ankle_right,Joint::foot_right}
}};
struct Branch {
  double cost = std::numeric_limits<double>::infinity();
  PointM end{}, bend{}, distal{};
};
namespace bg = boost::geometry;
namespace bgi = boost::geometry::index;
using SurfacePoint = bg::model::point<double,3,bg::cs::cartesian>;
using SurfaceIndex = bgi::rtree<SurfacePoint,bgi::quadratic<16>>;
SurfacePoint surface_point(const Vec& p) { return SurfacePoint(p.x(),p.y(),p.z()); }
double nearest_distance(const Vec& q, const SurfaceIndex& surface) {
  // Exact Euclidean nearest neighbour in 3D, no subsampling or approximate
  // search. Needed to evaluate the same objective on full sensor frames.
  const auto query = surface_point(q);
  const auto it = surface.qbegin(bgi::nearest(query,1));
  return it == surface.qend() ? std::numeric_limits<double>::infinity()
                             : bg::distance(query,*it);
}
double square(double x) { return x*x; }

// A branch must be supported by surface pixels on a nearly shortest
// connected path between its root and endpoint, rather than arbitrary
// nearby pixels of a different limb. The slack admits a finite-width band.
// This is surface topology evidence, not a reconstruction of hidden tissue.
SurfaceIndex corridor_index(const std::vector<std::optional<PointM>>& points,
                            const GeodesicResult& from_root,
                            const GeodesicResult& from_end,
                            std::size_t endpoint,double slack_m) {
  std::vector<SurfacePoint> support;
  const double shortest=from_root.distance_m[endpoint];
  if(std::isfinite(shortest)) {
    for(std::size_t i=0;i<points.size();++i) {
      if(points[i] && from_root.distance_m[i]+from_end.distance_m[i]<=shortest+slack_m+1e-9)
        support.push_back(surface_point(vec(*points[i])));
    }
  }
  return SurfaceIndex(support.begin(),support.end());
}
std::optional<std::size_t> nearest_root_pixel(
    const std::vector<std::optional<PointM>>& points,const GeodesicResult& torso,
    const Vec& root,double gate_m) {
  double best=gate_m;
  std::optional<std::size_t> pixel;
  for(std::size_t i=0;i<points.size();++i) {
    if(!points[i] || !std::isfinite(torso.distance_m[i])) continue;
    const double d=(vec(*points[i])-root).norm();
    if(d<=gate_m && (!pixel || d<best)) { best=d; pixel=i; }
  }
  return pixel;
}
// Use a metric, connected cap around the surface extremum. Its centroid
// is less sensitive to an isolated boundary pixel than the extremum itself.
Vec terminal_center(const std::vector<std::optional<PointM>>& points,
                    const GeodesicResult& from_end,std::size_t endpoint,
                    const TerminalPatchPrior& prior) {
  const Vec tip=vec(*points[endpoint]);
  if(prior.radius_m==0) return tip;
  Vec sum=Vec::Zero();
  double weight_sum=0;
  for(std::size_t i=0;i<points.size();++i) {
    const double d=from_end.distance_m[i];
    if(!points[i] || d>=prior.radius_m) continue;
    const double w=1-d/prior.radius_m;
    sum+=w*vec(*points[i]);
    weight_sum+=w;
  }
  const Vec center=weight_sum>0?Vec(sum/weight_sum):tip;
  // A single depth view does not measure the hidden back surface. The
  // radial inward displacement is deliberately a caller-supplied prior.
  return center+prior.inward_m*center.normalized();
}
bool reachable_endpoint(const Chain& c,const TorsoAnchorHypothesis& anchor,
                        const Vec& end,const BonePriors& bones,const InitializationOptions& o) {
  const auto& root=anchor.anchors_m[joint_index(c.root)];
  if(!root) return false;
  const auto a=bones[joint_index(c.bend)];
  const auto b=bones[joint_index(c.distal)];
  const double terminal=bones[joint_index(c.end)].length_m;
  const double d=(end-vec(*root)).norm();
  const double amin=std::max(0.0,a.length_m-o.length_search_sigma*a.sigma_m);
  const double amax=a.length_m+o.length_search_sigma*a.sigma_m;
  const double bmin=std::max(0.0,b.length_m-o.length_search_sigma*b.sigma_m)+terminal;
  const double bmax=b.length_m+o.length_search_sigma*b.sigma_m+terminal;
  return positive(d) && d>1e-9 && d<=amax+bmax+1e-9 &&
      d>=std::max({0.0,amin-bmax,bmin-amax})-1e-9;
}

// Use the same exact nearest-surface metric as the joint observations.
// Average each bone's interior cost so changing sample count does not
// automatically change the weight. Reject poorly supported samples.
double segment_cost(const Vec& a,const Vec& b,const SurfaceIndex& surface,
                    const InitializationOptions& o) {
  if(!o.segment_samples) return 0;
  double cost=0;
  for(std::size_t i=1;i<=o.segment_samples;++i) {
    const double t=static_cast<double>(i)/static_cast<double>(o.segment_samples+1);
    const double d=nearest_distance(a+t*(b-a),surface);
    if(d>o.support_gate_m) return std::numeric_limits<double>::infinity();
    cost+=square(d/o.support_sigma_m);
  }
  return cost/static_cast<double>(o.segment_samples);
}
double floor_height(const Vec& p,const StandingFrontPrior& prior) {
  return vec(prior.up).dot(p)+prior.camera_height_m;
}
bool standing_anchor(const TorsoAnchorHypothesis& anchor,const StandingFrontPrior& prior) {
  const auto& mid=anchor.anchors_m[joint_index(Joint::spine_mid)];
  if(!mid) return false;
  const auto p=vec(*mid);
  const double h=floor_height(p,prior)/prior.stature_m;
  return vec(anchor.headward).dot(vec(prior.up))>=.65 &&
         vec(anchor.anterior).dot(-p.normalized())>=.5 &&
         h>=.42 && h<=.78;
}
bool standing_endpoint(std::size_t e,const Vec& end,const TorsoAnchorHypothesis& anchor,
                       const StandingFrontPrior& prior) {
  const double h=floor_height(end,prior)/prior.stature_m;
  if(e==0) return h>=.84 && h<=1.12;
  const auto& mid=anchor.anchors_m[joint_index(Joint::spine_mid)];
  if(!mid) return false;
  const double lateral=(end-vec(*mid)).dot(vec(anchor.rightward));
  const bool left=e==1 || e==3;
  if((left && lateral>.03) || (!left && lateral<-.03)) return false;
  return e<=2 ? h>=.30 && h<=.83 : h>=-.03 && h<=.20;
}

Branch limb(const Chain& c, const TorsoAnchorHypothesis& anchor, const Vec& end,
            const BonePriors& bones, const InitializationOptions& o,
            const SurfaceIndex& surface) {
  Branch best;
  const auto& root = anchor.anchors_m[joint_index(c.root)];
  if (!root) return best;
  const Vec start = vec(*root);
  const auto upper=bones[joint_index(c.bend)];
  const auto lower=bones[joint_index(c.distal)];
  const double b2=bones[joint_index(c.end)].length_m;
  const Vec axis=end-start;
  const double d=axis.norm();
  if(!positive(d) || d<=1e-9) return best;
  const Vec u=axis/d;
  const Vec v=u.unitOrthogonal();
  const Vec w=u.cross(v);
  // Search a bounded grid in prior-sigma space; never treat an inferred
  // length from a single view as a calibrated subject measurement.
  const int steps=o.length_search_sigma>0?2:0;
  for(int ia=-steps;ia<=steps;++ia) for(int ib=-steps;ib<=steps;++ib) {
    const double da=steps?o.length_search_sigma*ia/steps:0;
    const double db=steps?o.length_search_sigma*ib/steps:0;
    const double a=upper.length_m+da*upper.sigma_m;
    const double b1=lower.length_m+db*lower.sigma_m;
    const double b=b1+b2;
    if(!positive(a)||!positive(b1)||d>a+b+1e-9||d<std::abs(a-b)-1e-9) continue;
    const double prior_cost=o.length_prior_weight*(square(da)+square(db));
    if(prior_cost>=best.cost) continue;
    const double x=(a*a-b*b+d*d)/(2*d);
    const double radius=std::sqrt(std::max(0.0,a*a-x*x));
    for(std::size_t k=0;k<o.bend_samples;++k) {
      const double angle=2*std::numbers::pi*static_cast<double>(k)/static_cast<double>(o.bend_samples);
      const Vec bend=start+x*u+radius*(std::cos(angle)*v+std::sin(angle)*w);
      const Vec distal=bend+(b1/b)*(end-bend);
      if(!valid(bend)||!valid(distal)) continue;
      const double bend_distance=nearest_distance(bend,surface);
      const double distal_distance=nearest_distance(distal,surface);
      if(bend_distance>o.support_gate_m||distal_distance>o.support_gate_m) continue;
      double cost=prior_cost+square(bend_distance/o.support_sigma_m)+square(distal_distance/o.support_sigma_m);
      if(cost>=best.cost) continue;
      cost+=segment_cost(start,bend,surface,o);
      if(cost>=best.cost) continue;
      cost+=segment_cost(bend,distal,surface,o);
      if(cost>=best.cost) continue;
      cost+=segment_cost(distal,end,surface,o);
      if(cost<best.cost) best={cost,point(end),point(bend),point(distal)};
    }
  }
  return best;
}
} // namespace

std::vector<InitialPoseCandidate> initialize_from_anchors(
    const std::vector<std::optional<PointM>>& points,
    std::size_t width, std::size_t height,
    const std::vector<TorsoAnchorHypothesis>& anchors,
    const BonePriors& bones, const InitializationOptions& o) {
  if (!width || !height || points.size()/width != height || points.size()%width ||
      !positive(o.max_edge_m) || !positive(o.support_sigma_m) ||
      !positive(o.support_gate_m) || !positive(o.missing_endpoint_cost) ||
      o.bend_samples < 4 || o.bend_samples > 128 || o.segment_samples > 64 ||
      !std::isfinite(o.limb_corridor_slack_m) || o.limb_corridor_slack_m<0 ||
      !std::isfinite(o.length_search_sigma) || o.length_search_sigma<0 || o.length_search_sigma>3 ||
      !positive(o.length_prior_weight))
    throw std::invalid_argument("invalid initialization options");
  if(o.standing_front) {
    const auto& p=*o.standing_front;
    const auto up=vec(p.up);
    if(!up.allFinite() || std::abs(up.norm()-1) > 1e-6 ||
       !positive(p.camera_height_m) || !positive(p.stature_m))
      throw std::invalid_argument("invalid standing-front prior");
  }
  for(const auto& p:o.terminal_patches)
    if(!std::isfinite(p.radius_m) || p.radius_m<0 ||
       !std::isfinite(p.inward_m) || p.inward_m<0 ||
       (p.radius_m==0 && p.inward_m!=0))
      throw std::invalid_argument("invalid terminal patch prior");
  for (std::size_t j=1;j<joint_count;++j)
    if (!positive(bones[j].length_m) || !positive(bones[j].sigma_m))
      throw std::invalid_argument("invalid bone prior");
  for (const auto& p:points)
    if (p && !valid(vec(*p))) throw std::invalid_argument("invalid point");
  std::vector<InitialPoseCandidate> result;
  constexpr std::size_t states=std::size_t{1}<<endpoint_count;
  const double inf=std::numeric_limits<double>::infinity();
  for (const auto& anchor:anchors) {
    for (const auto& p:anchor.anchors_m)
      if (p && !valid(vec(*p))) throw std::invalid_argument("invalid anchor");
    if(o.standing_front && !standing_anchor(anchor,*o.standing_front)) continue;
    const auto geo=geodesic_landmarks(points,width,height,anchor.seed_pixel,o.max_edge_m);
    std::vector<SurfacePoint> surface_points;
    for (std::size_t i=0;i<points.size();++i)
      if (points[i] && std::isfinite(geo.distance_m[i])) surface_points.push_back(surface_point(vec(*points[i])));
    const SurfaceIndex surface(surface_points.begin(),surface_points.end());
    std::array<std::optional<GeodesicResult>,4> root_paths{};
    if(o.limb_corridor_slack_m>0) {
      for(std::size_t k=0;k<chains.size();++k) {
        const auto& root=anchor.anchors_m[joint_index(chains[k].root)];
        if(!root) continue;
        const auto pixel=nearest_root_pixel(points,geo,vec(*root),o.support_gate_m);
        if(pixel) root_paths[k]=geodesic_landmarks(points,width,height,*pixel,o.max_edge_m);
      }
    }
    InitialPoseCandidate initial{anchor.seed_pixel,anchor.headward,anchor.anterior,anchor.anchors_m,{},0};
    std::array<InitialPoseCandidate,states> dp{};
    for(auto& s:dp) s.cost=inf;
    dp[0]=initial;
    for(const auto& landmark:geo.extrema) {
      const Vec tip=vec(*points[landmark.pixel]);
      std::optional<GeodesicResult> from_end;
      auto path=[&]() -> const GeodesicResult& {
        if(!from_end) from_end=geodesic_landmarks(points,width,height,landmark.pixel,o.max_edge_m);
        return *from_end;
      };
      auto center=[&](std::size_t e) -> Vec {
        const auto& prior=o.terminal_patches[e];
        return prior.radius_m>0?terminal_center(points,path(),landmark.pixel,prior):tip;
      };
      std::array<Branch,endpoint_count> branches{};
      const auto& neck=anchor.anchors_m[joint_index(Joint::neck)];
      if(neck && (!o.standing_front || standing_endpoint(0,tip,anchor,*o.standing_front))) {
        const Vec end=center(0);
        const auto prior=bones[joint_index(Joint::head)];
        const double error=std::abs((end-vec(*neck)).norm()-prior.length_m);
        if(error<=o.support_gate_m && (end-vec(*neck)).dot(vec(anchor.headward))>0)
          branches[0]={square(error/prior.sigma_m),point(end),{},{}};
      }
      for(std::size_t e=1;e<endpoint_count;++e) {
        if(o.standing_front && !standing_endpoint(e,tip,anchor,*o.standing_front)) continue;
        const auto& chain=chains[e-1];
        // Cheap conservative reach check for the raw extremum before a
        // full terminal patch query. The centroid can move by at most
        // its geodesic radius plus the explicitly assumed inward depth.
        const auto& root=anchor.anchors_m[joint_index(chain.root)];
        if(!root) continue;
        const auto& prior=o.terminal_patches[e];
        const double reach=bones[joint_index(chain.bend)].length_m+
            bones[joint_index(chain.distal)].length_m+bones[joint_index(chain.end)].length_m+
            o.length_search_sigma*(bones[joint_index(chain.bend)].sigma_m+bones[joint_index(chain.distal)].sigma_m);
        if((tip-vec(*root)).norm()>reach+prior.radius_m+prior.inward_m) continue;
        const Vec end=center(e);
        if(!reachable_endpoint(chain,anchor,end,bones,o)) continue;
        if(o.limb_corridor_slack_m==0) {
          branches[e]=limb(chain,anchor,end,bones,o,surface);
          continue;
        }
        const auto& root_path=root_paths[e-1];
        if(!root_path || !std::isfinite(root_path->distance_m[landmark.pixel])) continue;
        const auto corridor=corridor_index(points,*root_path,path(),landmark.pixel,o.limb_corridor_slack_m);
        branches[e]=limb(chain,anchor,end,bones,o,corridor);
      }
      auto next=dp;
      for(std::size_t e=0;e<endpoint_count;++e) {
        const auto& b=branches[e];
        if(!std::isfinite(b.cost)) continue;
        const auto bit=std::size_t{1}<<e;
        for(std::size_t mask=0;mask<states;++mask) {
          if((mask&bit)||!std::isfinite(dp[mask].cost)) continue;
          const double cost=dp[mask].cost+b.cost;
          auto& candidate=next[mask|bit];
          if(cost>=candidate.cost) continue;
          candidate=dp[mask];
          candidate.cost=cost;
          candidate.endpoint_pixels[e]=landmark.pixel;
          if(e==0) candidate.positions_m[joint_index(Joint::head)]=b.end;
          else {
            const auto& c=chains[e-1];
            candidate.positions_m[joint_index(c.end)]=b.end;
            candidate.positions_m[joint_index(c.bend)]=b.bend;
            candidate.positions_m[joint_index(c.distal)]=b.distal;
          }
        }
      }
      dp=next;
    }
    InitialPoseCandidate best=initial;
    best.cost=inf;
    for(std::size_t mask=0;mask<states;++mask) {
      double cost=dp[mask].cost;
      for(std::size_t e=0;e<endpoint_count;++e)
        if(!(mask&(std::size_t{1}<<e))) cost+=o.missing_endpoint_cost;
      if(cost<best.cost) { best=dp[mask]; best.cost=cost; }
    }
    if(!std::isfinite(best.cost)) throw std::overflow_error("initialization cost overflow");
    if(o.standing_front && !best.endpoint_pixels[0]) continue;
    for(std::size_t j=1;j<joint_count;++j) {
      const auto parent=joint_index(joint_parent(static_cast<Joint>(j)));
      if(best.positions_m[j] && best.positions_m[parent])
        best.bone_lengths_m[j]=(vec(*best.positions_m[j])-vec(*best.positions_m[parent])).norm();
    }
    best.leg_split_height_m=anchor.leg_split_height_m;
    result.push_back(best);
  }
  std::stable_sort(result.begin(),result.end(),[](const auto& a,const auto& b){return a.cost<b.cost;});
  return result;
}

std::vector<InitialPoseCandidate> initialize_pose(
    const std::vector<std::optional<PointM>>& points,
    std::size_t width, std::size_t height,
    const TorsoProposalOptions& torso_options, const TorsoAnchorProfile& profile,
    const BonePriors& bones, const InitializationOptions& options) {
  auto proposals=propose_torso(points,width,height,torso_options);
  if(options.level_standing_torso) {
    if(!options.standing_front) throw std::invalid_argument("level torso requires standing-front prior");
    proposals=level_torso_proposals(proposals,options.standing_front->up);
  }
  auto anchors=torso_anchor_hypotheses(proposals,profile);
  if(options.section_standing_pelvis) {
    if(!options.level_standing_torso || !options.standing_front)
      throw std::invalid_argument("section pelvis requires level standing torso");
    const auto& prior=*options.standing_front;
    std::vector<TorsoAnchorHypothesis> alternatives;
    for(const auto& anchor:anchors) {
      if(!standing_anchor(anchor,prior)) continue;
      // The visible clothing split can lie far below the internal hip
      // center. Do not equate it with a fixed offset. Compare bounded
      // hypotheses using the same downstream limb support objective.
      bool supported=false;
      for(double offset:{.09,.14,.19,.24,.29}) {
        const auto refined=refine_standing_pelvis(points,anchor,prior.up,
            prior.camera_height_m,prior.stature_m,offset*prior.stature_m/1.75);
        if(refined) { alternatives.push_back(*refined); supported=true; }
      }
      if(!supported) alternatives.push_back(anchor);
    }
    anchors=std::move(alternatives);
  }
  return initialize_from_anchors(points,width,height,anchors,bones,options);
}

} // namespace kinect2::body
