#include "Text.h"

#include "TextLayout.h"

#include "..\Scene\AssetPath.h"
#include "..\Scene\GameObject.h"

#include <cmath>
#include <format>
#include <stdexcept>
#include <string_view>
#include <utility>

namespace UI
{
	namespace
	{
		[[noreturn]] void Fail(const Scene::GameObject& gameObject, std::string_view message)
		{
			throw std::runtime_error(std::format("The Text of the game object \"{}\": {}.", gameObject.name, message));
		}

		// False for NaN.
		bool IsUnit(float value)
		{
			return value >= 0.0f && value <= 1.0f;
		}
	}

	CheckedText CheckText(const Text& text, uint32_t windowWidth, uint32_t windowHeight)
	{
		const Scene::GameObject& gameObject = text.GetGameObject();
		const ScreenRect* const screenRect = text.GetGameObject().GetComponent<ScreenRect>();
		if (screenRect == nullptr)
		{
			Fail(gameObject, "the game object has no ScreenRect");
		}
		if (const std::optional<std::string> error = Scene::FindAssetPathError(text.font))
		{
			Fail(gameObject, std::format("the font path \"{}\" {}", text.font, *error));
		}
		if (!(text.size > 0.0f) || !std::isfinite(text.size))
		{
			Fail(gameObject, std::format("the size {} is not a finite number above 0", text.size));
		}
		const Math::Vector4& color = text.color;
		if (!IsUnit(color.x) || !IsUnit(color.y) || !IsUnit(color.z) || !IsUnit(color.w))
		{
			Fail(gameObject, std::format("the color ({}, {}, {}, {}) is not from 0 to 1", color.x, color.y, color.z, color.w));
		}
		if (!IsUnit(text.alignment.x) || !IsUnit(text.alignment.y))
		{
			Fail(gameObject, std::format("the alignment ({}, {}) is not from 0 to 1", text.alignment.x, text.alignment.y));
		}
		std::optional<std::u32string> codepoints = DecodeUtf8(text.text);
		if (!codepoints)
		{
			Fail(gameObject, "the text is not UTF-8");
		}
		return { screenRect->GetRect(windowWidth, windowHeight), screenRect->order, std::move(*codepoints) };
	}
}
