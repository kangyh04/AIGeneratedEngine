#include "ParticleModule.h"

#include "ParticleSystem.h"

#include "..\..\Animation\JsonNode.h"
#include "..\..\Scene\AssetPath.h"
#include "..\..\Scene\World.h"

#include <algorithm>
#include <format>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace Particles
{
	namespace
	{
		std::string Utf8(const std::filesystem::path& path)
		{
			const std::u8string text = path.u8string();
			return std::string(text.begin(), text.end());
		}

		class WorldParticles final : public ParticleModule
		{
		public:
			explicit WorldParticles(std::filesystem::path assetRoot) :
				m_assetRoot(std::move(assetRoot))
			{
			}

			std::shared_ptr<const ParticleEffect> LoadEffect(std::string_view path) override
			{
				auto found = m_effects.find(path);
				if (found == m_effects.end())
				{
					const std::filesystem::path file = Scene::AssetFilePath(m_assetRoot, path);
					const std::vector<std::byte> text = Animation::ReadJsonFile(file, "particle effect");
					std::shared_ptr<const ParticleEffect> effect = ParticleEffect::Load(
						std::string_view(reinterpret_cast<const char*>(text.data()), text.size()), std::format("Particle effect file {}", Utf8(file)));
					found = m_effects.emplace(std::string(path), std::move(effect)).first;
				}
				return found->second;
			}

			void Animate(float deltaSeconds) override
			{
				for (ParticleSystem* const system : m_systems)
				{
					StepSystem(*system, deltaSeconds);
				}
			}

		private:
			uint64_t AddSystem(ParticleSystem& system) override
			{
				m_systems.push_back(&system);
				return m_nextInstance++;
			}

			void RemoveSystem(ParticleSystem& system) override
			{
				std::erase(m_systems, &system);
			}

			const std::filesystem::path m_assetRoot;
			std::map<std::string, std::shared_ptr<const ParticleEffect>, std::less<>> m_effects;	// By asset path.
			std::vector<ParticleSystem*> m_systems;	// In the order they started.
			uint64_t m_nextInstance = 0;
		};
	}

	void ParticleModule::StepSystem(ParticleSystem& system, float deltaSeconds)
	{
		if (Scene::World::CanTick(system))
		{
			system.m_spawn = Advance(*system.m_effect, system.m_emitter, deltaSeconds);
			system.m_stepSeconds = deltaSeconds;
		}
		else
		{
			system.m_spawn = { system.m_emitter.head, 0, system.m_emitter.sequence };
			system.m_stepSeconds = 0.0f;
		}
	}

	std::unique_ptr<ParticleModule> CreateParticleModule(std::filesystem::path assetRoot)
	{
		return std::make_unique<WorldParticles>(std::move(assetRoot));
	}
}
