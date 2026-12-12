#include "Button.h"

#include "UIModule.h"

#include "..\Scene\AssetPath.h"
#include "..\Scene\World.h"
#include "..\Scene\WorldSnapshot.h"

#include <format>
#include <stdexcept>
#include <string_view>

namespace UI
{
	namespace
	{
		[[noreturn]] void Fail(const Scene::GameObject& gameObject, std::string_view message)
		{
			throw std::runtime_error(std::format("The Button of the game object \"{}\": {}.", gameObject.name, message));
		}

		// False for NaN.
		bool IsUnit(const Math::Vector4& color)
		{
			const auto unit = [](float value) { return value >= 0.0f && value <= 1.0f; };
			return unit(color.x) && unit(color.y) && unit(color.z) && unit(color.w);
		}

		void CheckColor(const Scene::GameObject& gameObject, const char* name, const Math::Vector4& color)
		{
			if (!IsUnit(color))
			{
				Fail(gameObject, std::format("the {} ({}, {}, {}, {}) is not from 0 to 1", name, color.x, color.y, color.z, color.w));
			}
		}
	}

	void Button::Start()
	{
		m_ui = &GetGameObject().GetLevel().GetWorld().GetModule<UIModule>();
	}

	void Button::LoadState(const Json::Object&, const Scene::StateReader& reader)
	{
		m_ui = HasStarted() ? &reader.GetWorld().GetModule<UIModule>() : nullptr;
	}

	void Button::OnDestroy()
	{
		if (m_ui != nullptr)
		{
			m_ui->RemoveButton(*this);
			m_ui = nullptr;
		}
	}

	const Math::Vector4& Button::GetColor() const
	{
		switch (m_state)
		{
		case ButtonState::Hover:
			return hoverColor;
		case ButtonState::Pressed:
			return pressedColor;
		default:
			return normalColor;
		}
	}

	CheckedButton CheckButton(const Button& button, uint32_t windowWidth, uint32_t windowHeight)
	{
		Scene::GameObject& gameObject = button.GetGameObject();
		const ScreenRect* const screenRect = gameObject.GetComponent<ScreenRect>();
		if (screenRect == nullptr)
		{
			Fail(gameObject, "the game object has no ScreenRect");
		}
		CheckColor(gameObject, "normalColor", button.normalColor);
		CheckColor(gameObject, "hoverColor", button.hoverColor);
		CheckColor(gameObject, "pressedColor", button.pressedColor);
		if (button.sheet.empty())
		{
			if (!button.frame.empty())
			{
				Fail(gameObject, std::format("the frame \"{}\" has no sheet", button.frame));
			}
		}
		else if (const std::optional<std::string> error = Scene::FindAssetPathError(button.sheet))
		{
			Fail(gameObject, std::format("the sheet path \"{}\" {}", button.sheet, *error));
		}
		return { screenRect->GetRect(windowWidth, windowHeight), screenRect->order };
	}
}
