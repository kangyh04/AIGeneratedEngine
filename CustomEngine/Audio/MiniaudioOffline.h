#pragma once

#include "AudioModule.h"

#include <cstdint>
#include <filesystem>
#include <memory>
#include <span>

namespace Audio
{
	// The miniaudio module without a device, mixing at this sample rate and channel count only when MixOffline asks: what the tests
	// read the mix through. Throws std::runtime_error if miniaudio cannot start.
	std::unique_ptr<AudioModule> CreateOfflineMiniaudioModule(const std::filesystem::path& assetRoot, uint32_t sampleRate,
		uint32_t channels);

	// Mixes the next frames of a module from CreateOfflineMiniaudioModule into `frames`, whose size is a whole number of frames, as
	// interleaved samples. Throws std::invalid_argument for another module or size and std::runtime_error if miniaudio fails.
	void MixOffline(AudioModule& module, std::span<float> frames);
}
