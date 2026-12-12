#include "AudioSource.h"

#include "AudioModule.h"

#include "..\Scene\World.h"
#include "..\Scene\WorldSnapshot.h"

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

	void AudioSource::SaveState(Json::Object& state, const Scene::StateWriter&) const
	{
		state.push_back({ "playAtStart", m_playAtStart ? Json::Value(*m_playAtStart) : Json::Value() });
	}

	void AudioSource::LoadState(const Json::Object& state, const Scene::StateReader& reader)
	{
		m_audio = HasStarted() ? &reader.GetWorld().GetModule<AudioModule>() : nullptr;
		if (const Json::Value* const playAtStart = Scene::StateReader::Find(state, "playAtStart"); playAtStart != nullptr && !playAtStart->IsNull())
		{
			m_playAtStart = reader.Bool(*playAtStart, "playAtStart");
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
