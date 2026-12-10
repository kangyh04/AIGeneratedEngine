#pragma once

#include "AIModule.h"

namespace AI
{
	// Registers leaf types for game objects with a NavAgent and a Sight (NavAgent.h, Sight.h). A leaf that moves the agent gives
	// Running while the agent follows its request, Success when it arrives and Failure when it finds no path or another request
	// replaces the one of the leaf; halted, it stops its own request (NavAgent::Stop). A leaf throws std::logic_error when it is made
	// for, or ticked on, a game object without the component that it uses. Speeds are in meters per second, finite and more than 0.
	// - "canSee" with the Vector3 key "seen": Success if the Sight sees its target (Sight::CanSeeTarget), after setting the key to the
	//   position of the target at the height of the game object, which is where it can go after it on its own floor; Failure if not.
	// - "moveTo" with the Vector3 key "destination" and the float "speed": asks the NavAgent once for the value of the key at the
	//   speed. Failure if the key has no value.
	// - "chase" with the Vector3 key "target" and the float "speed": like moveTo, but asks again on every tick, following the value of
	//   the key as it changes.
	// - "patrol" with the float "speed": goes from waypoint to waypoint (Waypoint, BehaviorTreeComponent.h), first to the one of the
	//   level nearest to the game object that World would update, and gives Success at a waypoint without a next one and Failure if
	//   the level has no waypoint. Halted, it goes on to the same waypoint on its next tick.
	void RegisterNavigationLeaves(GameObjectLeafTypes& leafTypes);
}
