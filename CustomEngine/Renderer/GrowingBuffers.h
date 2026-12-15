#pragma once

#include "..\RHI\Device.h"

#include <algorithm>
#include <bit>
#include <format>
#include <stdexcept>

namespace CustomEngine
{
	// The elements of a buffer that has to hold `count` of them: the next power of two, so that a growing scene makes few buffers, or
	// as many as fit in maxBytes. Throws std::runtime_error, naming the buffer, if `count` elements do not fit.
	inline uint32_t GrowCapacity(uint64_t count, uint32_t stride, uint32_t maxBytes, const char* name)
	{
		const uint32_t most = maxBytes / stride;
		if (count > most)
		{
			throw std::runtime_error(std::format("The frame has {} elements for the buffer \"{}\", which holds at most {}.", count, name, most));
		}
		return std::min(std::bit_ceil(static_cast<uint32_t>(count)), most);
	}

	// A PerFrameBuffer for any number of elements from frame to frame.
	template <typename T>
	class GrowingFrameBuffer
	{
	public:
		explicit GrowingFrameBuffer(const char* name) : m_name(name) {}

		// As PerFrameBuffer::Write, for at least one element. Throws std::runtime_error for more than fit in a PerFrameBuffer.
		uint32_t Write(RHI::Device& device, std::vector<T>& elements)
		{
			const size_t count = elements.size();
			if (count > m_capacity)
			{
				const uint32_t capacity = GrowCapacity(count, sizeof(T), RHI::c_maxPerFrameBufferSize, m_name);
				m_buffer = device.CreatePerFrameBuffer(sizeof(T), capacity, m_name);
				m_capacity = capacity;
			}
			elements.resize(m_capacity);	// A write sets every element of the buffer.
			const uint32_t index = m_buffer->Write(std::as_bytes(std::span(elements)));
			elements.resize(count);
			return index;
		}

	private:
		const char* m_name;
		std::unique_ptr<RHI::PerFrameBuffer> m_buffer;
		uint32_t m_capacity = 0;
	};
}
