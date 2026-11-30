#pragma once

#include <array>
#include <cstddef>
#include <optional>
#include <memory>
#include <vector>

namespace kinect2::body {

using PointM = std::array<double, 3>;
struct Landmark {
  std::size_t pixel;
  double distance_m;
};
struct GeodesicResult {
  std::vector<double> distance_m; // infinity = unreachable / invalid
  std::vector<Landmark> extrema; // unlabeled, not anatomical joints
};

// Immutable metric graph reused across multiple exact shortest-path queries.
// Does not retain a reference to the input point buffer.
class GeodesicGraph {
public:
  GeodesicGraph(const std::vector<std::optional<PointM>>& points,
                std::size_t width, std::size_t height, double max_edge_m);
  GeodesicResult query(std::size_t seed, bool find_extrema = true) const;
private:
  struct Impl;
  std::shared_ptr<const Impl> impl_;
};

// Pixel-aligned, calibrated points belonging to one candidate region.
// Missing/background points are nullopt. The caller supplies a torso seed
// and the maximum permitted 3D edge length in metres. Four-connected
// image neighbors are joined only across sufficiently short 3D edges.
GeodesicResult geodesic_landmarks(
    const std::vector<std::optional<PointM>>& points, std::size_t width,
    std::size_t height, std::size_t seed, double max_edge_m);

} // namespace kinect2::body
