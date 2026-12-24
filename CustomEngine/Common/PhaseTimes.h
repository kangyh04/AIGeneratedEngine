#pragma once

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <functional>
#include <map>
#include <string_view>
#include <utility>
#include <vector>

namespace Common
{
	// Sums up the times of the phases of frames, each by its owner. The names are compared by their text and have to live as long as
	// this and what Take returned, like literals and the names of types do.
	class PhaseTimes
	{
	public:
		struct Phase
		{
			std::string_view name;
			std::string_view owner;
			double averageSeconds;	// Of all frames since the last Take, also those without the phase.
			double maxSeconds;		// The longest sum of a frame.
		};

		// Adds to the sum of the phase and the owner in the open frame.
		void Add(const char* phase, const char* owner, double seconds)
		{
			m_sums[{ phase, owner }].frame += seconds;
		}

		void EndFrame()
		{
			for (auto& [key, sums] : m_sums)
			{
				sums.total += sums.frame;
				sums.max = std::max(sums.max, sums.frame);
				sums.frame = 0.0;
			}
			m_frames++;
		}

		// Forgets the open frame, which then counts as no frame.
		void DiscardFrame()
		{
			for (auto& [key, sums] : m_sums)
			{
				sums.frame = 0.0;
			}
		}

		// The phases of the frames that ended since the last call, the largest average first. Leaves this empty, without an open frame.
		std::vector<Phase> Take()
		{
			std::vector<Phase> phases;
			if (m_frames != 0)
			{
				for (const auto& [key, sums] : m_sums)
				{
					phases.push_back({ key.first, key.second, sums.total / m_frames, sums.max });
				}
				std::ranges::stable_sort(phases, std::ranges::greater{}, &Phase::averageSeconds);
			}
			m_sums.clear();
			m_frames = 0;
			return phases;
		}

	private:
		// In seconds. The map creates them as zeros.
		struct Sums
		{
			double frame;
			double total;
			double max;
		};

		std::map<std::pair<std::string_view, std::string_view>, Sums> m_sums;	// By phase and owner.
		uint32_t m_frames = 0;
	};

	// Adds the time from its construction to its destruction to a phase. Without PhaseTimes it does nothing and reads no clock.
	class PhaseTimer
	{
	public:
		PhaseTimer(PhaseTimes* times, const char* phase, const char* owner) : m_times(times), m_phase(phase), m_owner(owner)
		{
			if (m_times != nullptr)
			{
				m_start = std::chrono::steady_clock::now();
			}
		}
		PhaseTimer(const PhaseTimer&) = delete;
		PhaseTimer& operator=(const PhaseTimer&) = delete;
		~PhaseTimer()
		{
			if (m_times != nullptr)
			{
				m_times->Add(m_phase, m_owner, std::chrono::duration<double>(std::chrono::steady_clock::now() - m_start).count());
			}
		}

	private:
		PhaseTimes* const m_times;
		const char* const m_phase;
		const char* const m_owner;
		std::chrono::steady_clock::time_point m_start;
	};
}
