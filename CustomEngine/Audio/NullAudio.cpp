#include "AudioModule.h"

#include "..\Scene\WorldSnapshot.h"

#include <array>
#include <cmath>
#include <format>
#include <functional>
#include <memory>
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

			// The volumes and mutes of the groups, as the miniaudio module saves them.
			void SaveState(Json::Object& modules, const Scene::StateWriter&) const override
			{
				Json::Object state;
				state.push_back({ "groupVolumes", Json::Array(m_volumes.begin(), m_volumes.end()) });
				state.push_back({ "groupMuted", Json::Array(m_muted.begin(), m_muted.end()) });
				modules.push_back({ std::string(c_stateName), std::move(state) });
			}

			// Skips the listeners and sources that the miniaudio module saves, of which this one keeps nothing.
			std::function<void()> LoadState(const Json::Object& modules, const Scene::StateReader& moduleReader) override
			{
				const Json::Value* const value = Scene::StateReader::Find(modules, c_stateName);
				if (value == nullptr)
				{
					return {};
				}
				const Scene::StateReader reader = moduleReader.At(c_stateName);
				const Json::Object& state = moduleReader.Object(*value, c_stateName);
				const Json::Array& volumes = reader.Array(reader.Get(state, "groupVolumes"), c_audioGroupCount, "groupVolumes");
				const Json::Array& muted = reader.Array(reader.Get(state, "groupMuted"), c_audioGroupCount, "groupMuted");
				auto loaded = std::make_shared<std::pair<std::array<float, c_audioGroupCount>, std::array<bool, c_audioGroupCount>>>();
				for (size_t i = 0; i < c_audioGroupCount; i++)
				{
					loaded->first[i] = reader.Number<float>(volumes[i], "groupVolumes");
					if (!(loaded->first[i] >= 0.0f))
					{
						reader.Fail(std::format("the group volume {} is not a finite number from 0", loaded->first[i]));
					}
					loaded->second[i] = reader.Bool(muted[i], "groupMuted");
				}
				return [this, loaded]
					{
						m_volumes = loaded->first;
						m_muted = loaded->second;
					};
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

			static constexpr std::string_view c_stateName = "audio";

			std::array<float, c_audioGroupCount> m_volumes = { 1.0f, 1.0f };
			std::array<bool, c_audioGroupCount> m_muted = {};
		};
	}

	std::unique_ptr<AudioModule> CreateNullAudioModule(const std::filesystem::path&)
	{
		return std::make_unique<NullAudio>();
	}
}
