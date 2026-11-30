#pragma once

#include "core/body/geodesic_landmarks.hpp"

namespace kinect2::body {

struct TorsoProposalOptions {
  double max_edge_m;
  double min_interior_m;
  double separation_m;
  double patch_radius_m;
  double axis_ratio; // > 1, minimum adjacent covariance eigenvalue ratio
  std::size_t max_proposals;
};
struct TorsoAxes {
  PointM long_axis; // unsigned unit direction; not necessarily headward
  PointM surface_normal; // unsigned unit direction; not necessarily anterior
};
struct TorsoProposal {
  std::size_t seed_pixel;
  double interior_m;
  PointM surface_center_m;
  std::optional<TorsoAxes> axes;
};

// Input is a calibrated, organized candidate-person region, not raw depth.
// Rank interior points by metric distance to the region boundary, then
// characterize their connected local surface patches. These are geometric
// proposals, not validated torso locations or anatomical orientations.
std::vector<TorsoProposal> propose_torso(
    const std::vector<std::optional<PointM>>& points,
    std::size_t width, std::size_t height, const TorsoProposalOptions& options);

} // namespace kinect2::body
