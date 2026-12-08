#pragma once

#include "..\Math\Quaternion.h"

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace Meshes
{
	// A skeleton has at most this many joints, as many as the 8-bit joint indices of a vertex reach (PackJoints in MeshFile.h).
	constexpr uint32_t c_maxJoints = 256;
	constexpr uint32_t c_maxJointNameBytes = 256;
	constexpr uint32_t c_noParent = UINT32_MAX;

	// How far the squared length of a joint rotation can be from 1, as for the quaternion keys of clips.
	constexpr float c_unitRotationTolerance = 5e-4f;

	// The local transform of a joint relative to its parent, as for Scene::Transform: scale, then rotation, then translation.
	struct JointPose
	{
		Math::Vector3 translation;
		Math::Quaternion rotation;	// Of the length 1.
		Math::Vector3 scale;
	};

	struct Joint
	{
		std::string name;		// Not empty, and no other joint of the skeleton has it, so that clips find the joint by its name.
		uint32_t parent;		// The index of a joint before it, or c_noParent.
		JointPose bind;			// The pose in which the skinned mesh has the shape of its vertices.
		// Takes a vertex of the mesh into the space of the joint in the bind pose. Its fourth column is 0, 0, 0, 1.
		Math::Matrix4x4 inverseBind;
	};

	// The joints of a skinned mesh, parents before their children.
	struct Skeleton
	{
		std::vector<Joint> joints;
		// The transform of the space in which the joints without a parent are placed, in the space of the mesh: the transform of
		// the ancestors of the skeleton in its source file. Its fourth column is 0, 0, 0, 1.
		Math::Matrix4x4 rootParent = { { { 1.0f, 0.0f, 0.0f, 0.0f }, { 0.0f, 1.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 1.0f, 0.0f }, { 0.0f, 0.0f, 0.0f, 1.0f } } };
	};

	// The index of the joint with the name, or nothing if there is none.
	std::optional<uint32_t> FindJoint(const Skeleton& skeleton, std::string_view name);

	// The matrix of a joint pose, for row vectors like the matrices of Math.
	Math::Matrix4x4 PoseMatrix(const JointPose& pose);

	// The joint matrix of each joint in the poses, one per joint: its inverse bind matrix, then its global transform, which is its
	// pose and then the global transform of its parent, or rootParent for a joint without one. A vertex times the weighted sum of
	// the joint matrices of its joints is its position in the space of the mesh, as glTF 2.0 skins do (section 3.7.3).
	void ComputeJointMatrices(const Skeleton& skeleton, std::span<const JointPose> poses, std::span<Math::Matrix4x4> matrices);
}
