// Particle effects. An effect asset is JSON text (format in ParticleEffect.cpp) that says how an emitter spawns particles and how
// they look over their life; it does not change once loaded, so that the particle systems that play it share it.
#pragma once

#include "..\..\Math\Vector.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace Particles
{
	// ParticleEffect::Load rejects effects past these, so that untrusted text takes bounded memory and time. The pool of an instance
	// is one GPU buffer of 32-byte particles, at most 128 MiB (RHI::c_maxWritableBufferSize), which holds 2^22 of them; drawing 64
	// in each mesh shader group, at most 65535 groups (RHI::c_maxMeshGroupCount), takes 64 fewer.
	constexpr uint32_t c_maxParticles = 65535 * 64;
	constexpr uint32_t c_gpuParticleBytes = 32;	// Of each particle in the pool, which saves hold as it is.
	constexpr size_t c_maxBursts = 64;
	// Particles per second. A frame of a second then spawns 2^20 particles at most, which a float counts exactly.
	constexpr float c_maxRate = 1048576.0f;
	// Seconds of a cycle and of the life of a particle. A float counts an hour in steps of a quarter of a millisecond, finer than
	// any frame.
	constexpr float c_maxSeconds = 3600.0f;
	constexpr float c_maxConeAngleDegrees = 90.0f;
	constexpr uint32_t c_maxSheetCells = 64;	// Columns and rows of a sheet each.
	constexpr float c_maxFramesPerSecond = 1000.0f;

	// The color and the size over the life of a particle are sampled at this many evenly spaced fractions of its life, from 0 to 1,
	// between which shaders interpolate linearly.
	constexpr uint32_t c_lifetimeSamples = 64;

	// Gravity scales this acceleration in meters per second squared along +y of the world.
	constexpr float c_standardGravity = -9.80665f;

	// Where a particle starts and in which direction it moves, in the space of the game object of the emitter.
	enum class EmitterShape
	{
		Point,	// At the origin, in a random direction.
		Sphere,	// Inside the radius, away from the center.
		Cone,	// On the disc of the radius in the xz plane, up to the angle away from +y.
		Box,	// Inside the box of the size around the origin, along +y.
	};

	enum class Blend
	{
		Translucent,	// Over what is behind, sorted from far to near.
		Additive,		// Adds its light, unsorted.
	};

	// Which frame of the sheet a particle shows.
	enum class SheetAnimation
	{
		Off,				// The first.
		OverLifetime,		// Each frame once, from the first, over the life of the particle.
		FramesPerSecond,	// In a loop, from the first at the birth of the particle.
	};

	struct Burst
	{
		float time;		// Seconds into the cycle.
		uint32_t count;
	};

	struct Range
	{
		float min;
		float max;
	};

	// One sample of the color and size over the life of a particle.
	struct LifetimeSample
	{
		Math::Vector4 color;	// Linear, alpha not premultiplied.
		float size;				// Width and height of the quad in meters.
	};

	struct ParticleEffect
	{
		uint32_t maxParticles;	// From 1 to c_maxParticles. Spawning more overwrites the oldest.

		EmitterShape shape;
		float radius;			// Sphere and cone.
		float coneAngle;		// Radians.
		Math::Vector3 boxSize;

		float rate;					// Particles per second while the emitter plays.
		std::vector<Burst> bursts;	// In the order of their times.
		float duration;				// Seconds of a cycle.
		bool loop;					// Starts a new cycle after each, instead of stopping after the first.

		Range lifetime;		// Seconds.
		Range speed;		// Meters per second.
		float gravity;		// Of c_standardGravity.

		std::array<LifetimeSample, c_lifetimeSamples> lifetimeSamples;

		Blend blend;
		// Asset path of a PNG file, or of the .texture file that the build makes from one, with mips, with the columns and rows of the
		// sheet as its grid (Textures\TextureConversion.props). Its color and alpha multiply those of the life.
		std::string texture;
		uint32_t sheetColumns;	// Frames of the texture, from the top left, row by row.
		uint32_t sheetRows;
		SheetAnimation animation;
		float framesPerSecond;	// Of SheetAnimation::FramesPerSecond.

		// Particles bounce off the colliders of the world (ParticleColliders.h) as spheres of half their size.
		bool collision;
		float restitution;	// Of collision, from 0 to 1: the share of its speed into a collider that a particle keeps away from it.
		float friction;		// Of collision, from 0 to 1: the speed along a collider that a particle loses, times the push of the collider.
		// Particles fade out where they come near the surfaces behind them, instead of cutting into them.
		bool depthFade;
		float depthFadeDistance;	// Meters of depthFade: gone at the surface, whole from this far before it.
		// Particles draw into the shadow maps, with the pixels whose alpha is below a half cut out, like those of opaque sprites by
		// default.
		bool castShadows;

		uint64_t fingerprint;	// Of the JSON data that it was loaded from (Common::Fingerprint).

		// Throws std::runtime_error, naming the source and where in the text, for text that is not JSON, is not an effect of this
		// format and version, lacks a member, has one that does not belong there or one of another kind or out of range.
		static std::shared_ptr<const ParticleEffect> Load(std::string_view text, std::string_view source);
	};
}
