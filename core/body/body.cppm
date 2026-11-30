module;

#include "core/body/geodesic_landmarks.hpp"
#include "core/body/pose_hypotheses.hpp"
#include "core/body/endpoint_association.hpp"
#include "core/body/skeleton_model.hpp"
#include "core/body/torso_proposals.hpp"
#include "core/body/pose_fit.hpp"
#include "core/body/seeded_pose.hpp"
#include "core/body/pose_initialization.hpp"
#include "core/body/floor_plane.hpp"

export module kinect2.body;

// Re-export the same declarations, not a second ABI or implementation.
// Standard and third-party headers remain in the global module fragment.
export namespace kinect2::body {
using ::kinect2::body::PointM;
using ::kinect2::body::Landmark;
using ::kinect2::body::GeodesicResult;
using ::kinect2::body::GeodesicGraph;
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
using ::kinect2::body::Joint;
using ::kinect2::body::joint_count;
using ::kinect2::body::joint_index;
using ::kinect2::body::BonePrior;
using ::kinect2::body::BonePriors;
using ::kinect2::body::AnatomicalHypotheses;
using ::kinect2::body::AnatomicalPose;
using ::kinect2::body::joint_parent;
using ::kinect2::body::choose_anatomical_pose;
using ::kinect2::body::TorsoProposalOptions;
using ::kinect2::body::TorsoAxes;
using ::kinect2::body::TorsoProposal;
using ::kinect2::body::propose_torso;
using ::kinect2::body::level_torso_proposals;
using ::kinect2::body::TorsoAnchorProfile;
using ::kinect2::body::TorsoAnchorHypothesis;
using ::kinect2::body::torso_anchor_hypotheses;
using ::kinect2::body::refine_standing_pelvis;
using ::kinect2::body::JointObservation;
using ::kinect2::body::JointObservations;
using ::kinect2::body::PoseFit;
using ::kinect2::body::fit_pose;
using ::kinect2::body::SeededPoseOptions;
using ::kinect2::body::SeededPoseResult;
using ::kinect2::body::refine_seeded_pose;
using ::kinect2::body::StandingFrontPrior;
using ::kinect2::body::TerminalPatchPrior;
using ::kinect2::body::InitializationOptions;
using ::kinect2::body::InitialPoseCandidate;
using ::kinect2::body::initialize_pose;
using ::kinect2::body::initialize_from_anchors;
using ::kinect2::body::FloorPlane;
using ::kinect2::body::estimate_floor;
}
