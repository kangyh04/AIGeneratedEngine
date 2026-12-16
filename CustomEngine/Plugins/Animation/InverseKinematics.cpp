#include "InverseKinematics.h"

#include "Animator.h"

#include "..\..\Math\Quaternion.h"
#include "..\..\Meshes\Skeleton.h"
#include "..\..\Scene\Level.h"
#include "..\..\Scene\SkinnedMeshRenderer.h"
#include "..\..\Scene\World.h"
#include "..\..\Scene\WorldSnapshot.h"

#include <algorithm>
#include <cassert>
#include <cfloat>
#include <cmath>
#include <format>
#include <numbers>
#include <optional>
#include <span>
#include <stdexcept>
#include <string_view>
#include <vector>

namespace Animation
{
	namespace
	{
		constexpr Math::Vector3 c_origin = { 0.0f, 0.0f, 0.0f };
		constexpr Math::Vector3 c_xAxis = { 1.0f, 0.0f, 0.0f };
		constexpr Math::Vector3 c_yAxis = { 0.0f, 1.0f, 0.0f };
		constexpr Math::Vector3 c_zAxis = { 0.0f, 0.0f, 1.0f };
		constexpr Math::Vector3 c_down = { 0.0f, -1.0f, 0.0f };
		constexpr Math::Quaternion c_noTurn = { 0.0f, 0.0f, 0.0f, 1.0f };
		constexpr float c_halfTurn = std::numbers::pi_v<float>;

		// A length below this part of the length of the limb or the chain counts as 0: a bone, or a vector for a direction.
		constexpr float c_degenerateFraction = 1e-4f;

		// Meters. A target nearer to the joint gives LookAtIK no direction.
		constexpr float c_minLookDistance = 1e-5f;

		// The legs of FootPlacement longer than three joints move like a ChainIK with these. A bent leg that lifts its foot far, like
		// the back leg of the fox by 8 cm, takes 20 to 30 passes to come within the tolerance, at which the passes stop.
		constexpr int32_t c_legIterations = 50;
		constexpr float c_legTolerance = 0.0001f;	// Meters.

		constexpr std::string_view c_twoBoneKind = "TwoBoneIK";
		constexpr std::string_view c_chainKind = "ChainIK";
		constexpr std::string_view c_lookAtKind = "LookAtIK";
		constexpr std::string_view c_footKind = "FootPlacement";

		void CheckWeight(const Scene::Component& component, std::string_view kind, std::string_view property, float value)
		{
			if (!(value >= 0.0f && value <= 1.0f))
			{
				throw std::invalid_argument(std::format("The {} of the game object \"{}\" has the {} {}, which is not from 0 to 1.", kind,
					component.GetGameObject().name, property, value));
			}
		}

		void CheckLength(const Scene::Component& component, std::string_view kind, std::string_view property, float value)
		{
			if (!(value >= 0.0f && value <= FLT_MAX))
			{
				throw std::invalid_argument(std::format("The {} of the game object \"{}\" has the {} {}, which is not finite and 0 or more.", kind,
					component.GetGameObject().name, property, value));
			}
		}

		void CheckAngle(const Scene::Component& component, std::string_view kind, std::string_view property, float value)
		{
			if (!(value >= 0.0f && value <= c_halfTurn))
			{
				throw std::invalid_argument(std::format("The {} of the game object \"{}\" has the {} {}, which is not from 0 to pi.", kind,
					component.GetGameObject().name, property, value));
			}
		}

		[[noreturn]] void ThrowNoHost(const Scene::Component& component, std::string_view kind)
		{
			throw std::logic_error(std::format("The {} of the game object \"{}\" needs an Animator and a SkinnedMeshRenderer on its game object.",
				kind, component.GetGameObject().name));
		}

		void CheckHost(const Scene::Component& component, std::string_view kind)
		{
			const Scene::GameObject& gameObject = component.GetGameObject();
			if (gameObject.GetComponent<Animator>() == nullptr || gameObject.GetComponent<Scene::SkinnedMeshRenderer>() == nullptr)
			{
				ThrowNoHost(component, kind);
			}
		}

		Math::Vector3 WorldPosition(const Scene::GameObject& gameObject)
		{
			return Math::TransformPoint(c_origin, gameObject.transform.GetWorldMatrix());
		}

		// Whether the vector is long enough to have a direction, next to the length of the limb or the chain.
		bool HasDirection(const Math::Vector3& vector, float scale)
		{
			return Math::Length(vector) > c_degenerateFraction * scale;
		}

		Math::Vector3 Direction(const Math::Vector3& vector, const Math::Vector3& fallback, float scale)
		{
			return HasDirection(vector, scale) ? Math::Normalize(vector) : fallback;
		}

		// The part of the vector perpendicular to the unit axis.
		Math::Vector3 Reject(const Math::Vector3& vector, const Math::Vector3& axis)
		{
			return vector - axis * Math::Dot(vector, axis);
		}

		// A unit vector perpendicular to the one given, which is not 0: in the plane of it and the coordinate axis least along it.
		Math::Vector3 Perpendicular(const Math::Vector3& vector)
		{
			const Math::Vector3 absolute = { std::abs(vector.x), std::abs(vector.y), std::abs(vector.z) };
			const Math::Vector3 least = absolute.x <= absolute.y && absolute.x <= absolute.z ? c_xAxis : absolute.y <= absolute.z ? c_yAxis : c_zAxis;
			return Math::Normalize(Math::Cross(vector, least));
		}

		// The angle from a to b around the unit axis, both perpendicular to it.
		float AngleAround(const Math::Vector3& a, const Math::Vector3& b, const Math::Vector3& axis)
		{
			return std::atan2(Math::Dot(Math::Cross(a, b), axis), Math::Dot(a, b));
		}

		struct SavedPose
		{
			uint32_t joint;
			Meshes::JointPose pose;
		};

		// The pose of the skinned mesh of a constraint, in the space of the joints without a parent (the skeleton space). Global
		// positions come from the matrices of the joints; global rotations from the products of their quaternions.
		// shortcut: the rotations, directions and the one length scale of ToSkeletonLength hold only for scales that are the same
		// along all axes, which is not checked; keep the global matrices and take rotations from them if characters need other scales.
		class SkeletonPose
		{
		public:
			// Throws std::logic_error if the game object of the constraint has no SkinnedMeshRenderer.
			SkeletonPose(const Scene::Component& constraint, std::string_view kind) : m_constraint(constraint), m_kind(kind)
			{
				Scene::GameObject& gameObject = constraint.GetGameObject();
				m_renderer = gameObject.GetComponent<Scene::SkinnedMeshRenderer>();
				if (m_renderer == nullptr)
				{
					ThrowNoHost(constraint, kind);
				}
				assert((m_renderer->skeleton == nullptr || m_renderer->poses.size() == m_renderer->skeleton->joints.size()) &&
					"the animation module sets a pose for each joint before the constraints");
				m_world = gameObject.transform.GetWorldMatrix();
				m_toWorld = m_renderer->skeleton != nullptr ? m_renderer->skeleton->rootParent * m_world : m_world;
				m_fromWorld = Math::Inverse(m_toWorld);
			}

			// Throws std::invalid_argument for a name that the skeleton lacks.
			uint32_t Find(std::string_view property, const std::string& name) const
			{
				const std::optional<uint32_t> joint = m_renderer->skeleton != nullptr ? Meshes::FindJoint(*m_renderer->skeleton, name) : std::nullopt;
				if (!joint)
				{
					throw std::invalid_argument(std::format("The {} of the game object \"{}\" has the {} \"{}\", which the skeleton of the mesh "
						"\"{}\" lacks.", m_kind, m_constraint.GetGameObject().name, property, name, m_renderer->mesh));
				}
				return *joint;
			}

			// Puts into `path` the joints from `root` down to `tip`. Throws std::invalid_argument unless tip is below root, by at
			// least minBones bones.
			void FindPath(std::string_view rootProperty, uint32_t root, std::string_view tipProperty, uint32_t tip, size_t minBones,
				std::vector<uint32_t>& path) const
			{
				path.clear();
				for (uint32_t joint = tip; joint != Meshes::c_noParent && joint != root; joint = GetParent(joint))
				{
					path.push_back(joint);
				}
				if (tip == root || GetParent(path.back()) != root || path.size() < minBones)
				{
					const std::vector<Meshes::Joint>& joints = m_renderer->skeleton->joints;
					throw std::invalid_argument(std::format("The {} of the game object \"{}\" has the {} \"{}\", which is not {} or more bones below "
						"its {} \"{}\".", m_kind, m_constraint.GetGameObject().name, tipProperty, joints[tip].name, minBones, rootProperty,
						joints[root].name));
				}
				path.push_back(root);
				std::ranges::reverse(path);
			}

			bool IsAtOrAbove(uint32_t joint, uint32_t below) const
			{
				for (uint32_t current = below; current != Meshes::c_noParent; current = GetParent(current))
				{
					if (current == joint)
					{
						return true;
					}
				}
				return false;
			}

			uint32_t GetParent(uint32_t joint) const
			{
				return m_renderer->skeleton->joints[joint].parent;
			}

			Math::Matrix4x4 Global(uint32_t joint) const
			{
				const uint32_t parent = GetParent(joint);
				const Math::Matrix4x4 local = Meshes::PoseMatrix(m_renderer->poses[joint]);
				return parent == Meshes::c_noParent ? local : local * Global(parent);
			}

			Math::Vector3 Position(uint32_t joint) const
			{
				return Math::TransformPoint(c_origin, Global(joint));
			}

			Math::Quaternion Rotation(uint32_t joint) const
			{
				const uint32_t parent = GetParent(joint);
				const Math::Quaternion& local = m_renderer->poses[joint].rotation;
				return Math::Normalize(parent == Meshes::c_noParent ? local : local * Rotation(parent));
			}

			void SetRotation(uint32_t joint, const Math::Quaternion& rotation)
			{
				const uint32_t parent = GetParent(joint);
				m_renderer->poses[joint].rotation = Math::Normalize(parent == Meshes::c_noParent ? rotation : rotation * Math::Conjugate(Rotation(parent)));
			}

			// Moves the joint, and so those below it, by the offset.
			void Move(uint32_t joint, const Math::Vector3& offset)
			{
				const uint32_t parent = GetParent(joint);
				Meshes::JointPose& pose = m_renderer->poses[joint];
				pose.translation = pose.translation + (parent == Meshes::c_noParent ? offset : Math::TransformDirection(offset, Math::Inverse(Global(parent))));
			}

			// Keeps the local poses of the joints, each once, for Blend.
			void Save(std::span<const uint32_t> joints, std::vector<SavedPose>& saved) const
			{
				for (const uint32_t joint : joints)
				{
					if (std::ranges::find(saved, joint, &SavedPose::joint) == saved.end())
					{
						saved.push_back({ joint, m_renderer->poses[joint] });
					}
				}
			}

			// Mixes the saved poses into the ones that the joints have now, from the saved one (0) to the one now (1).
			void Blend(std::span<const SavedPose> saved, float weight)
			{
				if (weight == 1.0f)
				{
					return;
				}
				for (const SavedPose& entry : saved)
				{
					Meshes::JointPose& pose = m_renderer->poses[entry.joint];
					pose.translation = Math::Lerp(entry.pose.translation, pose.translation, weight);
					pose.rotation = Math::Slerp(entry.pose.rotation, pose.rotation, weight);
				}
			}

			const Math::Matrix4x4& GetWorldMatrix() const { return m_world; }
			Math::Vector3 ToSkeleton(const Math::Vector3& point) const { return Math::TransformPoint(point, m_fromWorld); }
			Math::Vector3 ToSkeletonDirection(const Math::Vector3& direction) const { return Math::TransformDirection(direction, m_fromWorld); }
			Math::Vector3 ToWorld(const Math::Vector3& point) const { return Math::TransformPoint(point, m_toWorld); }
			float ToSkeletonLength(float meters) const { return meters * Math::Length(ToSkeletonDirection(c_xAxis)); }

			// The world rotation of the game object, turned into the skeleton space.
			Math::Quaternion ToSkeletonRotation(const Scene::GameObject& gameObject) const
			{
				return Math::ToQuaternion(gameObject.transform.GetWorldMatrix() * m_fromWorld);
			}

		private:
			const Scene::Component& m_constraint;
			std::string_view m_kind;
			Scene::SkinnedMeshRenderer* m_renderer = nullptr;
			Math::Matrix4x4 m_world;
			Math::Matrix4x4 m_toWorld;
			Math::Matrix4x4 m_fromWorld;
		};

		// Turns mid and then root so that tip reaches the goal, by the law of cosines, then turns the plane of the limb toward the
		// hint. Leaves the pose as it is for a bone of the length 0.
		void SolveTwoBone(SkeletonPose& pose, uint32_t root, uint32_t mid, uint32_t tip, const Math::Vector3& goal,
			const std::optional<Math::Vector3>& hint, float hintWeight)
		{
			const Math::Vector3 a = pose.Position(root);
			const Math::Vector3 b = pose.Position(mid);
			const Math::Vector3 c = pose.Position(tip);
			const float upper = Math::Length(b - a);
			const float lower = Math::Length(c - b);
			const float limb = upper + lower;
			if (!(upper > c_degenerateFraction * limb && lower > c_degenerateFraction * limb))
			{
				return;
			}

			// Turning the lower bone around the normal of the plane of the bones, toRoot x toTip, by a positive angle opens the angle
			// between them. A straight limb has no plane: the normal c - a x hint - a then puts mid on the side of the hint.
			const Math::Vector3 toRoot = a - b;
			const Math::Vector3 toTip = c - b;
			Math::Vector3 normal = Math::Cross(toRoot, toTip);
			if (!HasDirection(normal, upper * lower))
			{
				const Math::Vector3 hintNormal = hint ? Math::Cross(c - a, *hint - a) : c_origin;
				normal = HasDirection(hintNormal, limb * Math::Length(c - a)) ? hintNormal : Perpendicular(c - a);
			}
			normal = Math::Normalize(normal);
			const float current = AngleAround(toRoot, toTip, normal);
			// At the ends acos is too steep for the rounding of the cosine, so a stretched or folded limb takes its angle exactly.
			const float shortest = std::abs(upper - lower);
			const float reach = std::clamp(Math::Length(goal - a), shortest, limb);
			const float cosine = std::clamp((upper * upper + lower * lower - reach * reach) / (2.0f * upper * lower), -1.0f, 1.0f);
			const float angle = reach >= limb ? c_halfTurn : reach <= shortest ? 0.0f : std::acos(cosine);
			pose.SetRotation(mid, pose.Rotation(mid) * Math::QuaternionFromAxisAngle(normal, angle - current));

			// A goal at root leaves the direction of the limb.
			const Math::Vector3 reached = pose.Position(tip);
			if (HasDirection(goal - a, limb) && HasDirection(reached - a, limb))
			{
				pose.SetRotation(root, pose.Rotation(root) * Math::RotationBetween(reached - a, goal - a));
			}

			if (!hint || hintWeight == 0.0f)
			{
				return;
			}
			const Math::Vector3 line = pose.Position(tip) - a;
			if (!HasDirection(line, limb))
			{
				return;
			}
			const Math::Vector3 axis = Math::Normalize(line);
			const Math::Vector3 toMid = Reject(pose.Position(mid) - a, axis);
			const Math::Vector3 toHint = Reject(*hint - a, axis);
			if (HasDirection(toMid, limb) && HasDirection(toHint, limb))
			{
				const float angle = AngleAround(toMid, toHint, axis) * hintWeight;
				pose.SetRotation(root, pose.Rotation(root) * Math::QuaternionFromAxisAngle(axis, angle));
			}
		}

		// Moves the joints of the path, from its root down to its tip, so that the tip reaches the goal, by FABRIK, then turns each
		// joint by the smallest rotation from its old bone to its new one. Leaves the pose as it is for a bone of the length 0.
		void SolveChain(SkeletonPose& pose, std::span<const uint32_t> path, const Math::Vector3& goal, int32_t maxIterations, float tolerance)
		{
			std::vector<Math::Vector3> points(path.size());
			for (size_t i = 0; i < path.size(); i++)
			{
				points[i] = pose.Position(path[i]);
			}
			std::vector<float> lengths(path.size() - 1);
			std::vector<Math::Vector3> bones(path.size() - 1);
			float total = 0.0f;
			for (size_t i = 0; i < lengths.size(); i++)
			{
				lengths[i] = Math::Length(points[i + 1] - points[i]);
				total += lengths[i];
			}
			for (size_t i = 0; i < lengths.size(); i++)
			{
				if (!(lengths[i] > c_degenerateFraction * total))
				{
					return;
				}
				bones[i] = (points[i + 1] - points[i]) / lengths[i];
			}

			const Math::Vector3 base = points.front();
			if (Math::Length(goal - base) >= total)
			{
				// Out of reach: stretched along the line toward the goal, which is at least `total` away and so has a direction.
				const Math::Vector3 direction = Math::Normalize(goal - base);
				for (size_t i = 0; i < lengths.size(); i++)
				{
					points[i + 1] = points[i] + direction * lengths[i];
				}
			}
			else
			{
				// Each pass moves the tip to the goal and each joint back onto the line to the one after it, then the root back to
				// where it was and each joint onto the line from the one before it, keeping the lengths. Two joints on one point keep
				// the direction of their bone in the pose.
				for (int32_t pass = 0; pass < maxIterations && !(Math::Length(points.back() - goal) <= tolerance); pass++)
				{
					points.back() = goal;
					for (size_t i = lengths.size(); i-- > 0;)
					{
						points[i] = points[i + 1] + Direction(points[i] - points[i + 1], bones[i] * -1.0f, total) * lengths[i];
					}
					points.front() = base;
					for (size_t i = 0; i < lengths.size(); i++)
					{
						points[i + 1] = points[i] + Direction(points[i + 1] - points[i], bones[i], total) * lengths[i];
					}
				}
			}

			// From the root down, so that the joints below follow each turn before they turn themselves.
			for (size_t i = 0; i < lengths.size(); i++)
			{
				const Math::Vector3 bone = pose.Position(path[i + 1]) - pose.Position(path[i]);
				pose.SetRotation(path[i], pose.Rotation(path[i]) * Math::RotationBetween(bone, points[i + 1] - points[i]));
			}
		}
	}

	// -------------------------------------------------------------------------------------------------------------- TwoBoneIK

	void TwoBoneIK::Start()
	{
		CheckHost(*this, c_twoBoneKind);
	}

	void TwoBoneIK::Solve(float)
	{
		CheckWeight(*this, c_twoBoneKind, "weight", weight);
		CheckWeight(*this, c_twoBoneKind, "targetPositionWeight", targetPositionWeight);
		CheckWeight(*this, c_twoBoneKind, "targetRotationWeight", targetRotationWeight);
		CheckWeight(*this, c_twoBoneKind, "hintWeight", hintWeight);
		SkeletonPose pose(*this, c_twoBoneKind);
		const uint32_t rootJoint = pose.Find("root", root);
		const uint32_t midJoint = pose.Find("mid", mid);
		const uint32_t tipJoint = pose.Find("tip", tip);
		std::vector<uint32_t> path;
		pose.FindPath("root", rootJoint, "mid", midJoint, 1, path);
		pose.FindPath("mid", midJoint, "tip", tipJoint, 1, path);
		if (target == nullptr || weight == 0.0f)
		{
			return;
		}

		std::vector<SavedPose> saved;
		const uint32_t joints[] = { rootJoint, midJoint, tipJoint };
		pose.Save(joints, saved);
		const Math::Vector3 goal = Math::Lerp(pose.Position(tipJoint), pose.ToSkeleton(WorldPosition(*target)), targetPositionWeight);
		const std::optional<Math::Vector3> hintPosition =
			hint != nullptr && hintWeight > 0.0f ? std::optional(pose.ToSkeleton(WorldPosition(*hint))) : std::nullopt;
		SolveTwoBone(pose, rootJoint, midJoint, tipJoint, goal, hintPosition, hintWeight);
		if (targetRotationWeight > 0.0f)
		{
			pose.SetRotation(tipJoint, Math::Slerp(pose.Rotation(tipJoint), pose.ToSkeletonRotation(*target), targetRotationWeight));
		}
		pose.Blend(saved, weight);
	}

	// ---------------------------------------------------------------------------------------------------------------- ChainIK

	void ChainIK::Start()
	{
		CheckHost(*this, c_chainKind);
	}

	void ChainIK::Solve(float)
	{
		CheckWeight(*this, c_chainKind, "weight", weight);
		CheckWeight(*this, c_chainKind, "tipRotationWeight", tipRotationWeight);
		if (maxIterations < 1)
		{
			throw std::invalid_argument(std::format("The {} of the game object \"{}\" has the maxIterations {}, which is not 1 or more.", c_chainKind,
				GetGameObject().name, maxIterations));
		}
		CheckLength(*this, c_chainKind, "tolerance", tolerance);
		SkeletonPose pose(*this, c_chainKind);
		const uint32_t rootJoint = pose.Find("root", root);
		const uint32_t tipJoint = pose.Find("tip", tip);
		std::vector<uint32_t> path;
		pose.FindPath("root", rootJoint, "tip", tipJoint, 1, path);
		if (target == nullptr || weight == 0.0f)
		{
			return;
		}

		std::vector<SavedPose> saved;
		pose.Save(path, saved);
		SolveChain(pose, path, pose.ToSkeleton(WorldPosition(*target)), maxIterations, pose.ToSkeletonLength(tolerance));
		if (tipRotationWeight > 0.0f)
		{
			pose.SetRotation(tipJoint, Math::Slerp(pose.Rotation(tipJoint), pose.ToSkeletonRotation(*target), tipRotationWeight));
		}
		pose.Blend(saved, weight);
	}

	// --------------------------------------------------------------------------------------------------------------- LookAtIK

	void LookAtIK::Start()
	{
		CheckHost(*this, c_lookAtKind);
	}

	void LookAtIK::Solve(float)
	{
		CheckWeight(*this, c_lookAtKind, "weight", weight);
		CheckAngle(*this, c_lookAtKind, "maxAngle", maxAngle);
		const float aimLength = Math::Length(aimAxis);
		const float upLength = Math::Length(upAxis);
		if (!(aimLength > 0.0f && aimLength <= FLT_MAX && upLength > 0.0f && upLength <= FLT_MAX &&
			Math::Length(Math::Cross(aimAxis / aimLength, upAxis / upLength)) > c_degenerateFraction))
		{
			throw std::invalid_argument(std::format("The {} of the game object \"{}\" has the aimAxis ({}, {}, {}) and the upAxis ({}, {}, {}), which are "
				"not both finite and of a length other than 0, or are along each other.", c_lookAtKind, GetGameObject().name, aimAxis.x, aimAxis.y,
				aimAxis.z, upAxis.x, upAxis.y, upAxis.z));
		}
		SkeletonPose pose(*this, c_lookAtKind);
		const uint32_t joint = pose.Find("bone", bone);
		if (target == nullptr || weight == 0.0f)
		{
			return;
		}
		const Math::Vector3 targetPosition = WorldPosition(*target);
		const Math::Vector3 position = pose.Position(joint);
		if (!(Math::Length(targetPosition - pose.ToWorld(position)) >= c_minLookDistance))
		{
			return;
		}

		std::vector<SavedPose> saved;
		const uint32_t joints[] = { joint };
		pose.Save(joints, saved);
		const Math::Vector3 aimLocal = Math::Normalize(aimAxis);
		const Math::Vector3 upLocal = Math::Normalize(Reject(upAxis, aimLocal));

		// The aim turns toward the target by at most maxAngle. A target right ahead or right behind gives no side to turn to.
		const Math::Quaternion rotation = pose.Rotation(joint);
		const Math::Vector3 aim = Math::Rotate(aimLocal, rotation);
		Math::Vector3 toward = Math::Normalize(pose.ToSkeleton(targetPosition) - position);
		const Math::Vector3 side = Math::Cross(aim, toward);
		if (!HasDirection(side, 1.0f))
		{
			toward = aim;
		}
		else if (std::atan2(Math::Length(side), Math::Dot(aim, toward)) > maxAngle)
		{
			toward = Math::Rotate(aim, Math::QuaternionFromAxisAngle(side, maxAngle));
		}
		const Math::Quaternion aimed = rotation * Math::RotationBetween(aim, toward);

		// The twist turns the up axis around the aim to the side of the world up axis, which a target right above or below lacks.
		const Math::Vector3 worldUp = Reject(Math::Normalize(pose.ToSkeletonDirection(c_yAxis)), toward);
		Math::Quaternion turned = aimed;
		if (HasDirection(worldUp, 1.0f))
		{
			turned = aimed * Math::QuaternionFromAxisAngle(toward, AngleAround(Math::Rotate(upLocal, aimed), worldUp, toward));
		}
		pose.SetRotation(joint, turned);
		pose.Blend(saved, weight);
	}

	// ---------------------------------------------------------------------------------------------------------- FootPlacement

	void FootPlacement::Start()
	{
		CheckHost(*this, c_footKind);
	}

	void FootPlacement::Solve(float deltaSeconds)
	{
		const Scene::GameObject& gameObject = GetGameObject();
		CheckWeight(*this, c_footKind, "weight", weight);
		CheckLength(*this, c_footKind, "rayHeight", rayHeight);
		CheckLength(*this, c_footKind, "maxRaise", maxRaise);
		CheckLength(*this, c_footKind, "maxDrop", maxDrop);
		CheckLength(*this, c_footKind, "smoothTime", smoothTime);
		CheckWeight(*this, c_footKind, "footRotationWeight", footRotationWeight);
		CheckAngle(*this, c_footKind, "maxFootAngle", maxFootAngle);
		if (legRoots.size() != feet.size())
		{
			throw std::invalid_argument(std::format("The {} of the game object \"{}\" has {} legRoots and {} feet, which are not as many.", c_footKind,
				gameObject.name, legRoots.size(), feet.size()));
		}
		if (!(deltaSeconds >= 0.0f && deltaSeconds <= FLT_MAX))
		{
			throw std::invalid_argument(std::format("The {} of the game object \"{}\" cannot follow the ground over the frame time {} s, which is "
				"not finite and 0 or more.", c_footKind, gameObject.name, deltaSeconds));
		}
		SkeletonPose pose(*this, c_footKind);
		const uint32_t hipsJoint = pose.Find("hips", hips);
		std::vector<std::vector<uint32_t>> paths(feet.size());
		for (size_t i = 0; i < feet.size(); i++)
		{
			const uint32_t rootJoint = pose.Find("legRoots", legRoots[i]);
			pose.FindPath("legRoots", rootJoint, "feet", pose.Find("feet", feet[i]), 2, paths[i]);
			if (!pose.IsAtOrAbove(hipsJoint, rootJoint))
			{
				throw std::invalid_argument(std::format("The {} of the game object \"{}\" has the legRoots \"{}\", which is not the hips \"{}\" or below "
					"them.", c_footKind, gameObject.name, legRoots[i], hips));
			}
		}
		const Physics::PhysicsModule& physics = gameObject.GetLevel().GetWorld().GetModule<Physics::PhysicsModule>();

		if (m_legs.size() != feet.size())
		{
			m_legs.assign(feet.size(), { 0.0f, c_yAxis });
		}
		const float ground = Math::TransformPoint(c_origin, pose.GetWorldMatrix()).y;
		const float keep = smoothTime > 0.0f ? std::exp(-deltaSeconds / smoothTime) : 0.0f;
		std::vector<Math::Vector3> footPositions(feet.size());
		for (size_t i = 0; i < feet.size(); i++)
		{
			footPositions[i] = pose.ToWorld(pose.Position(paths[i].back()));
			const Math::Vector3 origin = footPositions[i] + c_yAxis * rayHeight;
			const float distance = origin.y - (ground - maxDrop);
			float height = 0.0f;
			Math::Vector3 normal = c_yAxis;
			if (distance > 0.0f)
			{
				if (const std::optional<Physics::RaycastHit> hit = physics.Raycast(origin, c_down, distance, layerMask))
				{
					height = std::clamp(hit->point.y - ground, -maxDrop, maxRaise);
					normal = hit->normal;
				}
			}
			Leg& leg = m_legs[i];
			leg.height = height + (leg.height - height) * keep;
			leg.normal = normal + (leg.normal - normal) * keep;
		}
		if (weight == 0.0f)
		{
			return;
		}

		std::vector<SavedPose> saved;
		const uint32_t hipsJoints[] = { hipsJoint };
		pose.Save(hipsJoints, saved);
		std::vector<Math::Quaternion> footRotations(feet.size());
		float lowest = 0.0f;
		for (size_t i = 0; i < feet.size(); i++)
		{
			pose.Save(paths[i], saved);
			footRotations[i] = pose.Rotation(paths[i].back());
			lowest = std::min(lowest, m_legs[i].height);
		}
		pose.Move(hipsJoint, pose.ToSkeletonDirection(c_yAxis * lowest));

		const Math::Vector3 up = pose.ToSkeletonDirection(c_yAxis);
		for (size_t i = 0; i < feet.size(); i++)
		{
			const std::vector<uint32_t>& path = paths[i];
			const Math::Vector3 goal = pose.ToSkeleton(footPositions[i] + c_yAxis * m_legs[i].height);
			if (path.size() == 3)
			{
				SolveTwoBone(pose, path[0], path[1], path[2], goal, std::nullopt, 0.0f);
			}
			else
			{
				SolveChain(pose, path, goal, c_legIterations, pose.ToSkeletonLength(c_legTolerance));
			}

			// The foot keeps its rotation in the pose, tilted toward the normal by at most maxFootAngle.
			Math::Quaternion tilt = c_noTurn;
			if (HasDirection(m_legs[i].normal, 1.0f))
			{
				const Math::Quaternion full = Math::RotationBetween(up, pose.ToSkeletonDirection(m_legs[i].normal));
				const float angle = 2.0f * std::acos(std::min(std::abs(full.w), 1.0f));
				tilt = Math::Slerp(c_noTurn, full, footRotationWeight * (angle > maxFootAngle ? maxFootAngle / angle : 1.0f));
			}
			pose.SetRotation(path.back(), footRotations[i] * tilt);
		}
		pose.Blend(saved, weight);
	}

	void FootPlacement::SaveState(Json::Object& state, const Scene::StateWriter&) const
	{
		Json::Array legs;
		for (const Leg& leg : m_legs)
		{
			legs.push_back(Json::Object{ { "height", leg.height }, { "normal", Scene::StateWriter::Write(leg.normal) } });
		}
		state.push_back({ "legs", std::move(legs) });
	}

	void FootPlacement::LoadState(const Json::Object& state, const Scene::StateReader& reader)
	{
		const Json::Value* const legs = Scene::StateReader::Find(state, "legs");
		if (legs == nullptr)
		{
			return;
		}
		for (const Json::Value& value : reader.Array(*legs, "legs"))
		{
			const Json::Object& leg = reader.Object(value, "legs");
			m_legs.push_back({ reader.GetNumber<float>(leg, "height"), reader.GetVector3(leg, "normal") });
		}
	}
}
