module;

#include "core/body/geodesic_landmarks.hpp"
#include "core/body/pose_hypotheses.hpp"
#include "core/body/endpoint_association.hpp"

export module kinect2.body;

// Re-export the same declarations, not a second ABI or implementation.
// Standard and third-party headers remain in the global module fragment.
export namespace kinect2::body {
using ::kinect2::body::PointM;
using ::kinect2::body::Landmark;
using ::kinect2::body::GeodesicResult;
using ::kinect2::body::geodesic_landmarks;
using ::kinect2::body::JointHypothesis;
using ::kinect2::body::JointChoices;
using ::kinect2::body::PoseChoice;
using ::kinect2::body::choose_pose;
using ::kinect2::body::Endpoint;
using ::kinect2::body::endpoint_count;
using ::kinect2::body::EndpointPoint;
using ::kinect2::body::EndpointPrior;
using ::kinect2::body::EndpointObservation;
using ::kinect2::body::EndpointAssignment;
using ::kinect2::body::associate_endpoints;
}
