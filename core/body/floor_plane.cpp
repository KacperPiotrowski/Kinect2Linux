#include "core/body/floor_plane.hpp"

#include <Eigen/Eigenvalues>
#include <Eigen/Geometry>
#include <algorithm>
#include <cmath>
#include <limits>
#include <random>
#include <stdexcept>

namespace kinect2::body {
namespace {
using Vec=Eigen::Vector3d;
constexpr double tolerance=.025;
struct Support {
  std::size_t inliers=0, below=0;
  double xmin=std::numeric_limits<double>::infinity(), xmax=-xmin;
  double zmin=std::numeric_limits<double>::infinity(), zmax=-zmin;
  bool sufficient(std::size_t n) const {
    return inliers>=std::max<std::size_t>(30,n/12) &&
           below<=n/20 && xmax-xmin>=.45 && zmax-zmin>=.35;
  }
};
Support support(const std::vector<Vec>& samples,const Vec& up,double h) {
  Support s;
  for(const auto& p:samples) {
    const double d=up.dot(p)+h;
    if(d<-.07) ++s.below;
    if(std::abs(d)>tolerance) continue;
    ++s.inliers;
    s.xmin=std::min(s.xmin,p.x()); s.xmax=std::max(s.xmax,p.x());
    s.zmin=std::min(s.zmin,p.z()); s.zmax=std::max(s.zmax,p.z());
  }
  return s;
}
bool plausible(const Vec& up,double h) {
  return up.allFinite() && up.y()<=-.65 && h>=.25 && h<=2.2;
}
}
double FloorPlane::signed_height_m(const PointM& p) const noexcept {
  return up[0]*p[0]+up[1]*p[1]+up[2]*p[2]+camera_height_m;
}
std::optional<FloorPlane> estimate_floor(const std::vector<std::optional<PointM>>& points) {
  std::vector<Vec> valid;
  for(const auto& p:points) if(p) {
    const Vec v((*p)[0],(*p)[1],(*p)[2]);
    if(!v.allFinite() || v.z()<=0) throw std::invalid_argument("invalid floor input point");
    valid.push_back(v);
  }
  if(valid.size()<60) return std::nullopt;
  std::vector<Vec> samples;
  const auto stride=std::max<std::size_t>(1,(valid.size()+5999)/6000);
  for(std::size_t i=0;i<valid.size();i+=stride) samples.push_back(valid[i]);
  if(samples.size()<60) return std::nullopt;
  std::mt19937 rng(42);
  std::uniform_int_distribution<std::size_t> pick(0,samples.size()-1);
  Vec best=Vec::Zero();
  double height=0;
  std::size_t score=0;
  for(int iteration=0;iteration<384;++iteration) {
    const Vec a=samples[pick(rng)], b=samples[pick(rng)], c=samples[pick(rng)];
    Vec up=(b-a).cross(c-a);
    if(up.norm()<1e-6) continue;
    up.normalize();
    if(up.y()>0) up=-up;
    const double h=-up.dot(a);
    if(!plausible(up,h)) continue;
    const auto s=support(samples,up,h);
    if(s.sufficient(samples.size()) && s.inliers>score) {
      best=up; height=h; score=s.inliers;
    }
  }
  if(!score) return std::nullopt;
  // Refine from all full-resolution inliers with orthogonal least squares.
  Vec mean=Vec::Zero();
  std::size_t n=0;
  for(const auto& v:valid) if(std::abs(best.dot(v)+height)<=tolerance) {
    mean+=v; ++n;
  }
  if(n<3) return std::nullopt;
  mean/=static_cast<double>(n);
  Eigen::Matrix3d cov=Eigen::Matrix3d::Zero();
  for(const auto& v:valid) if(std::abs(best.dot(v)+height)<=tolerance) {
    const Vec delta=v-mean;
    cov+=delta*delta.transpose();
  }
  Eigen::SelfAdjointEigenSolver<Eigen::Matrix3d> eig(cov);
  if(eig.info()!=Eigen::Success || eig.eigenvalues()[1]<=1e-8) return std::nullopt;
  Vec up=eig.eigenvectors().col(0);
  if(up.y()>0) up=-up;
  const double h=-up.dot(mean);
  if(!plausible(up,h)) return std::nullopt;
  const auto final=support(valid,up,h);
  if(!final.sufficient(valid.size())) return std::nullopt;
  return FloorPlane{{up.x(),up.y(),up.z()},h,final.inliers};
}
} // namespace kinect2::body
