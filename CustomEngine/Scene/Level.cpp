#include "Level.h"

#include "World.h"

namespace Scene
{
	Level::Level(World& world) : m_world(world), m_number(++world.m_lastLevelNumber)
	{
	}

	GameObject* Level::CreateGameObject(std::string name)
	{
		// The constructor is private, which make_unique cannot call.
		m_gameObjects.push_back(std::unique_ptr<GameObject>(new GameObject(*this, std::move(name))));
		return m_gameObjects.back().get();
	}
}
