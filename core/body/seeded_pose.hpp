#pragma once

#include "core/body/endpoint_association.hpp"
#include "core/body/geodesic_landmarks.hpp"
#include "core/body/pose_fit.hpp"

namespace kinect2::body {

struct SeededPoseOptions {
  double max_edge_m;
  std::array<double, joint_count> observation_sigma_m;
  int max_iterations = 50;
};

struct SeededPoseResult {
  EndpointAssignment association; // before anatomical selection
  AnatomicalPose selected;
  PoseFit fitted;
};

// Experimental, single-region CPU pipeline. The caller supplies calibrated
// organized points, a valid torso seed, predicted endpoint identities,
// bone priors and hypotheses for NON-endpoint joints. Empty non-endpoint
// hypothesis lists mean missing; endpoint lists must be empty.
// Surface extrema are provisional joint proxies, NOT measured joint centers.
// Associated extrema can still be rejected by the discrete pose solver.
// No person detection, cold-start pose estimation or temporal prediction.
SeededPoseResult refine_seeded_pose(
    const std::vector<std::optional<PointM>>& points,
    std::size_t width, std::size_t height, std::size_t torso_seed,
    const std::array<EndpointPrior, endpoint_count>& endpoint_priors,
    const AnatomicalHypotheses& interior_hypotheses,
    const BonePriors& bone_priors, const SeededPoseOptions& options);

} // namespace kinect2::body
