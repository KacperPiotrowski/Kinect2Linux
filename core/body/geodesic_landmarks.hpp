#pragma once

#include <boost/graph/adjacency_list.hpp>
#include <boost/graph/dijkstra_shortest_paths.hpp>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <limits>
#include <optional>
#include <stdexcept>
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

// Pixel-aligned, calibrated points belonging to one candidate region.
// Missing/background points are nullopt. The caller supplies a torso seed
// and the maximum permitted 3D edge length in metres. Four-connected
// image neighbors are joined only across sufficiently short 3D edges.
inline GeodesicResult geodesic_landmarks(
    const std::vector<std::optional<PointM>>& points, std::size_t width,
    std::size_t height, std::size_t seed, double max_edge_m) {
  if (!width || !height || points.size() / width != height ||
      points.size() % width || seed >= points.size() || !points[seed] ||
      !std::isfinite(max_edge_m) || max_edge_m <= 0)
    throw std::invalid_argument("invalid geodesic input");
  for (const auto& p : points)
    if (p && (!std::isfinite((*p)[0]) || !std::isfinite((*p)[1]) ||
              !std::isfinite((*p)[2]) || (*p)[2] <= 0))
      throw std::invalid_argument("invalid 3D sample");

  using Graph = boost::adjacency_list<boost::vecS, boost::vecS,
      boost::undirectedS, boost::no_property,
      boost::property<boost::edge_weight_t, double>>;
  Graph graph(points.size());
  auto connect = [&](std::size_t i, std::size_t j) {
    if (!points[i] || !points[j]) return;
    const auto& a = *points[i];
    const auto& b = *points[j];
    const double d = std::hypot(a[0]-b[0], a[1]-b[1], a[2]-b[2]);
    if (d <= max_edge_m) boost::add_edge(i, j, d, graph);
  };
  for (std::size_t i = 0; i < points.size(); ++i) {
    if (i % width + 1 < width) connect(i, i + 1);
    if (i / width + 1 < height) connect(i, i + width);
  }
  GeodesicResult out;
  const double inf = std::numeric_limits<double>::infinity();
  out.distance_m.resize(points.size(), inf);
  boost::dijkstra_shortest_paths(graph, seed,
      boost::distance_map(boost::make_iterator_property_map(
          out.distance_m.begin(), boost::get(boost::vertex_index, graph)))
          .distance_inf(inf).distance_zero(0.0));
  for (std::size_t i = 0; i < points.size(); ++i) {
    const double d = out.distance_m[i];
    if (i == seed || !std::isfinite(d) || d <= 0) continue;
    bool peak = true;
    const auto [begin, end] = boost::adjacent_vertices(i, graph);
    for (auto it = begin; it != end; ++it) {
      const auto j = *it;
      if (out.distance_m[j] > d || (out.distance_m[j] == d && j < i)) {
        peak = false;
        break;
      }
    }
    if (peak) out.extrema.push_back({i, d});
  }
  std::sort(out.extrema.begin(), out.extrema.end(), [](auto a, auto b) {
    return a.distance_m != b.distance_m ? a.distance_m > b.distance_m : a.pixel < b.pixel;
  });
  return out;
}

} // namespace kinect2::body
