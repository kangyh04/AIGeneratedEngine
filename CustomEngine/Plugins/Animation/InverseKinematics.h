#pragma once

#include "..\..\Physics\PhysicsModule.h"
#include "..\..\Scene\GameObject.h"

#include <cstdint>
#include <numbers>
#include <string>
#include <vector>

namespace Animation
{
	// An interface for the IK constraints below, which change the pose that the clips of the Animator of their game object gave the
	// Scene::SkinnedMeshRenderer of that game object. The game object has to have both; the renderer can be on no other game
	// object. In Animate, after the clips wrote the pose and before their events, the animation module solves the started
	// constraints of the game object that World would update: the FootPlacement first, then the others in the order of the
	// components. Each takes the pose that the ones before it left. Nothing carries over to the next frame but the smoothing of
	// FootPlacement, because the module sets the bind pose before the clips play in every frame.
	//
	// They work in the space of the joints without a parent, before Meshes::Skeleton::rootParent and the world matrix of the game
	// object, into which they take the positions and directions of the world. Angles come out right for scales that are the same
	// along all axes, of the game object, of rootParent and of the joints; positions for any scale. Joints are named as in the
	// skeleton of the mesh. A target or hint is the world position (and rotation) of a game object, which has to outlive the
	// pointer; without a target a constraint changes nothing. `weight` mixes the local pose of each joint that a constraint
	// changes, from the pose it took (0) to the solved one (1): translations in a line, rotations by Math::Slerp. Angles are in
	// radians, lengths in meters of the world.
	//
	// The game object needs an Animator and a SkinnedMeshRenderer when the constraint starts, or Start throws std::logic_error.
	// While solving, a constraint throws std::logic_error if the renderer is gone and std::invalid_argument for a property out of
	// its range or a joint that the skeleton lacks or that is not below the joint it has to be below; the messages name the game
	// object. A constraint does not leave values that are not finite for inputs that are: a bone of the length 0 (below a small
	// part of the length of the limb) leaves the pose as it is.
	class IKConstraint
	{
	public:
		virtual void Solve(float deltaSeconds) = 0;

	protected:
		// The game object owns the component, which is not deleted through the interface.
		~IKConstraint() = default;
	};

	// Turns the joints root and mid so that tip reaches the target, by the law of cosines. mid has to be below root and tip below mid;
	// joints between them keep their local poses. The limb bends in the plane of the pose it took, turned toward the hint; a limb
	// that is straight there bends toward the hint, or around an axis perpendicular to it without one. A target out of reach
	// stretches the limb toward it, and one nearer than the difference of the bones folds it as far as it goes; a target at root
	// leaves the direction of the limb as it was.
	CLASS()
	class TwoBoneIK : public Scene::Component, public IKConstraint
	{
		GENERATED_BODY()
	public:
		void Start() override;
		void Solve(float deltaSeconds) override;

		PROPERTY() std::string root;
		PROPERTY() std::string mid;
		PROPERTY() std::string tip;
		PROPERTY() Scene::GameObject* target = nullptr;
		PROPERTY() Scene::GameObject* hint = nullptr;	// Optional; a hint on the line from root to the target counts as none.
		PROPERTY() float weight = 1.0f;	// From 0 to 1, like the others.
		// Where tip goes: from where the pose put it (0) to the target (1), in a line.
		PROPERTY() float targetPositionWeight = 1.0f;
		// The rotation of tip: from the one the solved limb gives it (0) to the world rotation of the target (1), by Math::Slerp.
		PROPERTY() float targetRotationWeight = 0.0f;
		// How far the plane of the limb turns from the one of the pose (0) to the hint (1).
		PROPERTY() float hintWeight = 1.0f;
	};

	// Moves the joints from root to tip, which has to be below it, so that tip reaches the target, by FABRIK: it moves the joints
	// back from the target and forth from root, keeping the lengths of the bones, until tip is within the tolerance of the target
	// or it did maxIterations passes. A target out of reach stretches the chain toward it. Each joint then turns by the smallest
	// rotation from its old bone to its new one, so it keeps the twist of the pose.
	CLASS()
	class ChainIK : public Scene::Component, public IKConstraint
	{
		GENERATED_BODY()
	public:
		void Start() override;
		void Solve(float deltaSeconds) override;

		PROPERTY() std::string root;
		PROPERTY() std::string tip;
		PROPERTY() Scene::GameObject* target = nullptr;
		PROPERTY() float weight = 1.0f;
		// The rotation of tip: from the one the solved chain gives it (0) to the world rotation of the target (1).
		PROPERTY() float tipRotationWeight = 0.0f;
		PROPERTY() int32_t maxIterations = 15;	// 1 or more.
		PROPERTY() float tolerance = 0.0001f;	// Meters, 0 or more.
	};

	// Turns one joint so that its aim axis points at the target and its up axis, turned around the aim axis, lies on the side of
	// the world +y axis, which sets its twist. The aim turns from where the pose points it by at most maxAngle, toward the target;
	// a target right behind turns no aim, and one right above or below no twist. To turn several joints, like a neck and a head, add
	// one constraint for each, the first with a smaller weight: the later ones turn what is left.
	CLASS()
	class LookAtIK : public Scene::Component, public IKConstraint
	{
		GENERATED_BODY()
	public:
		void Start() override;
		void Solve(float deltaSeconds) override;

		PROPERTY() std::string bone;
		PROPERTY() Scene::GameObject* target = nullptr;
		PROPERTY() float weight = 1.0f;
		PROPERTY() Math::Vector3 aimAxis = { 0.0f, 0.0f, 1.0f };	// In the axes of the joint; any length but 0.
		PROPERTY() Math::Vector3 upAxis = { 0.0f, 1.0f, 0.0f };	// In the axes of the joint; any length but 0, not along aimAxis.
		PROPERTY() float maxAngle = std::numbers::pi_v<float> / 2.0f;	// From 0 to pi.
	};

	// Puts the feet of the legs on the ground below them, tilts them along it and lowers the hips so that the legs reach it. A clip
	// places the feet for flat ground at the height of the origin of the game object; for each leg a ray from rayHeight above the
	// foot of the pose goes down to maxDrop below that height (Physics::PhysicsModule::Raycast with the mask), and the foot moves
	// up or down by the height of what it hits over that height, at most maxRaise up and maxDrop down, so that a foot that the clip
	// lifts stays lifted. The hips go down by the largest of these drops, and never up. A leg of three joints bends like a
	// TwoBoneIK in the plane of the pose, a longer one moves like a ChainIK. The foot keeps the world rotation of the pose, tilted
	// by the turn from the world +y axis to the normal of the ground, at most maxFootAngle, times footRotationWeight. Without a hit
	// a leg takes the height 0 and the normal +y. Heights and normals follow what the rays hit with an exponential decay over
	// smoothTime of the frame time, which gives the same values for the same frames split in any way; they are the run-time state.
	// The game object can have one FootPlacement only; the animation module throws std::logic_error for more. A world without a
	// physics module makes it throw std::logic_error.
	CLASS()
	class FootPlacement : public Scene::Component, public IKConstraint
	{
		GENERATED_BODY()
	public:
		void Start() override;
		void Solve(float deltaSeconds) override;

		// The heights and normals of the legs. A count other than that of `feet`, like that of a snapshot before `feet` changed,
		// starts them again at 0 and +y.
		void SaveState(Json::Object& state, const Scene::StateWriter& writer) const override;
		void LoadState(const Json::Object& state, const Scene::StateReader& reader) override;

		PROPERTY() std::string hips;	// The joint that goes down: the root of each leg or a joint above it.
		// The root and the foot of each leg, as many of both; the foot is at least two joints below the root.
		PROPERTY() std::vector<std::string> legRoots;
		PROPERTY() std::vector<std::string> feet;
		PROPERTY() float weight = 1.0f;
		PROPERTY() uint32_t layerMask = Physics::c_allLayers;	// Of what the rays hit.
		PROPERTY() float rayHeight = 0.5f;	// Meters, 0 or more, like those below.
		PROPERTY() float maxRaise = 0.5f;
		PROPERTY() float maxDrop = 0.5f;
		PROPERTY() float smoothTime = 0.1f;	// Seconds; 0 follows the ground at once.
		PROPERTY() float footRotationWeight = 1.0f;	// From 0 to 1.
		PROPERTY() float maxFootAngle = std::numbers::pi_v<float> / 4.0f;	// From 0 to pi.

	private:
		struct Leg
		{
			float height;			// Meters over the height of the origin of the game object.
			Math::Vector3 normal;	// In the world, not normalized.
		};

		std::vector<Leg> m_legs;
	};
}
