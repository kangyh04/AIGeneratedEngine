// Values that the keys of clips name, in clip data of JSON (Plugins\Animation\Clip.cpp) and in skeleton clip files
// (SkeletonClipFile.h).
#pragma once

namespace Animation
{
	// How a curve gives the values between two keys, with the meaning of glTF 2.0 (section 3.11 and appendix C): the value of the
	// key before (step), a straight line or for a quaternion the shorter arc (linear), or a cubic Hermite spline through keys
	// that each have an in-tangent, a value and an out-tangent, the tangents multiplied by the time between the keys (cubic
	// spline), after which a quaternion is normalized. Before the first key and after the last, the value of that key holds.
	enum class Interpolation
	{
		Step,
		Linear,
		CubicSpline,
	};

	// How far the squared length of a quaternion value can be from 1. Half of what Math allows, so that rounding never makes the
	// interpolation in float assert.
	constexpr float c_unitQuaternionTolerance = 5e-4f;

	// The part of a transform or a joint pose that a track animates.
	enum class TransformChannel
	{
		Position,
		Rotation,
		Scale,
	};
}
