#pragma once

#include "AnimationModule.h"
#include "Pose.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace Animation
{
	enum class ParameterType
	{
		Bool,
		Int,
		Float,
		Trigger,	// A bool that the transition that tests it turns off when the Animator takes it.
	};

	// A bool for Bool and Trigger, an int32_t for Int and a float, which is finite, for Float.
	using ParameterValue = std::variant<bool, int32_t, float>;

	struct Parameter
	{
		std::string name;
		ParameterType type;
		ParameterValue initialValue;
	};

	// True and False test a Bool, Set a Trigger, Greater and Less an Int or a Float against the threshold, and Equals and
	// NotEquals an Int.
	enum class ConditionMode
	{
		True,
		False,
		Set,
		Greater,
		Less,
		Equals,
		NotEquals,
	};

	struct Condition
	{
		size_t parameter;	// Of Controller::GetParameters.
		ConditionMode mode;
		ParameterValue threshold;	// Of the type of the parameter for Greater, Less, Equals and NotEquals.
	};

	// From the state that plays to another state of the same layer, taken once all of its conditions hold and the normalized time
	// of the state that plays reaches the exit time if there is one. A crossfade of `duration` seconds of the frame time times the
	// absolute speed of the Animator leads into the destination, which starts at the normalized time 0.
	struct Transition
	{
		size_t destination;	// Of the states of the layer.
		float duration;		// From 0.
		std::optional<float> exitTime;	// From 0, in GetNormalizedTime of Animator: 2 is the end of the second pass of a looping state.
		bool canTransitionToSelf;	// Whether a transition from Any State is taken while its destination plays.
		std::vector<Condition> conditions;
	};

	enum class BlendTreeType
	{
		Simple1D,				// Between the two children around the value of one parameter.
		FreeformCartesian2D,	// Gradient band interpolation (BlendWeights2D) by the values of two parameters.
	};

	struct BlendChild
	{
		LoadedClip clip;
		Math::Vector2 position;	// Its threshold in x for Simple1D, and y 0.
	};

	// The most children that a blend tree has. Loading a FreeformCartesian2D tree compares each pair of positions and each frame
	// weighs each child against every other (BlendWeights2D), so the work grows with the square of the count and untrusted data
	// needs a bound. A tree of 8 directions at 3 speeds and a still pose has 25 children; this leaves room for more than twice that.
	constexpr size_t c_maxBlendChildren = 64;

	// Clips that a state blends by the values of float parameters. They play at the same normalized time, over the length of the
	// state, which is the weighted average of their lengths. They all loop or all do not.
	struct BlendTree
	{
		BlendTreeType type;
		std::array<size_t, 2> parameters;	// Of Controller::GetParameters, Float. The second is unused for Simple1D.
		std::vector<BlendChild> children;	// From 1 to c_maxBlendChildren.
	};

	struct State
	{
		std::string name;
		float speed;	// Multiplies the speed of the Animator; finite.
		std::variant<LoadedClip, BlendTree> motion;
		std::vector<Transition> transitions;	// In the order the Animator tests them.
	};

	// A state machine whose pose CombineLayer (Pose.h) puts on the result of the layers below it.
	struct ControllerLayer
	{
		std::string name;
		LayerBlending blending;
		float weight;	// From 0 to 1, where the Animator starts. The first layer always has the weight 1.
		std::vector<std::string> mask;	// Paths (FindTarget) whose game objects and those below it the layer animates; all if none.
		size_t defaultState;	// Of the states, where the Animator starts.
		std::vector<State> states;	// Their names differ.
		std::vector<Transition> anyStateTransitions;	// Tested before those of the state that plays.
	};

	// Parameters and layers of state machines, which an Animator plays (Animator::controller). Its data is UTF-8 JSON text
	// (format in Controller.cpp), which people and tools write. Load treats it as untrusted.
	class Controller
	{
	public:
		Controller(Controller&&) noexcept = default;
		Controller& operator=(Controller&&) noexcept = default;

		std::span<const Parameter> GetParameters() const { return m_parameters; }
		std::span<const ControllerLayer> GetLayers() const { return m_layers; }	// At least one.
		// Of the JSON data that it loaded from (Common::Fingerprint).
		uint64_t GetFingerprint() const { return m_fingerprint; }

		// The same controller gives the same text.
		std::vector<std::byte> Save() const;

		// Loads the clips through the module (AnimationModule::LoadClip), which throws for them. Throws std::runtime_error, naming
		// where in the data, for data that is not JSON (Json::Parse), is not a controller of this format and version, lacks a
		// member or has one of another kind, or has a name or a value that does not fit: a parameter name twice, a state name twice
		// in a layer, a default state or a transition to a state that the layer lacks, a condition on a parameter that is missing
		// or of a type that its mode does not test, a transition without conditions or exit time, a blend tree on a parameter that
		// is not a float, more children than c_maxBlendChildren, a threshold that is not more than the one before, two children at
		// the same position, children that do not all loop or all not loop, a mask path with an empty name, or a weight, a
		// duration or an exit time out of range.
		static Controller Load(std::span<const std::byte> data, AnimationModule& clips);

		// Load from a file, whose path the errors of the data name. Also throws std::runtime_error if the file cannot be read.
		static Controller LoadFile(const std::filesystem::path& path, AnimationModule& clips);

	private:
		Controller() = default;

		static Controller Load(std::span<const std::byte> data, AnimationModule& clips, std::string_view source);

		std::vector<Parameter> m_parameters;
		std::vector<ControllerLayer> m_layers;
		uint64_t m_fingerprint = 0;
	};

	// The weights of the children of a Simple1D blend tree, whose thresholds increase, at the value, which is finite: 1 for the
	// first child up to its threshold and for the last from its threshold on, and between two thresholds a straight line between
	// those two children.
	void BlendWeights1D(std::span<const BlendChild> children, float value, std::span<float> weights);

	// The weights of the children of a FreeformCartesian2D blend tree, at different positions, at the point, which is finite, by
	// gradient band interpolation (Johansen, "Automated Semi-Procedural Animation for Character Locomotion", 2009, section 6.3):
	// child i gets max(0, min over j other than i of 1 - (p - p_i).(p_j - p_i) / |p_j - p_i|^2), scaled so that the weights add up
	// to 1. A child alone gets 1. The child nearest to p gets at least 0.5 before the scaling, so the weights never add up to 0.
	void BlendWeights2D(std::span<const BlendChild> children, Math::Vector2 point, std::span<float> weights);

	// Whether a layer with the mask animates the target of a track (Track::GetTarget): a mask path covers its own game object
	// and those below it, and no mask paths cover every target, also a track without a target.
	bool MaskCovers(std::span<const std::string> mask, std::optional<std::string_view> target);
}
