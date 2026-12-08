#pragma once

#include <cstdint>
#include <immintrin.h>

namespace Environments
{
	// The largest finite 16-bit float (IEEE 754 binary16), the float of RHI::Format::R16G16B16A16Float and R16G16Float.
	constexpr float c_maxHalf = 65504.0f;

	// With the F16C instructions, which every CPU with AVX2 has (the projects build with /arch:AVX2). Rounds to the nearest half;
	// a value beyond c_maxHalf becomes infinity.
	inline uint16_t ToHalf(float value)
	{
		return static_cast<uint16_t>(_mm_extract_epi16(_mm_cvtps_ph(_mm_set_ss(value), _MM_FROUND_TO_NEAREST_INT), 0));
	}

	inline float FromHalf(uint16_t half)
	{
		return _mm_cvtss_f32(_mm_cvtph_ps(_mm_cvtsi32_si128(half)));
	}
}
