#pragma once

#include <algorithm>
#include <cstdint>
#include <optional>

namespace CustomEngine
{
	// Sums up the times of frames in intervals of a second. Each frame belongs to one interval, which ends with the frame that brings
	// it to a second or more, so an interval is longer than a second by a part of its last frame.
	class FrameTimes
	{
	public:
		struct Interval
		{
			uint32_t frames;
			double averageSeconds;
			double maxSeconds;
			double averageGpuSeconds;	// Of the frames with a GPU time, 0 if none has one.
		};

		// Adds a frame and returns the interval that it ends, if it ends one. A GPU time of 0 says that there is none.
		std::optional<Interval> Add(double frameSeconds, double gpuSeconds)
		{
			m_frames++;
			m_seconds += frameSeconds;
			m_maxSeconds = std::max(m_maxSeconds, frameSeconds);
			if (gpuSeconds > 0.0)
			{
				m_gpuFrames++;
				m_gpuSeconds += gpuSeconds;
			}
			if (m_seconds < c_intervalSeconds)
			{
				return std::nullopt;
			}
			const Interval interval = { m_frames, m_seconds / m_frames, m_maxSeconds, m_gpuFrames == 0 ? 0.0 : m_gpuSeconds / m_gpuFrames };
			*this = {};
			return interval;
		}

	private:
		static constexpr double c_intervalSeconds = 1.0;

		uint32_t m_frames = 0;
		uint32_t m_gpuFrames = 0;
		double m_seconds = 0.0;
		double m_maxSeconds = 0.0;
		double m_gpuSeconds = 0.0;
	};
}
