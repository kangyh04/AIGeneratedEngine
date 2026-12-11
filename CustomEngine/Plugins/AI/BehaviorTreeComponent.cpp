#include "BehaviorTreeComponent.h"

#include "AIModule.h"

#include "..\..\Scene\Level.h"
#include "..\..\Scene\World.h"

namespace AI
{
	void BehaviorTreeComponent::Start()
	{
		AIModule& ai = GetGameObject().GetLevel().GetWorld().GetModule<AIModule>();
		m_tree.emplace(ai.GetLeafTypes().Instantiate(ai.LoadTree(tree), GetGameObject()));
		ai.AddTree(*this);
		m_ai = &ai;
	}

	// The world calls it also when Start threw before the component was added.
	void BehaviorTreeComponent::OnDestroy()
	{
		if (m_ai != nullptr)
		{
			m_ai->RemoveTree(*this);
			m_ai = nullptr;
		}
		// The destructor of the tree halts its running leaf.
		m_tree.reset();
	}
}
