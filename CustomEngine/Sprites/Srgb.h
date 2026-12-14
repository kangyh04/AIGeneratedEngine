#pragma once

#include <cmath>

namespace Sprites
{
	// The sRGB transfer function (IEC 61966-2-1).
	constexpr double c_srgbEncodedLimit = 0.04045;
	constexpr double c_srgbLinearLimit = 0.0031308;
	constexpr double c_srgbLinearSlope = 12.92;
	constexpr double c_srgbScale = 1.055;
	constexpr double c_srgbOffset = 0.055;
	constexpr double c_srgbExponent = 2.4;

	// Both values are from 0 to 1.
	inline double DecodeSrgb(double value)
	{
		return value <= c_srgbEncodedLimit ? value / c_srgbLinearSlope : std::pow((value + c_srgbOffset) / c_srgbScale, c_srgbExponent);
	}

	inline double EncodeSrgb(double value)
	{
		return value <= c_srgbLinearLimit ? value * c_srgbLinearSlope : c_srgbScale * std::pow(value, 1.0 / c_srgbExponent) - c_srgbOffset;
	}
}
