#include "LightComponents.h"

#include "GameObject.h"
#include "Level.h"
#include "World.h"

#include "..\Math\Matrix4x4.h"

#include <algorithm>
#include <cmath>
#include <format>
#include <stdexcept>
#include <string_view>

namespace Scene
{
	namespace
	{
		constexpr Math::Vector3 c_forward = { 0.0f, 0.0f, -1.0f };	// KHR_lights_punctual lights shine along local -z.
		constexpr float c_maxConeAngle = std::numbers::pi_v<float> / 2.0f;

		[[noreturn]] void Fail(const GameObject& gameObject, std::string_view light, std::string_view message)
		{
			throw std::runtime_error(std::format("The {} of the game object \"{}\": {}.", light, gameObject.name, message));
		}

		// False for NaN.
		bool IsUnit(float value)
		{
			return value >= 0.0f && value <= 1.0f;
		}

		void CheckColor(const GameObject& gameObject, std::string_view light, const Math::Vector3& color, float intensity)
		{
			if (!IsUnit(color.x) || !IsUnit(color.y) || !IsUnit(color.z))
			{
				Fail(gameObject, light, std::format("the color ({}, {}, {}) is not from 0 to 1", color.x, color.y, color.z));
			}
			if (!(intensity >= 0.0f) || !std::isfinite(intensity))
			{
				Fail(gameObject, light, std::format("the intensity {} is not a finite number from 0", intensity));
			}
		}

		void CheckRange(const GameObject& gameObject, std::string_view light, float range)
		{
			if (!(range > 0.0f) || !std::isfinite(range))
			{
				Fail(gameObject, light, std::format("the range {} is not a finite number above 0", range));
			}
		}

		Math::Vector3 Direction(const GameObject& gameObject, std::string_view light, const Math::Matrix4x4& world)
		{
			const Math::Vector3 direction = Math::TransformDirection(c_forward, world);
			const float length = Math::Length(direction);
			if (!(length > 0.0f) || !std::isfinite(length))
			{
				Fail(gameObject, light, "the world matrix takes its -z axis to no direction");
			}
			return direction * (1.0f / length);
		}

		Math::Vector3 Position(const Math::Matrix4x4& world)
		{
			return { world.m[3][0], world.m[3][1], world.m[3][2] };
		}

		[[noreturn]] void FailShadowLimit(const GameObject& gameObject, std::string_view light, uint32_t limit)
		{
			Fail(gameObject, light, std::format("the world has more than the limit of {} such lights that cast shadows", limit));
		}

		// Makes the directional or point light with the index the one of its kind that casts shadows, or an error if the kind has one
		// already, as the limit of both kinds is 1.
		void SetShadowLight(uint32_t& shadowLight, uint32_t index, uint32_t limit, const GameObject& gameObject, std::string_view light)
		{
			static_assert(c_maxShadowDirectionalLights == 1 && c_maxShadowPointLights == 1,
				"Lights holds one directional and one point light that casts shadows");
			if (shadowLight != c_noShadowLight)
			{
				FailShadowLimit(gameObject, light, limit);
			}
			shadowLight = index;
		}

		void CheckShadowRange(const GameObject& gameObject, std::string_view light, float range)
		{
			if (!(range > c_shadowNearZ))
			{
				Fail(gameObject, light, std::format("the range {} of a light that casts shadows does not reach beyond the near plane of its "
					"shadow map, {} meters from it", range, c_shadowNearZ));
			}
		}

		// The next element of an array of lights of a kind, or an error past its limit.
		template <typename T>
		T& Next(std::vector<T>& lights, uint32_t& count, uint32_t limit, const GameObject& gameObject, std::string_view light)
		{
			if (count == limit)
			{
				Fail(gameObject, light, std::format("the world has more than the limit of {} such lights", limit));
			}
			return lights[count++];
		}
	}

	void CollectLights(const World& world, const LightLimits& limits, Lights& lights)
	{
		lights.directional.resize(std::max(limits.directional, 1u));
		lights.point.resize(std::max(limits.point, 1u));
		lights.spot.resize(std::max(limits.spot, 1u));
		lights.directionalCount = 0;
		lights.pointCount = 0;
		lights.spotCount = 0;
		lights.shadowLight = c_noShadowLight;
		lights.spotShadowLight = c_noShadowLight;
		lights.pointShadowLight = c_noShadowLight;
		uint32_t spotShadowCount = 0;
		for (const std::unique_ptr<Level>& level : world.GetLevels())
		{
			for (const std::unique_ptr<GameObject>& gameObject : level->GetGameObjects())
			{
				if (!gameObject->IsActiveInHierarchy())
				{
					continue;
				}
				if (const DirectionalLightComponent* const light = gameObject->GetComponent<DirectionalLightComponent>(); light != nullptr && light->enabled)
				{
					constexpr std::string_view c_name = "DirectionalLightComponent";
					CheckColor(*gameObject, c_name, light->color, light->intensity);
					const Math::Vector3 direction = Direction(*gameObject, c_name, gameObject->transform.GetWorldMatrix());
					if (light->castShadows)
					{
						SetShadowLight(lights.shadowLight, lights.directionalCount, c_maxShadowDirectionalLights, *gameObject, c_name);
					}
					Next(lights.directional, lights.directionalCount, limits.directional, *gameObject, c_name) =
						{ light->color, light->intensity, direction, 0.0f };
				}
				if (const PointLightComponent* const light = gameObject->GetComponent<PointLightComponent>(); light != nullptr && light->enabled)
				{
					constexpr std::string_view c_name = "PointLightComponent";
					CheckColor(*gameObject, c_name, light->color, light->intensity);
					CheckRange(*gameObject, c_name, light->range);
					if (light->castShadows)
					{
						CheckShadowRange(*gameObject, c_name, light->range);
						SetShadowLight(lights.pointShadowLight, lights.pointCount, c_maxShadowPointLights, *gameObject, c_name);
					}
					const Math::Vector3 position = Position(gameObject->transform.GetWorldMatrix());
					Next(lights.point, lights.pointCount, limits.point, *gameObject, c_name) =
						{ light->color, light->intensity, position, light->range };
				}
				if (const SpotLightComponent* const light = gameObject->GetComponent<SpotLightComponent>(); light != nullptr && light->enabled)
				{
					constexpr std::string_view c_name = "SpotLightComponent";
					CheckColor(*gameObject, c_name, light->color, light->intensity);
					CheckRange(*gameObject, c_name, light->range);
					if (!(light->innerConeAngle >= 0.0f && light->innerConeAngle < light->outerConeAngle && light->outerConeAngle <= c_maxConeAngle))
					{
						Fail(*gameObject, c_name, std::format("the cone angles {} and {} are not 0 <= inner < outer <= pi / 2", light->innerConeAngle,
							light->outerConeAngle));
					}
					uint32_t shadowMap = c_noShadowLight;
					if (light->castShadows)
					{
						CheckShadowRange(*gameObject, c_name, light->range);
						if (!(light->outerConeAngle < c_maxConeAngle))
						{
							Fail(*gameObject, c_name, std::format("the outer cone angle {} of a light that casts shadows is not below pi / 2",
								light->outerConeAngle));
						}
						if (spotShadowCount == limits.shadowSpot)
						{
							FailShadowLimit(*gameObject, c_name, limits.shadowSpot);
						}
						if (spotShadowCount == 0)
						{
							lights.spotShadowLight = lights.spotCount;
						}
						shadowMap = spotShadowCount++;
					}
					const Math::Matrix4x4 matrix = gameObject->transform.GetWorldMatrix();
					const Math::Vector3 direction = Direction(*gameObject, c_name, matrix);
					Next(lights.spot, lights.spotCount, limits.spot, *gameObject, c_name) = { light->color, light->intensity, Position(matrix),
						light->range, direction, light->innerConeAngle, light->outerConeAngle, shadowMap, {} };
				}
			}
		}
	}
}
