#pragma once

#include <algorithm>
#include <cstdint>
#include <span>

namespace CustomEngine
{
	// Calls `draw` with each draw whose game object is visible, in their order. Both are ascending by the index of the game object
	// in Spatial::SpatialModule::GetGameObjects, the draws by their member `index`; several draws can have the same game object.
	template <typename TDraw, typename TFunction>
	void ForEachVisible(std::span<const TDraw> draws, std::span<const uint32_t> visible, TFunction draw)
	{
		auto next = visible.begin();
		for (const TDraw& candidate : draws)
		{
			next = std::lower_bound(next, visible.end(), candidate.index);
			if (next == visible.end())
			{
				return;
			}
			if (*next == candidate.index)
			{
				draw(candidate);
			}
		}
	}
}
