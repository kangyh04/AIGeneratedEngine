#pragma once

#include "GameObject.h"

#include <memory>
#include <span>
#include <string>
#include <vector>

namespace Scene
{
	class World;

	// The game objects that are added to and removed from a World together. Owned by the World, and created by World::AddLevel or
	// LevelFile::Load.
	class Level
	{
	public:
		Level(const Level&) = delete;
		Level& operator=(const Level&) = delete;

		// The game object is a root and joins the updates with the next frame.
		GameObject* CreateGameObject(std::string name);

		std::span<const std::unique_ptr<GameObject>> GetGameObjects() const { return m_gameObjects; }
		World& GetWorld() const { return m_world; }

	private:
		friend class LevelFile;
		friend class World;
		friend class WorldSnapshot;

		explicit Level(World& world) : m_world(world) {}

		World& m_world;
		std::vector<std::unique_ptr<GameObject>> m_gameObjects;
		bool m_removeRequested = false;
		bool m_dying = false;	// Set by World while it deletes objects at the end of a frame.
	};
}
