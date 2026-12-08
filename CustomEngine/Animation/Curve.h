#pragma once

#include "Clip.h"

#include "..\Math\Quaternion.h"
#include "..\Reflection\Reflection.h"

#include <cstdint>
#include <optional>
#include <string>
#include <variant>
#include <vector>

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

	// Keys of one value over time. T is bool, int32_t, uint32_t, float, Math::Vector2/3/4 or Math::Quaternion.
	template <typename T>
	class Curve
	{
	public:
		// Throws std::runtime_error for keys that Check rejects.
		Curve(Interpolation interpolation, std::vector<float> times, std::vector<T> values);

		// Why the keys do not make a curve, or nothing if they do. The times are seconds, finite, from 0 and increasing, at least one
		// of them and two for a cubic spline. There is a value for each time, or for a cubic spline three in the order in-tangent,
		// value, out-tangent, as in glTF. Bools and integers take step interpolation only. Floats are finite, and the values of
		// quaternions, not their tangents, have the length 1 (c_unitQuaternionTolerance).
		static std::optional<std::string> Check(Interpolation interpolation, const std::vector<float>& times, const std::vector<T>& values);

		Interpolation GetInterpolation() const { return m_interpolation; }
		const std::vector<float>& GetTimes() const { return m_times; }
		const std::vector<T>& GetValues() const { return m_values; }

		// The value at the time, which is finite. Throws std::runtime_error where a cubic spline gives a value that is not finite or
		// a quaternion too close to 0 to normalize, which the keys alone do not rule out.
		T Sample(float seconds) const;

	private:
		Interpolation m_interpolation;
		std::vector<float> m_times;
		std::vector<T> m_values;
	};

	// The types are in the order of Reflection::PropertyType, so that index() is the type of the values.
	using AnyCurve = std::variant<Curve<bool>, Curve<int32_t>, Curve<uint32_t>, Curve<float>, Curve<Math::Vector2>, Curve<Math::Vector3>,
		Curve<Math::Vector4>, Curve<Math::Quaternion>>;

	inline Reflection::PropertyType TypeOf(const AnyCurve& curve)
	{
		return static_cast<Reflection::PropertyType>(curve.index());
	}

	// Reads the members "interpolation" ("step", "linear" or "cubicspline"), "times" (numbers) and "values" of a track whose values
	// have the type, which is not String or Pointer: bools, numbers, or arrays of numbers, x first, for vectors and quaternions.
	AnyCurve ReadCurve(const JsonNode& node, Reflection::PropertyType type);

	// Adds the members that ReadCurve reads.
	void WriteCurve(const AnyCurve& curve, Json::Object& members);
}
