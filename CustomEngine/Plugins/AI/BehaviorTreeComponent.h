#pragma once

#include "BehaviorTree.h"

#include "..\..\Scene\GameObject.h"

#include <optional>
#include <string>

namespace AI
{
	class AIModule;

	// Runs the behavior tree at the asset path `tree` (AIModule::LoadTree) for its game object: Start makes the tree with the leaf
	// types of the AI module, which ticks it in Simulate (AIModule.h), and OnDestroy halts and destroys it while the other components
	// of the game object still exist, for leaves that act on them. The blackboard and the running nodes are not saved in levels, only
	// the property.
	CLASS()
	class BehaviorTreeComponent : public Scene::Component
	{
		GENERATED_BODY()
	public:
		void Start() override;
		void OnDestroy() override;

		// The tree that it runs, with the asset path and fingerprint of its asset. A snapshot whose asset has another fingerprint than
		// the file has now leaves the component as Start would: a new tree of the asset at `tree`.
		void SaveState(Json::Object& state, const Scene::StateWriter& writer) const override;
		void LoadState(const Json::Object& state, const Scene::StateReader& reader) override;

		// nullptr before Start and after OnDestroy.
		Tree* GetTree() { return m_tree ? &*m_tree : nullptr; }

		PROPERTY() std::string tree;

	private:
		friend class AIModule;

		// A new tree of the asset at the path.
		void MakeTree(AIModule& ai, std::string_view path);

		AIModule* m_ai = nullptr;	// Set once Start has added the component.
		std::optional<Tree> m_tree;
		std::string m_treePath;	// That the asset of the tree was loaded from, which the property can leave.
	};

	// A point of a patrol route (the leaf type "patrol", NavigationLeaves.h) at the position of its game object. The route goes on to
	// the game object `next`, which needs a Waypoint too, and ends at a waypoint without one. The next game object has to outlive the
	// pointer.
	CLASS()
	class Waypoint : public Scene::Component
	{
		GENERATED_BODY()
	public:
		PROPERTY() Scene::GameObject* next = nullptr;
	};
}
