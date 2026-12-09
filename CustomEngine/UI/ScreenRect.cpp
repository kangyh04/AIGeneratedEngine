#include "ScreenRect.h"

#include "..\Scene\GameObject.h"

#include <cmath>
#include <format>
#include <stdexcept>
#include <string_view>

namespace UI
{
	namespace
	{
		[[noreturn]] void Fail(const Scene::GameObject& gameObject, std::string_view message)
		{
			throw std::runtime_error(std::format("The ScreenRect of the game object \"{}\": {}.", gameObject.name, message));
		}

		// False for NaN.
		bool IsUnit(const Math::Vector2& value)
		{
			return value.x >= 0.0f && value.x <= 1.0f && value.y >= 0.0f && value.y <= 1.0f;
		}
	}

	Rect ScreenRect::GetRect(uint32_t windowWidth, uint32_t windowHeight) const
	{
		if (!IsUnit(anchor) || !IsUnit(pivot))
		{
			Fail(GetGameObject(), std::format("the anchor ({}, {}) or the pivot ({}, {}) is not from 0 to 1", anchor.x, anchor.y, pivot.x, pivot.y));
		}
		if (!std::isfinite(position.x) || !std::isfinite(position.y))
		{
			Fail(GetGameObject(), std::format("the position ({}, {}) is not finite", position.x, position.y));
		}
		if (!(size.x >= 0.0f) || !(size.y >= 0.0f) || !std::isfinite(size.x) || !std::isfinite(size.y))
		{
			Fail(GetGameObject(), std::format("the size ({}, {}) is not a finite size from 0", size.x, size.y));
		}
		return {
			anchor.x * static_cast<float>(windowWidth) + position.x - pivot.x * size.x,
			anchor.y * static_cast<float>(windowHeight) + position.y - pivot.y * size.y,
			size.x,
			size.y };
	}
}
