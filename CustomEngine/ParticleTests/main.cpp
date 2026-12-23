// Tests the CPU side of particles: effect files (every member, the lifetime tables, the rejected ones with the source and the
// position in the message), the emitter (rate, bursts, cycles, the end of an effect that does not loop, the ring and its limits),
// the colliders that particles bounce off (which colliders, their shapes, the limit and the nearest first), and the module and the
// ParticleSystem component through worlds (loading, sharing, Play and Stop, inactive systems, levels, the campfire prefab and level
// and the debris effect of the assets). Prints every failed check and returns 1 if there is one.

#include "..\Plugins\Particles\Emitter.h"
#include "..\Plugins\Particles\ParticleColliders.h"
#include "..\Plugins\Particles\ParticleEffect.h"
#include "..\Plugins\Particles\ParticleModule.h"
#include "..\Plugins\Particles\ParticleSimulation.h"
#include "..\Plugins\Particles\ParticleSystem.h"
#include "..\Physics\Collider.h"
#include "..\Physics\PhysicsModule.h"
#include "..\Scene\AssetPath.h"
#include "..\Scene\LevelFile.h"
#include "..\Scene\MeshInstances.h"
#include "..\Scene\World.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <process.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <format>
#include <fstream>
#include <initializer_list>
#include <memory>
#include <numbers>
#include <optional>
#include <random>
#include <source_location>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace
{
	using Particles::Burst;
	using Particles::EmitterState;
	using Particles::ParticleEffect;
	using Particles::ParticleSystem;
	using Particles::SpawnStep;
	using Scene::Level;
	using Scene::World;

	int g_checks = 0;
	int g_failures = 0;

	void Check(bool condition, const std::string& expectation, const std::source_location& location = std::source_location::current())
	{
		g_checks++;
		if (!condition)
		{
			g_failures++;
			std::printf("FAILED line %u: %s\n", location.line(), expectation.c_str());
		}
	}

	void CheckNear(const std::string& name, double actual, double expected, double tolerance,
		const std::source_location& location = std::source_location::current())
	{
		g_checks++;
		if (!(std::abs(actual - expected) <= tolerance))
		{
			g_failures++;
			std::printf("FAILED line %u: %s is %.9g instead of %.9g\n", location.line(), name.c_str(), actual, expected);
		}
	}

	// Passes if the function throws a TException whose message contains every part.
	template <typename TException, typename TFunction>
	void CheckThrows(TFunction function, std::initializer_list<std::string_view> parts, const std::string& expectation,
		const std::source_location& location = std::source_location::current())
	{
		std::optional<std::string> message;
		try
		{
			function();
		}
		catch (const TException& exception)
		{
			message = exception.what();
		}
		catch (const std::exception& exception)
		{
			Check(false, std::format("{}: another exception: {}", expectation, exception.what()), location);
			return;
		}
		bool hasParts = message.has_value();
		for (std::string_view part : parts)
		{
			hasParts = hasParts && message->find(part) != std::string::npos;
		}
		Check(hasParts, std::format("{}: the message is \"{}\"", expectation, message.value_or("nothing thrown")), location);
	}

	// Deletes the folder and what it holds when the test ends, also by an exception.
	struct TemporaryFolder
	{
		TemporaryFolder() : path(std::filesystem::temp_directory_path() / std::format("ParticleTests-{}", _getpid()))
		{
			std::filesystem::create_directories(path / "Particles");
		}

		~TemporaryFolder()
		{
			std::error_code ignored;
			std::filesystem::remove_all(path, ignored);
		}

		const std::filesystem::path path;
	};

	void WriteFile(const std::filesystem::path& path, std::string_view text)
	{
		std::ofstream file(path, std::ios::binary | std::ios::trunc);
		file.write(text.data(), static_cast<std::streamsize>(text.size()));
		if (!file)
		{
			throw std::runtime_error("Cannot write a test file.");
		}
	}

	// The folder of the source assets, TechDemo\Assets two folders above the test program in x64\<configuration>.
	std::filesystem::path SourceAssets()
	{
		std::wstring path(MAX_PATH, L'\0');
		const DWORD length = GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size()));
		path.resize(length);
		return std::filesystem::path(path).parent_path().parent_path().parent_path() / "TechDemo" / "Assets";
	}

	constexpr std::string_view c_source = "Effect file test.json";

	// A member of an effect file, its value as JSON text. An empty value removes the member.
	struct Member
	{
		std::string_view name;
		std::string value;
	};

	// A valid effect with the members changed, removed or added.
	std::string EffectText(std::initializer_list<Member> changes = {})
	{
		std::vector<Member> members = {
			{ "format", "\"CustomEngine.ParticleEffect\"" },
			{ "version", "1" },
			{ "maxParticles", "100" },
			{ "emitter", R"({ "shape": "cone", "radius": 0.5, "angle": 30 })" },
			{ "rate", "12.5" },
			{ "bursts", R"([{ "time": 0, "count": 5 }, { "time": 0.5, "count": 3 }])" },
			{ "duration", "2" },
			{ "loop", "true" },
			{ "lifetime", "[1, 1.5]" },
			{ "speed", "[0.25, 2]" },
			{ "gravity", "-0.5" },
			{ "colorOverLife", R"({ "interpolation": "linear", "times": [0, 1], "values": [[0, 0, 0, 0], [1, 0.5, 0.25, 1]] })" },
			{ "sizeOverLife", R"({ "interpolation": "step", "times": [0, 0.5], "values": [1, 2] })" },
			{ "blend", "\"translucent\"" },
			{ "texture", "\"Particles/Smoke.png\"" },
			{ "sheet", R"({ "columns": 4, "rows": 2, "animation": "framesPerSecond", "framesPerSecond": 12 })" },
			{ "collision", R"({ "enabled": true, "restitution": 0.25, "friction": 0.75 })" },
			{ "depthFade", R"({ "enabled": true, "distance": 0.2 })" },
			{ "castShadows", "true" },
		};
		for (const Member& change : changes)
		{
			bool found = false;
			for (Member& member : members)
			{
				if (member.name == change.name)
				{
					member.value = change.value;
					found = true;
				}
			}
			if (!found)
			{
				members.push_back(change);
			}
		}
		std::string text = "{";
		for (const Member& member : members)
		{
			if (!member.value.empty())
			{
				text += std::format("{}\n  \"{}\": {}", text.size() > 1 ? "," : "", member.name, member.value);
			}
		}
		return text + "\n}";
	}

	std::shared_ptr<const ParticleEffect> Load(std::initializer_list<Member> changes = {})
	{
		return ParticleEffect::Load(EffectText(changes), c_source);
	}

	void CheckRejected(std::initializer_list<Member> changes, std::initializer_list<std::string_view> parts, const std::string& expectation,
		const std::source_location& location = std::source_location::current())
	{
		CheckThrows<std::runtime_error>([&] { Load(changes); }, parts, expectation, location);
	}

	void TestLoad()
	{
		const std::shared_ptr<const ParticleEffect> effect = Load();
		Check(effect->maxParticles == 100, "maxParticles");
		Check(effect->shape == Particles::EmitterShape::Cone && effect->radius == 0.5f, "the shape and the radius of the cone");
		CheckNear("the angle of the cone in radians", effect->coneAngle, std::numbers::pi / 6.0, 1e-6);
		Check(effect->rate == 12.5f && effect->duration == 2.0f && effect->loop, "the rate, the duration and the loop");
		Check(effect->bursts.size() == 2 && effect->bursts[0].time == 0.0f && effect->bursts[0].count == 5 && effect->bursts[1].time == 0.5f &&
			effect->bursts[1].count == 3, "the bursts in order");
		Check(effect->lifetime.min == 1.0f && effect->lifetime.max == 1.5f && effect->speed.min == 0.25f && effect->speed.max == 2.0f,
			"the ranges of the lifetime and the speed");
		Check(effect->gravity == -0.5f, "the gravity");
		Check(effect->blend == Particles::Blend::Translucent && effect->texture == "Particles/Smoke.png", "the blend and the texture");
		Check(effect->sheetColumns == 4 && effect->sheetRows == 2 && effect->animation == Particles::SheetAnimation::FramesPerSecond &&
			effect->framesPerSecond == 12.0f, "the sheet");
		Check(effect->collision && effect->restitution == 0.25f && effect->friction == 0.75f, "the collision");
		Check(effect->depthFade && effect->depthFadeDistance == 0.2f && effect->castShadows, "the depth fade and the shadows");

		const std::shared_ptr<const ParticleEffect> plain = Load({ { "collision", R"({ "enabled": false })" },
			{ "depthFade", R"({ "enabled": false })" }, { "castShadows", "false" } });
		Check(!plain->collision && plain->restitution == 0.0f && plain->friction == 0.0f, "no collision, with no restitution and friction");
		Check(!plain->depthFade && plain->depthFadeDistance == 0.0f && !plain->castShadows, "no depth fade and no shadows");
		const std::shared_ptr<const ParticleEffect> bounds = Load({ { "collision", R"({ "enabled": true, "restitution": 1, "friction": 0 })" } });
		Check(bounds->restitution == 1.0f && bounds->friction == 0.0f, "a restitution of 1 and a friction of 0 are allowed");
		const std::shared_ptr<const ParticleEffect> stuck = Load({ { "collision", R"({ "enabled": true, "restitution": 0, "friction": 1 })" } });
		Check(stuck->restitution == 0.0f && stuck->friction == 1.0f, "a restitution of 0 and a friction of 1 are allowed");

		const std::shared_ptr<const ParticleEffect> point = Load({ { "emitter", R"({ "shape": "point" })" }, { "bursts", "[]" },
			{ "blend", "\"additive\"" }, { "sheet", R"({ "columns": 1, "rows": 1, "animation": "off" })" } });
		Check(point->shape == Particles::EmitterShape::Point && point->radius == 0.0f && point->coneAngle == 0.0f, "a point emitter");
		Check(point->bursts.empty() && point->blend == Particles::Blend::Additive, "no bursts and the additive blend");
		Check(point->animation == Particles::SheetAnimation::Off && point->framesPerSecond == 0.0f, "a sheet without animation");

		const std::shared_ptr<const ParticleEffect> sphere = Load({ { "emitter", R"({ "shape": "sphere", "radius": 2 })" },
			{ "sheet", R"({ "columns": 8, "rows": 8, "animation": "overLifetime" })" } });
		Check(sphere->shape == Particles::EmitterShape::Sphere && sphere->radius == 2.0f, "a sphere emitter");
		Check(sphere->animation == Particles::SheetAnimation::OverLifetime && sphere->sheetColumns == 8, "a sheet over the lifetime");

		const std::shared_ptr<const ParticleEffect> box = Load({ { "emitter", R"({ "shape": "box", "size": [1, 2, 3] })" } });
		Check(box->shape == Particles::EmitterShape::Box && box->boxSize.x == 1.0f && box->boxSize.y == 2.0f && box->boxSize.z == 3.0f,
			"a box emitter");

		const std::shared_ptr<const ParticleEffect> limits = Load({ { "maxParticles", std::to_string(Particles::c_maxParticles) },
			{ "rate", std::format("{}", Particles::c_maxRate) }, { "duration", std::format("{}", Particles::c_maxSeconds) },
			{ "lifetime", "[0.001, 3600]" }, { "speed", "[0, 0]" }, { "bursts", R"([{ "time": 3600, "count": 1 }])" } });
		Check(limits->maxParticles == Particles::c_maxParticles && limits->rate == Particles::c_maxRate &&
			limits->duration == Particles::c_maxSeconds && limits->bursts[0].time == Particles::c_maxSeconds, "the limits are allowed");
	}

	void TestLifetimeTables()
	{
		const std::shared_ptr<const ParticleEffect> effect = Load();
		bool colors = true;
		bool sizes = true;
		for (uint32_t i = 0; i < Particles::c_lifetimeSamples; i++)
		{
			const float fraction = static_cast<float>(i) / static_cast<float>(Particles::c_lifetimeSamples - 1);
			const Math::Vector4& color = effect->lifetimeSamples[i].color;
			colors = colors && std::abs(color.x - fraction) < 1e-6f && std::abs(color.y - fraction * 0.5f) < 1e-6f &&
				std::abs(color.z - fraction * 0.25f) < 1e-6f && std::abs(color.w - fraction) < 1e-6f;
			sizes = sizes && effect->lifetimeSamples[i].size == (fraction < 0.5f ? 1.0f : 2.0f);
		}
		Check(colors, "the linear colors at each fraction of the life");
		Check(sizes, "the step sizes at each fraction of the life");
		Check(effect->lifetimeSamples.back().size == 2.0f && effect->lifetimeSamples[31].size == 1.0f && effect->lifetimeSamples[32].size == 2.0f,
			"the step changes between the samples on each side of the half of the life");

		// Before the first key the first value, after the last key the last one.
		const std::shared_ptr<const ParticleEffect> late = Load({ { "sizeOverLife", R"({ "interpolation": "linear", "times": [0.25, 0.75], "values": [3, 5] })" } });
		Check(late->lifetimeSamples.front().size == 3.0f && late->lifetimeSamples.back().size == 5.0f, "the sizes before and after the keys");
		CheckNear("the size at the middle of the life", late->lifetimeSamples[Particles::c_lifetimeSamples / 2].size,
			3.0 + 2.0 * ((32.0 / 63.0 - 0.25) / 0.5), 1e-5);

		const std::shared_ptr<const ParticleEffect> bright = Load({ { "colorOverLife", R"({ "interpolation": "step", "times": [0], "values": [[4, 3, 2, 1]] })" } });
		Check(bright->lifetimeSamples[10].color.x == 4.0f && bright->lifetimeSamples[10].color.w == 1.0f, "colors above 1 are allowed");
	}

	void TestRejected()
	{
		CheckThrows<std::runtime_error>([] { ParticleEffect::Load("{\n  \"format\": \n}", c_source); }, { c_source, "JSON line 3, column 1" },
			"a JSON syntax error with its line and column");
		CheckRejected({ { "format", "\"CustomEngine.Clip\"" } }, { c_source, "the root", "the format is not \"CustomEngine.ParticleEffect\"" },
			"another format");
		CheckRejected({ { "version", "2" } }, { c_source, "the root", "the version is 2 instead of 1" }, "another version");
		CheckRejected({ { "loop", "" } }, { c_source, "the root", "loop" }, "a missing member");

		CheckRejected({ { "colour", "1" } }, { c_source, "the root", "it has a member \"colour\", which does not belong there" },
			"an unknown member of the root");
		CheckRejected({ { "emitter", R"({ "shape": "point", "radius": 1 })" } }, { c_source, "emitter", "a member \"radius\"" },
			"a member of another shape in the emitter");
		CheckRejected({ { "emitter", R"({ "shape": "cone", "radius": 1, "angle": 10, "size": [1, 1, 1] })" } },
			{ c_source, "emitter", "a member \"size\"" }, "an unknown member of a cone");
		CheckRejected({ { "bursts", R"([{ "time": 0, "count": 1, "speed": 2 }])" } }, { c_source, "bursts[0]", "a member \"speed\"" },
			"an unknown member of a burst");
		CheckRejected({ { "sheet", R"({ "columns": 1, "rows": 1, "animation": "off", "framesPerSecond": 3 })" } },
			{ c_source, "sheet", "a member \"framesPerSecond\"" }, "frames per second without that animation");
		CheckRejected({ { "colorOverLife", R"({ "interpolation": "step", "times": [0], "values": [[1, 1, 1, 1]], "loop": true })" } },
			{ c_source, "colorOverLife", "a member \"loop\"" }, "an unknown member of a curve");

		CheckRejected({ { "maxParticles", "0" } }, { c_source, "\"maxParticles\" is not an integer from 1 to" }, "no particles");
		CheckRejected({ { "maxParticles", std::to_string(Particles::c_maxParticles + 1) } }, { c_source, "maxParticles" }, "too many particles");
		CheckRejected({ { "maxParticles", "1.5" } }, { c_source, "maxParticles" }, "a fraction of a particle");
		CheckRejected({ { "emitter", R"({ "shape": "ring" })" } }, { c_source, "emitter", "\"shape\" is \"ring\" instead of" }, "an unknown shape");
		CheckRejected({ { "emitter", R"({ "shape": "sphere", "radius": -1 })" } }, { c_source, "emitter", "\"radius\" is -1" }, "a negative radius");
		CheckRejected({ { "emitter", R"({ "shape": "cone", "radius": 1, "angle": 91 })" } }, { c_source, "emitter", "\"angle\" is 91" },
			"a cone wider than the limit");
		CheckRejected({ { "emitter", R"({ "shape": "box", "size": [1, 1] })" } }, { c_source, "emitter", "\"size\" is not an array of three" },
			"a box with two sizes");
		CheckRejected({ { "emitter", R"({ "shape": "box", "size": [1, -1, 1] })" } }, { c_source, "emitter", "\"size\"" }, "a negative size of a box");
		CheckRejected({ { "rate", "-1" } }, { c_source, "\"rate\" is -1" }, "a negative rate");
		CheckRejected({ { "rate", std::format("{}", Particles::c_maxRate * 2.0f) } }, { c_source, "\"rate\"" }, "a rate above the limit");
		CheckRejected({ { "duration", "0" } }, { c_source, "\"duration\" is 0, which is not above 0" }, "a cycle of no time");
		CheckRejected({ { "bursts", R"([{ "time": 3, "count": 1 }])" } }, { c_source, "bursts[0]", "\"time\" is 3" }, "a burst after the cycle");
		CheckRejected({ { "bursts", R"([{ "time": 1, "count": 1 }, { "time": 0.5, "count": 1 }])" } },
			{ c_source, "bursts[1]", "the time 0.5 is before the time 1" }, "bursts out of order");
		CheckRejected({ { "bursts", R"([{ "time": 0, "count": 0 }])" } }, { c_source, "bursts[0]", "\"count\"" }, "a burst of no particles");
		CheckRejected({ { "bursts", R"([{ "time": 0, "count": 101 }])" } }, { c_source, "bursts[0]", "\"count\" is not an integer from 1 to 100" },
			"a burst of more particles than the ring holds");
		std::string bursts = "[";
		for (uint32_t i = 0; i <= Particles::c_maxBursts; i++)
		{
			bursts += std::format("{}{{ \"time\": 0, \"count\": 1 }}", i == 0 ? "" : ", ");
		}
		CheckRejected({ { "bursts", bursts + "]" } }, { c_source, "more than 64 bursts" }, "too many bursts");
		CheckRejected({ { "lifetime", "[0, 1]" } }, { c_source, "\"lifetime\" is not an array of two numbers" }, "a lifetime of 0");
		CheckRejected({ { "lifetime", "[2, 1]" } }, { c_source, "\"lifetime\"" }, "a lifetime range with the most first");
		CheckRejected({ { "speed", "[1]" } }, { c_source, "\"speed\"" }, "a speed range of one number");
		CheckRejected({ { "speed", "[-1, 1]" } }, { c_source, "\"speed\"" }, "a negative speed");

		CheckRejected({ { "sizeOverLife", R"({ "interpolation": "linear", "times": [0, 1.5], "values": [1, 2] })" } },
			{ c_source, "sizeOverLife", "the last time is 1.5, after the end of the life" }, "a curve past the end of the life");
		CheckRejected({ { "colorOverLife", R"({ "interpolation": "step", "times": [0], "values": [[1, -0.5, 1, 1]] })" } },
			{ c_source, "colorOverLife", "at the fraction 0 of the life", "is not finite with no negative component" }, "a negative color");
		CheckRejected({ { "colorOverLife", R"({ "interpolation": "linear", "times": [0, 1], "values": [[1, 1, 1, 1], [1, 1, 1, 2]] })" } },
			{ c_source, "colorOverLife", "an alpha up to 1" }, "an alpha above 1");
		CheckRejected({ { "sizeOverLife", R"({ "interpolation": "step", "times": [0, 0.5], "values": [1, -1] })" } },
			{ c_source, "sizeOverLife", "the size -1 is not finite and from 0" }, "a negative size");
		CheckRejected({ { "sizeOverLife", R"({ "interpolation": "cubicspline", "times": [0, 1], "values": [0, 1, -10, 10, 1, 0] })" } },
			{ c_source, "sizeOverLife", "is not finite and from 0" }, "a cubic spline that dips below 0 between its keys");
		CheckRejected({ { "colorOverLife", R"({ "interpolation": "linear", "times": [0, 1], "values": [[1, 1, 1], [1, 1, 1]] })" } },
			{ c_source, "colorOverLife" }, "colors of three numbers");

		CheckRejected({ { "blend", "\"multiply\"" } }, { c_source, "\"blend\" is \"multiply\" instead of \"translucent\" or \"additive\"" },
			"an unknown blend");
		CheckRejected({ { "texture", "\"\"" } }, { c_source, "\"texture\" is empty" }, "no texture");
		CheckRejected({ { "sheet", R"({ "columns": 0, "rows": 1, "animation": "off" })" } }, { c_source, "sheet", "\"columns\"" }, "no columns");
		CheckRejected({ { "sheet", R"({ "columns": 1, "rows": 65, "animation": "off" })" } }, { c_source, "sheet", "\"rows\" is not an integer from 1 to 64" },
			"too many rows");
		CheckRejected({ { "sheet", R"({ "columns": 1, "rows": 1, "animation": "framesPerSecond", "framesPerSecond": 0 })" } },
			{ c_source, "sheet", "\"framesPerSecond\" is 0, which is not above 0" }, "no frames per second");
		CheckRejected({ { "sheet", R"({ "columns": 1, "rows": 1, "animation": "framesPerSecond" })" } }, { c_source, "sheet", "framesPerSecond" },
			"missing frames per second");
		CheckRejected({ { "sheet", R"({ "columns": 1, "rows": 1, "animation": "pingPong" })" } }, { c_source, "sheet", "\"animation\" is \"pingPong\"" },
			"an unknown animation");

		CheckRejected({ { "collision", "" } }, { c_source, "the root", "collision" }, "a missing collision");
		CheckRejected({ { "depthFade", "" } }, { c_source, "the root", "depthFade" }, "a missing depth fade");
		CheckRejected({ { "castShadows", "" } }, { c_source, "the root", "castShadows" }, "a missing castShadows");
		CheckRejected({ { "castShadows", "1" } }, { c_source, "the root", "castShadows" }, "castShadows that is not a bool");
		CheckRejected({ { "collision", "true" } }, { c_source, "collision" }, "a collision that is not an object");
		CheckRejected({ { "collision", R"({ "restitution": 0.5, "friction": 0.5 })" } }, { c_source, "collision", "enabled" },
			"a collision without enabled");
		CheckRejected({ { "collision", R"({ "enabled": 1 })" } }, { c_source, "collision", "enabled" }, "enabled that is not a bool");
		CheckRejected({ { "collision", R"({ "enabled": false, "restitution": 0.5 })" } }, { c_source, "collision", "a member \"restitution\"" },
			"a restitution while the collision is off");
		CheckRejected({ { "collision", R"({ "enabled": true, "restitution": 0.5 })" } }, { c_source, "collision", "friction" },
			"a collision without friction");
		CheckRejected({ { "collision", R"({ "enabled": true, "restitution": 1.5, "friction": 0.5 })" } },
			{ c_source, "collision", "\"restitution\" is 1.5, which is not from 0 and up to 1" }, "a restitution above 1");
		CheckRejected({ { "collision", R"({ "enabled": true, "restitution": -0.1, "friction": 0.5 })" } },
			{ c_source, "collision", "\"restitution\" is -0.1" }, "a negative restitution");
		CheckRejected({ { "collision", R"({ "enabled": true, "restitution": 0.5, "friction": 2 })" } }, { c_source, "collision", "\"friction\" is 2" },
			"a friction above 1");
		CheckRejected({ { "collision", R"({ "enabled": true, "restitution": 0.5, "friction": 0.5, "radius": 1 })" } },
			{ c_source, "collision", "a member \"radius\"" }, "an unknown member of the collision");
		CheckRejected({ { "depthFade", R"({ "enabled": true, "distance": 0 })" } }, { c_source, "depthFade", "\"distance\" is 0, which is not above 0" },
			"a depth fade over no distance");
		CheckRejected({ { "depthFade", R"({ "enabled": true, "distance": -1 })" } }, { c_source, "depthFade", "\"distance\" is -1" },
			"a depth fade over a negative distance");
		CheckRejected({ { "depthFade", R"({ "enabled": true })" } }, { c_source, "depthFade", "distance" }, "a depth fade without a distance");
		CheckRejected({ { "depthFade", R"({ "enabled": false, "distance": 1 })" } }, { c_source, "depthFade", "a member \"distance\"" },
			"a distance while the depth fade is off");
	}

	ParticleEffect MakeEffect(uint32_t maxParticles, float rate, float duration, bool loop, std::vector<Burst> bursts = {})
	{
		ParticleEffect effect = {};
		effect.maxParticles = maxParticles;
		effect.rate = rate;
		effect.duration = duration;
		effect.loop = loop;
		effect.bursts = std::move(bursts);
		return effect;
	}

	void TestRate()
	{
		const ParticleEffect effect = MakeEffect(100, 10.0f, 10.0f, false);
		EmitterState state;
		Check(Advance(effect, state, 1.0f).count == 0 && !state.playing, "an emitter that does not play spawns nothing");
		Particles::Play(state);
		uint32_t counts[4] = {};
		for (uint32_t& count : counts)
		{
			count = Advance(effect, state, 0.25f).count;
		}
		Check(counts[0] == 2 && counts[1] == 3 && counts[2] == 2 && counts[3] == 3, "2.5 particles per step spawn 2, 3, 2, 3");
		Check(state.head == 10 && state.sequence == 10 && state.time == 1.0f, "the head, the sequence and the time after a second");
		Check(Advance(effect, state, 0.0f).count == 0, "a step of no time spawns nothing");
	}

	void TestBursts()
	{
		const ParticleEffect effect = MakeEffect(100, 0.0f, 1.0f, false, { { 0.0f, 5 }, { 0.5f, 3 }, { 1.0f, 2 } });
		EmitterState state;
		Particles::Play(state);
		const SpawnStep first = Advance(effect, state, 0.25f);
		Check(first.first == 0 && first.count == 5 && first.sequence == 0, "the burst at 0 in the first step");
		Check(Advance(effect, state, 0.25f).count == 0, "a burst at the end of a step waits for the next one");
		const SpawnStep third = Advance(effect, state, 0.25f);
		Check(third.first == 5 && third.count == 3 && third.sequence == 5, "the burst at 0.5 after the head of the first burst");
		Check(Advance(effect, state, 0.5f).count == 2 && !state.playing && state.time == 1.0f,
			"an effect that does not loop spawns the burst at its end and stops");
		Check(Advance(effect, state, 1.0f).count == 0, "a stopped emitter spawns nothing");

		Particles::Play(state);
		Check(state.playing && state.time == 0.0f && state.nextBurst == 0 && state.head == 10 && state.sequence == 10,
			"Play starts the cycle again and keeps the ring");
		Check(Advance(effect, state, 2.0f).count == 10, "a step over the whole cycle spawns every burst");
	}

	void TestNoLoopRate()
	{
		const ParticleEffect effect = MakeEffect(100, 10.0f, 1.0f, false);
		EmitterState state;
		Particles::Play(state);
		Check(Advance(effect, state, 0.75f).count == 7, "7.5 particles spawn 7");
		Check(Advance(effect, state, 0.75f).count == 3 && !state.playing, "only the rest of the cycle spawns, then the emitter stops");
	}

	void TestLoop()
	{
		const ParticleEffect bursts = MakeEffect(100, 0.0f, 1.0f, true, { { 0.0f, 1 }, { 0.5f, 2 } });
		EmitterState state;
		Particles::Play(state);
		Check(Advance(bursts, state, 0.25f).count == 1, "the burst at 0 of the first cycle");
		Check(Advance(bursts, state, 0.75f).count == 2 && state.time == 0.0f && state.playing, "the burst at 0.5, the next cycle starts at 0");
		Check(Advance(bursts, state, 0.25f).count == 1, "the burst at 0 of the second cycle, once");
		Check(Advance(bursts, state, 3.0f).count == 9 && state.time == 0.25f,
			"a step over three cycles: 0.5 of this cycle, two whole cycles and 0 of the last");

		const ParticleEffect rate = MakeEffect(100, 4.0f, 1.0f, true);
		Particles::Play(state);
		Check(Advance(rate, state, 2.5f).count == 10 && state.playing, "the rate goes on over the cycles of an effect that loops");
	}

	void TestRing()
	{
		const ParticleEffect effect = MakeEffect(8, 0.0f, 1.0f, false, { { 0.0f, 6 }, { 0.25f, 5 } });
		EmitterState state;
		Particles::Play(state);
		Check(Advance(effect, state, 0.1f).count == 6 && state.head == 6, "six of the eight slots");
		const SpawnStep wrap = Advance(effect, state, 0.2f);
		Check(wrap.first == 6 && wrap.count == 5 && state.head == 3 && state.sequence == 11, "the ring wraps after its last slot");

		// A step spawns at most the ring, however many particles the rate and the bursts give.
		const ParticleEffect flood = MakeEffect(4, Particles::c_maxRate, 0.001f, true, { { 0.0f, 4 } });
		EmitterState flooded;
		Particles::Play(flooded);
		const SpawnStep step = Advance(flood, flooded, Particles::c_maxSeconds);
		Check(step.count == 4 && flooded.head == 0 && flooded.sequence == 4, "a step spawns at most the whole ring");
		Check(std::isfinite(flooded.time) && flooded.time >= 0.0f && flooded.time < 0.001f && std::isfinite(flooded.rateCredit),
			"the emitter stays within its cycle after a long step");

		EmitterState wrapping;
		wrapping.sequence = 0xFFFFFFFEu;
		Particles::Play(wrapping);
		Check(Advance(effect, wrapping, 0.1f).sequence == 0xFFFFFFFEu && wrapping.sequence == 4, "the sequence counts modulo 2^32");
	}

	using Particles::Collider;
	using Physics::Shape;
	using Physics::ShapeType;

	// The assets that the build converts, beside the test program in x64\<configuration>.
	std::filesystem::path BuiltAssets()
	{
		std::wstring path(MAX_PATH, L'\0');
		const DWORD length = GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size()));
		path.resize(length);
		return std::filesystem::path(path).parent_path() / "Assets";
	}

	constexpr char c_capsuleMesh[] = "Meshes/Capsule/Capsule.mesh";
	constexpr char c_pedestalMesh[] = "Meshes/Pedestal.mesh";	// Of few enough vertices for a convex hull.

	bool Near(const Math::Vector3& a, const Math::Vector3& b)
	{
		constexpr float c_tolerance = 1e-6f;
		return std::abs(a.x - b.x) < c_tolerance && std::abs(a.y - b.y) < c_tolerance && std::abs(a.z - b.z) < c_tolerance;
	}

	bool Same(const Math::Vector3& a, const Math::Vector3& b)
	{
		return a.x == b.x && a.y == b.y && a.z == b.z;
	}

	// The way of an emitter in a step, which is 0 where it has not moved there.
	void TestEmitterMove()
	{
		constexpr float c_seconds = 0.25f;
		constexpr float c_most = Particles::c_maxEmitterSpeed * c_seconds;
		constexpr Math::Vector3 c_none = { 0.0f, 0.0f, 0.0f };
		constexpr Math::Vector3 c_before = { 1.0f, 2.0f, 3.0f };
		Check(Same(Particles::EmitterMove(std::nullopt, c_before, c_seconds), c_none), "an emitter without a position before has not moved");
		Check(Same(Particles::EmitterMove(c_before, c_before, c_seconds), c_none), "an emitter at the same position has not moved");
		Check(Same(Particles::EmitterMove(c_before, { 3.0f, 1.0f, 3.5f }, c_seconds), { 2.0f, -1.0f, 0.5f }),
			"an emitter moves from the position before to the one now");
		Check(Same(Particles::EmitterMove(c_none, { 0.0f, 0.0f, -c_most }, c_seconds), { 0.0f, 0.0f, -c_most }), "an emitter moves at the most speed");
		Check(Same(Particles::EmitterMove(c_none, { 0.0f, 0.0f, -c_most - 0.5f }, c_seconds), c_none), "an emitter that is faster has jumped");
		// Each axis is below the most speed.
		Check(Same(Particles::EmitterMove(c_none, { 0.75f * c_most, 0.75f * c_most, 0.0f }, c_seconds), c_none), "the speed is that along the way");
		Check(Same(Particles::EmitterMove(c_before, { 1.0f, 2.0f, 3.5f }, 0.0f), c_none), "an emitter that moves in no time has jumped");
		Check(Same(Particles::EmitterMove(c_before, c_before, 0.0f), c_none), "an emitter that stays in no time has not moved");
	}

	template <typename TCollider>
	TCollider& AddCollider(Level& level, const std::string& name, const Math::Vector3& position)
	{
		Scene::GameObject& gameObject = *level.CreateGameObject(name);
		gameObject.transform.position = position;
		return *gameObject.AddComponent<TCollider>();
	}

	void TestCollectColliders()
	{
		World world;
		Level& first = world.AddLevel();
		Level& second = world.AddLevel();
		Physics::BoxCollider& box = AddCollider<Physics::BoxCollider>(first, "Box", { 1.0f, 2.0f, 3.0f });
		box.size = { 1.0f, 2.0f, 3.0f };
		box.GetGameObject().transform.scale = { 2.0f, -1.0f, 0.5f };
		box.GetGameObject().transform.rotation = Math::QuaternionFromAxisAngle({ 0.0f, 1.0f, 0.0f }, std::numbers::pi_v<float> / 2.0f);
		AddCollider<Physics::BoxCollider>(first, "Trigger", {}).trigger = true;
		AddCollider<Physics::SphereCollider>(first, "Inactive", {}).GetGameObject().active = false;
		first.CreateGameObject("No collider");
		Physics::SphereCollider& sphere = AddCollider<Physics::SphereCollider>(second, "Sphere", { -1.0f, 0.0f, 0.0f });
		sphere.GetGameObject().transform.scale = { 1.0f, -3.0f, 2.0f };

		std::vector<Collider> colliders;
		Particles::CollectColliders(world, colliders);
		Check(colliders.size() == 2 && colliders[0].mesh == nullptr && colliders[1].mesh == nullptr,
			"the box and the sphere, without the trigger, the inactive one and the game object without a collider");
		if (colliders.size() != 2)
		{
			return;
		}
		const Shape& boxShape = colliders[0].shape;
		Check(boxShape.type == ShapeType::Box && Near(boxShape.center, { 1.0f, 2.0f, 3.0f }), "the box first, at its position");
		Check(boxShape.halfExtents[0] == 1.0f && boxShape.halfExtents[1] == 1.0f && boxShape.halfExtents[2] == 0.75f,
			"half the size of the box times the absolute scale of each axis");
		Check(Near(boxShape.axes[0], { 0.0f, 0.0f, -1.0f }) && Near(boxShape.axes[1], { 0.0f, 1.0f, 0.0f }) && Near(boxShape.axes[2], { 1.0f, 0.0f, 0.0f }),
			"the axes of the box turned with its game object");
		const Shape& sphereShape = colliders[1].shape;
		Check(sphereShape.type == ShapeType::Sphere && Near(sphereShape.center, { -1.0f, 0.0f, 0.0f }) && sphereShape.radius == 1.5f,
			"the sphere of the next level, its radius times the largest absolute scale");

		// A Rigidbody moves its game object between frames; each collection reads where it is then.
		sphere.GetGameObject().transform.position = { -1.0f, -2.0f, 0.0f };
		colliders.clear();
		Particles::CollectColliders(world, colliders);
		Check(colliders.size() == 2 && Near(colliders[1].shape.center, { -1.0f, -2.0f, 0.0f }), "a collider that moved is collected where it is now");

		AddCollider<Physics::MeshCollider>(first, "Mesh", {}).mesh = "Meshes/Rock.mesh";
		colliders.clear();
		Particles::CollectColliders(world, colliders);
		Check(colliders.size() == 2, "a mesh collider that has not started gives nothing, as physics does not collide it yet");

		box.size = { 0.0f, 2.0f, 3.0f };
		CheckThrows<std::invalid_argument>([&] { Particles::CollectColliders(world, colliders); }, { "\"Box\"", "BoxCollider" },
			"a collider that physics cannot use throws as in physics, naming its game object");
	}

	Scene::MeshInstances& AddObjects(Physics::Collider& collider, const std::vector<Math::Vector3>& positions, const std::vector<Math::Vector3>& scales)
	{
		Scene::MeshInstances& instances = *collider.GetGameObject().AddComponent<Scene::MeshInstances>();
		instances.positions = positions;
		instances.rotations.assign(positions.size(), { 0.0f, 0.0f, 0.0f, 1.0f });
		instances.scales = scales;
		return instances;
	}

	// A collider at the objects of a MeshInstances gives a collider at each object, where physics collides it.
	void TestCollidersAtObjects()
	{
		const std::filesystem::path built = BuiltAssets();
		World world;
		Level& level = world.AddLevel();
		world.AddModule(Physics::CreateImpulsePhysicsModule(Physics::BroadPhaseKind::AabbTree, built));
		Physics::SphereCollider& before = AddCollider<Physics::SphereCollider>(level, "Before", { 0.0f, 10.0f, 0.0f });
		Physics::BoxCollider& boxes = AddCollider<Physics::BoxCollider>(level, "Boxes", { 1.0f, 2.0f, 3.0f });
		boxes.GetGameObject().transform.rotation = Math::QuaternionFromAxisAngle({ 0.0f, 1.0f, 0.0f }, std::numbers::pi_v<float> / 2.0f);
		boxes.GetGameObject().transform.scale = { 2.0f, 2.0f, 2.0f };
		AddObjects(boxes, { { 1.0f, 0.0f, 0.0f }, { 0.0f, 1.0f, 0.0f } }, { { 1.0f, 1.0f, 1.0f }, { 0.5f, 1.0f, 2.0f } });
		Physics::SphereCollider& triggers = AddCollider<Physics::SphereCollider>(level, "Triggers", {});
		triggers.trigger = true;
		AddObjects(triggers, { {} }, { { 1.0f, 1.0f, 1.0f } });
		Physics::MeshCollider& hulls = AddCollider<Physics::MeshCollider>(level, "Hulls", { 0.0f, 0.0f, -5.0f });
		hulls.mesh = c_pedestalMesh;
		hulls.convex = true;
		AddObjects(hulls, { { -1.0f, 0.0f, 0.0f }, { 1.0f, 0.0f, 0.0f } }, { { 1.0f, 1.0f, 1.0f }, { 1.0f, 1.0f, 1.0f } });
		world.Update(Physics::c_fixedStepSeconds);

		std::vector<Collider> colliders;
		Particles::CollectColliders(world, colliders);
		Check(colliders.size() == 5, std::format("the sphere, a box at each of two objects and a hull at each of two, without the triggers: {}",
			colliders.size()));
		if (colliders.size() != 5)
		{
			return;
		}
		Check(Near(colliders[0].shape.center, before.GetGameObject().transform.position), "in the order of the game objects");
		Check(Near(colliders[1].shape.center, { 1.0f, 2.0f, 1.0f }) && Near(colliders[2].shape.center, { 1.0f, 4.0f, 3.0f }),
			"each box at its object, turned and scaled with its game object");
		Check(colliders[1].shape.halfExtents == std::array<float, 3>{ 1.0f, 1.0f, 1.0f } &&
			colliders[2].shape.halfExtents == std::array<float, 3>{ 0.5f, 1.0f, 2.0f } && Near(colliders[2].shape.axes[0], { 0.0f, 0.0f, -1.0f }),
			"each box scaled by its object and its game object, and turned with its game object");
		Check(colliders[3].mesh == hulls.GetCollisionMesh() && colliders[4].mesh == hulls.GetCollisionMesh() &&
			Near(colliders[3].shape.center, { -1.0f, 0.0f, -5.0f }) && Near(colliders[4].shape.center, { 1.0f, 0.0f, -5.0f }),
			"a hull at each object, with the collision mesh of the collider");
	}

	// Mesh colliders that started give their shapes and collision meshes, whose triangles and tree the particle shader takes as
	// physics built them: the triangles of the mesh, or of the faces of the hull of a convex one.
	void TestMeshColliders()
	{
		const std::filesystem::path built = BuiltAssets();
		for (const char* const path : { c_capsuleMesh, c_pedestalMesh })
		{
			if (!std::filesystem::exists(built / path))
			{
				Check(false, std::format("the converted mesh is at {}", (built / path).string()));
				return;
			}
		}
		World world;
		Level& level = world.AddLevel();
		world.AddModule(Physics::CreateImpulsePhysicsModule(Physics::BroadPhaseKind::AabbTree, built));
		Physics::MeshCollider& triangles = AddCollider<Physics::MeshCollider>(level, "Triangles", { 1.0f, 0.0f, 0.0f });
		triangles.mesh = c_capsuleMesh;
		triangles.GetGameObject().transform.scale = { 2.0f, -1.0f, 0.5f };
		Physics::MeshCollider& hull = AddCollider<Physics::MeshCollider>(level, "Hull", { -1.0f, 0.0f, 0.0f });
		hull.mesh = c_pedestalMesh;
		hull.convex = true;
		world.Update(Physics::c_fixedStepSeconds);

		std::vector<Collider> colliders;
		Particles::CollectColliders(world, colliders);
		Check(colliders.size() == 2 && colliders[0].mesh == triangles.GetCollisionMesh() && colliders[1].mesh == hull.GetCollisionMesh() &&
			colliders[0].shape.type == ShapeType::TriangleMesh && colliders[1].shape.type == ShapeType::ConvexHull,
			"started mesh colliders give their shapes and collision meshes");
		if (colliders.size() != 2 || colliders[0].mesh == nullptr || colliders[1].mesh == nullptr)
		{
			return;
		}
		const Physics::MeshMap map = Physics::GetMeshMap(colliders[0].shape);
		Check(Near(map.origin, { 1.0f, 0.0f, 0.0f }) && Near(map.columns[0], { 2.0f, 0.0f, 0.0f }) && Near(map.columns[1], { 0.0f, -1.0f, 0.0f }) &&
			Near(map.columns[2], { 0.0f, 0.0f, 0.5f }) && map.determinant < 0.0f, "the shape puts the mesh where its game object is, scaled and mirrored");

		for (const Collider& collider : colliders)
		{
			const Physics::TriangleMesh& mesh = collider.mesh->triangles;
			const CustomEngine::GpuMesh packed = CustomEngine::PackMesh(mesh, collider.mesh->path);
			bool sameNodes = packed.nodes.size() == mesh.nodes.size();
			for (size_t i = 0; sameNodes && i < mesh.nodes.size(); i++)
			{
				const Physics::TriangleMesh::Node& node = mesh.nodes[i];
				const CustomEngine::GpuMeshNode& gpu = packed.nodes[i];
				sameNodes = Same(gpu.min, node.bounds.min) && Same(gpu.max, node.bounds.max) && gpu.first == node.first && gpu.count == node.count;
			}
			bool sameTriangles = packed.triangles.size() == mesh.triangles.size() && mesh.order.size() == mesh.triangles.size();
			int innerCount = 0;
			for (size_t i = 0; sameTriangles && i < mesh.order.size(); i++)
			{
				const Physics::TriangleMesh::Triangle& triangle = mesh.triangles[mesh.order[i]];
				const std::array<uint32_t, 3>& corners = triangle.vertices;
				const CustomEngine::GpuMeshTriangle& gpu = packed.triangles[i];
				uint32_t innerEdges = 0;
				for (uint32_t edge = 0; edge < 3; edge++)
				{
					innerEdges |= triangle.edges[edge] == Physics::EdgeKind::Inner ? 1u << edge : 0u;
				}
				sameTriangles = Same(gpu.a, mesh.vertices[corners[0]]) && Same(gpu.b, mesh.vertices[corners[1]]) &&
					Same(gpu.c, mesh.vertices[corners[2]]) && gpu.innerEdges == innerEdges;
				innerCount += std::popcount(innerEdges);
			}
			const bool convex = collider.mesh->convex;
			Check(sameNodes && sameTriangles && innerCount > 0, std::format("the packed {} has the nodes of the tree of physics and the "
				"triangles of its leaves in their order, each with its corners in their order and the edges that neighbors cover: {} of them",
				convex ? "convex pedestal" : "triangle capsule", innerCount));
			if (convex)
			{
				size_t faceTriangles = 0;
				for (const Physics::ConvexHull::Face& face : collider.mesh->hull.faces)
				{
					faceTriangles += face.vertexCount - 2;
				}
				Check(mesh.triangles.size() == faceTriangles, "a convex collider gives the triangles of the faces of its hull");
			}
		}

		Physics::TriangleMesh tooLarge;
		tooLarge.triangles.resize(size_t{ CustomEngine::c_maxParticleMeshTriangles } + 1);
		CheckThrows<std::invalid_argument>([&] { CustomEngine::PackMesh(tooLarge, "Meshes/Large.mesh"); },
			{ "at most 2097152 triangles", "2097153", "\"Meshes/Large.mesh\"" }, "a mesh of more triangles than particles take throws");
	}

	Shape MakeSphere(const Math::Vector3& center, float radius)
	{
		Shape shape = {};
		shape.type = ShapeType::Sphere;
		shape.center = center;
		shape.axes = { Math::Vector3{ 1.0f, 0.0f, 0.0f }, Math::Vector3{ 0.0f, 1.0f, 0.0f }, Math::Vector3{ 0.0f, 0.0f, 1.0f } };
		shape.radius = radius;
		return shape;
	}

	Shape MakeBox(const Math::Vector3& center, const std::array<float, 3>& halfExtents, float angleZ = 0.0f)
	{
		Shape shape = MakeSphere(center, 0.0f);
		shape.type = ShapeType::Box;
		shape.axes = { Math::Vector3{ std::cos(angleZ), std::sin(angleZ), 0.0f }, Math::Vector3{ -std::sin(angleZ), std::cos(angleZ), 0.0f },
			Math::Vector3{ 0.0f, 0.0f, 1.0f } };
		shape.halfExtents = halfExtents;
		return shape;
	}

	void TestSelectNearest()
	{
		constexpr Math::Vector3 c_point = { 0.0f, 0.0f, 0.0f };
		constexpr size_t c_extra = 8;
		std::vector<Collider> nearest;

		std::vector<Collider> few;
		for (size_t i = 0; i < Particles::c_maxColliders; i++)
		{
			few.push_back({ MakeSphere({ 100.0f - static_cast<float>(i), 0.0f, 0.0f }, 0.5f), nullptr });
		}
		Particles::SelectNearest(few, c_point, nearest);
		Check(nearest.size() == Particles::c_maxColliders && nearest.front().shape.center.x == 100.0f &&
			nearest.back().shape.center.x == few.back().shape.center.x, "up to the limit, every shape in its order");

		// Spheres of radius 0.5 at x = 1 + i, given farthest first.
		std::vector<Collider> many;
		for (size_t i = Particles::c_maxColliders + c_extra; i-- > 0;)
		{
			many.push_back({ MakeSphere({ 1.0f + static_cast<float>(i), 0.0f, 0.0f }, 0.5f), nullptr });
		}
		const std::vector<Collider> spheres = many;
		Particles::SelectNearest(many, c_point, nearest);
		bool ordered = nearest.size() == Particles::c_maxColliders;
		for (size_t i = 0; ordered && i < nearest.size(); i++)
		{
			ordered = nearest[i].shape.center.x == 1.0f + static_cast<float>(i);
		}
		Check(ordered, "past the limit, the nearest spheres, nearest first, without the farthest");

		// The surface of a long box is near while its center is the farthest; a rotated box reaches the point only with its rotation.
		many.push_back({ MakeBox({ 100.0f, 0.0f, 0.0f }, { 99.75f, 1.0f, 1.0f }), nullptr });
		many.push_back({ MakeBox({ 0.0f, -1.3f, 0.0f }, { 1.0f, 1.0f, 1.0f }, std::numbers::pi_v<float> / 4.0f), nullptr });
		Particles::SelectNearest(many, c_point, nearest);
		Check(nearest.size() == Particles::c_maxColliders && nearest[0].shape.type == ShapeType::Box && nearest[0].shape.center.y == -1.3f,
			"the rotated box that holds the point, at the distance 0, first");
		Check(nearest.size() == Particles::c_maxColliders && nearest[1].shape.type == ShapeType::Box && nearest[1].shape.center.x == 100.0f,
			"the long box by the distance 0.25 to its surface, before the nearest sphere at 0.5");
		Check(nearest.size() == Particles::c_maxColliders &&
			nearest.back().shape.center.x == static_cast<float>(Particles::c_maxColliders) - 2.0f, "the boxes push the two farthest of the spheres out");

		// A mesh by the distance to its bounds, here 0.3 to a long quad whose center is far.
		const std::vector<Math::Vector3> corners = { { -1.0f, 0.0f, -1.0f }, { 1.0f, 0.0f, -1.0f }, { 1.0f, 0.0f, 1.0f }, { -1.0f, 0.0f, 1.0f } };
		const std::vector<std::array<uint32_t, 3>> quad = { { 0, 2, 1 }, { 0, 3, 2 } };
		const Physics::TriangleMesh quadMesh = Physics::BuildTriangleMesh(corners, quad);
		Shape meshShape = MakeBox({ 50.15f, 0.0f, 0.0f }, {});
		meshShape.type = ShapeType::TriangleMesh;
		meshShape.triangleMesh = &quadMesh;
		meshShape.meshAxes = { Math::Vector3{ 49.85f, 0.0f, 0.0f }, Math::Vector3{ 0.0f, 1.0f, 0.0f }, Math::Vector3{ 0.0f, 0.0f, 1.0f } };
		std::vector<Collider> withMesh = spheres;
		withMesh.push_back({ meshShape, nullptr });
		Particles::SelectNearest(withMesh, c_point, nearest);
		Check(nearest.size() == Particles::c_maxColliders && nearest[0].shape.type == ShapeType::TriangleMesh &&
			nearest[1].shape.center.x == 1.0f, "a mesh 0.3 from its bounds before the nearest sphere at 0.5, though its center is far");

		std::vector<Collider> ties(Particles::c_maxColliders + 1, { MakeSphere({ 2.0f, 0.0f, 0.0f }, 1.0f), nullptr });
		for (size_t i = 0; i < ties.size(); i++)
		{
			ties[i].shape.axes[0].x = static_cast<float>(i);	// Marks the order; spheres do not use their axes.
		}
		Particles::SelectNearest(ties, c_point, nearest);
		bool stable = nearest.size() == Particles::c_maxColliders;
		for (size_t i = 0; stable && i < nearest.size(); i++)
		{
			stable = nearest[i].shape.axes[0].x == static_cast<float>(i);
		}
		Check(stable, "shapes at the same distance keep their order");
	}

	// The distance that SelectNearest orders by, as ParticleColliders.h gives it: to the surface of a box or a sphere and to the
	// bounds of a mesh, 0 inside.
	float ReferenceDistance(const Shape& shape, const Math::Vector3& point)
	{
		const Math::Vector3 offset = point - shape.center;
		if (shape.type == ShapeType::Sphere)
		{
			return std::max(Math::Length(offset) - shape.radius, 0.0f);
		}
		if (shape.type == ShapeType::Box)
		{
			float squared = 0.0f;
			for (size_t axis = 0; axis < shape.axes.size(); axis++)
			{
				const float outside = std::abs(Math::Dot(offset, shape.axes[axis])) - shape.halfExtents[axis];
				if (outside > 0.0f)
				{
					squared += outside * outside;
				}
			}
			return std::sqrt(squared);
		}
		const Spatial::Bounds bounds = Physics::GetBounds(shape);
		const Math::Vector3 outside = { std::max({ bounds.min.x - point.x, 0.0f, point.x - bounds.max.x }),
			std::max({ bounds.min.y - point.y, 0.0f, point.y - bounds.max.y }), std::max({ bounds.min.z - point.z, 0.0f, point.z - bounds.max.z }) };
		return Math::Length(outside);
	}

	// Random spheres, boxes and meshes, with copies of each other and some that hold the point so that many are at the same
	// distance, against a stable sort of all of them by distance: the same colliders in the same order.
	void TestSelectNearestMatchesSort()
	{
		constexpr uint32_t c_seed = 11;
		constexpr int c_rounds = 300;
		constexpr size_t c_maxCount = 4 * Particles::c_maxColliders;
		constexpr uint32_t c_kinds = 4;		// Sphere, box, mesh, copy.
		constexpr float c_reach = 12.0f;		// Of the centers from the origin.
		constexpr float c_pointReach = 3.0f;
		constexpr float c_maxSize = 3.0f;
		constexpr float c_minSize = 0.1f;

		const std::vector<Math::Vector3> corners = { { -1.0f, 0.0f, -1.0f }, { 1.0f, 0.0f, -1.0f }, { 1.0f, 0.0f, 1.0f }, { -1.0f, 0.0f, 1.0f } };
		const std::vector<std::array<uint32_t, 3>> quad = { { 0, 2, 1 }, { 0, 3, 2 } };
		const Physics::TriangleMesh quadMesh = Physics::BuildTriangleMesh(corners, quad);

		std::minstd_rand random(c_seed);
		const auto uniform = [&](float low, float high) { return std::uniform_real_distribution<float>(low, high)(random); };
		const auto position = [&](float reach) { return Math::Vector3{ uniform(-reach, reach), uniform(-reach, reach), uniform(-reach, reach) }; };
		int differing = 0;
		int tiedAcrossLimit = 0;
		std::vector<Collider> nearest;
		for (int round = 0; round < c_rounds; round++)
		{
			const size_t count = std::uniform_int_distribution<size_t>(0, c_maxCount)(random);
			const Math::Vector3 point = position(c_pointReach);
			std::vector<Collider> colliders;
			for (size_t i = 0; i < count; i++)
			{
				const uint32_t kind = random() % c_kinds;
				Shape shape;
				if (kind == 0)
				{
					shape = MakeSphere(position(c_reach), uniform(0.0f, c_maxSize));
				}
				else if (kind == 1 || colliders.empty())
				{
					shape = MakeBox(position(c_reach), { uniform(c_minSize, c_maxSize), uniform(c_minSize, c_maxSize), uniform(c_minSize, c_maxSize) },
						uniform(0.0f, 2.0f * std::numbers::pi_v<float>));
				}
				else if (kind == 2)
				{
					shape = MakeBox(position(c_reach), {}, uniform(0.0f, 2.0f * std::numbers::pi_v<float>));
					shape.type = ShapeType::TriangleMesh;
					shape.triangleMesh = &quadMesh;
					shape.meshAxes = { Math::Vector3{ uniform(c_minSize, c_maxSize), 0.0f, 0.0f }, Math::Vector3{ 0.0f, 1.0f, 0.0f },
						Math::Vector3{ 0.0f, 0.0f, uniform(c_minSize, c_maxSize) } };
				}
				else
				{
					shape = colliders[random() % colliders.size()].shape;
				}
				shape.halfHeight = static_cast<float>(i);	// Marks the order; spheres, boxes and meshes do not use it.
				colliders.push_back({ shape, nullptr });
			}

			std::vector<Collider> expected = colliders;
			if (expected.size() > Particles::c_maxColliders)
			{
				std::ranges::stable_sort(expected, {}, [&](const Collider& collider) { return ReferenceDistance(collider.shape, point); });
				const float last = ReferenceDistance(expected[Particles::c_maxColliders - 1].shape, point);
				tiedAcrossLimit += ReferenceDistance(expected[Particles::c_maxColliders].shape, point) == last ? 1 : 0;
				expected.resize(Particles::c_maxColliders);
			}
			Particles::SelectNearest(colliders, point, nearest);
			bool same = nearest.size() == expected.size();
			for (size_t i = 0; same && i < nearest.size(); i++)
			{
				same = nearest[i].shape.halfHeight == expected[i].shape.halfHeight;
			}
			differing += same ? 0 : 1;
		}
		Check(differing == 0, std::format("random colliders: the nearest and their order as by a stable sort, in {} of {} rounds not", differing, c_rounds));
		Check(tiedAcrossLimit > 0, std::format("random colliders: in {} rounds a collider past the limit is as near as the last taken", tiedAcrossLimit));
	}

	constexpr float c_frameSeconds = 0.25f;

	// A rate of 10 per second that does not loop, in 1 second, so 2 or 3 particles a frame of c_frameSeconds.
	constexpr std::string_view c_testEffect = R"({ "format": "CustomEngine.ParticleEffect", "version": 1, "maxParticles": 16,
		"emitter": { "shape": "point" }, "rate": 10, "bursts": [], "duration": 1, "loop": false, "lifetime": [1, 1], "speed": [0, 0],
		"gravity": 0, "colorOverLife": { "interpolation": "step", "times": [0], "values": [[1, 1, 1, 1]] },
		"sizeOverLife": { "interpolation": "step", "times": [0], "values": [1] }, "blend": "additive", "texture": "Particles/Test.png",
		"sheet": { "columns": 1, "rows": 1, "animation": "off" }, "collision": { "enabled": false }, "depthFade": { "enabled": false },
		"castShadows": false })";

	struct TestWorld
	{
		explicit TestWorld(const std::filesystem::path& assetRoot) : level(world.AddLevel())
		{
			world.AddModule(Particles::CreateParticleModule(assetRoot));
		}

		ParticleSystem& AddSystem(const std::string& name, const std::string& effect = "Particles/Test.json")
		{
			ParticleSystem& system = *level.CreateGameObject(name)->AddComponent<ParticleSystem>();
			system.effect = effect;
			return system;
		}

		World world;
		Level& level;
	};

	void TestSystem(const std::filesystem::path& assetRoot)
	{
		TestWorld scene(assetRoot);
		ParticleSystem& first = scene.AddSystem("First");
		ParticleSystem& second = scene.AddSystem("Second");
		Check(first.GetEffect() == nullptr && !first.IsPlaying(), "no effect and not playing before Start");
		scene.world.Update(c_frameSeconds);
		Check(first.GetEffect() != nullptr && first.GetEffect() == second.GetEffect(), "systems with the same path share the effect");
		Check(first.GetEffect() == scene.world.GetModule<Particles::ParticleModule>().LoadEffect("Particles/Test.json"),
			"the module gives the same effect again");
		Check(first.GetInstance() != second.GetInstance(), "each system has its own number");
		Check(first.IsPlaying() && first.GetSpawn().count == 2 && first.GetSpawn().first == 0 && first.GetStepSeconds() == c_frameSeconds,
			"the emitter moves in the frame of Start");
		scene.world.Update(c_frameSeconds);
		Check(first.GetSpawn().count == 3 && first.GetSpawn().first == 2 && first.GetSpawn().sequence == 2, "the next frame goes on from the head");

		first.GetGameObject().active = false;
		scene.world.Update(c_frameSeconds);
		Check(first.GetSpawn().count == 0 && first.GetSpawn().first == 5 && first.GetStepSeconds() == 0.0f && first.IsPlaying(),
			"an inactive system does not move");
		Check(second.GetSpawn().count == 2, "the active system moves");
		first.GetGameObject().active = true;
		scene.world.Update(c_frameSeconds);
		scene.world.Update(c_frameSeconds);
		Check(first.GetSpawn().count == 3 && !first.IsPlaying(), "the inactive frame did not count toward the end of the effect");

		first.Play();
		scene.world.Update(c_frameSeconds);
		Check(first.IsPlaying() && first.GetSpawn().count == 2 && first.GetSpawn().first == 10, "Play starts again where the ring is");
		first.Stop();
		scene.world.Update(c_frameSeconds);
		Check(!first.IsPlaying() && first.GetSpawn().count == 0, "Stop ends the spawning");

		second.GetGameObject().Destroy();
		scene.world.Update(c_frameSeconds);
		first.Play();
		scene.world.Update(c_frameSeconds);
		Check(first.GetSpawn().count == 2, "the module goes on after a system leaves");
	}

	void TestEnabled(const std::filesystem::path& assetRoot)
	{
		TestWorld scene(assetRoot);
		ParticleSystem& system = scene.AddSystem("System");
		ParticleSystem& other = *system.GetGameObject().AddComponent<ParticleSystem>();
		other.effect = system.effect;
		system.enabled = false;
		scene.world.Update(c_frameSeconds);
		Check(system.GetEffect() == nullptr && !system.IsPlaying() && other.GetSpawn().count == 2, "a system that was never enabled does not start");
		system.enabled = true;
		scene.world.Update(c_frameSeconds);
		Check(system.IsPlaying() && system.GetSpawn().count == 2 && system.GetSpawn().first == 0, "it plays from the start once enabled");
		system.enabled = false;
		scene.world.Update(c_frameSeconds);
		Check(system.GetSpawn().count == 0 && system.GetStepSeconds() == 0.0f && system.IsPlaying(), "a system that is not enabled does not move");
		system.enabled = true;
		scene.world.Update(c_frameSeconds);
		Check(system.GetSpawn().count == 3 && system.GetSpawn().first == 2 && system.GetStepSeconds() == c_frameSeconds,
			"enabled again it goes on from where it stopped");

		Physics::BoxCollider& box = AddCollider<Physics::BoxCollider>(scene.level, "Box", {});
		std::vector<Collider> colliders;
		for (const bool enabled : { true, false, true })
		{
			box.enabled = enabled;
			colliders.clear();
			Particles::CollectColliders(scene.world, colliders);
			Check(colliders.size() == (enabled ? 1u : 0u), "particles meet a collider only while it is enabled");
		}
	}

	void TestPlayBeforeStart(const std::filesystem::path& assetRoot)
	{
		TestWorld scene(assetRoot);
		ParticleSystem& waiting = scene.AddSystem("Waiting");
		waiting.playOnStart = false;
		ParticleSystem& stopped = scene.AddSystem("Stopped");
		stopped.Stop();
		ParticleSystem& played = scene.AddSystem("Played");
		played.playOnStart = false;
		played.Play();
		scene.world.Update(c_frameSeconds);
		Check(!waiting.IsPlaying() && waiting.GetSpawn().count == 0, "playOnStart false waits");
		Check(!stopped.IsPlaying() && stopped.GetSpawn().count == 0, "Stop before Start wins over playOnStart");
		Check(played.IsPlaying() && played.GetSpawn().count == 2, "Play before Start wins over playOnStart");
		waiting.Play();
		scene.world.Update(c_frameSeconds);
		Check(waiting.GetSpawn().count == 2, "Play after Start spawns from the next frame");
	}

	void TestRejectedFiles(const std::filesystem::path& assetRoot)
	{
		CheckThrows<std::runtime_error>([&] { TestWorld scene(assetRoot); scene.AddSystem("Missing", "Particles/Missing.json"); scene.world.Update(c_frameSeconds); },
			{ "Missing.json" }, "a missing effect file");
		CheckThrows<std::runtime_error>([&] { TestWorld scene(assetRoot); scene.AddSystem("Outside", "../Outside.json"); scene.world.Update(c_frameSeconds); },
			{ "../Outside.json" }, "a path out of the asset root");
		CheckThrows<std::runtime_error>([&] { TestWorld scene(assetRoot); scene.AddSystem("Damaged", "Particles/Damaged.json"); scene.world.Update(c_frameSeconds); },
			{ "Particle effect file", "Damaged.json", "the root", "\"rate\" is -1" }, "a damaged effect file names its file and the position");
		CheckThrows<std::logic_error>([&] { World world; world.AddLevel().CreateGameObject("Alone")->AddComponent<ParticleSystem>(); world.Update(c_frameSeconds); },
			{}, "a ParticleSystem in a world without a particle module");
	}

	void TestLevelRoundTrip()
	{
		World world;
		Level& level = world.AddLevel();
		ParticleSystem& system = *level.CreateGameObject("Fire")->AddComponent<ParticleSystem>();
		system.effect = "Particles/Flame.json";
		system.playOnStart = false;
		level.CreateGameObject("Default")->AddComponent<ParticleSystem>();

		const Level& loaded = Scene::LevelFile::Load(world, Scene::LevelFile::Save(level));
		const ParticleSystem* const fire = loaded.GetGameObjects().size() == 2 ? loaded.GetGameObjects()[0]->GetComponent<ParticleSystem>() : nullptr;
		const ParticleSystem* const plain = loaded.GetGameObjects().size() == 2 ? loaded.GetGameObjects()[1]->GetComponent<ParticleSystem>() : nullptr;
		Check(fire != nullptr && fire->effect == "Particles/Flame.json" && !fire->playOnStart, "the properties of the ParticleSystem");
		Check(plain != nullptr && plain->effect.empty() && plain->playOnStart, "the default properties of the ParticleSystem");
	}

	void TestCampfireLevel()
	{
		World world;
		world.AddModule(Particles::CreateParticleModule(SourceAssets()));
		Scene::LevelFile::LoadFile(world, Scene::AssetFilePath(SourceAssets(), "Levels/Campfire.json"), SourceAssets());
		world.Update(c_frameSeconds);
		uint32_t systems = 0;
		bool started = true;
		for (const std::unique_ptr<Level>& level : world.GetLevels())
		{
			for (const std::unique_ptr<Scene::GameObject>& gameObject : level->GetGameObjects())
			{
				if (const ParticleSystem* const system = gameObject->GetComponent<ParticleSystem>())
				{
					systems++;
					started = started && system->GetEffect() != nullptr && system->IsPlaying() && system->GetSpawn().count > 0;
				}
			}
		}
		Check(systems == 6 && started, "the flame, the smoke and the embers of both campfires load and spawn");

		const std::shared_ptr<const ParticleEffect> flame = world.GetModule<Particles::ParticleModule>().LoadEffect("Particles/Flame.json");
		const std::shared_ptr<const ParticleEffect> smoke = world.GetModule<Particles::ParticleModule>().LoadEffect("Particles/Smoke.json");
		const std::shared_ptr<const ParticleEffect> embers = world.GetModule<Particles::ParticleModule>().LoadEffect("Particles/Embers.json");
		Check(flame->depthFade && smoke->depthFade && !embers->depthFade, "the flame and the smoke fade by depth, the embers do not");
		Check(!flame->castShadows && !smoke->castShadows && !embers->castShadows, "no part of the campfire casts shadows");
	}

	// The effects of the ParticleSystem components of the children of the game object, in order.
	std::vector<std::string> ChildEffects(const Scene::GameObject& gameObject)
	{
		std::vector<std::string> effects;
		for (const Scene::Transform* const child : gameObject.transform.GetChildren())
		{
			if (const ParticleSystem* const system = child->GetGameObject().GetComponent<ParticleSystem>())
			{
				effects.push_back(system->effect);
			}
		}
		return effects;
	}

	const std::vector<std::string> c_campfireEffects = { "Particles/Flame.json", "Particles/Smoke.json", "Particles/Embers.json" };

	void TestCampfirePrefab()
	{
		World world;
		world.AddModule(Particles::CreateParticleModule(SourceAssets()));
		Level& level = world.AddLevel();
		const Scene::GameObject& campfire = Scene::LevelFile::Instantiate(level, SourceAssets(), "Prefabs/Campfire.json", nullptr);
		Check(campfire.name == "Campfire" && level.GetGameObjects().size() == 4 && ChildEffects(campfire) == c_campfireEffects &&
			Near(campfire.transform.position, { 0.0f, 0.0f, 0.0f }), "the campfire prefab is a root at the origin with the flame, the smoke and the embers");
	}

	// The level of the demo places the campfire prefab twice.
	void TestCampfirePlacements()
	{
		World world;
		world.AddModule(Particles::CreateParticleModule(SourceAssets()));
		const Level& level = Scene::LevelFile::LoadFile(world, Scene::AssetFilePath(SourceAssets(), "Levels/Campfire.json"), SourceAssets());
		world.Update(c_frameSeconds);
		std::vector<const Scene::GameObject*> roots;
		uint32_t systems = 0;
		bool started = true;
		for (const std::unique_ptr<Scene::GameObject>& gameObject : level.GetGameObjects())
		{
			if (gameObject->transform.GetParent() == nullptr)
			{
				roots.push_back(gameObject.get());
			}
			if (const ParticleSystem* const system = gameObject->GetComponent<ParticleSystem>())
			{
				systems++;
				started = started && system->GetEffect() != nullptr && system->IsPlaying() && system->GetSpawn().count > 0;
			}
		}
		Check(roots.size() == 2 && roots[0]->name == "Campfire" && Near(roots[0]->transform.position, { -0.5f, -0.51f, 0.7f }) &&
			roots[1]->name == "Back campfire" && Near(roots[1]->transform.position, { -1.4f, -0.51f, -1.0f }),
			"the two campfires of the level, by their names and positions");
		Check(roots.size() == 2 && ChildEffects(*roots[0]) == c_campfireEffects && ChildEffects(*roots[1]) == c_campfireEffects,
			"each campfire has the flame, the smoke and the embers of the prefab");
		Check(systems == 6 && started, "the six particle systems of the two campfires load and spawn");
	}

	// The burst that the falling boxes of the demo throw when they land.
	void TestDebrisEffect()
	{
		World world;
		world.AddModule(Particles::CreateParticleModule(SourceAssets()));
		const std::shared_ptr<const ParticleEffect> debris = world.GetModule<Particles::ParticleModule>().LoadEffect("Particles/Debris.json");
		Check(!debris->loop && debris->rate == 0.0f && !debris->bursts.empty() && debris->gravity > 0.0f, "a burst under gravity that does not loop");
		Check(debris->collision && debris->restitution > 0.0f && debris->castShadows, "debris bounces and casts shadows");
	}
}

int main()
{
	try
	{
		TestLoad();
		TestLifetimeTables();
		TestRejected();
		TestRate();
		TestBursts();
		TestNoLoopRate();
		TestLoop();
		TestRing();
		TestEmitterMove();
		TestCollectColliders();
		TestCollidersAtObjects();
		TestMeshColliders();
		TestSelectNearest();
		TestSelectNearestMatchesSort();

		const TemporaryFolder folder;
		WriteFile(folder.path / "Particles" / "Test.json", c_testEffect);
		WriteFile(folder.path / "Particles" / "Damaged.json", EffectText({ { "rate", "-1" } }));
		TestSystem(folder.path);
		TestEnabled(folder.path);
		TestPlayBeforeStart(folder.path);
		TestRejectedFiles(folder.path);
		TestLevelRoundTrip();
		TestCampfirePrefab();
		TestCampfirePlacements();
		TestCampfireLevel();
		TestDebrisEffect();
	}
	catch (const std::exception& exception)
	{
		std::printf("FAILED: %s\n", exception.what());
		return 1;
	}
	std::printf("%d checks, %d failed\n", g_checks, g_failures);
	return g_failures == 0 ? 0 : 1;
}
