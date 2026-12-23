#include "PostProcessComponent.h"

#include "GameObject.h"

#include <cmath>
#include <format>
#include <limits>
#include <stdexcept>

namespace Scene
{
	const PostProcessComponent* FindPostProcess(GameObject& camera)
	{
		const PostProcessComponent* const component = camera.GetComponent<PostProcessComponent>();
		if (component == nullptr || !component->enabled)
		{
			return nullptr;
		}
		const auto check = [&](const char* name, float value, float least)
		{
			if (!std::isfinite(value) || value < least)
			{
				throw std::runtime_error(std::format("The PostProcessComponent of the game object \"{}\": the {} {} is not a finite number{}.",
					camera.name, name, value, least == 0.0f ? " from 0" : ""));
			}
		};
		check("exposure", component->exposure, 0.0f);
		check("autoExposureMin", component->autoExposureMin, 0.0f);
		check("autoExposureMax", component->autoExposureMax, 0.0f);
		if (component->autoExposureMin == 0.0f || component->autoExposureMin > component->autoExposureMax)
		{
			throw std::runtime_error(std::format("The PostProcessComponent of the game object \"{}\": the autoExposureMin {} is not above 0 and "
				"at most the autoExposureMax {}.", camera.name, component->autoExposureMin, component->autoExposureMax));
		}
		check("autoExposureSpeed", component->autoExposureSpeed, 0.0f);
		check("bloomIntensity", component->bloomIntensity, 0.0f);
		check("bloomThreshold", component->bloomThreshold, 0.0f);
		check("ambientOcclusionIntensity", component->ambientOcclusionIntensity, 0.0f);
		check("ambientOcclusionRadius", component->ambientOcclusionRadius, 0.0f);
		check("depthOfFieldBlur", component->depthOfFieldBlur, 0.0f);
		check("focusDistance", component->focusDistance, 0.0f);
		check("contrast", component->contrast, 0.0f);
		check("saturation", component->saturation, 0.0f);
		check("temperature", component->temperature, std::numeric_limits<float>::lowest());
		check("red of the colorFilter", component->colorFilter.x, 0.0f);
		check("green of the colorFilter", component->colorFilter.y, 0.0f);
		check("blue of the colorFilter", component->colorFilter.z, 0.0f);
		check("vignette", component->vignette, 0.0f);
		return component;
	}
}
