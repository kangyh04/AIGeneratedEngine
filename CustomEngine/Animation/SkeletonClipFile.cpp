#include "SkeletonClipFile.h"

#include <array>
#include <bit>
#include <cfloat>
#include <cmath>
#include <cstring>
#include <format>
#include <optional>
#include <stdexcept>

// A skeleton clip file is little-endian binary, the fields one after another without padding:
//   header: the magic "CECL", the version (uint32), the length in seconds (float), whether it loops (uint32, 0 or 1) and the count
//     of curves (uint32)
//   curves: the byte length of the joint name (uint32) and its UTF-8 bytes, the channel (uint32, the value of TransformChannel),
//     the interpolation (uint32, the value of Interpolation), the count of keys (uint32), the times (float each) and the values
//     (float each)
// Nothing follows the last curve.

namespace Animation
{
	namespace
	{
		static_assert(std::endian::native == std::endian::little, "Skeleton clip files are little-endian and copied to and from memory as they are.");

		constexpr std::array<char, 4> c_magic = { 'C', 'E', 'C', 'L' };
		constexpr uint32_t c_version = 1;
		constexpr size_t c_headerBytes = c_magic.size() + 4 * sizeof(uint32_t);
		constexpr size_t c_curveFixedBytes = 4 * sizeof(uint32_t);
		constexpr uint32_t c_channelCount = 3;
		constexpr uint32_t c_interpolationCount = 3;
		constexpr uint32_t c_quaternionFloats = 4;
		constexpr uint32_t c_vectorFloats = 3;
		constexpr uint32_t c_cubicValuesPerKey = 3;	// In-tangent, value, out-tangent.
		constexpr uint32_t c_cubicValue = 1;

		constexpr std::string_view c_saveSource = "Skeleton clip to save";

		[[noreturn]] void Fail(std::string_view source, std::string_view message)
		{
			throw std::runtime_error(std::format("{}: {}.", source, message));
		}

		[[noreturn]] void Fail(std::string_view source, std::string_view where, std::string_view message)
		{
			throw std::runtime_error(std::format("{}, {}: {}.", source, where, message));
		}

		// Reads fields one after another from the start of the data.
		class Reader
		{
		public:
			Reader(std::span<const std::byte> data, std::string_view source) : m_data(data), m_source(source) {}

			// `what` names the field in the error if the data ends before it.
			void Read(void* destination, size_t size, std::string_view what)
			{
				if (size > GetLeft())
				{
					Fail(m_source, std::format("it is cut short in {} at byte {}", what, m_offset));
				}
				std::memcpy(destination, m_data.data() + m_offset, size);
				m_offset += size;
			}

			template <typename T>
			T Read(std::string_view what)
			{
				T value;
				Read(&value, sizeof(value), what);
				return value;
			}

			// Checks that the data holds the array before it allocates the memory.
			template <typename T>
			std::vector<T> ReadArray(size_t count, std::string_view what)
			{
				if (count > GetLeft() / sizeof(T))
				{
					Fail(m_source, std::format("it is cut short in {} at byte {}", what, m_offset));
				}
				std::vector<T> values(count);
				Read(values.data(), count * sizeof(T), what);
				return values;
			}

			size_t GetLeft() const { return m_data.size() - m_offset; }

		private:
			std::span<const std::byte> m_data;
			std::string_view m_source;
			size_t m_offset = 0;
		};

		template <typename T>
		void Append(std::vector<std::byte>& data, const T& value)
		{
			const auto bytes = std::as_bytes(std::span(&value, 1));
			data.insert(data.end(), bytes.begin(), bytes.end());
		}

		template <typename T>
		void AppendArray(std::vector<std::byte>& data, std::span<const T> values)
		{
			const auto bytes = std::as_bytes(values);
			data.insert(data.end(), bytes.begin(), bytes.end());
		}

		uint32_t ValuesPerKey(Interpolation interpolation)
		{
			return interpolation == Interpolation::CubicSpline ? c_cubicValuesPerKey : 1;
		}

		uint32_t FloatsPerValue(TransformChannel channel)
		{
			return channel == TransformChannel::Rotation ? c_quaternionFloats : c_vectorFloats;
		}

		std::optional<std::string> CheckLength(float length, bool looping)
		{
			if (!(length >= 0.0f && length <= FLT_MAX))
			{
				return std::format("the length {} s is not a finite time from 0", length);
			}
			if (looping && length == 0.0f)
			{
				return "a looping clip has the length 0";
			}
			return std::nullopt;
		}

		// The rules of Curve::Check for the keys of a curve of Vector3 values or quaternions, with the times within the length.
		std::optional<std::string> CheckKeys(const SkeletonCurve& curve, float length)
		{
			const uint32_t valuesPerKey = ValuesPerKey(curve.interpolation);
			const size_t minKeys = curve.interpolation == Interpolation::CubicSpline ? 2 : 1;
			if (curve.times.size() < minKeys)
			{
				return std::format("there are {} keys instead of at least {}", curve.times.size(), minKeys);
			}
			for (size_t i = 0; i < curve.times.size(); i++)
			{
				if (!(curve.times[i] >= 0.0f && curve.times[i] <= length))
				{
					return std::format("times[{}] is {}, which is not a time from 0 to the length {} s", i, curve.times[i], length);
				}
				if (i > 0 && !(curve.times[i] > curve.times[i - 1]))
				{
					return std::format("times[{}] is {}, which is not after times[{}]", i, curve.times[i], i - 1);
				}
			}
			const uint32_t floats = FloatsPerValue(curve.channel);
			if (curve.values.size() != curve.times.size() * valuesPerKey * floats)
			{
				return std::format("there are {} floats of values for {} keys instead of {}", curve.values.size(), curve.times.size(),
					curve.times.size() * valuesPerKey * floats);
			}
			for (size_t i = 0; i < curve.values.size(); i += floats)
			{
				float squaredLength = 0.0f;
				for (size_t k = i; k < i + floats; k++)
				{
					if (!std::isfinite(curve.values[k]))
					{
						return std::format("value {} is not finite", i / floats);
					}
					squaredLength += curve.values[k] * curve.values[k];
				}
				const bool tangent = valuesPerKey == c_cubicValuesPerKey && (i / floats) % valuesPerKey != c_cubicValue;
				if (curve.channel == TransformChannel::Rotation && !tangent && !(std::abs(squaredLength - 1.0f) <= c_unitQuaternionTolerance))
				{
					return std::format("value {} has the squared length {}, which is not 1", i / floats, squaredLength);
				}
			}
			return std::nullopt;
		}

		// Everything LoadSkeletonClip promises beyond the layout of the data.
		void Validate(const SkeletonClipData& clip, std::string_view source)
		{
			if (const std::optional<std::string> error = CheckLength(clip.length, clip.looping))
			{
				Fail(source, *error);
			}
			if (clip.curves.size() > c_maxSkeletonCurves)
			{
				Fail(source, std::format("it has {} curves, more than the limit of {}", clip.curves.size(), c_maxSkeletonCurves));
			}
			size_t keys = 0;
			for (size_t i = 0; i < clip.curves.size(); i++)
			{
				const SkeletonCurve& curve = clip.curves[i];
				const std::string where = std::format("curves[{}]", i);
				if (curve.joint.empty() || curve.joint.size() > Meshes::c_maxJointNameBytes)
				{
					Fail(source, where, std::format("the joint name has {} bytes instead of 1 to {}", curve.joint.size(), Meshes::c_maxJointNameBytes));
				}
				if (static_cast<uint32_t>(curve.channel) >= c_channelCount || static_cast<uint32_t>(curve.interpolation) >= c_interpolationCount)
				{
					Fail(source, where, std::format("the channel {} or the interpolation {} does not exist", static_cast<uint32_t>(curve.channel),
						static_cast<uint32_t>(curve.interpolation)));
				}
				for (size_t k = 0; k < i; k++)
				{
					if (clip.curves[k].joint == curve.joint && clip.curves[k].channel == curve.channel)
					{
						Fail(source, where, std::format("curves[{}] has the same channel of the joint \"{}\"", k, curve.joint));
					}
				}
				keys += curve.times.size();
				if (keys > c_maxSkeletonKeys)
				{
					Fail(source, where, std::format("the curves have more keys than the limit of {}", c_maxSkeletonKeys));
				}
				if (const std::optional<std::string> error = CheckKeys(curve, clip.length))
				{
					Fail(source, where, *error);
				}
			}
		}
	}

	extern const uint64_t c_maxSkeletonClipBytes = c_headerBytes + uint64_t{ c_maxSkeletonCurves } * (c_curveFixedBytes + Meshes::c_maxJointNameBytes) +
		uint64_t{ c_maxSkeletonKeys } * (1 + c_cubicValuesPerKey * c_quaternionFloats) * sizeof(float);

	bool IsSkeletonClip(std::span<const std::byte> data)
	{
		return data.size() >= c_magic.size() && std::memcmp(data.data(), c_magic.data(), c_magic.size()) == 0;
	}

	std::vector<std::byte> SaveSkeletonClip(const SkeletonClipData& clip)
	{
		Validate(clip, c_saveSource);
		std::vector<std::byte> data;
		Append(data, c_magic);
		Append(data, c_version);
		Append(data, clip.length);
		Append(data, uint32_t{ clip.looping ? 1u : 0u });
		Append(data, static_cast<uint32_t>(clip.curves.size()));
		for (const SkeletonCurve& curve : clip.curves)
		{
			Append(data, static_cast<uint32_t>(curve.joint.size()));
			AppendArray(data, std::span<const char>(curve.joint));
			Append(data, static_cast<uint32_t>(curve.channel));
			Append(data, static_cast<uint32_t>(curve.interpolation));
			Append(data, static_cast<uint32_t>(curve.times.size()));
			AppendArray(data, std::span<const float>(curve.times));
			AppendArray(data, std::span<const float>(curve.values));
		}
		return data;
	}

	SkeletonClipData LoadSkeletonClip(std::span<const std::byte> data, std::string_view source)
	{
		Reader reader(data, source);
		std::array<char, c_magic.size()> magic;
		reader.Read(magic.data(), magic.size(), "the header");
		if (magic != c_magic)
		{
			Fail(source, "it does not start with \"CECL\", so it is not a skeleton clip file");
		}
		const uint32_t version = reader.Read<uint32_t>("the header");
		if (version != c_version)
		{
			Fail(source, std::format("the version is {} instead of {}", version, c_version));
		}
		SkeletonClipData clip;
		clip.length = reader.Read<float>("the header");
		const uint32_t looping = reader.Read<uint32_t>("the header");
		if (looping > 1)
		{
			Fail(source, std::format("the loop flag is {} instead of 0 or 1", looping));
		}
		clip.looping = looping == 1;
		const uint32_t curveCount = reader.Read<uint32_t>("the header");
		if (curveCount > c_maxSkeletonCurves)
		{
			Fail(source, std::format("it has {} curves, more than the limit of {}", curveCount, c_maxSkeletonCurves));
		}

		size_t keys = 0;
		clip.curves.resize(curveCount);
		for (size_t i = 0; i < clip.curves.size(); i++)
		{
			SkeletonCurve& curve = clip.curves[i];
			const std::string where = std::format("curves[{}]", i);
			const uint32_t nameBytes = reader.Read<uint32_t>("the curves");
			if (nameBytes > Meshes::c_maxJointNameBytes)
			{
				Fail(source, where, std::format("the joint name has {} bytes, more than the limit of {}", nameBytes, Meshes::c_maxJointNameBytes));
			}
			curve.joint.resize(nameBytes);
			reader.Read(curve.joint.data(), nameBytes, "the curves");
			const uint32_t channel = reader.Read<uint32_t>("the curves");
			const uint32_t interpolation = reader.Read<uint32_t>("the curves");
			if (channel >= c_channelCount || interpolation >= c_interpolationCount)
			{
				Fail(source, where, std::format("the channel {} or the interpolation {} does not exist", channel, interpolation));
			}
			curve.channel = static_cast<TransformChannel>(channel);
			curve.interpolation = static_cast<Interpolation>(interpolation);
			const uint32_t keyCount = reader.Read<uint32_t>("the curves");
			if (keyCount > c_maxSkeletonKeys - keys)
			{
				Fail(source, where, std::format("the curves have more keys than the limit of {}", c_maxSkeletonKeys));
			}
			keys += keyCount;
			curve.times = reader.ReadArray<float>(keyCount, "the curves");
			curve.values = reader.ReadArray<float>(size_t{ keyCount } * ValuesPerKey(curve.interpolation) * FloatsPerValue(curve.channel), "the curves");
		}
		if (reader.GetLeft() != 0)
		{
			Fail(source, std::format("{} bytes follow the last curve", reader.GetLeft()));
		}
		Validate(clip, source);
		return clip;
	}
}
