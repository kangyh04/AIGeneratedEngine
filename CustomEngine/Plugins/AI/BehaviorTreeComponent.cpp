#include "BehaviorTreeComponent.h"

#include "AIModule.h"

#include "..\..\Scene\Level.h"
#include "..\..\Scene\World.h"
#include "..\..\Scene\WorldSnapshot.h"

namespace AI
{
	void BehaviorTreeComponent::Start()
	{
		AIModule& ai = GetGameObject().GetLevel().GetWorld().GetModule<AIModule>();
		MakeTree(ai, tree);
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

	void BehaviorTreeComponent::MakeTree(AIModule& ai, std::string_view path)
	{
		m_tree.reset();
		m_tree.emplace(ai.GetLeafTypes().Instantiate(ai.LoadTree(path), GetGameObject()));
		m_treePath = path;
	}

	void BehaviorTreeComponent::SaveState(Json::Object& state, const Scene::StateWriter& writer) const
	{
		if (!m_tree)
		{
			state.push_back({ "tree", nullptr });
			return;
		}
		Json::Object treeState;
		treeState.push_back({ "path", m_treePath });
		treeState.push_back({ "fingerprint", m_tree->GetAsset().GetFingerprint() });
		m_tree->SaveState(treeState, writer);
		state.push_back({ "tree", std::move(treeState) });
	}

	// The module takes the component back with its own state (AIModule).
	void BehaviorTreeComponent::LoadState(const Json::Object& state, const Scene::StateReader& reader)
	{
		if (!HasStarted())
		{
			return;
		}
		AIModule& ai = reader.GetWorld().GetModule<AIModule>();
		m_ai = &ai;
		const Json::Value* const saved = Scene::StateReader::Find(state, "tree");
		if (saved == nullptr)
		{
			MakeTree(ai, tree);
			return;
		}
		const Scene::StateReader at = reader.At("tree");
		const Json::Object& treeState = at.Object(*saved, "tree");
		const std::string& path = at.GetString(treeState, "path");
		if (at.GetNumber<uint64_t>(treeState, "fingerprint") != ai.LoadTree(path)->GetFingerprint())
		{
			MakeTree(ai, tree);
			return;
		}
		MakeTree(ai, path);
		m_tree->LoadState(treeState, at);
	}
}
