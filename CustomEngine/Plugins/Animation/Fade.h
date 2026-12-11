#pragma once

#include "AnimationModule.h"

#include <algorithm>
#include <cstddef>
#include <iterator>
#include <utility>
#include <vector>

namespace Animation
{
	// Entries that an Animator plays together: the clips without a controller, or the states of a controller layer. The last
	// entry fades in over a crossfade while the others fade out in proportion to the weights they had when it started, and the
	// others stop at its end. TEntry has a float member startWeight, which belongs to the fade.
	template <typename TEntry>
	struct Fade
	{
		// From 0 to 1 over the crossfade, or 1 without one.
		float GetProgress() const
		{
			return entries.size() > 1 ? std::min(elapsed / seconds, 1.0f) : 1.0f;
		}

		// Of the entry at the index in this frame. They add up to 1.
		float GetWeight(size_t index) const
		{
			const float progress = GetProgress();
			return index + 1 == entries.size() ? progress : entries[index].startWeight * (1.0f - progress);
		}

		// The entry alone, without a crossfade.
		void Play(TEntry entry)
		{
			entry.startWeight = 1.0f;
			entries.clear();
			entries.push_back(std::move(entry));
			seconds = 0.0f;
			elapsed = 0.0f;
		}

		// Fades the entry in over the seconds, which are more than 0, from the entries, which are not none. Keeps at most
		// c_maxCrossFadeClips entries: past it, the one with the smallest weight stops.
		void CrossFade(TEntry entry, float fadeSeconds)
		{
			// The weights of now become those that the crossfade starts from.
			for (size_t i = 0; i < entries.size(); i++)
			{
				entries[i].startWeight = GetWeight(i);
			}
			if (entries.size() == c_maxCrossFadeClips)
			{
				// The first of the smallest, so the oldest of equal ones.
				entries.erase(std::ranges::min_element(entries, {}, &TEntry::startWeight));
				float sum = 0.0f;
				for (const TEntry& other : entries)
				{
					sum += other.startWeight;
				}
				for (TEntry& other : entries)
				{
					other.startWeight /= sum;
				}
			}
			entry.startWeight = 0.0f;
			entries.push_back(std::move(entry));
			seconds = fadeSeconds;
			elapsed = 0.0f;
		}

		// Moves the crossfade on by the seconds, from 0, and stops the entries that faded out once it ends.
		void Advance(float elapsedSeconds)
		{
			if (entries.size() > 1)
			{
				elapsed += elapsedSeconds;
				if (GetProgress() >= 1.0f)
				{
					entries.erase(entries.begin(), std::prev(entries.end()));
				}
			}
		}

		std::vector<TEntry> entries;	// The oldest first, so the last is the one that came last.
		float seconds = 0.0f;	// Of the crossfade to the last entry while there are others.
		float elapsed = 0.0f;
	};
}
