#pragma once

#include "Collider.h"

namespace Physics
{
	// Which parts of the capsule of a CharacterController touched something in a move.
	struct ControllerCollisions
	{
		bool below;	// Ground: a surface under the capsule no steeper than the slope limit.
		bool sides;	// What the capsule met moving sideways, and steeper surfaces that it slid down along.
		bool above;	// What stopped the upward part of the move.
	};

	// A capsule that game code moves with Move, which slides it along what it meets instead of passing through (Unity's
	// CharacterController, PhysX's kinematic character controller). The capsule stands along the world y axis, centered on the
	// position of its game object, whatever the rotation and the scale of the game object.
	// - It is a collider that counts as a kinematic body: its game object has to be a root and can have no other collider and no
	//   Rigidbody (std::logic_error). Dynamic bodies are pushed by it and do not push it, triggers report it as they report a
	//   kinematic Rigidbody (ContactListener.h), rays and sweeps of the physics module hit it, and controllers stop each other.
	//   It cannot be a trigger. friction and restitution are those of its contacts with dynamic bodies.
	// - Move does not apply gravity: game code adds it to the displacement every frame, also while grounded.
	// - Within a frame, move the kinematic bodies that it can stand on first, then call Move, then place a camera that follows it
	//   (PhysX's "Time Stepping"): for example the bodies in the PrePhysics tick group, the component that calls Move in
	//   DuringPhysics, and the camera in PostPhysics or in the same Update after Move.
	CLASS()
	class CharacterController : public Collider
	{
		GENERATED_BODY()
	public:
		// Moves the capsule by the displacement, in meters in the world, from where its transform puts it, and writes the position
		// back. Reads the transforms of the colliders when it is called, skips the same colliders as PhysicsModule::Raycast and those
		// on layers that the layer of the controller does not collide with (PhysicsModule::SetLayersCollide), and stays skinWidth
		// away from what it meets.
		// 1. It follows the kinematic body that it stood on at the end of the last move, if that body still has a kinematic
		//    Rigidbody and is active and nothing else moved the controller since: the movement and the turn of the body since then
		//    carry the capsule, and the turn around the y axis also turns the game object. Then it pushes itself out of the static colliders, kinematic bodies and controllers that it
		//    overlaps; the steps push dynamic bodies out of it.
		// 2. It moves up by the upward part of the displacement, then sideways by the horizontal part, sliding along whatever it
		//    meets as along a wall, then down by the downward part, stopping on ground and sliding down along steeper surfaces.
		//    While it is grounded and not moving up, it first rises by stepOffset, or by as much as a slope at the limit would
		//    rise over the horizontal part if that is more, and comes back down by what it rose: it climbs steps and slopes. If it
		//    comes down onto something that it cannot stand on, it moves again without rising. It stands on the edge of a box if
		//    the face above the edge is ground and the edge is no higher than stepOffset above where it stood.
		// 3. A dynamic body that it meets sideways gets at least pushSpeed along the horizontal direction of the move, whatever its
		//    mass (Unity's example of OnControllerColliderHit); the steps then let it push others.
		// Then it calls OnControllerColliderHit (ContactListener.h) of its game object for what it touched, except what only the
		// rise for steps touched above it, and returns the collisions, which IsGrounded keeps.
		// Throws std::logic_error before Start, after OnDestroy and for a game object with a parent, and std::invalid_argument for
		// a displacement that is not finite or a property or transform that physics cannot use. Under the null physics module it
		// neither moves nor touches anything.
		ControllerCollisions Move(const Math::Vector3& displacement);

		// Whether the last Move ended on ground (ControllerCollisions::below).
		bool IsGrounded() const { return m_collisions.below; }

		void SaveState(Json::Object& state, const Scene::StateWriter& writer) const override;
		void LoadState(const Json::Object& state, const Scene::StateReader& reader) override;

		PROPERTY() float radius = 0.4f;			// Meters, more than 0.
		PROPERTY() float height = 1.8f;			// Meters from the bottom to the top, at least twice the radius.
		PROPERTY() float slopeLimit = 45.0f;	// Degrees, more than 0 and less than 90: steeper surfaces are not ground.
		PROPERTY() float stepOffset = 0.3f;		// Meters, from 0 to the height.
		PROPERTY() float skinWidth = 0.04f;		// Meters, more than 0.
		PROPERTY() float pushSpeed = 1.0f;		// Meters per second, 0 or more.

	private:
		ControllerCollisions m_collisions = {};
	};
}
