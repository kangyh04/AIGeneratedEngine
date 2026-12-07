#include "GameObject.h"

namespace Scene
{
	GameObject::GameObject(Level& level, std::string name) :
		name(std::move(name)),
		m_level(level)
	{
		transform.m_gameObject = this;
	}

	bool GameObject::IsActiveInHierarchy() const
	{
		for (const Transform* ancestor = &transform; ancestor != nullptr; ancestor = ancestor->GetParent())
		{
			if (!ancestor->GetGameObject().active)
			{
				return false;
			}
		}
		return true;
	}
}
