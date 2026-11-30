#pragma once
#include "core/body/geodesic_landmarks.hpp"

namespace kinect2::body {
struct FloorPlane {
  PointM up; // unit normal towards the camera, approximately -Y
  double camera_height_m;
  std::size_t inliers;
  double signed_height_m(const PointM& p) const noexcept;
};

// CPU diagnostic for an approximately upright camera above a visible floor.
// RANSAC fits a broad plane below the camera and rejects candidates with
// substantial geometry below them. A table or ramp can still fool it.
// No floor is fabricated when the geometric evidence is insufficient.
std::optional<FloorPlane> estimate_floor(
    const std::vector<std::optional<PointM>>& points);
} // namespace kinect2::body
