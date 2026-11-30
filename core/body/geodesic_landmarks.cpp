#include "core/body/geodesic_landmarks.hpp"

#include <boost/graph/adjacency_list.hpp>
#include <boost/graph/dijkstra_shortest_paths.hpp>
#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace kinect2::body {

namespace {
using Graph = boost::adjacency_list<boost::vecS, boost::vecS,
    boost::undirectedS, boost::no_property,
    boost::property<boost::edge_weight_t, double>>;
}
struct GeodesicGraph::Impl {
  Graph graph;
  std::vector<bool> valid;
  explicit Impl(std::size_t n) : graph(n), valid(n,false) {}
};
GeodesicGraph::GeodesicGraph(
    const std::vector<std::optional<PointM>>& points, std::size_t width,
    std::size_t height, double max_edge_m) {
  if (!width || !height || points.size()/width != height ||
      points.size()%width || !std::isfinite(max_edge_m) || max_edge_m<=0)
    throw std::invalid_argument("invalid geodesic input");
  auto impl=std::make_shared<Impl>(points.size());
  for(std::size_t i=0;i<points.size();++i) {
    const auto& p=points[i];
    if(p && (!std::isfinite((*p)[0]) || !std::isfinite((*p)[1]) ||
             !std::isfinite((*p)[2]) || (*p)[2]<=0))
      throw std::invalid_argument("invalid 3D sample");
    impl->valid[i]=p.has_value();
  }
  auto connect=[&](std::size_t i,std::size_t j) {
    if(!points[i] || !points[j]) return;
    const auto& a=*points[i];
    const auto& b=*points[j];
    const double d=std::hypot(a[0]-b[0],a[1]-b[1],a[2]-b[2]);
    if(d<=max_edge_m) boost::add_edge(i,j,d,impl->graph);
  };
  for(std::size_t i=0;i<points.size();++i) {
    if(i%width+1<width) connect(i,i+1);
    if(i/width+1<height) connect(i,i+width);
  }
  impl_=std::move(impl);
}
GeodesicResult GeodesicGraph::query(std::size_t seed,bool find_extrema) const {
  if(!impl_ || seed>=impl_->valid.size() || !impl_->valid[seed])
    throw std::invalid_argument("invalid geodesic seed");
  const auto& graph=impl_->graph;
  const auto count=impl_->valid.size();
  GeodesicResult out;
  const double inf = std::numeric_limits<double>::infinity();
  out.distance_m.resize(count, inf);
  boost::dijkstra_shortest_paths(graph, seed,
      boost::distance_map(boost::make_iterator_property_map(
          out.distance_m.begin(), boost::get(boost::vertex_index, graph)))
          .distance_inf(inf).distance_zero(0.0));
  if(!find_extrema) return out;
  for (std::size_t i = 0; i < count; ++i) {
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

GeodesicResult geodesic_landmarks(
    const std::vector<std::optional<PointM>>& points, std::size_t width,
    std::size_t height, std::size_t seed, double max_edge_m) {
  return GeodesicGraph(points,width,height,max_edge_m).query(seed);
}

} // namespace kinect2::body
