#include "core/body/torso_proposals.hpp"

#include <Eigen/Eigenvalues>
#include <Eigen/Geometry>
#include <boost/graph/adjacency_list.hpp>
#include <boost/graph/dijkstra_shortest_paths.hpp>
#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace kinect2::body {
namespace {
double distance(const PointM& a, const PointM& b) {
  return std::hypot(a[0]-b[0], a[1]-b[1], a[2]-b[2]);
}
Eigen::Vector3d vector(const PointM& p) { return {p[0], p[1], p[2]}; }
PointM point(const Eigen::Vector3d& p) { return {p.x(), p.y(), p.z()}; }
} // namespace

std::vector<TorsoProposal> propose_torso(
    const std::vector<std::optional<PointM>>& points,
    std::size_t width, std::size_t height, const TorsoProposalOptions& o) {
  const auto positive = [](double x) { return std::isfinite(x) && x > 0; };
  if (!width || !height || points.size()/width != height || points.size()%width ||
      points.size() == std::numeric_limits<std::size_t>::max() ||
      !positive(o.max_edge_m) || !positive(o.min_interior_m) ||
      !positive(o.separation_m) || !positive(o.patch_radius_m) ||
      !std::isfinite(o.axis_ratio) || o.axis_ratio <= 1 || !o.max_proposals)
    throw std::invalid_argument("invalid torso proposal input");
  for (const auto& p : points)
    if (p && (!std::isfinite((*p)[0]) || !std::isfinite((*p)[1]) ||
              !positive((*p)[2])))
      throw std::invalid_argument("invalid calibrated point");

  using Graph = boost::adjacency_list<boost::vecS, boost::vecS,
      boost::undirectedS, boost::no_property,
      boost::property<boost::edge_weight_t,double>>;
  const auto boundary = points.size();
  Graph graph(boundary+1);
  std::vector<bool> edge_of_region(boundary,false);
  auto connect = [&](std::size_t a, std::size_t b) {
    if (points[a] && points[b]) {
      const auto d = distance(*points[a], *points[b]);
      if (d <= o.max_edge_m) { boost::add_edge(a,b,d,graph); return; }
    }
    if (points[a]) edge_of_region[a] = true;
    if (points[b]) edge_of_region[b] = true;
  };
  for (std::size_t i = 0; i < boundary; ++i) {
    if (points[i] && (i%width == 0 || i%width == width-1 ||
                      i/width == 0 || i/width == height-1))
      edge_of_region[i] = true;
    if (i%width+1 < width) connect(i,i+1);
    if (i/width+1 < height) connect(i,i+width);
  }
  for (std::size_t i = 0; i < boundary; ++i)
    if (edge_of_region[i]) boost::add_edge(boundary,i,0.0,graph);
  const double inf = std::numeric_limits<double>::infinity();
  std::vector<double> interior(boundary+1,inf);
  boost::dijkstra_shortest_paths(graph,boundary,
      boost::distance_map(boost::make_iterator_property_map(
          interior.begin(),boost::get(boost::vertex_index,graph)))
          .distance_inf(inf).distance_zero(0.0));

  std::vector<std::size_t> candidates;
  for (std::size_t i = 0; i < boundary; ++i)
    if (points[i] && std::isfinite(interior[i]) && interior[i] >= o.min_interior_m)
      candidates.push_back(i);
  std::sort(candidates.begin(),candidates.end(),[&](auto a,auto b) {
    return interior[a] != interior[b] ? interior[a] > interior[b] : a < b;
  });

  std::vector<TorsoProposal> result;
  if(candidates.empty()) return result;
  const GeodesicGraph surface(points,width,height,o.max_edge_m);
  for (auto seed : candidates) {
    if (std::any_of(result.begin(),result.end(),[&](const auto& p) {
          return distance(*points[seed],*points[p.seed_pixel]) < o.separation_m;
        })) continue;
    // Use the original surface graph, WITHOUT the virtual boundary vertex.
    // Thus a patch cannot jump across a depth gap via the boundary source.
    const auto paths = surface.query(seed,false);
    Eigen::Vector3d mean = Eigen::Vector3d::Zero();
    std::size_t n = 0;
    for (std::size_t i = 0; i < boundary; ++i)
      if (points[i] && paths.distance_m[i] <= o.patch_radius_m) {
        ++n;
        mean += (vector(*points[i])-mean)/static_cast<double>(n);
      }
    if (!mean.allFinite()) throw std::overflow_error("torso mean overflow");
    TorsoProposal proposal{seed,interior[seed],point(mean),std::nullopt};
    if (n >= 3) {
      Eigen::Matrix3d covariance = Eigen::Matrix3d::Zero();
      for (std::size_t i = 0; i < boundary; ++i)
        if (points[i] && paths.distance_m[i] <= o.patch_radius_m) {
          const Eigen::Vector3d delta = vector(*points[i])-mean;
          covariance += (delta*delta.transpose())/static_cast<double>(n);
        }
      if (!covariance.allFinite()) throw std::overflow_error("torso covariance overflow");
      const Eigen::SelfAdjointEigenSolver<Eigen::Matrix3d> solver(covariance);
      if (solver.info() == Eigen::Success) {
        const auto& v = solver.eigenvalues(); // ascending
        if (v[1] > 0 && v[2]/v[1] >= o.axis_ratio &&
            std::max(0.0,v[0]) <= v[1]/o.axis_ratio) {
          proposal.axes = TorsoAxes{point(solver.eigenvectors().col(2)),
                                    point(solver.eigenvectors().col(0))};
        }
      }
    }
    result.push_back(proposal);
    if (result.size() == o.max_proposals) break;
  }
  return result;
}


std::vector<TorsoProposal> level_torso_proposals(
    const std::vector<TorsoProposal>& proposals,const PointM& world_up) {
  const Eigen::Vector3d up=vector(world_up);
  if(!up.allFinite() || std::abs(up.norm()-1)>1e-6)
    throw std::invalid_argument("invalid world up");
  auto leveled=proposals;
  for(auto& p:leveled) {
    if(!p.axes) continue;
    const auto normal=vector(p.axes->surface_normal);
    if(!normal.allFinite() || std::abs(normal.norm()-1)>1e-6)
      throw std::invalid_argument("invalid torso normal");
    const Eigen::Vector3d horizontal=normal-up*normal.dot(up);
    // A nearly horizontal patch cannot establish a reliable facing axis.
    if(horizontal.norm()<.5) { p.axes.reset(); continue; }
    p.axes=TorsoAxes{point(up),point(horizontal.normalized())};
  }
  return leveled;
}

std::vector<TorsoAnchorHypothesis> torso_anchor_hypotheses(
    const std::vector<TorsoProposal>& proposals, const TorsoAnchorProfile& profile) {
  const auto positive = [](double x) { return std::isfinite(x) && x > 0; };
  if (!std::isfinite(profile.surface_to_spine_m) || profile.surface_to_spine_m < 0 ||
      !positive(profile.spine_mid_to_base_m) || !positive(profile.spine_mid_to_shoulder_m) ||
      !positive(profile.shoulder_to_neck_m) || !positive(profile.shoulder_half_width_m) ||
      !positive(profile.hip_half_width_m))
    throw std::invalid_argument("invalid torso anchor profile");
  std::vector<TorsoAnchorHypothesis> result;
  for (const auto& p : proposals) {
    if (!p.axes) continue;
    const Eigen::Vector3d center = vector(p.surface_center_m);
    Eigen::Vector3d up = vector(p.axes->long_axis);
    Eigen::Vector3d normal = vector(p.axes->surface_normal);
    if (!center.allFinite() || center.z() <= 0 ||
        !up.allFinite() || !normal.allFinite() ||
        std::abs(up.norm()-1) > 1e-6 || std::abs(normal.norm()-1) > 1e-6 ||
        std::abs(up.dot(normal)) > 1e-6)
      throw std::invalid_argument("invalid torso proposal axes");
    // Numerical ambiguity threshold, not an anatomical confidence score.
    const double facing = normal.dot(center.normalized());
    if (std::abs(facing) <= 1e-6) continue;
    up.normalize();
    normal = (normal-up*up.dot(normal)).normalized();
    const Eigen::Vector3d mid = center +
        (facing > 0 ? 1.0 : -1.0)*profile.surface_to_spine_m*normal;
    for (double u : {-1.0,1.0}) {
      for (double f : {-1.0,1.0}) {
        const Eigen::Vector3d headward = u*up;
        const Eigen::Vector3d anterior = f*normal;
        const Eigen::Vector3d rightward = anterior.cross(headward);
        const Eigen::Vector3d base = mid-profile.spine_mid_to_base_m*headward;
        const Eigen::Vector3d shoulder = mid+profile.spine_mid_to_shoulder_m*headward;
        TorsoAnchorHypothesis h{p.seed_pixel,point(headward),point(anterior),point(rightward),{}};
        auto set = [&](Joint j, const Eigen::Vector3d& position) {
          h.anchors_m[joint_index(j)] = point(position);
        };
        set(Joint::spine_mid,mid);
        set(Joint::spine_base,base);
        set(Joint::spine_shoulder,shoulder);
        set(Joint::neck,shoulder+profile.shoulder_to_neck_m*headward);
        set(Joint::shoulder_left,shoulder-profile.shoulder_half_width_m*rightward);
        set(Joint::shoulder_right,shoulder+profile.shoulder_half_width_m*rightward);
        set(Joint::hip_left,base-profile.hip_half_width_m*rightward);
        set(Joint::hip_right,base+profile.hip_half_width_m*rightward);
        bool valid = true;
        for (const auto& x : h.anchors_m)
          if (x && (!vector(*x).allFinite() || (*x)[2] <= 0)) valid = false;
        if (valid) result.push_back(h);
      }
    }
  }
  return result;
}

std::optional<TorsoAnchorHypothesis> refine_standing_pelvis(
    const std::vector<std::optional<PointM>>& points,
    const TorsoAnchorHypothesis& anchor, const PointM& world_up,
    double camera_height_m, double stature_m,
    std::optional<double> split_to_hip_m) {
  const Eigen::Vector3d up=vector(world_up);
  if(!up.allFinite() || std::abs(up.norm()-1)>1e-6 ||
     !std::isfinite(camera_height_m) || camera_height_m<=0 ||
     !std::isfinite(stature_m) || stature_m<=0)
    throw std::invalid_argument("invalid pelvis section reference");
  if(split_to_hip_m && (!std::isfinite(*split_to_hip_m) || *split_to_hip_m<=0 || *split_to_hip_m>.4*stature_m))
    throw std::invalid_argument("invalid split-to-hip offset");
  const auto& base=anchor.anchors_m[joint_index(Joint::spine_base)];
  const auto& mid=anchor.anchors_m[joint_index(Joint::spine_mid)];
  if(!base || !mid) return std::nullopt;
  const Eigen::Vector3d center=vector(*base);
  const Eigen::Vector3d right=vector(anchor.rightward);
  const Eigen::Vector3d front=vector(anchor.anterior);
  if(!center.allFinite() || !right.allFinite() || !front.allFinite() ||
     std::abs(right.norm()-1)>1e-6 || std::abs(front.norm()-1)>1e-6 ||
     std::abs(right.dot(up))>1e-6 || std::abs(front.dot(up))>1e-6 ||
     std::abs(right.dot(front))>1e-6 ||
     vector(anchor.headward).dot(up)<.999) return std::nullopt;

  // Fixed grid dimensions; all physical bin sizes scale with stature.
  // Limit to a central region around the torso and reject distant clutter.
  constexpr int rows=40, cols=48;
  const double scale=stature_m/1.75;
  const double dy=.02*scale, dx=.015*scale;
  const double bottom=.30*stature_m, xmin=-cols*dx/2;
  std::array<std::array<unsigned,cols>,rows> histogram{};
  for(const auto& p:points) {
    if(!p) continue;
    const auto v=vector(*p);
    if(!v.allFinite() || v.z()<=0) throw std::invalid_argument("invalid pelvis point");
    const Eigen::Vector3d delta=v-center;
    const double h=up.dot(v)+camera_height_m;
    const double x=right.dot(delta);
    if(std::abs(front.dot(delta))>.30*scale ||
       h<bottom || h>=bottom+rows*dy || x<xmin || x>=xmin+cols*dx) continue;
    const int row=static_cast<int>((h-bottom)/dy);
    const int col=static_cast<int>((x-xmin)/dx);
    if(row>=0 && row<rows && col>=0 && col<cols) ++histogram[row][col];
  }
  struct Section {
    bool split=false, joined=false;
    double left=0,right=0; // signed band centers in the torso frame
  };
  std::array<Section,rows> sections{};
  for(int y=0;y<rows;++y) {
    // Bridge one empty bin (sampling hole), never a multi-bin leg gap.
    std::array<bool,cols> filled{};
    for(int x=0;x<cols;++x) filled[x]=histogram[y][x]>0;
    for(int x=1;x<cols-1;++x)
      if(histogram[y][x-1] && histogram[y][x+1]) filled[x]=true;
    struct Run { int lo,hi; };
    std::vector<Run> runs;
    for(int x=0;x<cols;) {
      if(!filled[x]) { ++x; continue; }
      const int lo=x;
      while(x<cols && filled[x]) ++x;
      if(x-lo>=4) runs.push_back({lo,x-1});
    }
    const auto coord=[&](int i){return xmin+(i+.5)*dx;};
    auto& section=sections[y];
    for(const auto& run:runs)
      if(coord(run.lo)<-.06*scale && coord(run.hi)>.06*scale)
        section.joined=true;
    for(std::size_t k=1;k<runs.size();++k) {
      const auto a=runs[k-1],b=runs[k];
      const double gap=(b.lo-a.hi-1)*dx;
      const double gap_center=(coord(a.hi)+coord(b.lo))/2;
      const double l=(coord(a.lo)+coord(a.hi))/2;
      const double r=(coord(b.lo)+coord(b.hi))/2;
      if(gap<.03*scale || gap>.20*scale || std::abs(gap_center)>.075*scale ||
         l>-.035*scale || r<.035*scale || r-l>.46*scale) continue;
      if(section.split) { section.split=false; break; }
      section.split=true; section.left=l; section.right=r;
    }
  }

  // Require three consistent split sections immediately below and three
  // joined sections above, allowing one uncertain transition slice.
  // Do not mistake a gap between an arm and torso for the two upper legs.
  std::vector<int> transitions;
  for(int y=3;y+3<rows;++y) {
    const double h=bottom+y*dy;
    if(h<.34*stature_m || h>.57*stature_m) continue;
    if(sections[y-3].split && sections[y-2].split && sections[y-1].split &&
       sections[y+1].joined && sections[y+2].joined && sections[y+3].joined)
      transitions.push_back(y);
  }
  if(transitions.empty() || transitions.back()-transitions.front()>2) return std::nullopt;
  const int y=transitions[transitions.size()/2];
  const double split=bottom+y*dy;
  double left=0,right_center=0;
  for(int k=y-3;k<y;++k) {
    left+=sections[k].left/3;
    right_center+=sections[k].right/3;
  }
  const double half=(right_center-left)/2;
  if(half<.065*scale || half>.20*scale) return std::nullopt;
  // Visible leg separation is not the hip joint level. The offset is
  // an explicit, unvalidated anatomical prior, not a sensor measurement.
  const double target_h=split+split_to_hip_m.value_or(.09*scale);
  const double base_h=up.dot(center)+camera_height_m;
  const double mid_h=up.dot(vector(*mid))+camera_height_m;
  if(mid_h-target_h<.08*scale || mid_h-target_h>.40*scale ||
     std::abs(target_h-base_h)>.25*scale) return std::nullopt;
  const Eigen::Vector3d pelvis=center+(target_h-base_h)*up+((left+right_center)/2)*right;
  auto refined=anchor;
  refined.anchors_m[joint_index(Joint::spine_base)]=point(pelvis);
  refined.anchors_m[joint_index(Joint::hip_left)]=point(pelvis-half*right);
  refined.anchors_m[joint_index(Joint::hip_right)]=point(pelvis+half*right);
  refined.leg_split_height_m=split;
  return refined;
}

} // namespace kinect2::body
