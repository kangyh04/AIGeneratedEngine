#include "ParticleModule.h"

#include "ParticleSystem.h"

#include "..\..\Animation\JsonNode.h"
#include "..\..\Common\Base64.h"
#include "..\..\Renderer\GraphicsModule.h"
#include "..\..\Renderer\WorldPass.h"
#include "..\..\Scene\AssetPath.h"
#include "..\..\Scene\World.h"
#include "..\..\Scene\WorldSnapshot.h"

#include <algorithm>
#include <cassert>
#include <format>
#include <functional>
#include <map>
#include <optional>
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

		// What the graphics module of the world keeps of the particles, or nullptr without a GPU.
		GpuParticles* FindGpuParticles(const Scene::World& world)
		{
			for (const std::unique_ptr<Scene::Module>& module : world.GetModules())
			{
				if (const CustomEngine::GraphicsModule* const graphics = dynamic_cast<const CustomEngine::GraphicsModule*>(module.get()))
				{
					for (const std::unique_ptr<CustomEngine::WorldPass>& pass : graphics->GetWorldPasses())
					{
						if (GpuParticles* const particles = dynamic_cast<GpuParticles*>(pass.get()))
						{
							return particles;
						}
					}
				}
			}
			return nullptr;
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

			// The order of the systems, in which they step, the number of the next one and, with a GPU, the particles of the systems
			// in base64 with the fingerprint of their effect; the systems keep their emitters and numbers.
			void SaveState(Json::Object& modules, const Scene::StateWriter& writer) const override
			{
				Json::Array systems;
				for (const ParticleSystem* const system : m_systems)
				{
					systems.push_back(writer.Reference(system));
				}
				Json::Object state;
				state.push_back({ "systems", std::move(systems) });
				state.push_back({ "nextInstance", m_nextInstance });
				if (const GpuParticles* const gpu = FindGpuParticles(writer.GetWorld()))
				{
					const GpuParticleBytes particles = gpu->ReadParticles();
					Json::Array saved;
					for (const ParticleSystem* const system : m_systems)
					{
						const auto found = particles.find(system->GetInstance());
						if (found == particles.end())
						{
							continue;
						}
						Json::Object entry;
						entry.push_back({ "system", writer.Reference(system) });
						entry.push_back({ "fingerprint", system->GetEffect()->fingerprint });
						entry.push_back({ "particleBytes", c_gpuParticleBytes });
						entry.push_back({ "count", found->second.size() / c_gpuParticleBytes });
						entry.push_back({ "data", Common::EncodeBase64(found->second) });
						saved.push_back(std::move(entry));
					}
					state.push_back({ "gpuParticles", std::move(saved) });
				}
				modules.push_back({ std::string(c_stateName), std::move(state) });
			}

			// A system that the snapshot started over without its number keeps its place in the list, or, when the list leaves it out,
			// comes after the others as a system that starts does; either way it takes the next free number once the snapshot is in place.
			std::function<void()> LoadState(const Json::Object& modules, const Scene::StateReader& moduleReader) override
			{
				const Json::Value* const value = Scene::StateReader::Find(modules, c_stateName);
				const Scene::StateReader reader = moduleReader.At(c_stateName);
				const Json::Object empty;
				const Json::Object& state = value != nullptr ? moduleReader.Object(*value, c_stateName) : empty;
				const auto unnumbered = [](const ParticleSystem& system) { return system.GetInstance() == c_noInstance; };
				std::vector<ParticleSystem*> systems = reader.GetStartedList<ParticleSystem>(state, "systems", unnumbered);
				const uint64_t nextInstance = value != nullptr ? reader.GetNumber<uint64_t>(state, "nextInstance") : 0;
				const size_t restarted = static_cast<size_t>(std::ranges::count_if(systems,
					[&](const ParticleSystem* system) { return unnumbered(*system); }));
				if (restarted > c_noInstance - nextInstance)
				{
					reader.Fail(std::format("the next number {} leaves no numbers for the {} systems that start over", nextInstance, restarted));
				}
				for (size_t i = 0; i < systems.size(); i++)
				{
					if (unnumbered(*systems[i]))
					{
						continue;
					}
					if (systems[i]->GetInstance() >= nextInstance || std::ranges::any_of(systems.begin(), systems.begin() + static_cast<ptrdiff_t>(i),
						[&](const ParticleSystem* other) { return other->GetInstance() == systems[i]->GetInstance(); }))
					{
						reader.Fail(std::format("the system of the game object \"{}\" has the number {}, which another has or is not below {}",
							systems[i]->GetGameObject().name, systems[i]->GetInstance(), nextInstance));
					}
				}
				GpuParticleBytes particles = ReadGpuParticles(state, reader);
				return [this, systems = std::move(systems), nextInstance, particles = std::move(particles), &world = reader.GetWorld()]
					{
						if (GpuParticles* const gpu = FindGpuParticles(world))
						{
							gpu->ReplaceParticles(particles);
						}
						assert(m_systems.empty() && "the systems of the levels that a load replaces are removed first");
						m_systems = systems;
						m_nextInstance = nextInstance;
						for (ParticleSystem* const system : m_systems)
						{
							if (system->GetInstance() == c_noInstance)
							{
								SetInstance(*system, m_nextInstance++);
							}
						}
					};
			}

		private:
			static constexpr std::string_view c_stateName = "particles";

			// The particles of the systems that kept their number and the fingerprint of their effect. Those of a system that started
			// over or left the snapshot are left out, as are those of all systems without "gpuParticles", saved without a GPU.
			static GpuParticleBytes ReadGpuParticles(const Json::Object& state, const Scene::StateReader& moduleReader)
			{
				GpuParticleBytes particles;
				const Json::Value* const value = Scene::StateReader::Find(state, "gpuParticles");
				if (value == nullptr)
				{
					return particles;
				}
				const Scene::StateReader reader = moduleReader.At("gpuParticles");
				const Json::Array& entries = moduleReader.Array(*value, "gpuParticles");
				for (size_t i = 0; i < entries.size(); i++)
				{
					const Scene::StateReader at = reader.At(std::format("[{}]", i));
					const Json::Object& entry = reader.Object(entries[i], "entry");
					const ParticleSystem* const system = at.GetReference<ParticleSystem>(entry, "system");
					if (system == nullptr || system->GetInstance() == c_noInstance || system->GetEffect() == nullptr ||
						system->GetEffect()->fingerprint != at.GetNumber<uint64_t>(entry, "fingerprint"))
					{
						continue;
					}
					const uint32_t particleBytes = at.GetNumber<uint32_t>(entry, "particleBytes");
					const uint32_t count = at.GetNumber<uint32_t>(entry, "count");
					if (particleBytes != c_gpuParticleBytes || count != system->GetEffect()->maxParticles)
					{
						at.Fail(std::format("the particles are {} of {} bytes instead of the {} of {} bytes of the effect", count, particleBytes,
							system->GetEffect()->maxParticles, c_gpuParticleBytes));
					}
					std::optional<std::vector<std::byte>> data = Common::DecodeBase64(at.GetString(entry, "data"));
					if (!data || data->size() != size_t{ count } * particleBytes)
					{
						at.Fail(data ? std::format("\"data\" has {} bytes instead of {}", data->size(), size_t{ count } * particleBytes) :
							"\"data\" is not base64");
					}
					if (!particles.emplace(system->GetInstance(), std::move(*data)).second)
					{
						at.Fail(std::format("the particles of the system of the game object \"{}\" are there twice", system->GetGameObject().name));
					}
				}
				return particles;
			}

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

	void ParticleModule::SetInstance(ParticleSystem& system, uint64_t instance)
	{
		system.m_instance = instance;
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
