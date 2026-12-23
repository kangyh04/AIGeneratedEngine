#include "World.h"

#include <algorithm>
#include <stdexcept>
#include <string>

namespace Scene
{
	World::~World()
	{
		for (const std::unique_ptr<Level>& level : m_levels)
		{
			level->m_removeRequested = true;
		}
		DeleteDestroyed();

		// Each module leaves the list before it is destroyed, so whatever its destructor causes reaches only the modules that are
		// still alive, which were added before it.
		while (!m_modules.empty())
		{
			const std::unique_ptr<Module> module = std::move(m_modules.back());
			m_modules.pop_back();
		}
	}

	void World::AddModule(std::unique_ptr<Module> module)
	{
		assert(module != nullptr && "the module is null");
		assert(!m_updating && "a module cannot be added during World::Update");
		m_modules.push_back(std::move(module));
	}

	void World::ThrowMissingModule(const char* typeName)
	{
		throw std::logic_error(std::string("The world has no module that is a ") + typeName + ".");
	}

	Level& World::AddLevel()
	{
		// The constructor is private, which make_unique cannot call.
		m_levels.push_back(std::unique_ptr<Level>(new Level(*this)));
		return *m_levels.back();
	}

	void World::RemoveLevel(Level& level)
	{
		assert(std::ranges::any_of(m_levels, [&](const std::unique_ptr<Level>& owned) { return owned.get() == &level; }) &&
			"the level belongs to another world");
		level.m_removeRequested = true;
	}

	void World::BeginFrame()
	{
		assert(!m_updating && "World::Update is not reentrant");
		m_updating = true;

		// Taken before any component or module runs, so what is added during the frame waits for the next one.
		m_starting.clear();
		for (std::vector<Component*>& group : m_ticking)
		{
			group.clear();
		}
		for (const std::unique_ptr<Level>& level : m_levels)
		{
			for (const std::unique_ptr<GameObject>& gameObject : level->m_gameObjects)
			{
				for (const std::unique_ptr<Component>& component : gameObject->m_components)
				{
					if (!component->m_started)
					{
						m_starting.push_back(component.get());
					}
					m_ticking[static_cast<size_t>(component->m_tickGroup)].push_back(component.get());
				}
			}
		}

		for (const std::unique_ptr<Module>& module : m_modules)
		{
			module->BeginFrame();
		}
	}

	void World::FinishFrame(float deltaSeconds)
	{
		for (const std::unique_ptr<Module>& module : m_modules)
		{
			module->BeginUpdate(deltaSeconds);
		}

		// Checked at each call, because the components that ran before can disable, deactivate or destroy the next ones.
		for (Component* component : m_starting)
		{
			if (CanTick(*component))
			{
				component->m_started = true;
				component->Start();
			}
		}
		for (size_t group = 0; group < c_tickGroupCount; group++)
		{
			if (group == static_cast<size_t>(TickGroup::DuringPhysics))
			{
				for (const std::unique_ptr<Module>& module : m_modules)
				{
					module->Simulate(deltaSeconds);
				}
			}
			else if (group == static_cast<size_t>(TickGroup::PostPhysics))
			{
				for (const std::unique_ptr<Module>& module : m_modules)
				{
					module->Animate(deltaSeconds);
				}
			}
			for (Component* component : m_ticking[group])
			{
				if (component->m_started && CanTick(*component))
				{
					component->Update(deltaSeconds);
				}
			}
		}

		DeleteDestroyed();

		for (const std::unique_ptr<Module>& module : m_modules)
		{
			module->EndUpdate();
		}
		for (const std::unique_ptr<Module>& module : m_modules)
		{
			module->Render(*this);
		}
		m_updating = false;

		// By index, as between frames a module can be added.
		for (size_t i = 0; i < m_modules.size(); i++)
		{
			m_modules[i]->EndFrame(*this);
		}
	}

	bool World::CanTick(const Component& component)
	{
		const GameObject& gameObject = component.GetGameObject();
		if (!component.enabled || component.m_destroyRequested || gameObject.GetLevel().m_removeRequested)
		{
			return false;
		}
		for (const Transform* ancestor = &gameObject.transform; ancestor != nullptr; ancestor = ancestor->GetParent())
		{
			const GameObject& owner = ancestor->GetGameObject();
			if (!owner.active || owner.m_destroyRequested)
			{
				return false;
			}
		}
		return true;
	}

	bool World::IsDestroyRequestedInHierarchy(const GameObject& gameObject)
	{
		for (const Transform* ancestor = &gameObject.transform; ancestor != nullptr; ancestor = ancestor->GetParent())
		{
			if (ancestor->GetGameObject().m_destroyRequested)
			{
				return true;
			}
		}
		return false;
	}

	// Repeats until nothing is left to delete, because OnDestroy can destroy more. The dying flags hold what was found before
	// OnDestroy ran; what OnDestroy creates or destroys waits for the next pass.
	void World::DeleteDestroyed()
	{
		for (;;)
		{
			m_destroying.clear();
			bool anyDying = false;
			for (const std::unique_ptr<Level>& level : m_levels)
			{
				level->m_dying = level->m_removeRequested;
				anyDying = anyDying || level->m_dying;
				for (const std::unique_ptr<GameObject>& gameObject : level->m_gameObjects)
				{
					gameObject->m_dying = level->m_dying || IsDestroyRequestedInHierarchy(*gameObject);
					anyDying = anyDying || gameObject->m_dying;
					for (const std::unique_ptr<Component>& component : gameObject->m_components)
					{
						component->m_dying = gameObject->m_dying || component->m_destroyRequested;
						anyDying = anyDying || component->m_dying;
						if (component->m_dying && component->m_started)
						{
							m_destroying.push_back(component.get());
						}
					}
				}
			}
			if (!anyDying)
			{
				return;
			}

			// Cleared before the call, so that a component whose OnDestroy threw does not get a second one from ~World.
			for (Component* component : m_destroying)
			{
				component->m_started = false;
				component->OnDestroy();
			}

			// OnDestroy can change parents. A dying game object leaves a surviving parent, and a surviving game object under a dying
			// parent leaves it and is destroyed in the next pass.
			for (const std::unique_ptr<Level>& level : m_levels)
			{
				for (const std::unique_ptr<GameObject>& gameObject : level->m_gameObjects)
				{
					const Transform* const parent = gameObject->transform.GetParent();
					if (parent != nullptr && gameObject->m_dying != parent->GetGameObject().m_dying)
					{
						gameObject->transform.SetParent(nullptr);
						gameObject->m_destroyRequested = true;
					}
				}
			}

			for (const std::unique_ptr<Level>& level : m_levels)
			{
				for (const std::unique_ptr<GameObject>& gameObject : level->m_gameObjects)
				{
					std::erase_if(gameObject->m_components, [](const std::unique_ptr<Component>& component) { return component->m_dying; });
				}
				std::erase_if(level->m_gameObjects, [](const std::unique_ptr<GameObject>& gameObject) { return gameObject->m_dying; });
			}
			std::erase_if(m_levels, [](const std::unique_ptr<Level>& level) { return level->m_dying; });
			m_deleteCount++;
		}
	}
}
