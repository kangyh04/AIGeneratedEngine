#pragma once

#include "..\..\Math\Quaternion.h"
#include "..\..\Reflection\Reflection.h"

#include <array>
#include <cfloat>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace Animation
{
	// A smaller weight counts as 0: its clip does not move, add to a pose or send events. Subnormal weights would lose the
	// precision that the blend of quaternions needs.
	constexpr float c_minWeight = FLT_MIN;

	// How a layer of an animator controller (Controller.h) changes the result of the layers below it (CombineLayer).
	enum class LayerBlending
	{
		Override,
		Additive,
	};

	// The blend of the values that the clips of a frame gave one target.
	struct PoseValue
	{
		void* target;
		Reflection::PropertyType type;
		std::array<float, 4> floats;	// Of a float, a vector or a quaternion, x first.
		std::array<float, 4> reference;	// Of a difference (Pose::Subtract), the blend of the values it is from; unused otherwise.
		uint32_t bits;		// Of a bool or an integer.
		std::string_view text;	// Of a string.
	};

	// The values that the clips of an Animator give their targets in a frame, each with the weight of its clip, and their blend.
	// Each target blends the values that it was given, with their weights scaled to add up to 1; a target that was given none
	// keeps its own value. Floats and vectors take the weighted average. Quaternions take the normalized weighted sum, each turned
	// to the half of the sphere of the sum before it, so that q and -q blend alike. Bools, integers and strings take the value of
	// the largest weight, the first of equal weights.
	class Pose
	{
	public:
		// The target is a transform value or a property, which has to stay valid until Apply. The weight is finite and at least
		// c_minWeight.
		void Add(bool& target, bool value, float weight);
		void Add(int32_t& target, int32_t value, float weight);
		void Add(uint32_t& target, uint32_t value, float weight);
		void Add(float& target, float value, float weight);
		void Add(Math::Vector2& target, const Math::Vector2& value, float weight);
		void Add(Math::Vector3& target, const Math::Vector3& value, float weight);
		void Add(Math::Vector4& target, const Math::Vector4& value, float weight);
		void Add(Math::Quaternion& target, const Math::Quaternion& value, float weight);
		// The text has to stay valid until Apply, or until the values of Blend are written.
		void Add(std::string& target, std::string_view value, float weight);

		// The number of values added, which Subtract takes.
		size_t GetSize() const { return m_samples.size(); }

		// Turns each value added from the index `first` on into its difference from the value that `reference` has for the same
		// target, the n-th value of a target matching the n-th one there: value - reference for a float or a vector, and for a
		// quaternion value * Math::Conjugate(reference), the turn that, applied before the reference, gives the value. The blend
		// of a target whose values are differences also blends their references, by the same rule. Drops bools, integers and
		// strings, which have no difference, and values whose target has no value in `reference`.
		void Subtract(size_t first, const Pose& reference);

		// The blend of each target into `values`, ordered by target; then holds nothing.
		void Blend(std::vector<PoseValue>& values);

		// Writes the blend of each target, then holds nothing.
		void Apply();

		// Drops what was added.
		void Clear() { m_samples.clear(); }

	private:
		struct Sample
		{
			void* target;
			Reflection::PropertyType type;
			uint32_t order;		// Of Add, which breaks ties.
			float weight;
			std::array<float, 4> floats;	// Of a float, a vector or a quaternion.
			std::array<float, 4> reference;	// Of a difference.
			uint32_t bits;		// Of a bool or an integer.
			bool difference;
			std::string_view text;	// Of a string.
		};

		void Push(void* target, Reflection::PropertyType type, const std::array<float, 4>& floats, uint32_t bits, float weight);
		static PoseValue BlendTarget(std::span<const Sample> samples);

		std::vector<Sample> m_samples;
		std::vector<PoseValue> m_values;	// Of Apply, kept so that its memory is reused.
	};

	// Writes each value to its target.
	void WritePose(std::span<const PoseValue> values);

	// Puts into `result` the values of `below`, the result of the layers below a layer, with the values of the layer combined in,
	// all ordered by target. The weight of the layer is from c_minWeight to 1. A target of the layer that `below` lacks takes the
	// value of the layer for Override whatever the weight, as a Pose scales the weights of the values of a target to add up to 1,
	// and starts from the reference of its difference for Additive. Override blends a value of `below` with that of the layer by
	// the weight, floats and vectors in a straight line, quaternions by the normalized line on the same half of the sphere, and
	// bools, integers and strings taking the value of the layer from the weight 0.5 on; the weight 1 gives the value of the layer.
	// Additive adds the weight times the difference (Pose::Subtract) to floats and vectors. For a quaternion b it applies the
	// normalized line from no turn to the difference d by the weight before b (Math::Quaternion applies the left factor first),
	// so in the local axes of the target. Since d = c * Conjugate(r) for the value c of a clip and its reference r, b equal to r
	// gives d * r = c with the weight 1, and the weight 0 would give b.
	void CombineLayer(std::span<const PoseValue> below, std::span<const PoseValue> layer, LayerBlending blending, float weight,
		std::vector<PoseValue>& result);
}
