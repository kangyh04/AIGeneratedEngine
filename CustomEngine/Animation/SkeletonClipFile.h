#pragma once

#include "Keys.h"

#include "..\Meshes\Skeleton.h"

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace Animation
{
	// Limits of a skeleton clip, so that an untrusted file takes bounded memory (c_maxSkeletonClipBytes): a curve for each channel
	// of each joint of the largest skeleton, and the keys of all curves together.
	constexpr uint32_t c_maxSkeletonCurves = 3 * Meshes::c_maxJoints;
	constexpr uint32_t c_maxSkeletonKeys = 1u << 20;

	// The keys of one channel of one joint, with the meaning of Curve (Curve.h): the times, and the values of the keys one after
	// another, x first, three floats each for the position and the scale and four for the rotation, with three values per key in
	// the order in-tangent, value, out-tangent for a cubic spline.
	struct SkeletonCurve
	{
		std::string joint;	// The name of the joint (Meshes::Joint::name).
		TransformChannel channel;
		Interpolation interpolation;
		std::vector<float> times;
		std::vector<float> values;
	};

	// A clip of the joints of a skeleton, which MeshConverter makes from an animation of a glTF file. Clip::Load reads it as a clip
	// of skeleton tracks (Plugins\Animation\Tracks.h) whose target is the game object of the Animator.
	struct SkeletonClipData
	{
		float length;	// Seconds.
		bool looping;
		std::vector<SkeletonCurve> curves;
	};

	// Largest skeleton clip file within the limits above.
	extern const uint64_t c_maxSkeletonClipBytes;

	// Whether the data starts like a skeleton clip file (format in SkeletonClipFile.cpp), which JSON text never does.
	bool IsSkeletonClip(std::span<const std::byte> data);

	// The bytes of a skeleton clip file. Throws std::runtime_error, naming the clip and where in it, for a clip that
	// LoadSkeletonClip would reject, so that every saved clip loads.
	std::vector<std::byte> SaveSkeletonClip(const SkeletonClipData& clip);

	// Reads a skeleton clip, treating the data as untrusted; `source` names the data in errors. Throws std::runtime_error, naming
	// the data and where in it, for data that is not a skeleton clip of this format and version, is cut short or longer, or breaks
	// a limit or a rule of Curve::Check or Clip: a length that is negative or not finite or 0 for a looping clip, more curves or
	// keys than the limits, a joint name that is empty or longer than Meshes::c_maxJointNameBytes, two curves for one channel of
	// a joint, a channel or interpolation that does not exist, times that are not finite, below 0, not increasing or after the
	// length, too few keys, values that are not as many as the keys need or not finite, or a rotation value whose length is not 1.
	SkeletonClipData LoadSkeletonClip(std::span<const std::byte> data, std::string_view source);
}
