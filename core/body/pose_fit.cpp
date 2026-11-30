#include "core/body/pose_fit.hpp"

#include <ceres/ceres.h>
#include <cmath>
#include <stdexcept>

namespace kinect2::body {
namespace {

struct ObservationResidual {
  JointObservation observation;
  template<class T>
  bool operator()(const T* p, T* residual) const {
    for (std::size_t i = 0; i < 3; ++i)
      residual[i] = (p[i] - T(observation.position_m[i])) / T(observation.sigma_m);
    return true;
  }
};

struct BoneResidual {
  BonePrior prior;
  template<class T>
  bool operator()(const T* parent, const T* child, T* residual) const {
    // Smooth squared-distance residual, normalized to agree to first order
    // with (distance - length)/sigma near the target bone length.
    T squared = T(0);
    for (std::size_t i = 0; i < 3; ++i) {
      const T d = child[i] - parent[i];
      squared += d*d;
    }
    const T length = T(prior.length_m);
    residual[0] = ((squared-length*length)/(T(2)*length))/T(prior.sigma_m);
    return true;
  }
};

bool positive(double x) { return std::isfinite(x) && x > 0; }
bool valid_position(const std::array<double, 3>& p) {
  return std::isfinite(p[0]) && std::isfinite(p[1]) && positive(p[2]);
}

} // namespace

PoseFit fit_pose(const JointObservations& observations, const BonePriors& priors,
                 int max_iterations) {
  if (max_iterations <= 0) throw std::invalid_argument("invalid iteration budget");
  PoseFit result{};
  std::array<std::array<double, 3>, joint_count> positions{};
  for (std::size_t j = 0; j < joint_count; ++j) {
    if (j && (!positive(priors[j].length_m) || !positive(priors[j].sigma_m)))
      throw std::invalid_argument("invalid bone prior");
    if (!observations[j]) continue;
    const auto& obs = *observations[j];
    if (!valid_position(obs.position_m) || !positive(obs.sigma_m))
      throw std::invalid_argument("invalid joint observation");
    positions[j] = obs.position_m;
    ++result.active_joints;
  }
  if (!result.active_joints) return result;

  ceres::Problem problem;
  for (std::size_t j = 0; j < joint_count; ++j) {
    if (!observations[j]) continue;
    problem.AddResidualBlock(
        new ceres::AutoDiffCostFunction<ObservationResidual, 3, 3>(
            new ObservationResidual{*observations[j]}),
        new ceres::HuberLoss(1.0), positions[j].data());
    // Positive camera depth; minimum is numerical, not a sensor range.
    problem.SetParameterLowerBound(positions[j].data(), 2, 0.0);
    if (!j) continue;
    const auto parent = joint_index(joint_parent(static_cast<Joint>(j)));
    if (!observations[parent]) continue;
    problem.AddResidualBlock(
        new ceres::AutoDiffCostFunction<BoneResidual, 1, 3, 3>(
            new BoneResidual{priors[j]}),
        new ceres::HuberLoss(1.0), positions[parent].data(), positions[j].data());
  }
  ceres::Solver::Options options;
  options.linear_solver_type = ceres::DENSE_QR;
  options.dense_linear_algebra_library_type = ceres::EIGEN;
  options.num_threads = 1;
  options.max_num_iterations = max_iterations;
  ceres::Solver::Summary summary;
  ceres::Solve(options, &problem, &summary);
  if (!summary.IsSolutionUsable() || !std::isfinite(summary.initial_cost) ||
      !std::isfinite(summary.final_cost))
    throw std::runtime_error("pose fit failed: " + summary.BriefReport());
  result.initial_cost = summary.initial_cost;
  result.final_cost = summary.final_cost;
  result.converged = summary.termination_type == ceres::CONVERGENCE;
  for (std::size_t j = 0; j < joint_count; ++j) {
    if (!observations[j]) continue;
    if (!valid_position(positions[j])) throw std::runtime_error("invalid fitted position");
    result.positions_m[j] = positions[j];
  }
  return result;
}

} // namespace kinect2::body
