#include "AudioSource.h"

#include "AudioModule.h"

#include "..\Scene\World.h"

namespace Audio
{
	void AudioSource::Start()
	{
		AudioModule& audio = GetGameObject().GetLevel().GetWorld().GetModule<AudioModule>();
		audio.AddSource(*this);
		m_audio = &audio;
		if (m_playAtStart.value_or(playOnStart))
		{
			audio.Play(*this);
		}
	}

	// The world calls it also when Start threw before the source was added.
	void AudioSource::OnDestroy()
	{
		if (m_audio != nullptr)
		{
			m_audio->RemoveSource(*this);
			m_audio = nullptr;
		}
	}

	void AudioSource::Play()
	{
		if (m_audio == nullptr)
		{
			m_playAtStart = true;
			return;
		}
		m_audio->Play(*this);
	}

	void AudioSource::Stop()
	{
		if (m_audio == nullptr)
		{
			m_playAtStart = false;
			return;
		}
		m_audio->Stop(*this);
	}

	bool AudioSource::IsPlaying() const
	{
		return m_audio != nullptr && m_audio->IsPlaying(*this);
	}
}
