#include "ParticleSystem.h"

#include "ParticleModule.h"

#include "..\..\Scene\Level.h"
#include "..\..\Scene\World.h"

namespace Particles
{
	void ParticleSystem::Start()
	{
		ParticleModule& particles = GetGameObject().GetLevel().GetWorld().GetModule<ParticleModule>();
		m_effect = particles.LoadEffect(effect);
		m_instance = particles.AddSystem(*this);
		m_module = &particles;
		if (m_playAtStart.value_or(playOnStart))
		{
			Particles::Play(m_emitter);
		}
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
