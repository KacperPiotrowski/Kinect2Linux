#pragma once

#include "core/body/torso_proposals.hpp"
#include "core/body/endpoint_association.hpp"

namespace kinect2::body {

// Opt-in diagnostic for a known standing, camera-facing subject with
// arms lowered and uncrossed. Never the default for general body tracking.
struct StandingFrontPrior {
  PointM up;
  double camera_height_m;
  double stature_m;
};
// Connected terminal surface patch and estimated depth behind it.
// Zero radius disables the model for that endpoint. The inward depth is
// an explicit anatomical prior, not measured thickness.
struct TerminalPatchPrior {
  double radius_m = 0;
  double inward_m = 0;
};
struct InitializationOptions {
  double max_edge_m;
  double support_sigma_m;
  double support_gate_m;
  double missing_endpoint_cost;
  std::size_t bend_samples;
  std::optional<StandingFrontPrior> standing_front = std::nullopt;
  // Interior samples per bone; 0 permits joint-only diagnostic comparison.
  // Proximity to the visible surface is evidence, not proof of occupancy.
  std::size_t segment_samples = 5;
  // Optional surface-path corridor slack in metres; zero uses global support.
  // Surface contacts and occlusions can make even this corridor ambiguous.
  double limb_corridor_slack_m = 0;
  std::array<TerminalPatchPrior,endpoint_count> terminal_patches{};
  // 0 retains fixed lengths. Otherwise sample upper/lower long bones
  // within +/- this many prior sigmas. Hand/foot lengths remain fixed.
  double length_search_sigma = 0;
  double length_prior_weight = 1;
  // Controlled upright comparison only; requires standing_front.
  bool level_standing_torso = false;
  bool section_standing_pelvis = false;
};
struct InitialPoseCandidate {
  std::size_t seed_pixel;
  PointM headward;
  PointM anterior;
  std::array<std::optional<PointM>, joint_count> positions_m{};
  std::array<std::optional<std::size_t>, endpoint_count> endpoint_pixels{};
  double cost = 0;
  // Inferred from candidate geometry, not independently measured lengths.
  std::array<std::optional<double>,joint_count> bone_lengths_m{};
  std::optional<double> leg_split_height_m{};
};

// Experimental cold-start from a calibrated candidate-person mask.
// Returns alternatives, not an accepted tracking state. Limb branches
// approximate the distal two segments as collinear; surface extrema are
// endpoint proxies and bend positions are inferred from bone geometry.
// No claim of anatomical certainty, joint visibility or person detection.
std::vector<InitialPoseCandidate> initialize_pose(
    const std::vector<std::optional<PointM>>& points,
    std::size_t width, std::size_t height,
    const TorsoProposalOptions& torso_options, const TorsoAnchorProfile& profile,
    const BonePriors& bones, const InitializationOptions& options);

// Also accepts precomputed torso alternatives for controlled testing.
std::vector<InitialPoseCandidate> initialize_from_anchors(
    const std::vector<std::optional<PointM>>& points,
    std::size_t width, std::size_t height,
    const std::vector<TorsoAnchorHypothesis>& anchors,
    const BonePriors& bones, const InitializationOptions& options);

} // namespace kinect2::body
