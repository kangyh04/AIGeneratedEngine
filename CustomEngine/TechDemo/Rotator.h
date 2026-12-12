#pragma once

#include "Scene\GameObject.h"

#include <numbers>

namespace CustomEngine
{
	// Turns its game object around the y axis at a constant speed, replacing its rotation.
	CLASS()
	class Rotator : public Scene::Component
	{
		GENERATED_BODY()
	public:
		void Update(float deltaSeconds) override
		{
			m_angle += deltaSeconds * radiansPerSecond;
			GetGameObject().transform.rotation = Math::QuaternionFromAxisAngle({ 0.0f, 1.0f, 0.0f }, m_angle);
		}

		PROPERTY() float radiansPerSecond = std::numbers::pi_v<float> / 4.0f;

	private:
		STATE() float m_angle = 0.0f;
	};
}
