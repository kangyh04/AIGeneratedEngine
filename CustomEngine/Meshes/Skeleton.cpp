#include "Skeleton.h"

#include <algorithm>
#include <cassert>

namespace Meshes
{
	std::optional<uint32_t> FindJoint(const Skeleton& skeleton, std::string_view name)
	{
		const auto found = std::ranges::find(skeleton.joints, name, &Joint::name);
		if (found == skeleton.joints.end())
		{
			return std::nullopt;
		}
		return static_cast<uint32_t>(found - skeleton.joints.begin());
	}

	Math::Matrix4x4 PoseMatrix(const JointPose& pose)
	{
		return Math::Scaling(pose.scale) * Math::ToMatrix(pose.rotation) * Math::Translation(pose.translation);
	}

	void ComputeJointMatrices(const Skeleton& skeleton, std::span<const JointPose> poses, std::span<Math::Matrix4x4> matrices)
	{
		assert(poses.size() == skeleton.joints.size() && matrices.size() >= skeleton.joints.size() && "a pose and a matrix for each joint");

		// The global transforms fill the matrices first; a parent comes before its children, so its global transform is there when
		// they need it.
		for (size_t i = 0; i < skeleton.joints.size(); i++)
		{
			const uint32_t parent = skeleton.joints[i].parent;
			matrices[i] = PoseMatrix(poses[i]) * (parent == c_noParent ? skeleton.rootParent : matrices[parent]);
		}
		for (size_t i = 0; i < skeleton.joints.size(); i++)
		{
			matrices[i] = skeleton.joints[i].inverseBind * matrices[i];
		}
	}
}
