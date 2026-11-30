#pragma once

#include <array>
#include <cstddef>
#include <optional>
#include <vector>

namespace kinect2::body {

// Anatomical identity, never left/right in image coordinates.
enum class Endpoint : std::size_t { head, hand_left, hand_right, foot_left, foot_right, count };
inline constexpr std::size_t endpoint_count = static_cast<std::size_t>(Endpoint::count);
using EndpointPoint = std::array<double, 3>;
struct EndpointPrior {
  std::optional<EndpointPoint> predicted_m;
  double sigma_m;
  double gate_m;
  double missing_cost;
};
struct EndpointObservation {
  std::size_t pixel;
  EndpointPoint position_m;
};
struct EndpointAssignment {
  std::array<std::optional<std::size_t>, endpoint_count> pixels{};
  double cost = 0;
};

// Exact one-to-one assignment for five endpoints and any number of observed
// extrema. Costs are dimensionless squared normalized position residuals.
// A missing prediction cannot label an observation. Missing observations
// remain absent; this function never extrapolates or initializes a pose.
EndpointAssignment associate_endpoints(
    const std::array<EndpointPrior, endpoint_count>& priors,
    const std::vector<EndpointObservation>& observations);

} // namespace kinect2::body
