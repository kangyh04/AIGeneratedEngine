// Tests the audio modules through worlds with AudioSource components, reading the mix of the miniaudio module without a device:
// WAV samples as they are in the file, the end, looping, Stop and Play, volume and pitch from the next frame, the groups and their
// muting, Ogg Vorbis decoded and streamed, rejected properties and files, damaged WAV and Ogg files, the null module, saving and
// loading, clips held while inactive, the rules for AudioListener components, and spatial sounds: panning, the forward of the
// camera, the gain by distance, the doppler shift and the limit of speeds. Prints every failed check and returns 1 if there is one.

#include "..\Audio\AudioListener.h"
#include "..\Audio\AudioModule.h"
#include "..\Audio\AudioSource.h"
#include "..\Audio\MiniaudioOffline.h"
#include "..\Scene\CameraController.h"
#include "..\Scene\LevelFile.h"
#include "..\Scene\World.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <process.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <format>
#include <fstream>
#include <iterator>
#include <limits>
#include <memory>
#include <numbers>
#include <optional>
#include <random>
#include <source_location>
#include <span>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

namespace
{
	using Audio::AudioGroup;
	using Audio::AudioModule;
	using Audio::AudioSource;
	using Scene::GameObject;
	using Scene::Level;
	using Scene::World;

	int g_checks = 0;
	int g_failures = 0;

	void Check(bool condition, const std::string& expectation, const std::source_location& location = std::source_location::current())
	{
		g_checks++;
		if (!condition)
		{
			g_failures++;
			std::printf("FAILED line %u: %s\n", location.line(), expectation.c_str());
		}
	}

	void CheckNear(const std::string& name, double actual, double expected, double tolerance,
		const std::source_location& location = std::source_location::current())
	{
		g_checks++;
		if (!(std::abs(actual - expected) <= tolerance))
		{
			g_failures++;
			std::printf("FAILED line %u: %s is %.9g instead of %.9g, off by %.3g with %.3g allowed\n", location.line(), name.c_str(),
				actual, expected, std::abs(actual - expected), tolerance);
		}
	}

	// The message of the TException that the function throws, or nothing if it throws none. Another exception fails the check.
	template <typename TException, typename TFunction>
	std::optional<std::string> Thrown(TFunction function, const std::source_location& location = std::source_location::current())
	{
		try
		{
			function();
		}
		catch (const TException& exception)
		{
			return exception.what();
		}
		catch (const std::exception& exception)
		{
			Check(false, std::format("another exception: {}", exception.what()), location);
			return std::string();
		}
		return std::nullopt;
	}

	// Passes if the function throws a TException whose message contains every part.
	template <typename TException, typename TFunction>
	void CheckThrows(TFunction function, std::initializer_list<std::string_view> parts, const std::string& expectation,
		const std::source_location& location = std::source_location::current())
	{
		const std::optional<std::string> message = Thrown<TException>(function, location);
		bool hasParts = message.has_value();
		for (std::string_view part : parts)
		{
			hasParts = hasParts && message->find(part) != std::string::npos;
		}
		Check(hasParts, std::format("{}: the message is \"{}\"", expectation, message.value_or("nothing thrown")), location);
	}

	// Deletes the folder and what it holds when the test ends, also by an exception.
	struct TemporaryFolder
	{
		TemporaryFolder() : path(std::filesystem::temp_directory_path() / std::format("AudioTests-{}", _getpid()))
		{
			std::filesystem::create_directories(path);
		}

		~TemporaryFolder()
		{
			std::error_code ignored;
			std::filesystem::remove_all(path, ignored);
		}

		const std::filesystem::path path;
	};

	void WriteFile(const std::filesystem::path& path, std::span<const std::byte> data)
	{
		std::ofstream file(path, std::ios::binary | std::ios::trunc);
		file.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
		if (!file)
		{
			throw std::runtime_error("Cannot write a test file.");
		}
	}

	std::vector<std::byte> ReadFile(const std::filesystem::path& path)
	{
		std::ifstream file(path, std::ios::binary);
		const std::vector<char> data((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
		if (!file.eof() && !file)
		{
			throw std::runtime_error("Cannot read a test file.");
		}
		const std::span<const std::byte> bytes = std::as_bytes(std::span(data));
		return std::vector<std::byte>(bytes.begin(), bytes.end());
	}

	// The folder of the source assets, TechDemo\Assets two folders above the test program in x64\<configuration>.
	std::filesystem::path SourceAssets()
	{
		std::wstring path(MAX_PATH, L'\0');
		const DWORD length = GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size()));
		path.resize(length);
		return std::filesystem::path(path).parent_path().parent_path().parent_path() / "TechDemo" / "Assets";
	}

	// ------------------------------------------------------------------------------------------------------------- WAV files

	constexpr uint16_t c_wavePcm = 1;
	constexpr uint16_t c_waveFloat = 3;
	constexpr uint32_t c_fmtSize = 16;
	constexpr uint32_t c_bitsPerByte = 8;
	constexpr uint32_t c_riffHeaderSize = 4;	// "WAVE" in the size of the RIFF chunk.
	constexpr uint32_t c_chunkHeaderSize = 8;

	void Append(std::vector<std::byte>& bytes, std::string_view text)
	{
		for (char character : text)
		{
			bytes.push_back(static_cast<std::byte>(character));
		}
	}

	template <typename T>
	void AppendLittleEndian(std::vector<std::byte>& bytes, T value)
	{
		const auto raw = std::bit_cast<std::array<std::byte, sizeof(T)>>(value);
		bytes.insert(bytes.end(), raw.begin(), raw.end());
	}

	// A RIFF WAVE file with a "fmt " chunk of 16 bytes and a "data" chunk, from samples of the type T: int16_t (PCM) or float.
	template <typename T>
	std::vector<std::byte> MakeWav(uint32_t sampleRate, uint16_t channels, std::span<const T> samples)
	{
		const uint16_t bits = static_cast<uint16_t>(sizeof(T) * c_bitsPerByte);
		const uint16_t blockAlign = static_cast<uint16_t>(channels * sizeof(T));
		const uint32_t dataSize = static_cast<uint32_t>(samples.size_bytes());
		std::vector<std::byte> bytes;
		Append(bytes, "RIFF");
		AppendLittleEndian(bytes, c_riffHeaderSize + c_chunkHeaderSize + c_fmtSize + c_chunkHeaderSize + dataSize);
		Append(bytes, "WAVEfmt ");
		AppendLittleEndian(bytes, c_fmtSize);
		AppendLittleEndian(bytes, std::is_floating_point_v<T> ? c_waveFloat : c_wavePcm);
		AppendLittleEndian(bytes, channels);
		AppendLittleEndian(bytes, sampleRate);
		AppendLittleEndian(bytes, sampleRate * blockAlign);
		AppendLittleEndian(bytes, blockAlign);
		AppendLittleEndian(bytes, bits);
		Append(bytes, "data");
		AppendLittleEndian(bytes, dataSize);
		for (T sample : samples)
		{
			AppendLittleEndian(bytes, sample);
		}
		return bytes;
	}

	// ------------------------------------------------------------------------------------------------------------- Worlds

	constexpr uint32_t c_sampleRate = 48000;
	constexpr uint32_t c_mono = 1;
	constexpr float c_frameSeconds = 1.0f / 60.0f;
	constexpr float c_s16Scale = 1.0f / 32768.0f;	// What miniaudio multiplies 16-bit samples by.

	// The linear resampler that gives sounds their pitch holds one input frame back, also at pitch 1 (miniaudio.h,
	// ma_linear_resampler_process_pcm_frames_f32_upsample): a sound starts this many frames after the mix that plays it begins,
	// and its last frame, which no later frame pushes out, is not heard.
	constexpr size_t c_startFrames = 1;

	// A sound reads its clip this many frames ahead into a cache in an engine without a device (miniaudio.h,
	// ma_sound_init_from_data_source_internal: processingCacheCap). A seek or a change of looping is heard once the sound has
	// played what is in the cache.
	constexpr size_t c_readAheadFrames = 512;

	// A world with a level and an audio module, by default miniaudio mixing mono at c_sampleRate when the test asks.
	struct TestWorld
	{
		explicit TestWorld(std::unique_ptr<AudioModule> module) : level(world.AddLevel()), audio(*module)
		{
			world.AddModule(std::move(module));
		}

		explicit TestWorld(const std::filesystem::path& assetRoot, uint32_t sampleRate = c_sampleRate, uint32_t channels = c_mono) :
			TestWorld(Audio::CreateOfflineMiniaudioModule(assetRoot, sampleRate, channels))
		{
		}

		AudioSource& AddSource(const std::string& name, const std::string& clip)
		{
			AudioSource& source = *level.CreateGameObject(name)->AddComponent<AudioSource>();
			source.clip = clip;
			return source;
		}

		void Update()
		{
			world.Update(c_frameSeconds);
		}

		// The next frames of the mix with `channels` interleaved samples each.
		std::vector<float> Mix(size_t frames, uint32_t channels = c_mono)
		{
			std::vector<float> samples(frames * channels);
			Audio::MixOffline(audio, samples);
			return samples;
		}

		World world;
		Level& level;
		AudioModule& audio;
	};

	// Whether `mix` holds `expected` from `at` on, exactly; prints the first difference.
	bool SameSamples(std::span<const float> mix, size_t at, std::span<const float> expected, const std::string& name)
	{
		if (mix.size() < at + expected.size())
		{
			std::printf("  %s: the mix has %zu samples, not %zu\n", name.c_str(), mix.size(), at + expected.size());
			return false;
		}
		for (size_t i = 0; i < expected.size(); i++)
		{
			if (mix[at + i] != expected[i])
			{
				std::printf("  %s: sample %zu is %.9g instead of %.9g\n", name.c_str(), at + i, mix[at + i], expected[i]);
				return false;
			}
		}
		return true;
	}

	bool IsSilent(std::span<const float> samples)
	{
		return std::ranges::all_of(samples, [](float sample) { return sample == 0.0f; });
	}

	// The first sample that is not 0, or the size if there is none.
	size_t FirstSound(std::span<const float> samples)
	{
		return static_cast<size_t>(std::ranges::find_if(samples, [](float sample) { return sample != 0.0f; }) - samples.begin());
	}

	// One past the last sample that is not 0.
	size_t EndOfSound(std::span<const float> samples)
	{
		const auto last = std::ranges::find_if(samples.rbegin(), samples.rend(), [](float sample) { return sample != 0.0f; });
		return static_cast<size_t>(samples.rend() - last);
	}

	// Where `expected` starts in `mix`, at most `limit` samples in, or nothing.
	std::optional<size_t> Find(std::span<const float> mix, std::span<const float> expected, size_t limit)
	{
		for (size_t at = 0; at <= limit && at + expected.size() <= mix.size(); at++)
		{
			if (std::ranges::equal(mix.subspan(at, expected.size()), expected))
			{
				return at;
			}
		}
		return std::nullopt;
	}

	// Distinct 16-bit samples that start away from 0, so the first frame of a clip shows in the mix.
	std::vector<int16_t> RampSamples(size_t count)
	{
		constexpr int c_step = 7919;
		constexpr int c_range = 30000;
		constexpr int c_offset = 15000;
		std::vector<int16_t> samples(count);
		for (size_t i = 0; i < count; i++)
		{
			samples[i] = static_cast<int16_t>(static_cast<int>(i * c_step % c_range) - c_offset);
		}
		return samples;
	}

	std::vector<float> ToFloat(std::span<const int16_t> samples, float scale = 1.0f)
	{
		std::vector<float> result;
		for (int16_t sample : samples)
		{
			result.push_back(sample * c_s16Scale * scale);
		}
		return result;
	}

	// A mono 16-bit clip of `samples` written as `name` into the folder.
	void WriteClip(const std::filesystem::path& folder, const std::string& name, std::span<const int16_t> samples)
	{
		WriteFile(folder / name, MakeWav(c_sampleRate, static_cast<uint16_t>(c_mono), samples));
	}

	// ------------------------------------------------------------------------------------------------------------- Playback

	constexpr size_t c_clipFrames = 1000;
	constexpr size_t c_tailFrames = 500;	// Mixed after the end of a clip.

	// A 16-bit clip at the sample rate of the mix plays its samples times 2^-15, then silence, and is no longer playing.
	void TestS16Wav(const std::filesystem::path& folder)
	{
		const std::vector<int16_t> samples = RampSamples(c_clipFrames);
		WriteClip(folder, "S16.wav", samples);
		TestWorld scene(folder);
		AudioSource& source = scene.AddSource("Clip", "S16.wav");
		source.playOnStart = true;
		Check(!source.IsPlaying(), "a source is not playing before Start");
		scene.Update();
		Check(source.IsPlaying(), "a source that plays on start is playing after Start");

		const std::vector<float> mix = scene.Mix(c_clipFrames + c_tailFrames);
		Check(FirstSound(mix) == c_startFrames, std::format("the clip starts at frame {} ({})", c_startFrames, FirstSound(mix)));
		const std::vector<float> heard = ToFloat(std::span(samples).first(c_clipFrames - c_startFrames));
		Check(SameSamples(mix, c_startFrames, heard, "16-bit"), "the mix holds the 16-bit samples as they are");
		Check(IsSilent(std::span(mix).subspan(c_clipFrames)), "the mix is silent after the clip");
		scene.Update();
		Check(!source.IsPlaying(), "a clip that does not loop is no longer playing after its end");
	}

	// A 32-bit float clip plays its samples unchanged.
	void TestF32Wav(const std::filesystem::path& folder)
	{
		constexpr float c_radiansPerFrame = 0.05f;
		constexpr float c_amplitude = 0.75f;
		constexpr float c_offset = 0.125f;
		std::vector<float> samples(c_clipFrames);
		for (size_t i = 0; i < samples.size(); i++)
		{
			samples[i] = c_offset + c_amplitude * std::sin(static_cast<float>(i) * c_radiansPerFrame);
		}
		WriteFile(folder / "F32.wav", MakeWav(c_sampleRate, static_cast<uint16_t>(c_mono), std::span<const float>(samples)));
		TestWorld scene(folder);
		AudioSource& source = scene.AddSource("Clip", "F32.wav");
		source.playOnStart = true;
		scene.Update();

		const std::vector<float> mix = scene.Mix(c_clipFrames + c_tailFrames);
		Check(SameSamples(mix, c_startFrames, std::span(samples).first(c_clipFrames - c_startFrames), "float"),
			"the mix holds the float samples as they are");
		Check(IsSilent(std::span(mix).subspan(c_clipFrames)), "the mix is silent after the float clip");
	}

	// A looping clip repeats without a gap; turned off, the clip plays to its end and stops.
	void TestLoop(const std::filesystem::path& folder)
	{
		constexpr size_t c_loopFrames = 100;
		constexpr size_t c_repeats = 7;
		const std::vector<int16_t> samples = RampSamples(c_loopFrames);
		WriteClip(folder, "Loop.wav", samples);
		TestWorld scene(folder);
		AudioSource& source = scene.AddSource("Loop", "Loop.wav");
		source.playOnStart = true;
		source.loop = true;
		scene.Update();

		const std::vector<float> mix = scene.Mix(c_startFrames + c_loopFrames * c_repeats);
		std::vector<float> expected;
		for (size_t i = 0; i < c_repeats; i++)
		{
			const std::vector<float> once = ToFloat(samples);
			expected.insert(expected.end(), once.begin(), once.end());
		}
		Check(SameSamples(mix, c_startFrames, expected, "loop"), "a looping clip repeats sample by sample");
		scene.Update();
		Check(source.IsPlaying(), "a looping clip is still playing");

		source.loop = false;
		scene.Update();
		scene.Mix(c_readAheadFrames + c_loopFrames * 2);
		scene.Update();
		Check(!source.IsPlaying(), "a clip whose looping was turned off ends");
	}

	// Stop silences the clip at once. Play starts it again from its first sample, also while it plays and once it has ended, once
	// the clip has played what it read ahead.
	void TestStopAndPlay(const std::filesystem::path& folder)
	{
		constexpr size_t c_playedFrames = 300;
		constexpr size_t c_compared = 64;
		constexpr size_t c_afterPlayFrames = c_readAheadFrames + c_startFrames + c_compared;
		const std::vector<int16_t> samples = RampSamples(c_clipFrames);
		const std::vector<float> start = ToFloat(std::span(samples).first(c_compared));
		WriteClip(folder, "Clip.wav", samples);

		// Where the clip starts again after Play, at most c_readAheadFrames + c_startFrames into the mix.
		const auto playAgain = [&](TestWorld& scene, AudioSource& source, const std::string& name) {
			source.Play();
			Check(source.IsPlaying(), std::format("{}: the clip is playing", name));
			const std::vector<float> mix = scene.Mix(c_afterPlayFrames);
			const std::optional<size_t> at = Find(mix, start, c_readAheadFrames + c_startFrames);
			Check(at.has_value(), std::format("{}: the clip plays from its start", name));
			std::printf("  %s: the clip starts at frame %zu of the mix\n", name.c_str(), at.value_or(SIZE_MAX));
		};

		TestWorld scene(folder);
		AudioSource& source = scene.AddSource("Clip", "Clip.wav");
		Check(!source.IsPlaying(), "a source that does not play on start is not playing");
		scene.Update();
		Check(!source.IsPlaying() && IsSilent(scene.Mix(c_playedFrames)), "a source that does not play on start is silent");

		source.Play();
		Check(source.IsPlaying(), "Play plays the clip");
		const std::vector<float> mix = scene.Mix(c_playedFrames);
		Check(SameSamples(mix, c_startFrames, start, "play"), "Play plays a clip that has not played from its start at once");

		source.Stop();
		Check(!source.IsPlaying(), "Stop stops the clip");
		Check(IsSilent(scene.Mix(c_playedFrames)), "a stopped clip is silent at once");
		playAgain(scene, source, "Play after Stop");
		playAgain(scene, source, "Play while playing");

		// Mixed one frame past what is heard of the clip, so the mixer has read the end of the clip.
		TestWorld ending(folder);
		AudioSource& ended = ending.AddSource("Clip", "Clip.wav");
		ended.playOnStart = true;
		ending.Update();
		ending.Mix(c_clipFrames + 1);
		Check(!ended.IsPlaying(), "a clip that has reached its end is not playing");
		playAgain(ending, ended, "Play at the end of the clip");

		ending.Mix(c_clipFrames + c_tailFrames);
		ending.Update();
		Check(!ended.IsPlaying(), "the clip has ended");
		playAgain(ending, ended, "Play after the end of the clip");
	}

	// Calls of Play and Stop before Start choose whether the source plays then, instead of playOnStart.
	void TestPlayBeforeStart(const std::filesystem::path& folder)
	{
		WriteClip(folder, "Clip.wav", RampSamples(c_clipFrames));
		TestWorld scene(folder);
		AudioSource& played = scene.AddSource("Played", "Clip.wav");
		played.Play();
		AudioSource& stopped = scene.AddSource("Stopped", "Clip.wav");
		stopped.playOnStart = true;
		stopped.Stop();
		Check(!played.IsPlaying(), "Play before Start does not play yet");
		scene.Update();
		Check(played.IsPlaying(), "Play before Start plays the clip at Start");
		Check(!stopped.IsPlaying(), "Stop before Start keeps a source that plays on start from playing");
	}

	// Destroying the game object removes its sound from the mix.
	void TestDestroy(const std::filesystem::path& folder)
	{
		WriteClip(folder, "Clip.wav", RampSamples(c_clipFrames));
		TestWorld scene(folder);
		AudioSource& source = scene.AddSource("Clip", "Clip.wav");
		source.playOnStart = true;
		source.loop = true;
		scene.Update();
		Check(!IsSilent(scene.Mix(c_clipFrames)), "the clip plays");
		source.GetGameObject().Destroy();
		scene.Update();
		Check(IsSilent(scene.Mix(c_clipFrames)), "the clip of a destroyed game object is silent");
	}

	// The volume multiplies the samples, and changes to the volume are heard from the end of the frame.
	void TestVolume(const std::filesystem::path& folder)
	{
		constexpr float c_half = 0.5f;
		constexpr size_t c_compared = 200;
		const std::vector<int16_t> samples = RampSamples(c_clipFrames);
		WriteClip(folder, "Clip.wav", samples);
		TestWorld scene(folder);
		AudioSource& source = scene.AddSource("Clip", "Clip.wav");
		source.playOnStart = true;
		source.volume = c_half;
		scene.Update();
		std::vector<float> mix = scene.Mix(c_compared);
		const std::vector<float> half = ToFloat(samples, c_half);
		Check(SameSamples(mix, c_startFrames, std::span(half).first(c_compared - c_startFrames), "volume"),
			"the volume 0.5 halves the samples");

		source.volume = 1.0f;
		mix = scene.Mix(c_compared);
		Check(SameSamples(mix, 0, std::span(half).subspan(c_compared - c_startFrames, c_compared), "volume before the update"),
			"a new volume is not heard before the end of the frame");
		scene.Update();
		mix = scene.Mix(c_compared);
		const std::vector<float> full = ToFloat(samples);
		Check(SameSamples(mix, 0, std::span(full).subspan(2 * c_compared - c_startFrames, c_compared), "volume after the update"),
			"a new volume is heard after the end of the frame");

		source.volume = 0.0f;
		scene.Update();
		Check(IsSilent(scene.Mix(c_compared)), "the volume 0 is silent");
	}

	// The number of times consecutive samples change sign.
	size_t SignChanges(std::span<const float> samples)
	{
		size_t changes = 0;
		for (size_t i = 1; i < samples.size(); i++)
		{
			changes += (samples[i - 1] < 0.0f) != (samples[i] < 0.0f) ? 1 : 0;
		}
		return changes;
	}

	// The pitch 2 plays a clip in half the time, so with the same cycles at twice the frequency.
	void TestPitch(const std::filesystem::path& folder)
	{
		constexpr size_t c_frames = 4800;
		constexpr double c_cyclesPerFrame = 1.0 / 48.0;		// 1 kHz at 48 kHz.
		constexpr double c_amplitude = 16000.0;
		constexpr float c_pitch = 2.0f;
		constexpr size_t c_lengthTolerance = 2;
		constexpr size_t c_changeTolerance = 2;
		std::vector<int16_t> samples(c_frames);
		for (size_t i = 0; i < c_frames; i++)
		{
			samples[i] = static_cast<int16_t>(std::lround(c_amplitude * std::cos(2.0 * std::numbers::pi * c_cyclesPerFrame * static_cast<double>(i))));
		}
		WriteClip(folder, "Tone.wav", samples);
		TestWorld scene(folder);
		AudioSource& source = scene.AddSource("Tone", "Tone.wav");
		source.playOnStart = true;
		source.pitch = c_pitch;
		scene.Update();

		const std::vector<float> mix = scene.Mix(c_frames);
		const size_t begin = FirstSound(mix);
		const size_t end = EndOfSound(mix);
		const size_t length = end - std::min(begin, end);
		CheckNear("the length of the clip at pitch 2", static_cast<double>(length), c_frames / c_pitch, c_lengthTolerance);
		const size_t original = SignChanges(ToFloat(samples));
		const size_t played = SignChanges(std::span(mix).subspan(begin, length));
		CheckNear("the sign changes of the clip at pitch 2", static_cast<double>(played), static_cast<double>(original), c_changeTolerance);
		scene.Update();
		Check(!source.IsPlaying(), "the clip at pitch 2 ends in half the time");
	}

	// Each group multiplies the sources in it by its volume, and muting one silences only its sources.
	void TestGroups(const std::filesystem::path& folder)
	{
		constexpr int16_t c_effectLevel = 8192;		// 0.25
		constexpr int16_t c_musicLevel = 16384;		// 0.5
		constexpr size_t c_loopFrames = 100;
		constexpr size_t c_mixed = 256;
		constexpr float c_half = 0.5f;
		WriteClip(folder, "Effect.wav", std::vector<int16_t>(c_loopFrames, c_effectLevel));
		WriteClip(folder, "Music.wav", std::vector<int16_t>(c_loopFrames, c_musicLevel));
		TestWorld scene(folder);
		for (const auto& [name, music] : { std::pair{ "Effect", false }, std::pair{ "Music", true } })
		{
			AudioSource& source = scene.AddSource(name, std::format("{}.wav", name));
			source.music = music;
			source.loop = true;
			source.playOnStart = true;
		}
		scene.Update();

		const float effect = c_effectLevel * c_s16Scale;
		const float music = c_musicLevel * c_s16Scale;
		const auto level = [&](const std::string& name) {
			const std::vector<float> mix = scene.Mix(c_mixed);
			const float value = mix.back();
			Check(std::ranges::all_of(std::span(mix).subspan(c_startFrames), [&](float sample) { return sample == value; }),
				std::format("{}: the mix is constant", name));
			return value;
		};
		Check(scene.audio.GetGroupVolume(AudioGroup::Effects) == 1.0f && scene.audio.GetGroupVolume(AudioGroup::Music) == 1.0f,
			"the groups start at the volume 1");
		Check(!scene.audio.IsGroupMuted(AudioGroup::Effects) && !scene.audio.IsGroupMuted(AudioGroup::Music), "no group starts muted");
		Check(level("both groups") == effect + music, "both groups at the volume 1 add up");

		scene.audio.SetGroupVolume(AudioGroup::Music, c_half);
		Check(scene.audio.GetGroupVolume(AudioGroup::Music) == c_half, "the volume of the music group");
		Check(level("music at 0.5") == effect + c_half * music, "the volume of the music group multiplies only its sources");

		scene.audio.SetGroupMuted(AudioGroup::Music, true);
		Check(scene.audio.IsGroupMuted(AudioGroup::Music) && scene.audio.GetGroupVolume(AudioGroup::Music) == c_half,
			"a muted group keeps its volume");
		Check(level("music muted") == effect, "muting the music group silences only the music");

		scene.audio.SetGroupMuted(AudioGroup::Music, false);
		scene.audio.SetGroupMuted(AudioGroup::Effects, true);
		Check(level("effects muted") == c_half * music, "muting the effects group silences only the effects, and unmuting restores the volume");

		scene.audio.SetGroupVolume(AudioGroup::Effects, 0.0f);
		scene.audio.SetGroupMuted(AudioGroup::Effects, false);
		Check(level("effects at 0") == c_half * music, "the volume 0 silences a group");
	}

	// Group volumes that are not finite numbers from 0 are rejected and leave the volume as it was, in both modules.
	void TestGroupVolumeRules(const std::filesystem::path& folder)
	{
		const float rejected[] = { -1.0f, -0.0001f, std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity() };
		std::unique_ptr<AudioModule> modules[] = { Audio::CreateOfflineMiniaudioModule(folder, c_sampleRate, c_mono),
			Audio::CreateNullAudioModule(folder) };
		for (const std::unique_ptr<AudioModule>& module : modules)
		{
			for (float volume : rejected)
			{
				CheckThrows<std::invalid_argument>([&] { module->SetGroupVolume(AudioGroup::Music, volume); }, { "volume" },
					std::format("the group volume {} is rejected", volume));
			}
			Check(module->GetGroupVolume(AudioGroup::Music) == 1.0f, "a rejected volume leaves the volume of the group");
			module->SetGroupVolume(AudioGroup::Effects, 2.0f);
			Check(module->GetGroupVolume(AudioGroup::Effects) == 2.0f, "a group can be louder than 1");
		}
	}

	// ------------------------------------------------------------------------------------------------------------- Ogg Vorbis

	constexpr char c_oggClip[] = "Sounds/A Brand New Wisdom.ogg";
	constexpr uint32_t c_oggSampleRate = 44100;
	constexpr uint32_t c_stereo = 2;

	// The music of the demo, decoded at once and streamed, mixes the same first second, and the decoded clip ends after its 16.6
	// seconds.
	void TestOgg()
	{
		constexpr size_t c_comparedFrames = c_oggSampleRate;
		constexpr double c_minimumRms = 0.01;
		constexpr size_t c_clipSeconds = 17;
		std::vector<float> mixes[2];
		for (bool stream : { false, true })
		{
			TestWorld scene(SourceAssets(), c_oggSampleRate, c_stereo);
			AudioSource& source = scene.AddSource("Music", c_oggClip);
			source.stream = stream;
			source.playOnStart = true;
			scene.Update();
			Check(source.IsPlaying(), std::format("the Ogg Vorbis clip plays (stream {})", stream));
			mixes[stream] = scene.Mix(c_comparedFrames, c_stereo);
			if (!stream)
			{
				scene.Mix(c_oggSampleRate * c_clipSeconds, c_stereo);
				scene.Update();
				Check(!source.IsPlaying(), "the decoded Ogg Vorbis clip ends");
			}
		}
		double sum = 0.0;
		for (float sample : mixes[0])
		{
			sum += static_cast<double>(sample) * sample;
		}
		const double rms = std::sqrt(sum / static_cast<double>(mixes[0].size()));
		Check(rms > c_minimumRms, std::format("the first second of the music is not silent (RMS {})", rms));
		Check(SameSamples(mixes[1], 0, mixes[0], "stream"), "the streamed clip mixes the same samples as the decoded one");
	}

	// ------------------------------------------------------------------------------------------------------------- Rejected

	// Starts a source of a new world with the properties that `setUp` gives it and checks that Start throws std::runtime_error
	// naming the game object, the clip and `part`.
	template <typename TSetUp>
	void CheckRejected(const std::filesystem::path& folder, const std::string& clip, TSetUp setUp, std::string_view part,
		const std::string& expectation, const std::source_location& location = std::source_location::current())
	{
		constexpr char c_name[] = "Rejected source";
		TestWorld scene(folder);
		AudioSource& source = scene.AddSource(c_name, clip);
		setUp(source);
		CheckThrows<std::runtime_error>([&] { scene.Update(); }, { c_name, clip, part }, expectation, location);
	}

	// Properties out of range, paths that are not asset paths, and files that are missing or not sounds.
	void TestRejected(const std::filesystem::path& folder)
	{
		WriteClip(folder, "Clip.wav", RampSamples(c_clipFrames));
		const std::string text = "not a sound";
		WriteFile(folder / "Text.wav", std::as_bytes(std::span(text)));
		constexpr float c_nan = std::numeric_limits<float>::quiet_NaN();
		constexpr float c_infinity = std::numeric_limits<float>::infinity();

		for (float volume : { -1.0f, c_nan, c_infinity })
		{
			CheckRejected(folder, "Clip.wav", [&](AudioSource& source) { source.volume = volume; }, "volume",
				std::format("the volume {} is rejected", volume));
		}
		for (float pitch : { 0.0f, -1.0f, c_nan, c_infinity })
		{
			CheckRejected(folder, "Clip.wav", [&](AudioSource& source) { source.pitch = pitch; }, "pitch",
				std::format("the pitch {} is rejected", pitch));
		}
		for (const char* path : { "", "/Clip.wav", "../Clip.wav", "C:/Clip.wav", "Sub\\Clip.wav", "NUL.wav" })
		{
			CheckRejected(folder, path, [](AudioSource&) {}, "the path", std::format("the path \"{}\" is rejected", path));
		}
		CheckRejected(folder, "Missing.wav", [](AudioSource&) {}, "cannot be loaded", "a missing file is rejected");
		CheckRejected(folder, "Text.wav", [](AudioSource&) {}, "cannot be loaded", "a file that is not a sound is rejected");
		CheckRejected(folder, "Text.wav", [](AudioSource& source) { source.stream = true; }, "cannot be loaded",
			"a stream of a file that is not a sound is rejected");

		// Out of range after Start: the update that would give it to the sound throws.
		TestWorld scene(folder);
		AudioSource& source = scene.AddSource("Changed source", "Clip.wav");
		scene.Update();
		source.pitch = 0.0f;
		CheckThrows<std::runtime_error>([&] { scene.Update(); }, { "Changed source", "pitch" },
			"a pitch out of range after Start throws at the end of the frame");
	}

	// The null module loads nothing, so it neither rejects anything nor plays; it keeps the muting of the groups.
	void TestNullModule(const std::filesystem::path& folder)
	{
		TestWorld scene(Audio::CreateNullAudioModule(folder));
		AudioSource& source = scene.AddSource("Clip", "Missing.wav");
		source.playOnStart = true;
		source.volume = -1.0f;
		std::string thrown;
		try
		{
			scene.Update();
		}
		catch (const std::exception& exception)
		{
			thrown = exception.what();
		}
		Check(thrown.empty(), std::format("the null module loads nothing and rejects nothing, not \"{}\"", thrown));
		Check(!source.IsPlaying(), "nothing plays with the null module");
		source.Play();
		Check(!source.IsPlaying(), "Play plays nothing with the null module");
		source.Stop();
		scene.audio.SetGroupMuted(AudioGroup::Music, true);
		Check(scene.audio.IsGroupMuted(AudioGroup::Music) && !scene.audio.IsGroupMuted(AudioGroup::Effects),
			"the null module keeps the muting of the groups");
	}

	// ------------------------------------------------------------------------------------------------------------- Damaged files

	struct DamageCount
	{
		int loaded = 0;
		int rejected = 0;
	};

	// Writes the bytes as the clip and plays them for a moment in a new world: Start either throws std::runtime_error or plays.
	void PlayDamaged(const std::filesystem::path& folder, std::span<const std::byte> bytes, const std::string& clip, bool stream,
		uint32_t sampleRate, uint32_t channels, DamageCount& count, const std::string& name)
	{
		constexpr size_t c_mixedFrames = 4096;
		WriteFile(folder / clip, bytes);
		TestWorld scene(folder, sampleRate, channels);
		AudioSource& source = scene.AddSource("Damaged", clip);
		source.stream = stream;
		source.playOnStart = true;
		std::string other;
		try
		{
			scene.Update();
			scene.Mix(c_mixedFrames, channels);
			count.loaded++;
		}
		catch (const std::runtime_error&)
		{
			count.rejected++;
		}
		catch (const std::exception& exception)
		{
			other = exception.what();
		}
		Check(other.empty(), std::format("{}: only std::runtime_error, not \"{}\"", name, other));
	}

	// Flips 1 to c_maxFlips bytes of the file to random other values, the same for every run.
	std::vector<std::byte> Flip(std::span<const std::byte> original, std::mt19937& random)
	{
		constexpr int c_maxFlips = 4;
		constexpr unsigned c_byteValues = 256;
		std::vector<std::byte> bytes(original.begin(), original.end());
		const int flips = std::uniform_int_distribution<int>(1, c_maxFlips)(random);
		for (int i = 0; i < flips; i++)
		{
			const size_t at = std::uniform_int_distribution<size_t>(0, bytes.size() - 1)(random);
			bytes[at] ^= static_cast<std::byte>(std::uniform_int_distribution<unsigned>(1, c_byteValues - 1)(random));
		}
		return bytes;
	}

	// Every prefix of a WAV file and WAV files with flipped bytes, decoded at once; prefixes of the start of the music and the
	// start of the music with flipped bytes, decoded at once and streamed. Being able to run them all is the check that miniaudio
	// does not crash on them; this is not fuzzing.
	void TestDamagedFiles(const std::filesystem::path& folder)
	{
		constexpr size_t c_wavFrames = 200;
		constexpr int c_wavFlipCases = 400;
		constexpr size_t c_oggBytes = 32768;	// The first two seconds or so of the music.
		constexpr size_t c_oggPrefixStep = 128;
		constexpr int c_oggFlipCases = 200;
		constexpr unsigned c_seed = 20261209;

		std::mt19937 random(c_seed);
		const std::vector<int16_t> samples = RampSamples(c_wavFrames);
		const std::vector<std::byte> wav = MakeWav(c_sampleRate, static_cast<uint16_t>(c_mono), std::span<const int16_t>(samples));
		DamageCount wavCount;
		for (size_t size = 0; size < wav.size(); size++)
		{
			PlayDamaged(folder, std::span(wav).first(size), "Damaged.wav", false, c_sampleRate, c_mono, wavCount,
				std::format("the WAV file cut at {} bytes", size));
		}
		for (int i = 0; i < c_wavFlipCases; i++)
		{
			PlayDamaged(folder, Flip(wav, random), "Damaged.wav", false, c_sampleRate, c_mono, wavCount,
				std::format("the WAV file with flipped bytes {}", i));
		}
		std::printf("  damaged WAV files: %d played, %d rejected\n", wavCount.loaded, wavCount.rejected);

		const std::vector<std::byte> music = ReadFile(SourceAssets() / std::filesystem::path(c_oggClip));
		Check(music.size() > c_oggBytes, "the music is there to damage");
		if (music.size() <= c_oggBytes)
		{
			return;
		}
		const std::span<const std::byte> start = std::span(music).first(c_oggBytes);
		DamageCount oggCount;
		for (size_t size = 0; size <= c_oggBytes; size += c_oggPrefixStep)
		{
			PlayDamaged(folder, start.first(size), "Damaged.ogg", size % (2 * c_oggPrefixStep) != 0, c_oggSampleRate, c_stereo, oggCount,
				std::format("the Ogg file cut at {} bytes", size));
		}
		for (int i = 0; i < c_oggFlipCases; i++)
		{
			PlayDamaged(folder, Flip(start, random), "Damaged.ogg", i % 2 != 0, c_oggSampleRate, c_stereo, oggCount,
				std::format("the Ogg file with flipped bytes {}", i));
		}
		std::printf("  damaged Ogg files: %d played, %d rejected\n", oggCount.loaded, oggCount.rejected);
	}

	// ------------------------------------------------------------------------------------------------------------- Levels

	void TestLevelRoundTrip()
	{
		World world;
		Level& level = world.AddLevel();
		AudioSource& source = *level.CreateGameObject("Music")->AddComponent<AudioSource>();
		source.clip = "Sounds/Music.ogg";
		source.music = true;
		source.stream = true;
		source.playOnStart = true;
		source.loop = true;
		source.volume = 0.25f;
		source.pitch = 1.5f;
		source.spatial = true;
		source.minDistance = 2.5f;
		source.maxDistance = 40.0f;
		source.rolloff = 0.75f;
		source.dopplerFactor = 0.5f;
		level.CreateGameObject("Effect")->AddComponent<AudioSource>();
		level.CreateGameObject("Ear")->AddComponent<Audio::AudioListener>();

		const Level& loaded = Scene::LevelFile::Load(world, Scene::LevelFile::Save(level));
		Check(loaded.GetGameObjects().size() == 3, "the loaded level has the three game objects");
		if (loaded.GetGameObjects().size() != 3)
		{
			return;
		}
		Check(loaded.GetGameObjects()[2]->GetComponent<Audio::AudioListener>() != nullptr, "the AudioListener is loaded");
		const AudioSource* const music = loaded.GetGameObjects()[0]->GetComponent<AudioSource>();
		const AudioSource* const effect = loaded.GetGameObjects()[1]->GetComponent<AudioSource>();
		Check(music != nullptr && effect != nullptr, "the AudioSource components are loaded");
		if (music == nullptr || effect == nullptr)
		{
			return;
		}
		Check(music->clip == "Sounds/Music.ogg" && music->music && music->stream && music->playOnStart && music->loop &&
			music->volume == 0.25f && music->pitch == 1.5f, "the properties of the AudioSource");
		Check(music->spatial && music->minDistance == 2.5f && music->maxDistance == 40.0f && music->rolloff == 0.75f &&
			music->dopplerFactor == 0.5f, "the spatial properties of the AudioSource");
		Check(effect->clip.empty() && !effect->music && !effect->stream && !effect->playOnStart && !effect->loop &&
			effect->volume == 1.0f && effect->pitch == 1.0f, "the default properties of the AudioSource");
		Check(!effect->spatial && effect->minDistance == 1.0f && effect->maxDistance == std::numeric_limits<float>::max() &&
			effect->rolloff == 1.0f && effect->dopplerFactor == 1.0f, "the default spatial properties of the AudioSource");
	}

	// ------------------------------------------------------------------------------------------------------------- Inactive game objects

	constexpr size_t c_longClipFrames = 48000;

	// A clip that plays holds while its game object or an ancestor is inactive and goes on from there once active again, playing
	// all the while for IsPlaying; Play then restarts it once active, and Stop stops it for good.
	void TestInactive(const std::filesystem::path& folder)
	{
		constexpr size_t c_playedFrames = 1000;
		constexpr size_t c_heldFrames = 2000;
		constexpr size_t c_comparedFrames = 100;
		constexpr size_t c_resumeTolerance = 2;
		const std::vector<int16_t> samples = RampSamples(c_longClipFrames);
		WriteClip(folder, "Long.wav", samples);
		const std::vector<float> clip = ToFloat(samples);
		{
			TestWorld scene(folder);
			AudioSource& source = scene.AddSource("Held", "Long.wav");
			source.playOnStart = true;
			scene.Update();
			const std::vector<float> before = scene.Mix(c_playedFrames);
			const size_t heard = EndOfSound(before) - c_startFrames;

			source.GetGameObject().active = false;
			scene.Update();
			Check(source.IsPlaying(), "a clip whose game object is inactive is still playing");
			Check(IsSilent(scene.Mix(c_heldFrames)), "a clip whose game object is inactive is silent");
			scene.Update();
			Check(source.IsPlaying(), "a held clip is still playing in the next frame");

			source.GetGameObject().active = true;
			scene.Update();
			const std::vector<float> after = scene.Mix(c_playedFrames);
			Check(Find(after, std::span(clip).subspan(heard, c_comparedFrames), c_resumeTolerance).has_value(),
				"a clip goes on from where it was held once its game object is active again");
		}
		{
			TestWorld scene(folder);
			GameObject& parent = *scene.level.CreateGameObject("Parent");
			AudioSource& source = scene.AddSource("Child", "Long.wav");
			source.GetGameObject().transform.SetParent(&parent.transform);
			source.playOnStart = true;
			scene.Update();
			scene.Mix(c_playedFrames);
			parent.active = false;
			scene.Update();
			Check(IsSilent(scene.Mix(c_heldFrames)) && source.IsPlaying(), "an inactive parent holds the clip of its child");

			source.Play();
			Check(source.IsPlaying(), "Play while inactive is playing");
			Check(IsSilent(scene.Mix(c_heldFrames)), "Play while inactive is silent");
			parent.active = true;
			scene.Update();
			const std::vector<float> mix = scene.Mix(c_playedFrames);
			Check(Find(mix, std::span(clip).first(c_comparedFrames), c_readAheadFrames + c_startFrames).has_value(),
				"Play while inactive plays the clip from its start once active");
		}
		{
			TestWorld scene(folder);
			AudioSource& source = scene.AddSource("Stopped", "Long.wav");
			source.playOnStart = true;
			scene.Update();
			source.GetGameObject().active = false;
			scene.Update();
			source.Stop();
			Check(!source.IsPlaying(), "Stop while inactive stops the clip");
			source.GetGameObject().active = true;
			scene.Update();
			Check(!source.IsPlaying() && IsSilent(scene.Mix(c_heldFrames)), "a clip stopped while inactive stays stopped once active");
		}
		{
			TestWorld scene(folder);
			AudioSource& source = scene.AddSource("Quiet", "Long.wav");
			scene.Update();
			source.GetGameObject().active = false;
			scene.Update();
			Check(!source.IsPlaying(), "a clip that does not play is not playing while inactive");
			source.GetGameObject().active = true;
			scene.Update();
			Check(!source.IsPlaying() && IsSilent(scene.Mix(c_heldFrames)), "a clip that did not play does not start once active");
		}
	}

	// ------------------------------------------------------------------------------------------------------------- Spatial sounds

	constexpr double c_toneCyclesPerFrame = 1.0 / 48.0;	// 1 kHz at c_sampleRate.
	constexpr double c_toneAmplitude = 16000.0;
	constexpr float c_speedOfSound = 343.3f;	// Of a miniaudio listener (miniaudio.h, ma_spatializer_listener_config_init).
	constexpr size_t c_settleFrames = 2048;		// Past the gain smoothing of a spatial sound, 8 ms (ma_engine_init).
	constexpr size_t c_measuredFrames = 4800;
	constexpr char c_toneClip[] = "Tone1k.wav";

	void WriteTone(const std::filesystem::path& folder)
	{
		std::vector<int16_t> samples(c_longClipFrames);
		for (size_t i = 0; i < samples.size(); i++)
		{
			samples[i] = static_cast<int16_t>(std::lround(c_toneAmplitude * std::cos(2.0 * std::numbers::pi * c_toneCyclesPerFrame * static_cast<double>(i))));
		}
		WriteClip(folder, c_toneClip, samples);
	}

	GameObject& AddListener(TestWorld& scene, const std::string& name)
	{
		GameObject& listener = *scene.level.CreateGameObject(name);
		listener.AddComponent<Audio::AudioListener>();
		return listener;
	}

	// A spatial, looping tone at the position.
	AudioSource& AddTone(TestWorld& scene, const std::string& name, const Math::Vector3& position)
	{
		AudioSource& source = scene.AddSource(name, c_toneClip);
		source.spatial = true;
		source.loop = true;
		source.playOnStart = true;
		source.GetGameObject().transform.position = position;
		return source;
	}

	double ChannelRms(std::span<const float> mix, uint32_t channels, uint32_t channel)
	{
		double sum = 0.0;
		size_t count = 0;
		for (size_t i = channel; i < mix.size(); i += channels)
		{
			sum += static_cast<double>(mix[i]) * mix[i];
			count++;
		}
		return std::sqrt(sum / static_cast<double>(count));
	}

	// Of a mono mix, from its sign changes.
	double Frequency(std::span<const float> mix)
	{
		return static_cast<double>(SignChanges(mix)) / 2.0 / static_cast<double>(mix.size()) * c_sampleRate;
	}

	// The RMS of each channel of the next c_measuredFrames, after the gain has settled.
	std::vector<double> SettledRms(TestWorld& scene, uint32_t channels)
	{
		scene.Update();
		scene.Mix(c_settleFrames, channels);
		const std::vector<float> mix = scene.Mix(c_measuredFrames, channels);
		std::vector<double> rms;
		for (uint32_t channel = 0; channel < channels; channel++)
		{
			rms.push_back(ChannelRms(mix, channels, channel));
		}
		return rms;
	}

	// At most one active listener: two throw at the end of the frame, naming both; a spatial clip that plays needs one, a clip that
	// is not spatial or does not play does not.
	void TestListenerRules(const std::filesystem::path& folder)
	{
		WriteTone(folder);
		{
			TestWorld scene(folder);
			GameObject& first = AddListener(scene, "Left ear");
			scene.Update();
			first.active = false;
			AddListener(scene, "Right ear");
			const std::optional<std::string> thrown = Thrown<std::runtime_error>([&] { scene.Update(); });
			Check(!thrown, std::format("a listener whose game object is inactive does not count, not \"{}\"", thrown.value_or("")));
			first.active = true;
			CheckThrows<std::runtime_error>([&] { scene.Update(); }, { "Left ear", "Right ear", "AudioListener" },
				"two active listeners throw at the end of the frame");
		}
		{
			TestWorld scene(folder);
			AudioSource& flat = scene.AddSource("Flat", c_toneClip);
			flat.playOnStart = true;
			AudioSource& silent = AddTone(scene, "Silent", { 0.0f, 0.0f, -1.0f });
			silent.playOnStart = false;
			const std::optional<std::string> thrown = Thrown<std::runtime_error>([&] { scene.Update(); });
			Check(!thrown, std::format("a clip that is not spatial or does not play needs no listener, not \"{}\"", thrown.value_or("")));
			silent.Play();
			CheckThrows<std::runtime_error>([&] { scene.Update(); }, { "Silent", c_toneClip, "AudioListener" },
				"a spatial clip that plays without a listener throws at the end of the frame");
		}
		{
			TestWorld scene(folder);
			GameObject& listener = AddListener(scene, "Ear");
			AddTone(scene, "Tone", { 0.0f, 0.0f, -1.0f });
			scene.Update();
			listener.active = false;
			CheckThrows<std::runtime_error>([&] { scene.Update(); }, { "Tone", "AudioListener" },
				"a spatial clip that plays while the only listener is inactive throws");
		}
	}

	// A source that is not enabled holds its clip as one of an inactive game object does, and a listener that is not enabled does not
	// count.
	void TestEnabled(const std::filesystem::path& folder)
	{
		constexpr size_t c_playedFrames = 1000;
		constexpr size_t c_heldFrames = 2000;
		constexpr size_t c_comparedFrames = 100;
		constexpr size_t c_resumeTolerance = 2;
		const std::vector<int16_t> samples = RampSamples(c_longClipFrames);
		WriteClip(folder, "Long.wav", samples);
		WriteTone(folder);
		const std::vector<float> clip = ToFloat(samples);
		{
			TestWorld scene(folder);
			AudioSource& source = scene.AddSource("Held", "Long.wav");
			source.playOnStart = true;
			source.enabled = false;
			scene.Update();
			Check(!source.IsPlaying() && IsSilent(scene.Mix(c_heldFrames)), "a source that was never enabled does not play on start");
			source.enabled = true;
			scene.Update();
			const size_t heard = EndOfSound(scene.Mix(c_playedFrames)) - c_startFrames;
			source.enabled = false;
			scene.Update();
			Check(source.IsPlaying() && IsSilent(scene.Mix(c_heldFrames)), "a clip whose source is not enabled is silent and still playing");
			source.enabled = true;
			scene.Update();
			Check(Find(scene.Mix(c_playedFrames), std::span(clip).subspan(heard, c_comparedFrames), c_resumeTolerance).has_value(),
				"a clip goes on from where it was held once its source is enabled again");

			source.enabled = false;
			source.Play();
			Check(source.IsPlaying() && IsSilent(scene.Mix(c_heldFrames)), "Play while not enabled is playing and silent");
			source.enabled = true;
			scene.Update();
			Check(Find(scene.Mix(c_playedFrames), std::span(clip).first(c_comparedFrames), c_readAheadFrames + c_startFrames).has_value(),
				"Play while not enabled plays the clip from its start once enabled");
		}
		{
			TestWorld scene(folder);
			GameObject& first = AddListener(scene, "Left ear");
			AddTone(scene, "Tone", { 0.0f, 0.0f, -1.0f });
			first.GetComponent<Audio::AudioListener>()->enabled = false;
			GameObject& second = AddListener(scene, "Right ear");
			scene.Update();
			Check(!IsSilent(scene.Mix(c_playedFrames)), "the enabled one of two listeners hears");
			second.GetComponent<Audio::AudioListener>()->enabled = false;
			CheckThrows<std::runtime_error>([&] { scene.Update(); }, { "Tone", "AudioListener" }, "a spatial clip without an enabled listener throws");
		}
		{
			TestWorld scene(folder);
			Audio::AudioListener& first = *AddListener(scene, "Left ear").GetComponent<Audio::AudioListener>();
			Audio::AudioListener& second = *AddListener(scene, "Right ear").GetComponent<Audio::AudioListener>();
			first.enabled = second.enabled = false;
			scene.Update();
			first.enabled = second.enabled = true;
			CheckThrows<std::runtime_error>([&] { scene.Update(); }, { "Left ear", "Right ear" }, "two enabled listeners throw");
		}
	}

	// A tone on the right of the listener is louder on the right; turned a quarter to the left, the listener has the tone behind
	// it, as loud on both sides, and hears one in front of where it faced on the right; upside down, it hears the first on the left.
	void TestPanning(const std::filesystem::path& folder)
	{
		constexpr float c_distance = 2.0f;
		constexpr double c_minSideRatio = 2.0;
		constexpr double c_balanceTolerance = 0.01;
		constexpr size_t c_left = 0;
		constexpr size_t c_right = 1;
		WriteTone(folder);
		TestWorld scene(folder, c_sampleRate, c_stereo);
		GameObject& listener = AddListener(scene, "Ear");
		AudioSource& tone = AddTone(scene, "Tone", { c_distance, 0.0f, 0.0f });

		std::vector<double> rms = SettledRms(scene, c_stereo);
		Check(rms[c_right] > c_minSideRatio * rms[c_left], std::format("a tone on the right is louder on the right ({} and {})",
			rms[c_left], rms[c_right]));

		listener.transform.rotation = Math::QuaternionFromAxisAngle({ 0.0f, 1.0f, 0.0f }, std::numbers::pi_v<float> / 2.0f);
		rms = SettledRms(scene, c_stereo);
		CheckNear("the right less the left of a tone behind the turned listener, over their sum", (rms[c_right] - rms[c_left]) /
			(rms[c_right] + rms[c_left]), 0.0, c_balanceTolerance);

		tone.GetGameObject().transform.position = { 0.0f, 0.0f, -c_distance };
		rms = SettledRms(scene, c_stereo);
		Check(rms[c_right] > c_minSideRatio * rms[c_left], std::format("the turned listener hears a tone ahead of where it faced on "
			"its right ({} and {})", rms[c_left], rms[c_right]));

		listener.transform.rotation = Math::QuaternionFromAxisAngle({ 0.0f, 0.0f, 1.0f }, std::numbers::pi_v<float>);
		tone.GetGameObject().transform.position = { c_distance, 0.0f, 0.0f };
		rms = SettledRms(scene, c_stereo);
		Check(rms[c_left] > c_minSideRatio * rms[c_right], std::format("a listener upside down hears a tone on the world right on its "
			"left ({} and {})", rms[c_left], rms[c_right]));
	}

	// The engine camera looks along its -z (Scene\Camera.h), which miniaudio takes as ahead: with four channels, front left, front
	// right, front center and back center (miniaudio.h, ma_channel_map_init_standard_channel_microsoft), a tone ahead of a turned and
	// tilted listener is louder in front, and one behind it at the back.
	void TestCameraForward(const std::filesystem::path& folder)
	{
		constexpr uint32_t c_fourChannels = 4;
		constexpr size_t c_frontCenter = 2;
		constexpr size_t c_backCenter = 3;
		constexpr Scene::CameraAngles c_angles = { 0.7f, -0.3f };
		constexpr Math::Vector3 c_eye = { 1.0f, 2.0f, 3.0f };
		constexpr float c_distance = 2.0f;
		WriteTone(folder);
		TestWorld scene(folder, c_sampleRate, c_fourChannels);
		GameObject& listener = AddListener(scene, "Camera");
		const Math::Quaternion rotation = Scene::CameraRotation(c_angles);
		listener.transform.position = c_eye;
		listener.transform.rotation = rotation;
		const Math::Vector3 forward = Math::Rotate({ 0.0f, 0.0f, -1.0f }, rotation);
		AudioSource& tone = AddTone(scene, "Tone", c_eye + forward * c_distance);

		std::vector<double> rms = SettledRms(scene, c_fourChannels);
		Check(rms[c_frontCenter] > rms[c_backCenter], std::format("a tone ahead of the camera is louder in front ({} and {} at the back)",
			rms[c_frontCenter], rms[c_backCenter]));
		tone.GetGameObject().transform.position = c_eye - forward * c_distance;
		rms = SettledRms(scene, c_fourChannels);
		Check(rms[c_backCenter] > rms[c_frontCenter], std::format("a tone behind the camera is louder at the back ({} and {} in front)",
			rms[c_backCenter], rms[c_frontCenter]));
	}

	// The gain of a spatial tone relative to the same tone not spatial, in a mono mix, where miniaudio does not pan.
	template <typename TSetUp>
	double SpatialGain(const std::filesystem::path& folder, float distance, TSetUp setUp)
	{
		double rms[2] = {};
		for (bool spatial : { false, true })
		{
			TestWorld scene(folder);
			AddListener(scene, "Ear");
			AudioSource& tone = AddTone(scene, "Tone", { 0.0f, 0.0f, -distance });
			tone.spatial = spatial;
			setUp(tone);
			rms[spatial] = SettledRms(scene, c_mono)[0];
		}
		return rms[1] / rms[0];
	}

	// The gain falls with the distance as miniaudio's inverse model (miniaudio.h, ma_attenuation_inverse): minDistance / (minDistance
	// + rolloff * (clamp(distance, minDistance, maxDistance) - minDistance)), and 1 if maxDistance is not above minDistance.
	void TestDistance(const std::filesystem::path& folder)
	{
		constexpr double c_tolerance = 0.005;
		WriteTone(folder);
		struct Case
		{
			const char* name;
			float distance;
			float minDistance;
			float maxDistance;
			float rolloff;
		};
		constexpr float c_noLimit = std::numeric_limits<float>::max();
		constexpr Case c_cases[] = {
			{ "within the minimum distance", 0.5f, 1.0f, c_noLimit, 1.0f },
			{ "at 4 with the defaults", 4.0f, 1.0f, c_noLimit, 1.0f },
			{ "at 4 with the minimum distance 2", 4.0f, 2.0f, c_noLimit, 1.0f },
			{ "at 4 with the rolloff 0.5", 4.0f, 1.0f, c_noLimit, 0.5f },
			{ "at 10 beyond the maximum distance 4", 10.0f, 1.0f, 4.0f, 1.0f },
			{ "at 4 with the rolloff 0", 4.0f, 1.0f, c_noLimit, 0.0f },
			{ "at 4 with equal distances", 4.0f, 2.0f, 2.0f, 1.0f },
		};
		for (const Case& test : c_cases)
		{
			const double gain = SpatialGain(folder, test.distance, [&](AudioSource& tone)
			{
				tone.minDistance = test.minDistance;
				tone.maxDistance = test.maxDistance;
				tone.rolloff = test.rolloff;
			});
			const double expected = test.minDistance >= test.maxDistance ? 1.0 : test.minDistance / (test.minDistance + test.rolloff *
				(std::clamp(test.distance, test.minDistance, test.maxDistance) - test.minDistance));
			CheckNear(std::format("the gain {}", test.name), gain, expected, c_tolerance);
		}
	}

	// The frequency of a 1 kHz tone over c_dopplerFrames frames in which the source and the listener move by their velocities each
	// frame, after a first frame in which neither has a speed yet, rolloff 0 keeping the gain.
	double DopplerFrequency(const std::filesystem::path& folder, const Math::Vector3& sourceStart, const Math::Vector3& sourceVelocity,
		const Math::Vector3& listenerVelocity, float dopplerFactor)
	{
		constexpr size_t c_dopplerFrames = 30;
		constexpr size_t c_framesPerUpdate = static_cast<size_t>(c_sampleRate * c_frameSeconds);
		TestWorld scene(folder);
		GameObject& listener = AddListener(scene, "Ear");
		AudioSource& tone = AddTone(scene, "Tone", sourceStart);
		tone.rolloff = 0.0f;
		tone.dopplerFactor = dopplerFactor;
		scene.Update();
		scene.Mix(c_framesPerUpdate);
		std::vector<float> mix;
		for (size_t i = 0; i < c_dopplerFrames; i++)
		{
			tone.GetGameObject().transform.position = tone.GetGameObject().transform.position + sourceVelocity * c_frameSeconds;
			listener.transform.position = listener.transform.position + listenerVelocity * c_frameSeconds;
			scene.Update();
			const std::vector<float> frame = scene.Mix(c_framesPerUpdate);
			mix.insert(mix.end(), frame.begin(), frame.end());
		}
		return Frequency(mix);
	}

	// A tone that nears the listener at a tenth of the speed of sound sounds 1 / 0.9 as high, one that leaves 1 / 1.1 as high, and
	// a listener that nears it 1.1 as high (miniaudio.h, ma_doppler_pitch); the doppler factor 0 keeps the pitch.
	void TestDoppler(const std::filesystem::path& folder)
	{
		constexpr double c_tone = c_sampleRate * c_toneCyclesPerFrame;
		constexpr float c_speed = c_speedOfSound / 10.0f;
		constexpr double c_tolerance = 0.01;
		constexpr Math::Vector3 c_far = { 0.0f, 0.0f, -100.0f };
		constexpr Math::Vector3 c_near = { 0.0f, 0.0f, -2.0f };
		constexpr Math::Vector3 c_toward = { 0.0f, 0.0f, c_speed };
		constexpr Math::Vector3 c_still = { 0.0f, 0.0f, 0.0f };
		WriteTone(folder);
		CheckNear("the frequency of a nearing tone", DopplerFrequency(folder, c_far, c_toward, c_still, 1.0f), c_tone / 0.9,
			c_tone * c_tolerance);
		CheckNear("the frequency of a leaving tone", DopplerFrequency(folder, c_near, c_toward * -1.0f, c_still, 1.0f), c_tone / 1.1,
			c_tone * c_tolerance);
		CheckNear("the frequency of a tone that a listener nears", DopplerFrequency(folder, c_far, c_still, c_toward * -1.0f, 1.0f),
			c_tone * 1.1, c_tone * c_tolerance);
		CheckNear("the frequency of a nearing tone with the doppler factor 0", DopplerFrequency(folder, c_far, c_toward, c_still, 0.0f),
			c_tone, c_tone * c_tolerance);
	}

	// A jump toward the listener between two frames is far faster than sound, where the doppler ratio of miniaudio has no finite
	// value; the speed is limited to half that of sound, which doubles the pitch. A source that becomes active again starts without
	// a speed, however far it was moved meanwhile. The pitch is read after the frames that the sound had read ahead.
	void TestSpeedLimits(const std::filesystem::path& folder)
	{
		constexpr size_t c_framesPerUpdate = static_cast<size_t>(c_sampleRate * c_frameSeconds);
		constexpr double c_tone = c_sampleRate * c_toneCyclesPerFrame;
		constexpr double c_maxRatio = 2.0;
		constexpr double c_tolerance = 0.05;
		constexpr Math::Vector3 c_far = { 0.0f, 0.0f, -200.0f };
		constexpr Math::Vector3 c_near = { 0.0f, 0.0f, -1.0f };
		WriteTone(folder);
		{
			TestWorld scene(folder);
			AddListener(scene, "Ear");
			AudioSource& tone = AddTone(scene, "Tone", c_far);
			tone.rolloff = 0.0f;
			scene.Update();
			scene.Mix(c_framesPerUpdate);
			tone.GetGameObject().transform.position = c_near;
			scene.Update();
			scene.Mix(c_readAheadFrames);
			const std::vector<float> mix = scene.Mix(c_measuredFrames);
			Check(std::ranges::all_of(mix, [](float sample) { return std::isfinite(sample); }), "a jump faster than sound mixes finite samples");
			CheckNear("the frequency of a tone that jumps toward the listener faster than sound", Frequency(mix), c_tone * c_maxRatio,
				c_tone * c_tolerance);
		}
		{
			TestWorld scene(folder);
			AddListener(scene, "Ear");
			AudioSource& tone = AddTone(scene, "Tone", c_far);
			tone.rolloff = 0.0f;
			scene.Update();
			scene.Mix(c_framesPerUpdate);
			tone.GetGameObject().active = false;
			scene.Update();
			tone.GetGameObject().transform.position = c_near;
			tone.GetGameObject().active = true;
			scene.Update();
			scene.Mix(c_readAheadFrames);
			CheckNear("the frequency of a moved source in the frame it is active again", Frequency(scene.Mix(c_measuredFrames)), c_tone,
				c_tone * c_tolerance);
		}
	}

	// The distances, the rolloff and the doppler factor are checked like the volume, in Start and at the end of each frame.
	void TestSpatialRanges(const std::filesystem::path& folder)
	{
		WriteClip(folder, "Clip.wav", RampSamples(c_clipFrames));
		constexpr float c_nan = std::numeric_limits<float>::quiet_NaN();
		constexpr float c_infinity = std::numeric_limits<float>::infinity();
		for (float distance : { 0.0f, -1.0f, c_nan, c_infinity })
		{
			CheckRejected(folder, "Clip.wav", [&](AudioSource& source) { source.minDistance = distance; source.maxDistance = c_infinity; },
				"minimum distance", std::format("the minimum distance {} is rejected", distance));
		}
		for (float distance : { 0.5f, c_nan, c_infinity })
		{
			CheckRejected(folder, "Clip.wav", [&](AudioSource& source) { source.maxDistance = distance; }, "maximum distance",
				std::format("the maximum distance {} is rejected with the minimum distance 1", distance));
		}
		for (float rolloff : { -1.0f, c_nan, c_infinity })
		{
			CheckRejected(folder, "Clip.wav", [&](AudioSource& source) { source.rolloff = rolloff; }, "rolloff",
				std::format("the rolloff {} is rejected", rolloff));
		}
		for (float factor : { -1.0f, c_nan, c_infinity })
		{
			CheckRejected(folder, "Clip.wav", [&](AudioSource& source) { source.dopplerFactor = factor; }, "doppler factor",
				std::format("the doppler factor {} is rejected", factor));
		}

		TestWorld scene(folder);
		AudioSource& source = scene.AddSource("Changed source", "Clip.wav");
		scene.Update();
		source.minDistance = 0.0f;
		CheckThrows<std::runtime_error>([&] { scene.Update(); }, { "Changed source", "minimum distance" },
			"a minimum distance out of range after Start throws at the end of the frame");
	}

	// The null module plays nothing, so it needs no listener and does not count them.
	void TestNullListeners(const std::filesystem::path& folder)
	{
		TestWorld scene(Audio::CreateNullAudioModule(folder));
		AddListener(scene, "Left ear");
		AddListener(scene, "Right ear");
		AudioSource& source = scene.AddSource("Tone", c_toneClip);
		source.spatial = true;
		source.playOnStart = true;
		const std::optional<std::string> thrown = Thrown<std::runtime_error>([&] { scene.Update(); });
		Check(!thrown, std::format("the null module allows two listeners and a spatial clip, not \"{}\"", thrown.value_or("")));
	}
}

int main()
{
	try
	{
		const TemporaryFolder folder;
		TestS16Wav(folder.path);
		TestF32Wav(folder.path);
		TestLoop(folder.path);
		TestStopAndPlay(folder.path);
		TestPlayBeforeStart(folder.path);
		TestDestroy(folder.path);
		TestVolume(folder.path);
		TestPitch(folder.path);
		TestGroups(folder.path);
		TestGroupVolumeRules(folder.path);
		TestOgg();
		TestRejected(folder.path);
		TestNullModule(folder.path);
		TestDamagedFiles(folder.path);
		TestLevelRoundTrip();
		TestInactive(folder.path);
		TestListenerRules(folder.path);
		TestEnabled(folder.path);
		TestPanning(folder.path);
		TestCameraForward(folder.path);
		TestDistance(folder.path);
		TestDoppler(folder.path);
		TestSpeedLimits(folder.path);
		TestSpatialRanges(folder.path);
		TestNullListeners(folder.path);
	}
	catch (const std::exception& exception)
	{
		std::printf("FAILED: %s\n", exception.what());
		return 1;
	}
	std::printf("%d checks, %d failed\n", g_checks, g_failures);
	return g_failures == 0 ? 0 : 1;
}
