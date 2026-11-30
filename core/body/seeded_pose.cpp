#include "core/body/seeded_pose.hpp"

#include <cmath>
#include <stdexcept>

namespace kinect2::body {
namespace {
constexpr std::array<Joint, endpoint_count> endpoint_joints{
    Joint::head, Joint::hand_left, Joint::hand_right, Joint::foot_left, Joint::foot_right};
} // namespace

SeededPoseResult refine_seeded_pose(
    const std::vector<std::optional<PointM>>& points,
    std::size_t width, std::size_t height, std::size_t torso_seed,
    const std::array<EndpointPrior, endpoint_count>& endpoint_priors,
    const AnatomicalHypotheses& interior_hypotheses,
    const BonePriors& bone_priors, const SeededPoseOptions& options) {
  if (options.max_iterations <= 0)
    throw std::invalid_argument("invalid iteration budget");
  for (double sigma : options.observation_sigma_m)
    if (!std::isfinite(sigma) || sigma <= 0)
      throw std::invalid_argument("invalid joint observation sigma");
  for (auto joint : endpoint_joints)
    if (!interior_hypotheses[joint_index(joint)].empty())
      throw std::invalid_argument("endpoint hypotheses must come from association");
  auto hypotheses = interior_hypotheses;
  for (auto& list : hypotheses) {
    if (list.empty()) list.push_back({std::nullopt, 0});
    for (const auto& h : list)
      if (h.position_m && (!std::isfinite((*h.position_m)[2]) || (*h.position_m)[2] <= 0))
        throw std::invalid_argument("invalid candidate depth");
  }
  const auto surface = geodesic_landmarks(points, width, height, torso_seed,
                                         options.max_edge_m);
  std::vector<EndpointObservation> extrema;
  extrema.reserve(surface.extrema.size());
  for (const auto& landmark : surface.extrema)
    extrema.push_back({landmark.pixel, *points[landmark.pixel]});
  auto association = associate_endpoints(endpoint_priors, extrema);
  for (std::size_t e = 0; e < endpoint_count; ++e) {
    auto& list = hypotheses[joint_index(endpoint_joints[e])];
    const auto& prior = endpoint_priors[e];
    list.clear();
    if (association.pixels[e]) {
      const auto& x = *points[*association.pixels[e]];
      const auto& y = *prior.predicted_m;
      const double r = std::hypot(x[0]-y[0], x[1]-y[1], x[2]-y[2]) / prior.sigma_m;
      list.push_back({x, r*r});
    }
    list.push_back({std::nullopt, prior.missing_cost});
  }
  auto selected = choose_anatomical_pose(hypotheses, bone_priors);
  JointObservations observations{};
  for (std::size_t j = 0; j < joint_count; ++j)
    if (selected.positions_m[j])
      observations[j] = JointObservation{*selected.positions_m[j],
                                         options.observation_sigma_m[j]};
  auto fitted = fit_pose(observations, bone_priors, options.max_iterations);
  return {association, selected, fitted};
}

} // namespace kinect2::body
