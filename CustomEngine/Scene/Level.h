#pragma once

#include "GameObject.h"

#include <cstdint>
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

		// Above 0 and larger than that of every level created for the world before, also of those that are gone, so that a module can
		// tell which levels it has not seen. Not saved.
		uint64_t GetNumber() const { return m_number; }

	private:
		friend class LevelFile;
		friend class World;
		friend class WorldSnapshot;

		explicit Level(World& world);

		World& m_world;
		const uint64_t m_number;
		std::vector<std::unique_ptr<GameObject>> m_gameObjects;
		bool m_removeRequested = false;
		bool m_dying = false;	// Set by World while it deletes objects at the end of a frame.
	};
}
