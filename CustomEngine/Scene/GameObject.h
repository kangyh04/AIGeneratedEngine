#pragma once

#include "Transform.h"

#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

namespace Scene
{
	class Level;
	struct PrefabInstance;

	// A name, a transform and the components that give it behavior. Created and owned by a Level.
	CLASS()
	class GameObject
	{
		GENERATED_BODY()
	public:
		GameObject(const GameObject&) = delete;
		GameObject& operator=(const GameObject&) = delete;

		Transform transform;
		PROPERTY() std::string name;
		// While this or an ancestor is false, the components get no Start or Update.
		PROPERTY() bool active = true;

		Level& GetLevel() const { return m_level; }
		bool IsActiveInHierarchy() const;

		// The component starts with the next frame.
		template <typename T, typename... TArguments>
		T* AddComponent(TArguments&&... arguments)
		{
			static_assert(std::is_base_of_v<Component, T> && !std::is_same_v<T, Transform>, "T has to be a component other than Transform");
			// An inherited GetType is a member of the class that declares it, so this fails for a class without its own GENERATED_BODY().
			static_assert(std::is_same_v<decltype(&T::GetType), const Reflection::TypeInfo& (T::*)() const>,
				"T needs CLASS() and GENERATED_BODY()");
			std::unique_ptr<T> component = std::make_unique<T>(std::forward<TArguments>(arguments)...);
			T* const added = component.get();
			added->m_gameObject = this;
			m_components.push_back(std::move(component));
			return added;
		}

		// The transform or the first component that is a T, or nullptr.
		template <typename T>
		T* GetComponent()
		{
			static_assert(std::is_base_of_v<Component, T>, "T has to be a component");
			if (T* const found = dynamic_cast<T*>(&transform))
			{
				return found;
			}
			for (const std::unique_ptr<Component>& component : m_components)
			{
				if (T* const found = dynamic_cast<T*>(component.get()))
				{
					return found;
				}
			}
			return nullptr;
		}

		template <typename T>
		const T* GetComponent() const
		{
			return const_cast<GameObject*>(this)->GetComponent<T>();
		}

		// The components other than the transform, in the order they were added.
		std::span<const std::unique_ptr<Component>> GetComponents() const { return m_components; }

		// Deletes the game object and its children at the end of the frame (the next one if called between frames), after OnDestroy
		// of their components. Until then they stay valid but their components get no Start or Update.
		void Destroy() { m_destroyRequested = true; }

	private:
		friend class Level;
		friend class LevelFile;
		friend class World;
		friend class WorldSnapshot;

		GameObject(Level& level, std::string name);

		Level& m_level;
		std::vector<std::unique_ptr<Component>> m_components;
		// The prefab instance that this game object belongs to and its id in the prefab, which a level saves instead of the game
		// object (LevelFile.h). Null for a game object of the level.
		std::shared_ptr<const PrefabInstance> m_prefabInstance;
		uint64_t m_prefabId = 0;
		bool m_destroyRequested = false;
		bool m_dying = false;	// Set by World while it deletes objects at the end of a frame.
	};
}
