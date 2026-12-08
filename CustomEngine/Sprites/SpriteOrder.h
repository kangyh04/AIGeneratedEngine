#pragma once

#include <algorithm>
#include <compare>
#include <span>

namespace Sprites
{
	// The order in which the graphics module draws sprites, for draws with a `sequence`, their order in the world, which breaks
	// ties so that every frame draws them alike.

	// Translucent world sprites: the largest `viewDepth` first, so that nearer ones blend over farther ones. NaN takes the place
	// that std::strong_order gives it.
	template <typename TDraw>
	void SortFarToNear(std::span<TDraw> draws)
	{
		std::ranges::sort(draws, [](const TDraw& a, const TDraw& b)
		{
			const std::strong_ordering depth = std::strong_order(b.viewDepth, a.viewDepth);
			return depth != 0 ? depth < 0 : a.sequence < b.sequence;
		});
	}

	// Screen sprites: the smallest `order` first, so that larger orders draw over smaller ones.
	template <typename TDraw>
	void SortByOrder(std::span<TDraw> draws)
	{
		std::ranges::sort(draws, [](const TDraw& a, const TDraw& b)
		{
			return a.order != b.order ? a.order < b.order : a.sequence < b.sequence;
		});
	}
}
