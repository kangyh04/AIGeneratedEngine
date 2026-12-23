#include "EnvironmentComponent.h"

#include "GameObject.h"
#include "Level.h"
#include "World.h"

#include <cmath>
#include <format>
#include <stdexcept>

namespace Scene
{
	const EnvironmentComponent* FindEnvironment(const World& world)
	{
		for (const std::unique_ptr<Level>& level : world.GetLevels())
		{
			for (const std::unique_ptr<GameObject>& gameObject : level->GetGameObjects())
			{
				if (!gameObject->IsActiveInHierarchy())
				{
					continue;
				}
				if (const EnvironmentComponent* const environment = gameObject->GetComponent<EnvironmentComponent>();
					environment != nullptr && environment->enabled)
				{
					if (!(environment->intensity >= 0.0f) || !std::isfinite(environment->intensity))
					{
						throw std::runtime_error(std::format("The EnvironmentComponent of the game object \"{}\": the intensity {} is not a finite "
							"number from 0.", gameObject->name, environment->intensity));
					}
					return environment;
				}
			}
		}
		return nullptr;
	}
}
