#include "GameObject.h"

namespace Scene
{
	namespace
	{
		bool IsSelfOrAncestor(const Transform& transform, const Transform* descendant)
		{
			for (const Transform* ancestor = descendant; ancestor != nullptr; ancestor = ancestor->GetParent())
			{
				if (ancestor == &transform)
				{
					return true;
				}
			}
			return false;
		}
	}

	void Transform::SetParent(Transform* parent)
	{
		assert((parent == nullptr || &parent->GetGameObject().GetLevel() == &GetGameObject().GetLevel()) &&
			"the parent has to be in the same level");
		assert(!IsSelfOrAncestor(*this, parent) && "the parent cannot be the transform itself or one of its descendants");

		if (m_parent != nullptr)
		{
			std::erase(m_parent->m_children, this);
		}
		m_parent = parent;
		if (m_parent != nullptr)
		{
			m_parent->m_children.push_back(this);
		}
	}

	Math::Matrix4x4 Transform::GetLocalMatrix() const
	{
		return Math::Scaling(scale) * Math::ToMatrix(rotation) * Math::Translation(position);
	}

	Math::Matrix4x4 Transform::GetWorldMatrix() const
	{
		return m_parent == nullptr ? GetLocalMatrix() : GetLocalMatrix() * m_parent->GetWorldMatrix();
	}
}
