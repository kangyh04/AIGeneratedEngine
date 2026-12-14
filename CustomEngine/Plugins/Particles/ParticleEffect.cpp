#include "ParticleEffect.h"

#include "..\..\Animation\Curve.h"
#include "..\..\Common\Fingerprint.h"
#include "..\..\Json\Json.h"

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <format>
#include <initializer_list>
#include <numbers>
#include <optional>
#include <stdexcept>
#include <utility>

// The text is a JSON object (Json.h) with these members and no others:
//   "format": "CustomEngine.ParticleEffect", "version": 1
//   "maxParticles": an integer from 1 to c_maxParticles
//   "emitter": an object with "shape" and, by the shape, these members and no others (EmitterShape):
//     "point": none
//     "sphere": "radius", a number from 0
//     "cone": "radius", a number from 0, and "angle", degrees from 0 to c_maxConeAngleDegrees
//     "box": "size", an array of three numbers from 0, x first
//   "rate": particles per second, a number from 0 to c_maxRate
//   "bursts": an array of up to c_maxBursts objects with "time", seconds from 0 to the duration, not before the time of the burst
//     before it, and "count", an integer from 1 to maxParticles
//   "duration": seconds of a cycle, a number above 0 and up to c_maxSeconds
//   "loop": a bool
//   "lifetime": seconds, "speed": meters per second, each an array of two numbers, the least first: lifetime above 0 and up to
//     c_maxSeconds, speed from 0
//   "gravity": a number, the share of c_standardGravity
//   "colorOverLife": a curve of linear colors as arrays of four numbers, red first and alpha not premultiplied, and
//   "sizeOverLife": a curve of sizes in meters, each with the members of a curve of a clip (Animation::ReadCurve) and no others:
//     "interpolation", "times" and "values", the times being fractions of the life up to 1. Sampled at c_lifetimeSamples fractions,
//     the colors have to be finite with no negative component and an alpha up to 1, and the sizes finite and from 0.
//   "blend": "translucent" or "additive"
//   "texture": the asset path of a PNG file, which is drawn without mips, or of a .texture file made from one, with mips
//     (ParticleEffect::texture)
//   "sheet": an object with "columns" and "rows", integers from 1 to c_maxSheetCells, and "animation": "off", "overLifetime" or
//     "framesPerSecond", which also has "framesPerSecond", a number above 0 and up to c_maxFramesPerSecond
//   "collision": an object with "enabled", a bool, and while it is true "restitution" and "friction", numbers from 0 to 1
//   "depthFade": an object with "enabled", a bool, and while it is true "distance", meters above 0
//   "castShadows": a bool
// For example, embers that rise from a fire:
//   { "format": "CustomEngine.ParticleEffect", "version": 1, "maxParticles": 96,
//     "emitter": { "shape": "cone", "radius": 0.05, "angle": 40 },
//     "rate": 14, "bursts": [{ "time": 0, "count": 12 }], "duration": 2, "loop": true,
//     "lifetime": [1, 1.8], "speed": [0.2, 0.5], "gravity": -0.05,
//     "colorOverLife": { "interpolation": "linear", "times": [0, 1], "values": [[1, 0.6, 0.2, 1], [1, 0.2, 0, 0]] },
//     "sizeOverLife": { "interpolation": "linear", "times": [0, 1], "values": [0.02, 0.01] },
//     "blend": "additive", "texture": "Particles/Ember.png",
//     "sheet": { "columns": 1, "rows": 1, "animation": "off" },
//     "collision": { "enabled": false }, "depthFade": { "enabled": false }, "castShadows": false }

namespace Particles
{
	namespace
	{
		using Animation::JsonNode;

		constexpr std::string_view c_format = "CustomEngine.ParticleEffect";
		constexpr uint32_t c_version = 1;
		constexpr float c_degreesToRadians = std::numbers::pi_v<float> / 180.0f;
		constexpr size_t c_vectorComponents = 3;

		// In the order of the enumerations.
		constexpr std::array<std::string_view, 4> c_shapeNames = { "point", "sphere", "cone", "box" };
		constexpr std::array<std::string_view, 2> c_blendNames = { "translucent", "additive" };
		constexpr std::array<std::string_view, 3> c_animationNames = { "off", "overLifetime", "framesPerSecond" };

		// The node of an object member of `parent`, which is the object `value`.
		JsonNode ChildNode(const JsonNode& parent, const Json::Value& value, std::string_view source, std::string_view name, const std::string& path)
		{
			parent.Get(name);
			return JsonNode(*value.Find(name), source, path);
		}

		void CheckMembers(const Json::Value& value, const JsonNode& node, std::initializer_list<std::string_view> allowed)
		{
			for (const Json::Member& member : *value.AsObject())
			{
				if (std::ranges::find(allowed, member.name) == allowed.end())
				{
					node.Fail(std::format("it has a member \"{}\", which does not belong there", member.name));
				}
			}
		}

		template <size_t N>
		size_t FindName(const JsonNode& node, std::string_view member, const std::array<std::string_view, N>& names)
		{
			const std::string& name = node.GetString(member);
			const auto found = std::ranges::find(names, name);
			if (found == names.end())
			{
				std::string list;
				for (size_t i = 0; i < N; i++)
				{
					list += std::format("{}\"{}\"", i == 0 ? "" : i + 1 == N ? " or " : ", ", names[i]);
				}
				node.Fail(std::format("\"{}\" is \"{}\" instead of {}", member, name, list));
			}
			return static_cast<size_t>(found - names.begin());
		}

		// A number from `min` to `max`, or above `min` if `aboveMin`.
		float GetFloat(const JsonNode& node, std::string_view name, float min, float max, bool aboveMin = false)
		{
			const float value = node.GetFloat(name);
			if (!(aboveMin ? value > min : value >= min) || !(value <= max))
			{
				node.Fail(std::format("\"{}\" is {}, which is not {} {} and up to {}", name, value, aboveMin ? "above" : "from", min, max));
			}
			return value;
		}

		uint32_t GetUInt32(const JsonNode& node, std::string_view name, uint32_t min, uint32_t max)
		{
			const std::optional<uint32_t> value = node.Get(name).AsNumber<uint32_t>();
			if (!value || *value < min || *value > max)
			{
				node.Fail(std::format("\"{}\" is not an integer from {} to {}", name, min, max));
			}
			return *value;
		}

		// An array of two numbers, the least first, from `min` (or above it if `aboveMin`) up to `max`.
		Range GetRange(const JsonNode& node, std::string_view name, float min, float max, bool aboveMin)
		{
			const Json::Array& array = node.GetArray(name);
			const auto element = [&](size_t i) { return array.size() == 2 ? array[i].AsNumber<float>() : std::nullopt; };
			const auto inRange = [&](const std::optional<float>& value) { return value && (aboveMin ? *value > min : *value >= min) && *value <= max; };
			const std::optional<float> least = element(0);
			const std::optional<float> most = element(1);
			if (!inRange(least) || !inRange(most) || *least > *most)
			{
				node.Fail(std::format("\"{}\" is not an array of two numbers, the least first, {} {} and up to {}", name, aboveMin ? "above" : "from", min, max));
			}
			return { *least, *most };
		}

		// Reads the curve of the member, of values of the type, its times up to the end of the life, and samples it at each fraction
		// of c_lifetimeSamples into `write`, which gives why a sample does not fit, or nothing.
		template <typename T, typename TWrite>
		void SampleLifetimeCurve(const JsonNode& parent, const Json::Value& value, std::string_view source, std::string_view name,
			Reflection::PropertyType type, TWrite write)
		{
			const JsonNode node = ChildNode(parent, value, source, name, std::string(name));
			CheckMembers(*value.Find(name), node, { "interpolation", "times", "values" });
			const Animation::Curve<T> curve = std::get<Animation::Curve<T>>(Animation::ReadCurve(node, type));
			if (!(curve.GetTimes().back() <= 1.0f))
			{
				node.Fail(std::format("the last time is {}, after the end of the life at 1", curve.GetTimes().back()));
			}
			for (uint32_t sample = 0; sample < c_lifetimeSamples; sample++)
			{
				const float fraction = static_cast<float>(sample) / static_cast<float>(c_lifetimeSamples - 1);
				std::optional<T> sampled;
				try
				{
					sampled = curve.Sample(fraction);
				}
				catch (const std::runtime_error& error)
				{
					node.Fail(std::format("at the fraction {} of the life: {}", fraction, error.what()));
				}
				if (const std::optional<std::string> error = write(sample, *sampled))
				{
					node.Fail(std::format("at the fraction {} of the life, {}", fraction, *error));
				}
			}
		}

		bool IsColor(const Math::Vector4& color)
		{
			return std::isfinite(color.x) && std::isfinite(color.y) && std::isfinite(color.z) && color.x >= 0.0f && color.y >= 0.0f &&
				color.z >= 0.0f && color.w >= 0.0f && color.w <= 1.0f;
		}

		void ReadEmitter(const JsonNode& file, const Json::Value& root, std::string_view source, ParticleEffect& effect)
		{
			const Json::Value& value = *root.Find("emitter");
			const JsonNode emitter = ChildNode(file, root, source, "emitter", "emitter");
			effect.shape = static_cast<EmitterShape>(FindName(emitter, "shape", c_shapeNames));
			effect.radius = 0.0f;
			effect.coneAngle = 0.0f;
			effect.boxSize = { 0.0f, 0.0f, 0.0f };
			switch (effect.shape)
			{
			case EmitterShape::Point:
				CheckMembers(value, emitter, { "shape" });
				break;
			case EmitterShape::Sphere:
				CheckMembers(value, emitter, { "shape", "radius" });
				effect.radius = GetFloat(emitter, "radius", 0.0f, FLT_MAX);
				break;
			case EmitterShape::Cone:
				CheckMembers(value, emitter, { "shape", "radius", "angle" });
				effect.radius = GetFloat(emitter, "radius", 0.0f, FLT_MAX);
				effect.coneAngle = GetFloat(emitter, "angle", 0.0f, c_maxConeAngleDegrees) * c_degreesToRadians;
				break;
			case EmitterShape::Box:
			{
				CheckMembers(value, emitter, { "shape", "size" });
				const Json::Array& size = emitter.GetArray("size");
				std::array<float, c_vectorComponents> components = {};
				for (size_t i = 0; i < c_vectorComponents; i++)
				{
					const std::optional<float> component = size.size() == c_vectorComponents ? size[i].AsNumber<float>() : std::nullopt;
					if (!component || !(*component >= 0.0f))
					{
						emitter.Fail("\"size\" is not an array of three numbers from 0");
					}
					components[i] = *component;
				}
				effect.boxSize = { components[0], components[1], components[2] };
				break;
			}
			}
		}

		void ReadBursts(const JsonNode& file, const Json::Value& root, ParticleEffect& effect)
		{
			const Json::Array& bursts = file.GetArray("bursts");
			if (bursts.size() > c_maxBursts)
			{
				file.Fail(std::format("there are more than {} bursts", c_maxBursts));
			}
			for (size_t i = 0; i < bursts.size(); i++)
			{
				const JsonNode burst = file.Element("bursts", i);
				CheckMembers((*root.Find("bursts")->AsArray())[i], burst, { "time", "count" });
				const float time = GetFloat(burst, "time", 0.0f, effect.duration);
				if (!effect.bursts.empty() && time < effect.bursts.back().time)
				{
					burst.Fail(std::format("the time {} is before the time {} of the burst before it", time, effect.bursts.back().time));
				}
				effect.bursts.push_back({ time, GetUInt32(burst, "count", 1, effect.maxParticles) });
			}
		}

		void ReadSheet(const JsonNode& file, const Json::Value& root, std::string_view source, ParticleEffect& effect)
		{
			const Json::Value& value = *root.Find("sheet");
			const JsonNode sheet = ChildNode(file, root, source, "sheet", "sheet");
			effect.sheetColumns = GetUInt32(sheet, "columns", 1, c_maxSheetCells);
			effect.sheetRows = GetUInt32(sheet, "rows", 1, c_maxSheetCells);
			effect.animation = static_cast<SheetAnimation>(FindName(sheet, "animation", c_animationNames));
			effect.framesPerSecond = 0.0f;
			if (effect.animation == SheetAnimation::FramesPerSecond)
			{
				CheckMembers(value, sheet, { "columns", "rows", "animation", "framesPerSecond" });
				effect.framesPerSecond = GetFloat(sheet, "framesPerSecond", 0.0f, c_maxFramesPerSecond, true);
			}
			else
			{
				CheckMembers(value, sheet, { "columns", "rows", "animation" });
			}
		}

		// The object member `name` whose `members` are "enabled", a bool, and while it is true the numbers after it, from 0 (above 0
		// if `aboveMin`) up to `max`, read in their order into `values`, which are 0 while it is not. Returns whether it is enabled.
		bool ReadSwitch(const JsonNode& file, const Json::Value& root, std::string_view source, std::string_view name,
			std::initializer_list<std::string_view> members, float max, bool aboveMin, std::initializer_list<float*> values)
		{
			const JsonNode node = ChildNode(file, root, source, name, std::string(name));
			const Json::Value& value = *root.Find(name);
			const bool enabled = node.GetBool("enabled");
			for (float* const target : values)
			{
				*target = 0.0f;
			}
			if (!enabled)
			{
				CheckMembers(value, node, { "enabled" });
				return false;
			}
			CheckMembers(value, node, members);
			auto target = values.begin();
			for (auto member = members.begin() + 1; member != members.end(); ++member)
			{
				**target++ = GetFloat(node, *member, 0.0f, max, aboveMin);
			}
			return true;
		}
	}

	std::shared_ptr<const ParticleEffect> ParticleEffect::Load(std::string_view text, std::string_view source)
	{
		const Json::Value root = Json::Parse(text, source);
		const JsonNode file(root, source, "the root");
		if (file.GetString("format") != c_format)
		{
			file.Fail(std::format("the format is not \"{}\"", c_format));
		}
		const std::optional<uint32_t> version = file.Get("version").AsNumber<uint32_t>();
		if (version != c_version)
		{
			file.Fail(version ? std::format("the version is {} instead of {}", *version, c_version) : std::format("the version is not {}", c_version));
		}
		CheckMembers(root, file, { "format", "version", "maxParticles", "emitter", "rate", "bursts", "duration", "loop", "lifetime", "speed",
			"gravity", "colorOverLife", "sizeOverLife", "blend", "texture", "sheet", "collision", "depthFade", "castShadows" });

		auto effect = std::make_shared<ParticleEffect>();
		effect->fingerprint = Common::Fingerprint(text);
		effect->maxParticles = GetUInt32(file, "maxParticles", 1, c_maxParticles);
		ReadEmitter(file, root, source, *effect);
		effect->rate = GetFloat(file, "rate", 0.0f, c_maxRate);
		effect->duration = GetFloat(file, "duration", 0.0f, c_maxSeconds, true);
		ReadBursts(file, root, *effect);
		effect->loop = file.GetBool("loop");
		effect->lifetime = GetRange(file, "lifetime", 0.0f, c_maxSeconds, true);
		effect->speed = GetRange(file, "speed", 0.0f, FLT_MAX, false);
		effect->gravity = file.GetFloat("gravity");

		SampleLifetimeCurve<Math::Vector4>(file, root, source, "colorOverLife", Reflection::PropertyType::Vector4,
			[&](uint32_t sample, const Math::Vector4& color) -> std::optional<std::string>
			{
				effect->lifetimeSamples[sample].color = color;
				if (IsColor(color))
				{
					return std::nullopt;
				}
				return std::format("the color ({}, {}, {}, {}) is not finite with no negative component and an alpha up to 1", color.x, color.y,
					color.z, color.w);
			});
		SampleLifetimeCurve<float>(file, root, source, "sizeOverLife", Reflection::PropertyType::Float,
			[&](uint32_t sample, float size) -> std::optional<std::string>
			{
				effect->lifetimeSamples[sample].size = size;
				if (size >= 0.0f && size <= FLT_MAX)
				{
					return std::nullopt;
				}
				return std::format("the size {} is not finite and from 0", size);
			});

		effect->blend = static_cast<Blend>(FindName(file, "blend", c_blendNames));
		effect->texture = file.GetString("texture");
		if (effect->texture.empty())
		{
			file.Fail("\"texture\" is empty");
		}
		ReadSheet(file, root, source, *effect);
		effect->collision = ReadSwitch(file, root, source, "collision", { "enabled", "restitution", "friction" }, 1.0f, false,
			{ &effect->restitution, &effect->friction });
		effect->depthFade = ReadSwitch(file, root, source, "depthFade", { "enabled", "distance" }, FLT_MAX, true, { &effect->depthFadeDistance });
		effect->castShadows = file.GetBool("castShadows");
		return effect;
	}
}
