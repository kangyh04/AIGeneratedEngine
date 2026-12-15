#include "Curve.h"

#include <algorithm>
#include <array>
#include <cassert>
#include <cfloat>
#include <cmath>
#include <format>
#include <limits>
#include <stdexcept>
#include <type_traits>

namespace Animation
{
	namespace
	{
		using Reflection::PropertyType;

		template <PropertyType type, typename T>
		constexpr bool c_curveOf = std::is_same_v<std::variant_alternative_t<static_cast<size_t>(type), AnyCurve>, Curve<T>>;
		static_assert(c_curveOf<PropertyType::Bool, bool> && c_curveOf<PropertyType::Int32, int32_t> &&
			c_curveOf<PropertyType::UInt32, uint32_t> && c_curveOf<PropertyType::Float, float> &&
			c_curveOf<PropertyType::Vector2, Math::Vector2> && c_curveOf<PropertyType::Vector3, Math::Vector3> &&
			c_curveOf<PropertyType::Vector4, Math::Vector4> && c_curveOf<PropertyType::Quaternion, Math::Quaternion>,
			"AnyCurve has the types in the order of Reflection::PropertyType");

		template <typename T>
		constexpr bool c_discrete = std::is_same_v<T, bool> || std::is_same_v<T, int32_t> || std::is_same_v<T, uint32_t>;

		// Of a value that is not discrete.
		template <typename T>
		constexpr size_t c_floatCount = std::is_same_v<T, float> ? 1 : std::is_same_v<T, Math::Vector2> ? 2 : std::is_same_v<T, Math::Vector3> ? 3 : 4;

		template <typename T>
		using Floats = std::array<float, c_floatCount<T>>;

		template <typename T>
		Floats<T> ToFloats(const T& value)
		{
			if constexpr (std::is_same_v<T, float>)
			{
				return { value };
			}
			else if constexpr (std::is_same_v<T, Math::Vector2>)
			{
				return { value.x, value.y };
			}
			else if constexpr (std::is_same_v<T, Math::Vector3>)
			{
				return { value.x, value.y, value.z };
			}
			else
			{
				return { value.x, value.y, value.z, value.w };
			}
		}

		template <typename T>
		T FromFloats(const Floats<T>& floats)
		{
			if constexpr (std::is_same_v<T, float>)
			{
				return floats[0];
			}
			else if constexpr (std::is_same_v<T, Math::Vector2>)
			{
				return { floats[0], floats[1] };
			}
			else if constexpr (std::is_same_v<T, Math::Vector3>)
			{
				return { floats[0], floats[1], floats[2] };
			}
			else
			{
				return { floats[0], floats[1], floats[2], floats[3] };
			}
		}

		template <typename T>
		bool IsFinite(const T& value)
		{
			return std::ranges::all_of(ToFloats(value), [](float element) { return std::isfinite(element); });
		}

		// The names in clip data, in the order of Interpolation.
		constexpr std::array<std::string_view, 3> c_interpolationNames = { "step", "linear", "cubicspline" };

		template <typename T>
		std::string Description()
		{
			if constexpr (std::is_same_v<T, bool>)
			{
				return "a bool";
			}
			else if constexpr (std::is_integral_v<T>)
			{
				return std::format("an integer from {} to {}", std::numeric_limits<T>::min(), std::numeric_limits<T>::max());
			}
			else if constexpr (std::is_same_v<T, float>)
			{
				return "a number that a float holds";
			}
			else
			{
				return std::format("an array of {} numbers that floats hold", c_floatCount<T>);
			}
		}

		template <typename T>
		std::optional<T> ReadValue(const Json::Value& value)
		{
			if constexpr (std::is_same_v<T, bool>)
			{
				const bool* const boolean = value.AsBool();
				return boolean == nullptr ? std::nullopt : std::optional<bool>(*boolean);
			}
			else if constexpr (std::is_arithmetic_v<T>)
			{
				return value.AsNumber<T>();
			}
			else
			{
				const Json::Array* const array = value.AsArray();
				if (array == nullptr || array->size() != c_floatCount<T>)
				{
					return std::nullopt;
				}
				Floats<T> floats = {};
				for (size_t i = 0; i < floats.size(); i++)
				{
					const std::optional<float> element = (*array)[i].AsNumber<float>();
					if (!element)
					{
						return std::nullopt;
					}
					floats[i] = *element;
				}
				return FromFloats<T>(floats);
			}
		}

		template <typename T>
		Json::Value WriteValue(const T& value)
		{
			if constexpr (std::is_arithmetic_v<T>)
			{
				return value;
			}
			else
			{
				Json::Array array;
				for (const float element : ToFloats(value))
				{
					array.push_back(element);
				}
				return array;
			}
		}

		template <typename T>
		AnyCurve ReadTypedCurve(const JsonNode& node)
		{
			const std::string& name = node.GetString("interpolation");
			const auto found = std::ranges::find(c_interpolationNames, name);
			if (found == c_interpolationNames.end())
			{
				node.Fail(std::format("the interpolation \"{}\" is not step, linear or cubicspline", name));
			}
			const Interpolation interpolation = static_cast<Interpolation>(found - c_interpolationNames.begin());

			const Json::Array& timeValues = node.GetArray("times");
			std::vector<float> times;
			times.reserve(timeValues.size());
			for (size_t i = 0; i < timeValues.size(); i++)
			{
				const std::optional<float> time = timeValues[i].AsNumber<float>();
				if (!time)
				{
					node.Fail(std::format("times[{}] is not a number that a float holds", i));
				}
				times.push_back(*time);
			}

			const Json::Array& valueValues = node.GetArray("values");
			std::vector<T> values;
			values.reserve(valueValues.size());
			for (size_t i = 0; i < valueValues.size(); i++)
			{
				const std::optional<T> value = ReadValue<T>(valueValues[i]);
				if (!value)
				{
					node.Fail(std::format("values[{}] is not {}", i, Description<T>()));
				}
				values.push_back(*value);
			}

			if (const std::optional<std::string> error = Curve<T>::Check(interpolation, times, values))
			{
				node.Fail(*error);
			}
			return Curve<T>(interpolation, std::move(times), std::move(values));
		}
	}

	template <typename T>
	Curve<T>::Curve(Interpolation interpolation, std::vector<float> times, std::vector<T> values) :
		m_interpolation(interpolation),
		m_times(std::move(times)),
		m_values(std::move(values))
	{
		if (const std::optional<std::string> error = Check(m_interpolation, m_times, m_values))
		{
			throw std::runtime_error(std::format("The keys do not make a curve: {}.", *error));
		}
	}

	template <typename T>
	std::optional<std::string> Curve<T>::Check(Interpolation interpolation, const std::vector<float>& times, const std::vector<T>& values)
	{
		const bool cubic = interpolation == Interpolation::CubicSpline;
		if (c_discrete<T> && interpolation != Interpolation::Step)
		{
			return "bools and integers take step interpolation only";
		}
		const size_t minKeys = cubic ? 2 : 1;
		if (times.size() < minKeys)
		{
			return std::format("there are {} keys instead of at least {}", times.size(), minKeys);
		}
		for (size_t i = 0; i < times.size(); i++)
		{
			if (!(times[i] >= 0.0f && times[i] <= FLT_MAX))
			{
				return std::format("times[{}] is {}, which is not a finite time from 0", i, times[i]);
			}
			if (i > 0 && !(times[i] > times[i - 1]))
			{
				return std::format("times[{}] is {}, which is not after times[{}]", i, times[i], i - 1);
			}
		}
		const size_t valuesPerKey = cubic ? 3 : 1;
		if (values.size() != times.size() * valuesPerKey)
		{
			return std::format("there are {} values for {} keys instead of {}", values.size(), times.size(), times.size() * valuesPerKey);
		}
		if constexpr (!c_discrete<T>)
		{
			for (size_t i = 0; i < values.size(); i++)
			{
				if (!IsFinite(values[i]))
				{
					return std::format("values[{}] is not finite", i);
				}
				if constexpr (std::is_same_v<T, Math::Quaternion>)
				{
					const bool tangent = cubic && i % valuesPerKey != 1;
					const Math::Vector4 quaternion = { values[i].x, values[i].y, values[i].z, values[i].w };
					const float squaredLength = Math::Dot(quaternion, quaternion);
					if (!tangent && !(std::abs(squaredLength - 1.0f) <= c_unitQuaternionTolerance))
					{
						return std::format("values[{}] is a quaternion of the squared length {} instead of 1", i, squaredLength);
					}
				}
			}
		}
		return std::nullopt;
	}

	template <typename T>
	T Curve<T>::Sample(float seconds) const
	{
		assert(std::isfinite(seconds) && "the time is not finite");
		const bool cubic = m_interpolation == Interpolation::CubicSpline;
		const auto value = [&](size_t key) -> T { return m_values[cubic ? key * 3 + 1 : key]; };

		// The first key after the time.
		const size_t next = static_cast<size_t>(std::ranges::upper_bound(m_times, seconds) - m_times.begin());
		if (next == 0)
		{
			return value(0);
		}
		// The time of a key takes its value as it is (glTF 2.0, C.1).
		const size_t key = next - 1;
		if (next == m_times.size() || m_times[key] == seconds || m_interpolation == Interpolation::Step)
		{
			return value(key);
		}

		if constexpr (c_discrete<T>)
		{
			assert(false && "Check lets discrete values take step interpolation only");
			return value(key);
		}
		else
		{
			const float duration = m_times[next] - m_times[key];
			const float t = std::clamp((seconds - m_times[key]) / duration, 0.0f, 1.0f);
			if (m_interpolation == Interpolation::Linear)
			{
				if constexpr (std::is_same_v<T, Math::Quaternion>)
				{
					return Math::Slerp(value(key), value(next), t);
				}
				else if constexpr (std::is_same_v<T, float>)
				{
					return std::lerp(value(key), value(next), t);
				}
				else
				{
					return Math::Lerp(value(key), value(next), t);
				}
			}

			// glTF 2.0, C.5: the value at the key and the next one, and the out-tangent of the key and the in-tangent of the next.
			const float t2 = t * t;
			const float t3 = t2 * t;
			const float startWeight = 2.0f * t3 - 3.0f * t2 + 1.0f;
			const float outWeight = duration * (t3 - 2.0f * t2 + t);
			const float endWeight = -2.0f * t3 + 3.0f * t2;
			const float inWeight = duration * (t3 - t2);
			const Floats<T> start = ToFloats(value(key));
			const Floats<T> out = ToFloats(m_values[key * 3 + 2]);
			const Floats<T> end = ToFloats(value(next));
			const Floats<T> in = ToFloats(m_values[next * 3]);
			Floats<T> result = {};
			for (size_t i = 0; i < result.size(); i++)
			{
				result[i] = startWeight * start[i] + outWeight * out[i] + endWeight * end[i] + inWeight * in[i];
			}
			const T interpolated = FromFloats<T>(result);
			if (!IsFinite(interpolated))
			{
				throw std::runtime_error(std::format("The cubic spline between the keys at {} s and {} s gives a value that is not finite at {} s.",
					m_times[key], m_times[next], seconds));
			}
			if constexpr (std::is_same_v<T, Math::Quaternion>)
			{
				const Math::Vector4 sum = { interpolated.x, interpolated.y, interpolated.z, interpolated.w };
				const float squaredLength = Math::Dot(sum, sum);
				if (!(squaredLength >= FLT_MIN))
				{
					throw std::runtime_error(std::format("The cubic spline between the keys at {} s and {} s gives a quaternion too close to 0 to "
						"normalize at {} s.", m_times[key], m_times[next], seconds));
				}
				const Math::Vector4 unit = Math::Normalize(sum);
				return { unit.x, unit.y, unit.z, unit.w };
			}
			else
			{
				return interpolated;
			}
		}
	}

	template class Curve<bool>;
	template class Curve<int32_t>;
	template class Curve<uint32_t>;
	template class Curve<float>;
	template class Curve<Math::Vector2>;
	template class Curve<Math::Vector3>;
	template class Curve<Math::Vector4>;
	template class Curve<Math::Quaternion>;

	AnyCurve ReadCurve(const JsonNode& node, Reflection::PropertyType type)
	{
		switch (type)
		{
		case PropertyType::Bool:
			return ReadTypedCurve<bool>(node);
		case PropertyType::Int32:
			return ReadTypedCurve<int32_t>(node);
		case PropertyType::UInt32:
			return ReadTypedCurve<uint32_t>(node);
		case PropertyType::Float:
			return ReadTypedCurve<float>(node);
		case PropertyType::Vector2:
			return ReadTypedCurve<Math::Vector2>(node);
		case PropertyType::Vector3:
			return ReadTypedCurve<Math::Vector3>(node);
		case PropertyType::Vector4:
			return ReadTypedCurve<Math::Vector4>(node);
		case PropertyType::Quaternion:
			return ReadTypedCurve<Math::Quaternion>(node);
		case PropertyType::String:
		case PropertyType::Pointer:
		case PropertyType::Array:
			break;
		}
		node.Fail("strings, pointers and arrays have no curves");
	}

	void WriteCurve(const AnyCurve& curve, Json::Object& members)
	{
		std::visit([&](const auto& typed)
		{
			Json::Array times;
			for (const float time : typed.GetTimes())
			{
				times.push_back(time);
			}
			Json::Array values;
			for (const auto& value : typed.GetValues())
			{
				values.push_back(WriteValue(value));
			}
			members.push_back({ "interpolation", std::string(c_interpolationNames[static_cast<size_t>(typed.GetInterpolation())]) });
			members.push_back({ "times", std::move(times) });
			members.push_back({ "values", std::move(values) });
		}, curve);
	}
}
