#pragma once

#include <cstdint>
#include <numeric>
#include <stdexcept>
#include <vector>

namespace RHI
{
	// Hands out the indices of a descriptor heap. A freed index is handed out again by the next call.
	class BindlessIndexAllocator
	{
	public:
		// The list of free indices starts full, so Free never allocates memory.
		explicit BindlessIndexAllocator(uint32_t capacity) : m_free(capacity)
		{
			std::iota(m_free.rbegin(), m_free.rend(), 0u);
		}

		uint32_t Allocate()
		{
			if (m_free.empty())
			{
				throw std::runtime_error("Every bindless index is in use.");
			}
			const uint32_t index = m_free.back();
			m_free.pop_back();
			return index;
		}

		void Free(uint32_t index)
		{
			m_free.push_back(index);
		}

	private:
		std::vector<uint32_t> m_free;
	};
}
