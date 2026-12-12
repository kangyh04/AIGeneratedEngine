#include "ParticleSystem.h"

#include "ParticleModule.h"

#include "..\..\Scene\Level.h"
#include "..\..\Scene\World.h"
#include "..\..\Scene\WorldSnapshot.h"

namespace Particles
{
	namespace
	{
		constexpr size_t c_spawnNumbers = 3;	// The first slot, the count and the sequence of a SpawnStep in a snapshot.
	}

	void ParticleSystem::Start()
	{
		ParticleModule& particles = GetGameObject().GetLevel().GetWorld().GetModule<ParticleModule>();
		m_effect = particles.LoadEffect(effect);
		m_effectPath = effect;
		m_instance = particles.AddSystem(*this);
		m_module = &particles;
		if (m_playAtStart.value_or(playOnStart))
		{
			Particles::Play(m_emitter);
		}
	}

	void ParticleSystem::Restart(ParticleModule& particles, std::string_view path)
	{
		m_effect = particles.LoadEffect(path);
		m_effectPath = path;
		m_emitter = {};
		m_spawn = {};
		m_stepSeconds = 0.0f;
		if (m_playAtStart.value_or(playOnStart))
		{
			Particles::Play(m_emitter);
		}
	}

	void ParticleSystem::SaveState(Json::Object& state, const Scene::StateWriter&) const
	{
		state.push_back({ "playAtStart", m_playAtStart ? Json::Value(*m_playAtStart) : Json::Value() });
		if (m_module == nullptr)
		{
			return;
		}
		Json::Object emitter;
		emitter.push_back({ "playing", m_emitter.playing });
		emitter.push_back({ "time", m_emitter.time });
		emitter.push_back({ "rateCredit", m_emitter.rateCredit });
		emitter.push_back({ "nextBurst", m_emitter.nextBurst });
		emitter.push_back({ "head", m_emitter.head });
		emitter.push_back({ "sequence", m_emitter.sequence });
		state.push_back({ "effect", m_effectPath });
		state.push_back({ "fingerprint", m_effect->fingerprint });
		state.push_back({ "instance", m_instance });
		state.push_back({ "emitter", std::move(emitter) });
		state.push_back({ "spawn", Json::Array{ m_spawn.first, m_spawn.count, m_spawn.sequence } });
		state.push_back({ "stepSeconds", m_stepSeconds });
	}

	// The particle module takes the system back with its own state (ParticleModule).
	void ParticleSystem::LoadState(const Json::Object& state, const Scene::StateReader& reader)
	{
		if (const Json::Value* const playAtStart = Scene::StateReader::Find(state, "playAtStart"); playAtStart != nullptr && !playAtStart->IsNull())
		{
			m_playAtStart = reader.Bool(*playAtStart, "playAtStart");
		}
		if (!HasStarted())
		{
			return;
		}
		ParticleModule& particles = reader.GetWorld().GetModule<ParticleModule>();
		m_module = &particles;
		if (Scene::StateReader::Find(state, "instance") == nullptr)
		{
			m_instance = ParticleModule::c_noInstance;
			Restart(particles, effect);
			return;
		}
		m_instance = reader.GetNumber<uint64_t>(state, "instance");
		const std::string& path = reader.GetString(state, "effect");
		if (reader.GetNumber<uint64_t>(state, "fingerprint") != particles.LoadEffect(path)->fingerprint)
		{
			Restart(particles, effect);
			return;
		}
		m_effect = particles.LoadEffect(path);
		m_effectPath = path;
		const Scene::StateReader at = reader.At("emitter");
		const Json::Object& emitter = reader.GetChild(state, "emitter");
		m_emitter.playing = at.GetBool(emitter, "playing");
		m_emitter.time = at.GetNumber<float>(emitter, "time");
		m_emitter.rateCredit = at.GetNumber<float>(emitter, "rateCredit");
		m_emitter.nextBurst = at.GetNumber<size_t>(emitter, "nextBurst");
		m_emitter.head = at.GetNumber<uint32_t>(emitter, "head");
		m_emitter.sequence = at.GetNumber<uint32_t>(emitter, "sequence");
		if (m_emitter.nextBurst > m_effect->bursts.size() || m_emitter.head >= m_effect->maxParticles)
		{
			at.Fail(std::format("the next burst {} or the head {} is past the {} bursts or {} particles of the effect", m_emitter.nextBurst,
				m_emitter.head, m_effect->bursts.size(), m_effect->maxParticles));
		}
		const Json::Array& spawn = reader.Array(reader.Get(state, "spawn"), c_spawnNumbers, "spawn");
		m_spawn = { reader.Number<uint32_t>(spawn[0], "spawn"), reader.Number<uint32_t>(spawn[1], "spawn"), reader.Number<uint32_t>(spawn[2], "spawn") };
		m_stepSeconds = reader.GetNumber<float>(state, "stepSeconds");
	}

	// The world calls it also when Start threw before the system was added.
	void ParticleSystem::OnDestroy()
	{
		if (m_module != nullptr)
		{
			m_module->RemoveSystem(*this);
			m_module = nullptr;
		}
	}

	void ParticleSystem::Play()
	{
		if (m_module == nullptr)
		{
			m_playAtStart = true;
			return;
		}
		Particles::Play(m_emitter);
	}

	void ParticleSystem::Stop()
	{
		if (m_module == nullptr)
		{
			m_playAtStart = false;
			return;
		}
		m_emitter.playing = false;
	}

	bool ParticleSystem::IsPlaying() const
	{
		return m_emitter.playing;
	}
}
