#pragma once

#include <array>
#include <cmath>
#include <cstddef>
#include <limits>
#include <optional>
#include <stdexcept>
#include <unordered_set>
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
inline EndpointAssignment associate_endpoints(
    const std::array<EndpointPrior, endpoint_count>& priors,
    const std::vector<EndpointObservation>& observations) {
  auto valid_point = [](const EndpointPoint& p) {
    return std::isfinite(p[0]) && std::isfinite(p[1]) &&
           std::isfinite(p[2]) && p[2] > 0;
  };
  for (const auto& p : priors) {
    if (!std::isfinite(p.sigma_m) || p.sigma_m <= 0 ||
        !std::isfinite(p.gate_m) || p.gate_m <= 0 ||
        !std::isfinite(p.missing_cost) || p.missing_cost < 0 ||
        (p.predicted_m && !valid_point(*p.predicted_m)))
      throw std::invalid_argument("invalid endpoint prior");
  }
  std::unordered_set<std::size_t> seen;
  for (const auto& o : observations)
    if (!valid_point(o.position_m) || !seen.insert(o.pixel).second)
      throw std::invalid_argument("invalid or duplicate endpoint observation");

  // Each DP state records which anatomical endpoints have been assigned.
  // Processing an observation once ensures it cannot serve two endpoints.
  constexpr std::size_t states = std::size_t{1} << endpoint_count;
  const double inf = std::numeric_limits<double>::infinity();
  std::array<EndpointAssignment, states> dp{};
  for (auto& s : dp) s.cost = inf;
  dp[0].cost = 0;
  for (const auto& o : observations) {
    auto next = dp;
    for (std::size_t e = 0; e < endpoint_count; ++e) {
      const auto& p = priors[e];
      if (!p.predicted_m) continue;
      const auto& q = *p.predicted_m;
      const double d = std::hypot(q[0]-o.position_m[0], q[1]-o.position_m[1], q[2]-o.position_m[2]);
      if (d > p.gate_m) continue;
      const double r = d / p.sigma_m;
      const double cost = r * r;
      const std::size_t bit = std::size_t{1} << e;
      for (std::size_t mask = 0; mask < states; ++mask) {
        if ((mask & bit) || !std::isfinite(dp[mask].cost)) continue;
        const double total = dp[mask].cost + cost;
        if (total < next[mask | bit].cost) {
          next[mask | bit] = dp[mask];
          next[mask | bit].cost = total;
          next[mask | bit].pixels[e] = o.pixel;
        }
      }
    }
    dp = next;
  }
  EndpointAssignment best;
  best.cost = inf;
  for (std::size_t mask = 0; mask < states; ++mask) {
    double total = dp[mask].cost;
    for (std::size_t e = 0; e < endpoint_count; ++e)
      if (!(mask & (std::size_t{1} << e))) total += priors[e].missing_cost;
    if (total < best.cost) { best = dp[mask]; best.cost = total; }
  }
  if (!std::isfinite(best.cost)) throw std::overflow_error("endpoint cost overflow");
  return best;
}

} // namespace kinect2::body
