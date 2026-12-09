#include "AudioListener.h"

#include "AudioModule.h"

#include "..\Scene\World.h"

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
}
