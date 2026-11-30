#pragma once

#include "core/body/geodesic_landmarks.hpp"
#include "core/body/skeleton_model.hpp"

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


// Controlled upright diagnostic: replace the unsigned local long axis
// by the supplied world up and project the patch normal onto its horizontal
// plane. Preserve the patch center and reject a degenerate horizontal normal.
// This is NOT a general pose assumption (leaning, sitting, lying).
std::vector<TorsoProposal> level_torso_proposals(
    const std::vector<TorsoProposal>& proposals,const PointM& world_up);

struct TorsoAnchorProfile {
  // Explicit initial anatomical model, all distances in metres.
  // Patch centre is assumed to project to spine_mid along the surface normal.
  double surface_to_spine_m;
  double spine_mid_to_base_m;
  double spine_mid_to_shoulder_m;
  double shoulder_to_neck_m;
  double shoulder_half_width_m;
  double hip_half_width_m;
};
struct TorsoAnchorHypothesis {
  std::size_t seed_pixel;
  PointM headward;
  PointM anterior;
  PointM rightward;
  // Model-derived anchors, NOT direct observations of joints.
  std::array<std::optional<PointM>, joint_count> anchors_m{};
  std::optional<double> leg_split_height_m{};
};

// Retain four signed frames for each unambiguous geometric patch. The
// inward normal is oriented away from the camera origin, independently of
// the anatomical anterior sign. No ranking or selection of anatomy here.
// Patches without axes or with grazing/behind-camera geometry are skipped.
std::vector<TorsoAnchorHypothesis> torso_anchor_hypotheses(
    const std::vector<TorsoProposal>& proposals, const TorsoAnchorProfile& profile);

// Upright, separated legs only. Detect the visible split/merge transition
// in gravity-aligned horizontal sections. Hip centers are inferred from
// the upper leg bands and an explicit offset above the split, not measured.
// Returns no evidence if the transition is missing or ambiguous.
std::optional<TorsoAnchorHypothesis> refine_standing_pelvis(
    const std::vector<std::optional<PointM>>& points,
    const TorsoAnchorHypothesis& anchor, const PointM& world_up,
    double camera_height_m, double stature_m,
    std::optional<double> split_to_hip_m = std::nullopt);

} // namespace kinect2::body
