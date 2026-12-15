#include "Pose.h"

#include <algorithm>
#include <cassert>
#include <functional>

namespace Animation
{
	namespace
	{
		using Reflection::PropertyType;

		constexpr float c_halfWeight = 0.5f;
		constexpr std::array<float, 4> c_noTurn = { 0.0f, 0.0f, 0.0f, 1.0f };

		Math::Vector4 ToVector4(const std::array<float, 4>& floats)
		{
			return { floats[0], floats[1], floats[2], floats[3] };
		}

		std::array<float, 4> ToFloats(const Math::Vector4& vector)
		{
			return { vector.x, vector.y, vector.z, vector.w };
		}

		Math::Quaternion ToQuaternion(const std::array<float, 4>& floats)
		{
			return { floats[0], floats[1], floats[2], floats[3] };
		}

		std::array<float, 4> ToFloats(const Math::Quaternion& quaternion)
		{
			return { quaternion.x, quaternion.y, quaternion.z, quaternion.w };
		}

		bool IsDiscrete(PropertyType type)
		{
			return type == PropertyType::Bool || type == PropertyType::Int32 || type == PropertyType::UInt32 || type == PropertyType::String;
		}

		bool Before(const void* a, const void* b)
		{
			return std::less<>()(a, b);
		}

		// The normalized line from a to b by the weight, b turned to the half of the sphere of a first.
		std::array<float, 4> QuaternionLine(const std::array<float, 4>& a, std::array<float, 4> b, float weight)
		{
			Math::Vector4 end = ToVector4(b);
			if (Math::Dot(ToVector4(a), end) < 0.0f)
			{
				end = end * -1.0f;
			}
			return ToFloats(Math::Normalize(ToVector4(a) * (1.0f - weight) + end * weight));
		}

		PoseValue Combine(const PoseValue& base, const PoseValue& layer, LayerBlending blending, float weight)
		{
			PoseValue result = base;
			if (blending == LayerBlending::Override)
			{
				if (weight == 1.0f)
				{
					return layer;
				}
				if (IsDiscrete(layer.type))
				{
					return weight >= c_halfWeight ? layer : base;
				}
				if (layer.type == PropertyType::Quaternion)
				{
					result.floats = QuaternionLine(base.floats, layer.floats, weight);
				}
				else
				{
					for (size_t i = 0; i < result.floats.size(); i++)
					{
						result.floats[i] = base.floats[i] * (1.0f - weight) + layer.floats[i] * weight;
					}
				}
				return result;
			}

			assert(!IsDiscrete(layer.type) && "a difference is not a bool, an integer or a string");
			if (layer.type == PropertyType::Quaternion)
			{
				// Applied before the base, so in the local axes of the target.
				const Math::Quaternion turn = ToQuaternion(QuaternionLine(c_noTurn, layer.floats, weight));
				result.floats = ToFloats(Math::Normalize(turn * ToQuaternion(base.floats)));
			}
			else
			{
				for (size_t i = 0; i < result.floats.size(); i++)
				{
					result.floats[i] = base.floats[i] + layer.floats[i] * weight;
				}
			}
			return result;
		}
	}

	void Pose::Add(bool& target, bool value, float weight)
	{
		Push(&target, PropertyType::Bool, {}, value ? 1 : 0, weight);
	}

	void Pose::Add(int32_t& target, int32_t value, float weight)
	{
		Push(&target, PropertyType::Int32, {}, static_cast<uint32_t>(value), weight);
	}

	void Pose::Add(uint32_t& target, uint32_t value, float weight)
	{
		Push(&target, PropertyType::UInt32, {}, value, weight);
	}

	void Pose::Add(float& target, float value, float weight)
	{
		Push(&target, PropertyType::Float, { value, 0.0f, 0.0f, 0.0f }, 0, weight);
	}

	void Pose::Add(Math::Vector2& target, const Math::Vector2& value, float weight)
	{
		Push(&target, PropertyType::Vector2, { value.x, value.y, 0.0f, 0.0f }, 0, weight);
	}

	void Pose::Add(Math::Vector3& target, const Math::Vector3& value, float weight)
	{
		Push(&target, PropertyType::Vector3, { value.x, value.y, value.z, 0.0f }, 0, weight);
	}

	void Pose::Add(Math::Vector4& target, const Math::Vector4& value, float weight)
	{
		Push(&target, PropertyType::Vector4, { value.x, value.y, value.z, value.w }, 0, weight);
	}

	void Pose::Add(Math::Quaternion& target, const Math::Quaternion& value, float weight)
	{
		Push(&target, PropertyType::Quaternion, { value.x, value.y, value.z, value.w }, 0, weight);
	}

	void Pose::Add(std::string& target, std::string_view value, float weight)
	{
		Push(&target, PropertyType::String, {}, 0, weight);
		m_samples.back().text = value;
	}

	void Pose::Push(void* target, PropertyType type, const std::array<float, 4>& floats, uint32_t bits, float weight)
	{
		assert(weight >= c_minWeight && weight <= FLT_MAX && "the weight is below c_minWeight or not finite");
		m_samples.push_back({ target, type, static_cast<uint32_t>(m_samples.size()), weight, floats, {}, bits, false });
	}

	void Pose::Subtract(size_t first, const Pose& reference)
	{
		assert(first <= m_samples.size() && "there are fewer values than that");
		for (size_t i = first; i < m_samples.size(); i++)
		{
			Sample& sample = m_samples[i];
			if (IsDiscrete(sample.type))
			{
				continue;
			}
			// The n-th value of the target matches the n-th one of the reference.
			size_t earlier = 0;
			for (size_t j = first; j < i; j++)
			{
				earlier += m_samples[j].target == sample.target ? 1 : 0;
			}
			const auto match = std::ranges::find_if(reference.m_samples, [&](const Sample& candidate)
			{
				return candidate.target == sample.target && candidate.type == sample.type && earlier-- == 0;
			});
			if (match == reference.m_samples.end())
			{
				continue;
			}
			sample.reference = match->floats;
			sample.difference = true;
			if (sample.type == PropertyType::Quaternion)
			{
				sample.floats = ToFloats(ToQuaternion(sample.floats) * Math::Conjugate(ToQuaternion(match->floats)));
			}
			else
			{
				for (size_t component = 0; component < sample.floats.size(); component++)
				{
					sample.floats[component] -= match->floats[component];
				}
			}
		}
		// Dropped only now, so that the targets before each value stay as they were added.
		const auto kept = std::remove_if(m_samples.begin() + static_cast<ptrdiff_t>(first), m_samples.end(), [](const Sample& sample) { return !sample.difference; });
		m_samples.erase(kept, m_samples.end());
	}

	// Sorted by target, so that the values of each target are together whatever their order, and then in the order they came.
	void Pose::Blend(std::vector<PoseValue>& values)
	{
		values.clear();
		std::ranges::sort(m_samples, [](const Sample& a, const Sample& b)
		{
			return a.target != b.target ? Before(a.target, b.target) : a.order < b.order;
		});
		for (size_t first = 0; first < m_samples.size();)
		{
			size_t end = first + 1;
			while (end < m_samples.size() && m_samples[end].target == m_samples[first].target)
			{
				end++;
			}
			values.push_back(BlendTarget(std::span(m_samples).subspan(first, end - first)));
			first = end;
		}
		m_samples.clear();
	}

	void Pose::Apply()
	{
		Blend(m_values);
		WritePose(m_values);
	}

	PoseValue Pose::BlendTarget(std::span<const Sample> samples)
	{
		const Sample& first = samples.front();
		assert(std::ranges::all_of(samples, [&](const Sample& sample) { return sample.type == first.type && sample.difference == first.difference; }) &&
			"a target has values of two types, or differences and values");

		float totalWeight = 0.0f;
		for (const Sample& sample : samples)
		{
			totalWeight += sample.weight;
		}

		PoseValue value = { first.target, first.type, {}, {}, 0 };
		switch (first.type)
		{
		case PropertyType::Bool:
		case PropertyType::Int32:
		case PropertyType::UInt32:
		case PropertyType::String:
		{
			const Sample* chosen = &first;
			for (const Sample& sample : samples)
			{
				if (sample.weight > chosen->weight)
				{
					chosen = &sample;
				}
			}
			value.bits = chosen->bits;
			value.text = chosen->text;
			break;
		}
		case PropertyType::Quaternion:
		{
			// Each turned value adds at least its own weight squared to the squared length of the sum, so the sum is not 0.
			const auto blend = [&](std::array<float, 4> Sample::*member)
			{
				Math::Vector4 sum = { 0.0f, 0.0f, 0.0f, 0.0f };
				for (const Sample& sample : samples)
				{
					Math::Vector4 turn = ToVector4(sample.*member);
					if (Math::Dot(sum, turn) < 0.0f)
					{
						turn = turn * -1.0f;
					}
					sum = sum + turn * (sample.weight / totalWeight);
				}
				return ToFloats(Math::Normalize(sum));
			};
			value.floats = blend(&Sample::floats);
			if (first.difference)
			{
				value.reference = blend(&Sample::reference);
			}
			break;
		}
		case PropertyType::Float:
		case PropertyType::Vector2:
		case PropertyType::Vector3:
		case PropertyType::Vector4:
			// One value with the scaled weight 1 comes out exactly.
			for (const Sample& sample : samples)
			{
				const float weight = sample.weight / totalWeight;
				for (size_t i = 0; i < value.floats.size(); i++)
				{
					value.floats[i] += sample.floats[i] * weight;
					value.reference[i] += sample.reference[i] * weight;
				}
			}
			break;
		case PropertyType::Pointer:
		case PropertyType::Array:
			assert(false && "a pose has no pointers or arrays");
			break;
		}
		return value;
	}

	void WritePose(std::span<const PoseValue> values)
	{
		for (const PoseValue& value : values)
		{
			const std::array<float, 4>& floats = value.floats;
			switch (value.type)
			{
			case PropertyType::Bool:
				*static_cast<bool*>(value.target) = value.bits != 0;
				break;
			case PropertyType::Int32:
				*static_cast<int32_t*>(value.target) = static_cast<int32_t>(value.bits);
				break;
			case PropertyType::UInt32:
				*static_cast<uint32_t*>(value.target) = value.bits;
				break;
			case PropertyType::Float:
				*static_cast<float*>(value.target) = floats[0];
				break;
			case PropertyType::Vector2:
				*static_cast<Math::Vector2*>(value.target) = { floats[0], floats[1] };
				break;
			case PropertyType::Vector3:
				*static_cast<Math::Vector3*>(value.target) = { floats[0], floats[1], floats[2] };
				break;
			case PropertyType::Vector4:
				*static_cast<Math::Vector4*>(value.target) = ToVector4(floats);
				break;
			case PropertyType::Quaternion:
				*static_cast<Math::Quaternion*>(value.target) = ToQuaternion(floats);
				break;
			case PropertyType::String:
				*static_cast<std::string*>(value.target) = value.text;
				break;
			case PropertyType::Pointer:
			case PropertyType::Array:
				assert(false && "a pose has no pointers or arrays");
				break;
			}
		}
	}

	void CombineLayer(std::span<const PoseValue> below, std::span<const PoseValue> layer, LayerBlending blending, float weight,
		std::vector<PoseValue>& result)
	{
		assert(weight >= c_minWeight && weight <= 1.0f && "the weight of the layer is below c_minWeight or above 1");
		result.clear();
		size_t next = 0;
		for (const PoseValue& value : layer)
		{
			while (next < below.size() && Before(below[next].target, value.target))
			{
				result.push_back(below[next++]);
			}
			if (next < below.size() && below[next].target == value.target)
			{
				assert(below[next].type == value.type && "a target has values of two types");
				result.push_back(Combine(below[next++], value, blending, weight));
			}
			else if (blending == LayerBlending::Override)
			{
				result.push_back(value);
			}
			else
			{
				result.push_back(Combine({ value.target, value.type, value.reference, {}, 0 }, value, blending, weight));
			}
		}
		result.insert(result.end(), below.begin() + static_cast<ptrdiff_t>(next), below.end());
	}
}
