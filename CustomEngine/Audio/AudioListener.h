#pragma once

#include "..\Scene\GameObject.h"

namespace Audio
{
	class AudioModule;

	// Where the spatial sources (AudioSource::spatial) of the world are heard from: the position of its game object, which faces its
	// -z with +y up, like a camera (Scene\Camera.h). Only listeners whose game objects are active count (IsActiveInHierarchy): the
	// audio module throws std::runtime_error in EndUpdate if two or more do, and if a spatial source plays while none does.
	CLASS()
	class AudioListener : public Scene::Component
	{
		GENERATED_BODY()
	public:
		void Start() override;
		void OnDestroy() override;
		void LoadState(const Json::Object& state, const Scene::StateReader& reader) override;

	private:
		AudioModule* m_audio = nullptr;	// Set once Start has added the listener.
	};
}
