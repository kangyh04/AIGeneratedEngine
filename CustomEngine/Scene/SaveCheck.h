#pragma once

#include "..\Json\Json.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace Scene
{
	class World;

	// Where two snapshots of a world (WorldSnapshot::SaveValue) first differ and what each holds there, or nothing if every value
	// is written the same, so that floats are the same to the bit. Leaves out only "cursor" of the sources in the state of the audio
	// module: where a sound is in its clip, which the audio thread moves with the clock of the device. A sound that ends about when
	// the snapshots are taken can so differ in "playing".
	std::optional<std::string> FindSnapshotDifference(const Json::Value& first, const Json::Value& second);

	// Checks on a running game that a load goes on as the save went on: saves the world in memory after framesBefore frames, takes
	// what it comes to framesAfter frames later, loads the save into the same world, and compares what that comes to after as many
	// frames. The caller gives the frames the same times and no input from outside. What a save lost does not show if the frames
	// after it make up for it, so different numbers of frames, also small ones, check more.
	class SaveCheck
	{
	public:
		// Throws std::invalid_argument for a number of frames below 1.
		SaveCheck(uint32_t framesBefore, uint32_t framesAfter);

		// After each World::Update, from the first. Returns true once the check is over; not to be called after that. Throws as
		// WorldSnapshot::Save and Load.
		bool FinishFrame(World& world);

		// The FindSnapshotDifference of the check once it is over.
		const std::optional<std::string>& GetDifference() const { return m_difference; }

	private:
		uint64_t m_framesBefore;
		uint64_t m_framesAfter;
		uint64_t m_frames = 0;
		std::vector<std::byte> m_saved;
		Json::Value m_expected;
		std::optional<std::string> m_difference;
	};
}
