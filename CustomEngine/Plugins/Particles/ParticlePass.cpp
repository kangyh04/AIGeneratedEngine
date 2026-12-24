#include "pch.h"
#include "ParticlePass.h"

#include "..\..\Common\Win32Helper.h"
#include "ParticleSystem.h"
#include "..\..\Scene\AssetPath.h"
#include "..\..\Sprites\SpriteOrder.h"

namespace CustomEngine
{
	namespace
	{
		constexpr Math::Vector3 c_right = { 1.0f, 0.0f, 0.0f };
		constexpr Math::Vector3 c_up = { 0.0f, 1.0f, 0.0f };
		constexpr Math::Vector3 c_forward = { 0.0f, 0.0f, -1.0f };	// The camera looks along -z of its rotation.

		struct LoadedShaders
		{
			std::vector<std::byte> spawn = ReadData(L"ParticleSpawnComputeShader.cso");
			std::vector<std::byte> simulate = ReadData(L"ParticleSimulateComputeShader.cso");
			std::vector<std::byte> sortKeys = ReadData(L"ParticleSortKeysComputeShader.cso");
			std::vector<std::byte> sortStep = ReadData(L"ParticleSortStepComputeShader.cso");
			std::vector<std::byte> mesh = ReadData(L"ParticleMeshShader.cso");
			std::vector<std::byte> shadowPixel = ReadData(L"ParticleShadowPixelShader.cso");
		};

		ParticlePipelines CreatePipelines(RHI::Device& device, RHI::Format renderTargetFormat, RHI::Format depthFormat, uint32_t sampleCount,
			RHI::Format shadowFormat, const RHI::DepthBias& shadowBias)
		{
			const LoadedShaders shaders;
			const std::vector<std::byte> pixelShader = ReadData(sampleCount > 1 ? L"ParticleMultisampledPixelShader.cso" : L"ParticlePixelShader.cso");
			return ParticlePipelines(device, { shaders.spawn, shaders.simulate, shaders.sortKeys, shaders.sortStep, shaders.mesh, pixelShader,
				shaders.shadowPixel }, renderTargetFormat, depthFormat, sampleCount, shadowFormat, shadowBias);
		}

		// The direction in world space along which x or y of the projection of the matrix grows: the first or second column of a view
		// times a perspective or parallel projection without skew.
		Math::Vector3 ProjectionAxis(const Math::Matrix4x4& viewProjection, int column)
		{
			return Math::Normalize(Math::Vector3{ viewProjection.m[0][column], viewProjection.m[1][column], viewProjection.m[2][column] });
		}

		// The random values of a system differ from those of the systems started just before and after it.
		uint32_t Seed(uint64_t instance)
		{
			return static_cast<uint32_t>(instance) ^ static_cast<uint32_t>(instance >> 32);
		}
	}

	ParticlePass::ParticlePass(RHI::Device& device, RHI::Format renderTargetFormat, RHI::Format depthFormat, uint32_t sampleCount,
		RHI::Format shadowFormat, const RHI::DepthBias& shadowBias, std::filesystem::path assetRoot) :
		m_device(device),
		m_assetRoot(std::move(assetRoot)),
		m_pipelines(CreatePipelines(device, renderTargetFormat, depthFormat, sampleCount, shadowFormat, shadowBias)),
		m_meshes(device)
	{
	}

	std::unique_ptr<WorldPass> CreateParticlePass(RHI::Device& device, RHI::Format renderTargetFormat, RHI::Format depthFormat,
		uint32_t sampleCount, RHI::Format shadowFormat, const RHI::DepthBias& shadowBias, const std::filesystem::path& assetRoot)
	{
		return std::make_unique<ParticlePass>(device, renderTargetFormat, depthFormat, sampleCount, shadowFormat, shadowBias, assetRoot);
	}

	void ParticlePass::Preload(const Scene::Level& level)
	{
		for (const std::unique_ptr<Scene::GameObject>& gameObject : level.GetGameObjects())
		{
			for (const std::unique_ptr<Scene::Component>& component : gameObject->GetComponents())
			{
				const Particles::ParticleSystem* const system = dynamic_cast<const Particles::ParticleSystem*>(component.get());
				if (system == nullptr)
				{
					continue;
				}
				if (system->GetEffect() != nullptr)
				{
					GetEffect(system->GetEffect(), system->GetEffectPath());
				}
				// A system that did not start has the effect that Start will get. The game can still set an empty one before that.
				else if (!system->effect.empty())
				{
					GetEffect(level.GetWorld().GetModule<Particles::ParticleModule>().LoadEffect(system->effect), system->effect);
				}
			}
		}
	}

	// shortcut: every frame walks all game objects and casts their components to find the systems; keep a list that the components
	// register in when scenes grow to many game objects.
	void ParticlePass::Update(RHI::CommandList& commandList, const Scene::World& world, const Scene::Camera& camera)
	{
		for (auto& [number, instance] : m_instances)
		{
			instance.inWorld = false;
		}
		m_draws.clear();
		m_colliders.clear();
		Particles::CollectColliders(world, m_colliders);

		const Math::Vector3 cameraForward = Math::Rotate(c_forward, camera.rotation);
		commandList.BeginEvent("Move particles");
		uint32_t sequence = 0;
		for (const std::unique_ptr<Scene::Level>& level : world.GetLevels())
		{
			for (const std::unique_ptr<Scene::GameObject>& gameObject : level->GetGameObjects())
			{
				for (const std::unique_ptr<Scene::Component>& component : gameObject->GetComponents())
				{
					const Particles::ParticleSystem* const system = dynamic_cast<const Particles::ParticleSystem*>(component.get());
					if (system == nullptr || system->GetEffect() == nullptr)
					{
						continue;
					}
					auto found = m_instances.find(system->GetInstance());
					if (found == m_instances.end())
					{
						const LoadedEffect& effect = GetEffect(system->GetEffect(), system->GetEffectPath());
						std::span<const std::byte> start;
						if (m_replacement)
						{
							if (const auto replaced = m_replacement->find(system->GetInstance()); replaced != m_replacement->end())
							{
								start = replaced->second;
							}
						}
						auto particles = std::make_unique<ParticleInstance>(m_device, system->GetEffect(),
							std::format("Particles of {}", gameObject->name).c_str(), start);
						found = m_instances.emplace(system->GetInstance(), Instance{ std::move(particles), &effect, false }).first;
					}
					Instance& instance = found->second;
					instance.inWorld = true;
					if (!Scene::World::CanTick(*system))
					{
						instance.emitterPosition.reset();
						continue;
					}

					const Math::Matrix4x4 emitter = gameObject->transform.GetWorldMatrix();
					const Math::Vector3 position = { emitter.m[3][0], emitter.m[3][1], emitter.m[3][2] };
					m_nearest.clear();
					m_frameColliders.clear();
					if (instance.effect->effect->collision)
					{
						Particles::SelectNearest(m_colliders, position, m_nearest);
						for (const Particles::Collider& collider : m_nearest)
						{
							m_frameColliders.push_back({ collider.shape, collider.mesh != nullptr ? &m_meshes.Get(*collider.mesh) : nullptr });
						}
					}
					instance.particles->Update(commandList, m_pipelines, { system->GetSpawn(), system->GetStepSeconds(), Seed(system->GetInstance()),
						emitter, camera.position, cameraForward, m_frameColliders,
						Particles::EmitterMove(instance.emitterPosition, position, system->GetStepSeconds()) }, *instance.effect->lifetimeSamples);
					instance.emitterPosition = position;
					m_draws.push_back({ &instance, Math::Dot(position - camera.position, cameraForward), sequence++ });
				}
			}
		}
		commandList.EndEvent();
		std::erase_if(m_instances, [](const auto& entry) { return !entry.second.inWorld; });
		m_replacement.reset();
		m_updated = true;
	}

	Particles::GpuParticleBytes ParticlePass::ReadParticles() const
	{
		if (m_replacement)
		{
			return *m_replacement;
		}
		Particles::GpuParticleBytes particles;
		for (const auto& [number, instance] : m_instances)
		{
			particles.emplace(number, m_device.ReadBuffer(instance.particles->GetParticles()));
		}
		return particles;
	}

	// The instances, also those of systems with the same numbers and effects as in the snapshot, hold the particles of before.
	void ParticlePass::ReplaceParticles(Particles::GpuParticleBytes particles)
	{
		m_instances.clear();
		m_draws.clear();
		m_replacement = std::move(particles);
	}

	void ParticlePass::DrawShadows(RHI::CommandList& commandList, const Math::Matrix4x4& viewProjection)
	{
		RequireUpdate("DrawShadows");
		const ParticleView view = { viewProjection, ProjectionAxis(viewProjection, 0), ProjectionAxis(viewProjection, 1), nullptr, 0.0f, 0.0f };
		for (const DrawItem& draw : m_draws)
		{
			const LoadedEffect& effect = *draw.instance->effect;
			if (effect.effect->castShadows)
			{
				draw.instance->particles->DrawShadow(commandList, m_pipelines, view, *effect.lifetimeSamples, *effect.texture->texture);
			}
		}
	}

	void ParticlePass::Draw(RHI::CommandList& commandList, const Math::Matrix4x4& viewProjection, const Scene::Camera& camera,
		const RHI::DepthBuffer& depthBuffer)
	{
		RequireUpdate("Draw");
		Sprites::SortFarToNear(std::span(m_draws));
		const ParticleView view = { viewProjection, Math::Rotate(c_right, camera.rotation), Math::Rotate(c_up, camera.rotation), &depthBuffer,
			camera.nearZ, camera.farZ };
		commandList.BeginEvent("Draw particles");
		for (const DrawItem& draw : m_draws)
		{
			const LoadedEffect& effect = *draw.instance->effect;
			draw.instance->particles->Draw(commandList, m_pipelines, view, *effect.lifetimeSamples, *effect.texture->texture);
		}
		commandList.EndEvent();
		m_updated = false;
	}

	void ParticlePass::RequireUpdate(const char* caller) const
	{
		if (!m_updated)
		{
			throw std::logic_error(std::format("ParticlePass::{} needs an Update before it in the frame.", caller));
		}
	}

	const ParticlePass::LoadedEffect& ParticlePass::GetEffect(const std::shared_ptr<const Particles::ParticleEffect>& effect,
		const std::string& path)
	{
		if (const auto found = m_effects.find(effect.get()); found != m_effects.end())
		{
			return found->second;
		}
		auto texture = m_textures.find(effect->texture);
		if (texture == m_textures.end())
		{
			texture = m_textures.emplace(effect->texture, LoadImageTexture(m_device, m_assetRoot, effect->texture)).first;
		}
		if (texture->second.frameInSlice && texture->second.sliceCount != effect->sheetColumns * effect->sheetRows)
		{
			throw std::runtime_error(std::format("The particle effect {} has a sheet of {} x {} frames, but the texture {} has {} slices: it was "
				"made with another grid.", path, effect->sheetColumns, effect->sheetRows, effect->texture,
				texture->second.sliceCount));
		}
		LoadedEffect loaded = { effect, CreateLifetimeBuffer(m_device, *effect, "Particle lifetime samples"), &texture->second };
		return m_effects.emplace(effect.get(), std::move(loaded)).first->second;
	}
}
