#include "pch.h"
#include "AudioDemo.h"

#include "..\Audio\AudioModule.h"
#include "..\Audio\AudioSource.h"
#include "..\Input\InputModule.h"
#include "..\Scene\MeshRenderer.h"
#include "..\Scene\World.h"

#include <cmath>

namespace CustomEngine
{
	namespace
	{
		constexpr char c_musicClip[] = "Sounds/A Brand New Wisdom.ogg";
		// The decoded clip peaks at 1.06 (mixed without a device at 44.1 and 48 kHz), which this keeps below full scale with room
		// for the effects, which peak at about 0.18 together.
		constexpr float c_musicVolume = 0.75f;

		constexpr char c_engineClip[] = "Sounds/engine.ogg";
		constexpr float c_engineVolume = 0.4f;
		// Level with the start of the camera (App.cpp) and 2 m behind it, so that it passes out of view and the distance halves the
		// gain there; at 25 m/s the pitch rises by about 8% as it nears and falls by about 7% as it leaves.
		constexpr Math::Vector3 c_flybyStart = { -25.0f, 0.7f, 3.5f };
		constexpr float c_flybyHalfPath = 25.0f;
		constexpr float c_flybySpeed = 25.0f;
		constexpr Math::Vector3 c_flybySize = { 0.2f, 0.2f, 0.2f };

		constexpr char c_hitClip[] = "Sounds/impact.ogg";
		constexpr float c_hitVolume = 0.5f;

		constexpr char c_footstepClip[] = "Sounds/land.ogg";
		constexpr char c_footstepEvent[] = "footstep";
		constexpr float c_footstepVolume = 4.0f;	// The clip peaks at 0.1.
		constexpr float c_footstepMinWeight = 0.5f;

		Audio::AudioSource& AddSpatialSound(Scene::GameObject& gameObject, const char* clip, float volume)
		{
			Audio::AudioSource* const source = gameObject.AddComponent<Audio::AudioSource>();
			source->clip = clip;
			source->volume = volume;
			source->spatial = true;
			return *source;
		}
	}

	void CreateAudioDemo(Scene::Level& level)
	{
		Scene::GameObject* const music = level.CreateGameObject("Music");
		Audio::AudioSource* const source = music->AddComponent<Audio::AudioSource>();
		source->clip = c_musicClip;
		source->music = true;
		source->stream = true;
		source->loop = true;
		source->playOnStart = true;
		source->volume = c_musicVolume;
		music->AddComponent<MusicMuteToggle>();

		Scene::GameObject* const flyby = level.CreateGameObject("Engine flyby");
		flyby->transform.position = c_flybyStart;
		flyby->transform.scale = c_flybySize;
		flyby->AddComponent<Scene::MeshRenderer>();
		Audio::AudioSource& engine = AddSpatialSound(*flyby, c_engineClip, c_engineVolume);
		engine.loop = true;
		engine.playOnStart = true;
		Flyby* const motion = flyby->AddComponent<Flyby>();
		motion->halfPath = c_flybyHalfPath;
		motion->speed = c_flybySpeed;
	}

	void AddHitSound(Scene::GameObject& gameObject)
	{
		AddSpatialSound(gameObject, c_hitClip, c_hitVolume);
		gameObject.AddComponent<HitSound>();
	}

	void AddFootstepSound(Scene::GameObject& gameObject)
	{
		AddSpatialSound(gameObject, c_footstepClip, c_footstepVolume);
		gameObject.AddComponent<FootstepSound>();
	}

	void MusicMuteToggle::Update(float)
	{
		Scene::World& world = GetGameObject().GetLevel().GetWorld();
		if (world.GetModule<Input::InputModule>().WasKeyPressed(c_musicMuteKey))
		{
			Audio::AudioModule& audio = world.GetModule<Audio::AudioModule>();
			audio.SetGroupMuted(Audio::AudioGroup::Music, !audio.IsGroupMuted(Audio::AudioGroup::Music));
		}
	}

	void HitSound::OnCollisionEnter(Physics::Collider&)
	{
		GetGameObject().GetComponent<Audio::AudioSource>()->Play();
	}

	void FootstepSound::OnAnimationEvent(const Animation::AnimationEvent& event)
	{
		if (event.key.name == c_footstepEvent && event.weight > c_footstepMinWeight)
		{
			GetGameObject().GetComponent<Audio::AudioSource>()->Play();
		}
	}

	void Flyby::Start()
	{
		m_start = GetGameObject().transform.position;
	}

	void Flyby::Update(float deltaSeconds)
	{
		const float roundTrip = 4.0f * halfPath;
		m_distance = std::fmod(m_distance + speed * deltaSeconds, roundTrip);
		const float offset = m_distance < roundTrip / 2.0f ? m_distance : roundTrip - m_distance;
		GetGameObject().transform.position = { m_start.x + offset, m_start.y, m_start.z };
	}
}
