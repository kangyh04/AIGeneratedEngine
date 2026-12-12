#include "AudioListener.h"

#include "AudioModule.h"

#include "..\Scene\World.h"
#include "..\Scene\WorldSnapshot.h"

namespace Audio
{
	void AudioListener::Start()
	{
		AudioModule& audio = GetGameObject().GetLevel().GetWorld().GetModule<AudioModule>();
		audio.AddListener(*this);
		m_audio = &audio;
	}

	void AudioListener::OnDestroy()
	{
		if (m_audio != nullptr)
		{
			m_audio->RemoveListener(*this);
			m_audio = nullptr;
		}
	}

	// The audio module takes the listener back with its own state (AudioModule).
	void AudioListener::LoadState(const Json::Object&, const Scene::StateReader& reader)
	{
		m_audio = HasStarted() ? &reader.GetWorld().GetModule<AudioModule>() : nullptr;
	}
}
