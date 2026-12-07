#pragma once

#include "Component.h"

#include <span>
#include <vector>

namespace Scene
{
	// Position, rotation and scale relative to the parent, or to the world without one. Every game object has one as its member
	// `transform`, which cannot be removed or destroyed. The parent has to be in the same level.
	CLASS()
	class Transform : public Component
	{
		GENERATED_BODY()
	public:
		PROPERTY() Math::Vector3 position = { 0.0f, 0.0f, 0.0f };
		PROPERTY() Math::Quaternion rotation = { 0.0f, 0.0f, 0.0f, 1.0f };	// Unit length.
		PROPERTY() Math::Vector3 scale = { 1.0f, 1.0f, 1.0f };

		void Destroy() = delete;

		Transform* GetParent() const { return m_parent; }
		std::span<Transform* const> GetChildren() const { return m_children; }

		// Keeps the local values, so the world transform changes with the parent. nullptr makes the transform a root.
		void SetParent(Transform* parent);

		// Scales, then rotates, then moves.
		Math::Matrix4x4 GetLocalMatrix() const;
		Math::Matrix4x4 GetWorldMatrix() const;

	private:
		friend class GameObject;

		Transform() = default;

		Transform* m_parent = nullptr;
		std::vector<Transform*> m_children;
	};
}
