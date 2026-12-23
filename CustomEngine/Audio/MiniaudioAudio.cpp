#include "AudioListener.h"
#include "AudioModule.h"
#include "AudioSource.h"
#include "MiniaudioOffline.h"

#include "..\Math\Matrix4x4.h"
#include "..\Scene\AssetPath.h"
#include "..\Scene\WorldSnapshot.h"

#include "..\..\ThirdParty\miniaudio\miniaudio.h"

#include <algorithm>
#include <array>
#include <cassert>
#include <cmath>
#include <format>
#include <functional>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace Audio
{
	namespace
	{
		// Groups only mix sounds that are spatialized already, and keep their pitch, which would otherwise go through one more
		// resampler.
		constexpr ma_uint32 c_groupFlags = MA_SOUND_FLAG_NO_SPATIALIZATION | MA_SOUND_FLAG_NO_PITCH;

		// The doppler ratio of miniaudio divides by the speed of sound less the doppler factor times the speed of the source toward
		// the listener (ma_doppler_pitch), which a jump between two frames can bring to 0: speeds stay within this share of it.
		constexpr float c_maxSpeedShare = 0.5f;

		std::string Describe(ma_result result)
		{
			return std::format("{} (miniaudio result {})", ma_result_description(result), static_cast<int>(result));
		}

		// False for NaN.
		bool IsVolume(float volume)
		{
			return volume >= 0.0f && std::isfinite(volume);
		}

		struct EngineDeleter
		{
			void operator()(ma_engine* engine) const noexcept
			{
				ma_engine_uninit(engine);
				delete engine;
			}
		};

		// Also of groups, whose uninit is that of sounds. It returns once the audio thread no longer reads the sound (section 7.2,
		// "Thread Safety and Locking", of the miniaudio documentation) and, for a stream, once its decoding jobs are done (6.2.3).
		struct SoundDeleter
		{
			void operator()(ma_sound* sound) const noexcept
			{
				ma_sound_uninit(sound);
				delete sound;
			}
		};

		using EnginePointer = std::unique_ptr<ma_engine, EngineDeleter>;
		using SoundPointer = std::unique_ptr<ma_sound, SoundDeleter>;

		// The sound of a source and what EndUpdate keeps of it between frames.
		struct Sound
		{
			SoundPointer sound;
			bool held = false;							// Plays, but stopped where it is while the game object is inactive.
			std::optional<Math::Vector3> position;		// Of a spatial source in the last EndUpdate, if its game object was active.
		};

		// The axes and the position of the active listener in the world, in which miniaudio places the sources relative to it: +x to
		// the right, +y up and -z ahead, as the axes of its game object face (miniaudio.h, "the engine's coordinate system").
		struct ListenerFrame
		{
			Math::Vector3 position;
			Math::Vector3 right;
			Math::Vector3 up;
			Math::Vector3 forward;

			Math::Vector3 ToListener(const Math::Vector3& direction) const
			{
				return { Math::Dot(direction, right), Math::Dot(direction, up), -Math::Dot(direction, forward) };
			}
		};

		Math::Vector3 WorldPosition(const Scene::GameObject& gameObject)
		{
			return Math::TransformPoint({ 0.0f, 0.0f, 0.0f }, gameObject.transform.GetWorldMatrix());
		}

		// The forward and the up of a scaled or sheared transform need not be at right angles, so up is made so from forward.
		ListenerFrame MakeListenerFrame(const AudioListener& listener)
		{
			const Math::Matrix4x4 world = listener.GetGameObject().transform.GetWorldMatrix();
			const Math::Vector3 forward = Math::Normalize(Math::TransformDirection({ 0.0f, 0.0f, -1.0f }, world));
			const Math::Vector3 right = Math::Normalize(Math::Cross(forward, Math::TransformDirection({ 0.0f, 1.0f, 0.0f }, world)));
			return { Math::TransformPoint({ 0.0f, 0.0f, 0.0f }, world), right, Math::Cross(right, forward), forward };
		}

		Math::Vector3 LimitSpeed(const Math::Vector3& velocity, float maxSpeed)
		{
			const float speed = Math::Length(velocity);
			return speed > maxSpeed ? velocity * (maxSpeed / speed) : velocity;
		}

		// `failure` and `advice` go before and after the reason in the message of the exception.
		EnginePointer StartEngine(const ma_engine_config& config, std::string_view failure, std::string_view advice)
		{
			auto engine = std::make_unique<ma_engine>();
			const ma_result result = ma_engine_init(&config, engine.get());
			if (result != MA_SUCCESS)
			{
				throw std::runtime_error(std::format("{}: {}.{}", failure, Describe(result), advice));
			}
			return EnginePointer(engine.release());
		}

		// Every call into miniaudio is on the thread of the world. The setters of volume, pitch, looping, playing state, seek target,
		// distances, rolloff, doppler factor and positioning only store atomics that the audio thread reads when it next mixes
		// (ma_engine_node_set_volume, ma_sound_set_pitch, ma_data_source_set_looping, ma_node_set_state, ma_sound_seek_to_pcm_frame,
		// ma_spatializer_set_min_distance, _max_distance, _rolloff, _doppler_factor, _positioning), and those of positions and
		// velocities copy them under a spin lock that the audio thread takes only to copy them too (ma_atomic_vec3f_set), so they
		// never wait for mixing. That of the world up of the listener writes it unguarded (ma_spatializer_listener_set_world_up), so
		// the sources are placed relative to the listener here, which also turns them with its roll.
		class Miniaudio final : public AudioModule
		{
		public:
			Miniaudio(const std::filesystem::path& assetRoot, EnginePointer engine) :
				m_assetRoot(assetRoot),
				m_engine(std::move(engine)),
				m_speedOfSound(ma_spatializer_listener_get_speed_of_sound(&m_engine->listeners[0]))
			{
				for (SoundPointer& group : m_groups)
				{
					auto sound = std::make_unique<ma_sound>();
					const ma_result result = ma_sound_group_init(m_engine.get(), c_groupFlags, nullptr, sound.get());
					if (result != MA_SUCCESS)
					{
						throw std::runtime_error(std::format("The audio module cannot create a mixer group: {}.", Describe(result)));
					}
					group.reset(sound.release());
				}
			}

			void SetGroupVolume(AudioGroup group, float volume) override
			{
				if (!IsVolume(volume))
				{
					throw std::invalid_argument(std::format("A mixer group cannot have the volume {}, which is not a finite number from 0.",
						volume));
				}
				m_groupVolumes.at(static_cast<size_t>(group)) = volume;
				UpdateGroup(group);
			}

			float GetGroupVolume(AudioGroup group) const override
			{
				return m_groupVolumes.at(static_cast<size_t>(group));
			}

			void SetGroupMuted(AudioGroup group, bool muted) override
			{
				m_groupMuted.at(static_cast<size_t>(group)) = muted;
				UpdateGroup(group);
			}

			bool IsGroupMuted(AudioGroup group) const override
			{
				return m_groupMuted.at(static_cast<size_t>(group));
			}

			// Keeps the time of the frame for EndUpdate, which has none.
			void Animate(float deltaSeconds) override
			{
				m_frameSeconds = deltaSeconds;
			}

			void EndUpdate() override
			{
				const AudioListener* const listener = FindListener();
				std::optional<ListenerFrame> frame;
				if (listener != nullptr)
				{
					frame = MakeListenerFrame(*listener);
					const Math::Vector3 velocity = listener == m_lastListener ? Velocity(frame->position, m_lastListenerPosition) :
						Math::Vector3{ 0.0f, 0.0f, 0.0f };
					const Math::Vector3 heard = frame->ToListener(LimitSpeed(velocity, m_speedOfSound * c_maxSpeedShare));
					ma_engine_listener_set_velocity(m_engine.get(), 0, heard.x, heard.y, heard.z);
					m_lastListenerPosition = frame->position;
				}
				m_lastListener = listener;

				for (auto& [source, sound] : m_sounds)
				{
					CheckProperties(*source);
					SetProperties(*source, *sound.sound);
					const bool active = IsActive(*source);
					if (!active && !sound.held && PlaysNow(*sound.sound))
					{
						ma_sound_stop(sound.sound.get());
						sound.held = true;
					}
					else if (active && sound.held)
					{
						Start(*source, *sound.sound);
						sound.held = false;
					}
					if (!source->spatial || !active)
					{
						sound.position.reset();
						continue;
					}
					const Math::Vector3 position = WorldPosition(source->GetGameObject());
					const Math::Vector3 velocity = sound.position ? Velocity(position, *sound.position) : Math::Vector3{ 0.0f, 0.0f, 0.0f };
					sound.position = position;
					if (!frame)
					{
						if (PlaysNow(*sound.sound))
						{
							Fail(*source, "it is spatial and plays while no AudioListener is active");
						}
						continue;
					}
					Place(*source, *sound.sound, *frame, velocity);
				}
			}

			// The volumes and mutes of the groups, the order of the listeners, which picks the active one, and whether each source plays
			// and where in its clip. A source that plays starts again in the next EndUpdate, as one held while its game object was
			// inactive does, so that loading needs nothing of the device that can fail. The velocities that the doppler effect takes
			// from the positions of the last frame are not saved: they start at 0.
			// shortcut: the position is that of the decoder, which reads ahead of what is heard by up to the cache of the sound, so a
			// load skips that much; save the frames that the mix played instead if the skip is heard.
			void SaveState(Json::Object& modules, const Scene::StateWriter& writer) const override
			{
				std::vector<std::pair<uint64_t, Json::Object>> sources;
				for (const auto& [source, sound] : m_sounds)
				{
					ma_uint64 cursor = 0;
					const ma_result result = ma_sound_get_cursor_in_pcm_frames(sound.sound.get(), &cursor);
					if (result != MA_SUCCESS)
					{
						Fail(*source, std::format("the position in the clip cannot be read: {}", Describe(result)));
					}
					Json::Value id = writer.Reference(source);
					const uint64_t number = *id.AsNumber<uint64_t>();
					Json::Object entry;
					entry.push_back({ "source", std::move(id) });
					entry.push_back({ "playing", sound.held || PlaysNow(*sound.sound) });
					entry.push_back({ "cursor", static_cast<uint64_t>(cursor) });
					sources.emplace_back(number, std::move(entry));
				}
				// By id, as the map of the sounds has no order.
				std::ranges::sort(sources, {}, &std::pair<uint64_t, Json::Object>::first);
				Json::Array sourceStates;
				for (auto& [id, entry] : sources)
				{
					sourceStates.push_back(std::move(entry));
				}
				Json::Array listeners;
				for (const AudioListener* const listener : m_listeners)
				{
					listeners.push_back(writer.Reference(listener));
				}
				Json::Object state;
				state.push_back({ "groupVolumes", Json::Array(m_groupVolumes.begin(), m_groupVolumes.end()) });
				state.push_back({ "groupMuted", Json::Array(m_groupMuted.begin(), m_groupMuted.end()) });
				state.push_back({ "listeners", std::move(listeners) });
				state.push_back({ "sources", std::move(sourceStates) });
				modules.push_back({ std::string(c_stateName), std::move(state) });
			}

			std::function<void()> LoadState(const Json::Object& modules, const Scene::StateReader& moduleReader) override
			{
				const Json::Value* const value = Scene::StateReader::Find(modules, c_stateName);
				const Scene::StateReader reader = moduleReader.At(c_stateName);
				const Json::Object empty;
				const Json::Object& state = value != nullptr ? moduleReader.Object(*value, c_stateName) : empty;
				auto loaded = std::make_shared<LoadedState>();
				loaded->groupVolumes = m_groupVolumes;
				loaded->groupMuted = m_groupMuted;
				if (value != nullptr)
				{
					const Json::Array& volumes = reader.Array(reader.Get(state, "groupVolumes"), c_audioGroupCount, "groupVolumes");
					const Json::Array& muted = reader.Array(reader.Get(state, "groupMuted"), c_audioGroupCount, "groupMuted");
					for (size_t i = 0; i < c_audioGroupCount; i++)
					{
						loaded->groupVolumes[i] = reader.Number<float>(volumes[i], "groupVolumes");
						if (!IsVolume(loaded->groupVolumes[i]))
						{
							reader.Fail(std::format("the group volume {} is not a finite number from 0", loaded->groupVolumes[i]));
						}
						loaded->groupMuted[i] = reader.Bool(muted[i], "groupMuted");
					}
				}
				// A snapshot of the null module has no listeners and sources: they start in the order of the world, and silent.
				const std::vector<AudioListener*> listeners = Scene::StateReader::Find(state, "listeners") != nullptr ?
					reader.GetStartedList<AudioListener>(state, "listeners") : reader.GetStarted<AudioListener>();
				loaded->listeners.assign(listeners.begin(), listeners.end());
				if (const Json::Value* const sources = Scene::StateReader::Find(state, "sources"))
				{
					const Json::Array& entries = reader.Array(*sources, "sources");
					for (size_t i = 0; i < entries.size(); i++)
					{
						const Scene::StateReader at = reader.At(std::format("sources[{}]", i));
						const Json::Object& entry = at.Object(entries[i], "source");
						const AudioSource* const source = at.GetReference<AudioSource>(entry, "source");
						if (source == nullptr)
						{
							continue;
						}
						if (!source->HasStarted() || loaded->sounds.contains(source))
						{
							at.Fail("the source did not start or is in the list before");
						}
						Sound sound = { LoadSound(*source) };
						const ma_result seek = ma_sound_seek_to_pcm_frame(sound.sound.get(), at.GetNumber<uint64_t>(entry, "cursor"));
						if (seek != MA_SUCCESS)
						{
							Fail(*source, std::format("the clip cannot play from where it was saved: {}", Describe(seek)));
						}
						sound.held = at.GetBool(entry, "playing");
						loaded->sounds.emplace(source, std::move(sound));
					}
				}
				for (const AudioSource* const source : reader.GetStarted<AudioSource>())
				{
					if (!loaded->sounds.contains(source))
					{
						loaded->sounds.emplace(source, Sound{ LoadSound(*source) });
					}
				}
				return [this, loaded]
					{
						assert(m_sounds.empty() && m_listeners.empty() && "the sources and listeners of the levels that a load replaces are removed first");
						m_sounds = std::move(loaded->sounds);
						m_listeners = std::move(loaded->listeners);
						m_lastListener = nullptr;
						m_groupVolumes = loaded->groupVolumes;
						m_groupMuted = loaded->groupMuted;
						UpdateGroup(AudioGroup::Effects);
						UpdateGroup(AudioGroup::Music);
					};
			}

			// Throws std::invalid_argument for a module with a device, which mixes on its own thread.
			void MixOffline(std::span<float> frames)
			{
				const ma_uint32 channels = ma_engine_get_channels(m_engine.get());
				if (ma_engine_get_device(m_engine.get()) != nullptr || frames.size() % channels != 0)
				{
					throw std::invalid_argument("Only a module without a device mixes whole frames on request.");
				}
				const ma_uint64 frameCount = frames.size() / channels;
				ma_uint64 framesRead = 0;
				const ma_result result = ma_engine_read_pcm_frames(m_engine.get(), frames.data(), frameCount, &framesRead);
				if (result != MA_SUCCESS || framesRead != frameCount)
				{
					throw std::runtime_error(std::format("The audio module mixed {} of {} frames: {}.", framesRead, frameCount, Describe(result)));
				}
			}

		private:
			[[noreturn]] static void Fail(const AudioSource& source, std::string_view message)
			{
				throw std::runtime_error(std::format("The AudioSource of the game object \"{}\" with the clip \"{}\": {}.",
					source.GetGameObject().name, source.clip, message));
			}

			static void CheckProperties(const AudioSource& source)
			{
				if (!IsVolume(source.volume))
				{
					Fail(source, std::format("the volume {} is not a finite number from 0", source.volume));
				}
				if (!(source.pitch > 0.0f) || !std::isfinite(source.pitch))
				{
					Fail(source, std::format("the pitch {} is not a finite number above 0", source.pitch));
				}
				if (!(source.minDistance > 0.0f) || !std::isfinite(source.minDistance))
				{
					Fail(source, std::format("the minimum distance {} is not a finite number above 0", source.minDistance));
				}
				if (!(source.maxDistance >= source.minDistance) || !std::isfinite(source.maxDistance))
				{
					Fail(source, std::format("the maximum distance {} is not a finite number from the minimum distance {}", source.maxDistance,
						source.minDistance));
				}
				if (!IsVolume(source.rolloff))
				{
					Fail(source, std::format("the rolloff {} is not a finite number from 0", source.rolloff));
				}
				if (!IsVolume(source.dopplerFactor))
				{
					Fail(source, std::format("the doppler factor {} is not a finite number from 0", source.dopplerFactor));
				}
			}

			static void SetProperties(const AudioSource& source, ma_sound& sound)
			{
				ma_sound_set_volume(&sound, source.volume);
				ma_sound_set_pitch(&sound, source.pitch);
				ma_sound_set_looping(&sound, source.loop ? MA_TRUE : MA_FALSE);
				ma_sound_set_min_distance(&sound, source.minDistance);
				ma_sound_set_max_distance(&sound, source.maxDistance);
				ma_sound_set_rolloff(&sound, source.rolloff);
				ma_sound_set_doppler_factor(&sound, source.dopplerFactor);
			}

			// The audio thread marks the end when it reads it and stops the sound only when it next mixes it.
			static bool PlaysNow(const ma_sound& sound)
			{
				return ma_sound_is_playing(&sound) && !ma_sound_at_end(&sound);
			}

			static void Start(const AudioSource& source, ma_sound& sound)
			{
				const ma_result result = ma_sound_start(&sound);
				if (result != MA_SUCCESS)
				{
					Fail(source, std::format("the clip cannot play: {}", Describe(result)));
				}
			}

			// Of the frame, or none for a frame without time.
			Math::Vector3 Velocity(const Math::Vector3& position, const Math::Vector3& last) const
			{
				return m_frameSeconds > 0.0f ? (position - last) / m_frameSeconds : Math::Vector3{ 0.0f, 0.0f, 0.0f };
			}

			static bool IsActive(const Scene::Component& component)
			{
				return component.enabled && component.GetGameObject().IsActiveInHierarchy();
			}

			// The active listener, or nullptr. Throws std::runtime_error if there are more.
			const AudioListener* FindListener() const
			{
				std::vector<const AudioListener*> active;
				std::ranges::copy_if(m_listeners, std::back_inserter(active),
					[](const AudioListener* listener) { return IsActive(*listener); });
				if (active.size() > 1)
				{
					std::string names;
					for (const AudioListener* listener : active)
					{
						names += std::format("{}\"{}\"", names.empty() ? "" : ", ", listener->GetGameObject().name);
					}
					throw std::runtime_error(std::format("The world hears from one AudioListener at most, but those of the game objects {} are "
						"active.", names));
				}
				return active.empty() ? nullptr : active.front();
			}

			void Place(const AudioSource& source, ma_sound& sound, const ListenerFrame& frame, const Math::Vector3& velocity) const
			{
				const Math::Vector3 position = frame.ToListener(WorldPosition(source.GetGameObject()) - frame.position);
				const Math::Vector3 heard = frame.ToListener(source.dopplerFactor > 0.0f ?
					LimitSpeed(velocity, m_speedOfSound * c_maxSpeedShare / source.dopplerFactor) : velocity);
				ma_sound_set_position(&sound, position.x, position.y, position.z);
				ma_sound_set_velocity(&sound, heard.x, heard.y, heard.z);
			}

			void UpdateGroup(AudioGroup group)
			{
				const size_t index = static_cast<size_t>(group);
				ma_sound_group_set_volume(m_groups[index].get(), m_groupMuted[index] ? 0.0f : m_groupVolumes[index]);
			}

			void AddSource(AudioSource& source) override
			{
				SoundPointer sound = LoadSound(source);
				if (source.spatial)
				{
					// Placed at once, so that a clip that plays before the next EndUpdate does not start at the listener.
					if (const AudioListener* const listener = FindListener())
					{
						Place(source, *sound, MakeListenerFrame(*listener), { 0.0f, 0.0f, 0.0f });
					}
				}
				m_sounds.emplace(&source, Sound{ std::move(sound) });
			}

			// The sound of the clip of the source, with its properties, which does not play.
			SoundPointer LoadSound(const AudioSource& source) const
			{
				CheckProperties(source);
				if (const std::optional<std::string> error = Scene::FindAssetPathError(source.clip))
				{
					Fail(source, std::format("the path {}", *error));
				}
				const std::filesystem::path path = Scene::AssetFilePath(m_assetRoot, source.clip);

				// Returns once the clip is loaded: decoded whole on this thread, or for a stream, opened and its first two pages of a
				// second decoded on the job thread of the resource manager, which decodes the next pages while it plays (section 6.2.3
				// of the miniaudio documentation). A stream that loops has to say so here, because it decodes its pages ahead.
				const ma_uint32 flags = (source.spatial ? 0 : MA_SOUND_FLAG_NO_SPATIALIZATION) |
					(source.stream ? MA_SOUND_FLAG_STREAM : MA_SOUND_FLAG_DECODE) | (source.loop ? MA_SOUND_FLAG_LOOPING : 0);
				ma_sound_group* const group = m_groups[static_cast<size_t>(source.music ? AudioGroup::Music : AudioGroup::Effects)].get();
				auto sound = std::make_unique<ma_sound>();
				const ma_result result = ma_sound_init_from_file_w(m_engine.get(), path.c_str(), flags, group, nullptr, sound.get());
				if (result != MA_SUCCESS)
				{
					Fail(source, std::format("the file cannot be loaded: {}", Describe(result)));
				}
				SoundPointer owned(sound.release());
				SetProperties(source, *owned);
				if (source.spatial)
				{
					ma_sound_set_positioning(owned.get(), ma_positioning_relative);
				}
				return owned;
			}

			void RemoveSource(AudioSource& source) override
			{
				m_sounds.erase(&source);
			}

			void Play(AudioSource& source) override
			{
				// Stopped first: ma_sound_start does nothing to a sound that is still playing, which includes one whose end the audio
				// thread has just read and is about to stop.
				Sound& sound = m_sounds.at(&source);
				ma_sound_stop(sound.sound.get());
				const ma_result seek = ma_sound_seek_to_pcm_frame(sound.sound.get(), 0);
				if (seek != MA_SUCCESS)
				{
					Fail(source, std::format("the clip cannot play from its start: {}", Describe(seek)));
				}
				sound.held = !IsActive(source);
				if (!sound.held)
				{
					Start(source, *sound.sound);
				}
			}

			void Stop(AudioSource& source) override
			{
				Sound& sound = m_sounds.at(&source);
				ma_sound_stop(sound.sound.get());
				sound.held = false;
			}

			bool IsPlaying(const AudioSource& source) const override
			{
				const Sound& sound = m_sounds.at(&source);
				return sound.held || PlaysNow(*sound.sound);
			}

			void AddListener(const AudioListener& listener) override
			{
				m_listeners.push_back(&listener);
			}

			// A listener added later at the same address does not take on the position of this one.
			void RemoveListener(const AudioListener& listener) override
			{
				std::erase(m_listeners, &listener);
				if (m_lastListener == &listener)
				{
					m_lastListener = nullptr;
				}
			}

			static constexpr std::string_view c_stateName = "audio";

			// What LoadState read, until it is put in place.
			struct LoadedState
			{
				std::array<float, c_audioGroupCount> groupVolumes;
				std::array<bool, c_audioGroupCount> groupMuted;
				std::vector<const AudioListener*> listeners;
				std::unordered_map<const AudioSource*, Sound> sounds;
			};

			const std::filesystem::path m_assetRoot;
			// Destroyed in the reverse order: the sounds before their groups, and the groups before the engine.
			EnginePointer m_engine;
			const float m_speedOfSound;	// Of the listener that miniaudio places the sources around, in world units per second.
			std::array<SoundPointer, c_audioGroupCount> m_groups;
			std::array<float, c_audioGroupCount> m_groupVolumes = { 1.0f, 1.0f };
			std::array<bool, c_audioGroupCount> m_groupMuted = {};
			std::unordered_map<const AudioSource*, Sound> m_sounds;
			std::vector<const AudioListener*> m_listeners;	// In the order they were added.
			const AudioListener* m_lastListener = nullptr;	// The active listener in the last EndUpdate.
			Math::Vector3 m_lastListenerPosition = { 0.0f, 0.0f, 0.0f };
			float m_frameSeconds = 0.0f;
		};
	}

	std::unique_ptr<AudioModule> CreateMiniaudioModule(const std::filesystem::path& assetRoot)
	{
		const ma_engine_config config = ma_engine_config_init();
		return std::make_unique<Miniaudio>(assetRoot, StartEngine(config, "The audio module cannot open the default playback device",
			" Start the app with -audio=null to run without sound."));
	}

	std::unique_ptr<AudioModule> CreateOfflineMiniaudioModule(const std::filesystem::path& assetRoot, uint32_t sampleRate,
		uint32_t channels)
	{
		ma_engine_config config = ma_engine_config_init();
		config.noDevice = MA_TRUE;
		config.sampleRate = sampleRate;
		config.channels = channels;
		return std::make_unique<Miniaudio>(assetRoot, StartEngine(config, "The audio module cannot start miniaudio without a device", ""));
	}

	void MixOffline(AudioModule& module, std::span<float> frames)
	{
		Miniaudio* const miniaudio = dynamic_cast<Miniaudio*>(&module);
		if (miniaudio == nullptr)
		{
			throw std::invalid_argument("Only a miniaudio module without a device mixes on request.");
		}
		miniaudio->MixOffline(frames);
	}
}
