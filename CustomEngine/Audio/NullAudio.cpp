#include "AudioModule.h"

#include <array>
#include <cmath>
#include <format>
#include <stdexcept>

namespace Audio
{
	namespace
	{
		// Takes the place of the audio module without a device: sources load nothing and never play, so no listener is needed.
		class NullAudio final : public AudioModule
		{
		public:
			void SetGroupVolume(AudioGroup group, float volume) override
			{
				if (!(volume >= 0.0f) || !std::isfinite(volume))
				{
					throw std::invalid_argument(std::format("A mixer group cannot have the volume {}, which is not a finite number from 0.",
						volume));
				}
				m_volumes.at(static_cast<size_t>(group)) = volume;
			}

			float GetGroupVolume(AudioGroup group) const override
			{
				return m_volumes.at(static_cast<size_t>(group));
			}

			void SetGroupMuted(AudioGroup group, bool muted) override
			{
				m_muted.at(static_cast<size_t>(group)) = muted;
			}

			bool IsGroupMuted(AudioGroup group) const override
			{
				return m_muted.at(static_cast<size_t>(group));
			}

		private:
			void AddSource(AudioSource&) override {}
			void RemoveSource(AudioSource&) override {}
			void Play(AudioSource&) override {}
			void Stop(AudioSource&) override {}
			bool IsPlaying(const AudioSource&) const override
			{
				return false;
			}
			void AddListener(const AudioListener&) override {}
			void RemoveListener(const AudioListener&) override {}

			std::array<float, c_audioGroupCount> m_volumes = { 1.0f, 1.0f };
			std::array<bool, c_audioGroupCount> m_muted = {};
		};
	}

	std::unique_ptr<AudioModule> CreateNullAudioModule(const std::filesystem::path&)
	{
		return std::make_unique<NullAudio>();
	}
}
