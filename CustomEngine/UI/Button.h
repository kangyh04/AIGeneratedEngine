#pragma once

#include "ScreenRect.h"

#include <string>

namespace UI
{
	class UIModule;

	// How a button looks in a frame, which the UI module sets (UIModule.h).
	enum class ButtonState
	{
		Normal,
		Hover,		// The pointer is over it and the left button is up.
		Pressed,	// It holds the press of the left button and the pointer is over it.
	};

	// A button in the ScreenRect of its game object. The UI module clicks it with the pointer (UIModule.h) and tells the
	// ButtonListener components of its game object (ButtonListener.h). While the game object is active, the graphics module draws it
	// over the screen sprites in the color of its state: a rectangle of that color while `sheet` is empty, else the frame of the
	// sheet stretched over the rectangle and multiplied by that color, without 9-slicing. Start throws std::logic_error for a world
	// without a UI module. The UI module and the graphics module throw std::runtime_error for what CheckButton rejects, and the
	// graphics module for a sheet that cannot be loaded and a frame that the sheet lacks.
	CLASS()
	class Button : public Scene::Component
	{
		GENERATED_BODY()
	public:
		void Start() override;
		void OnDestroy() override;
		// The state is not saved: the UI module sets it from the pointer in the next frame, and a press held across a save is lost.
		void LoadState(const Json::Object& state, const Scene::StateReader& reader) override;

		// Linear, alpha not premultiplied, each from 0 to 1.
		PROPERTY() Math::Vector4 normalColor = { 0.2f, 0.2f, 0.2f, 1.0f };
		PROPERTY() Math::Vector4 hoverColor = { 0.4f, 0.4f, 0.4f, 1.0f };
		PROPERTY() Math::Vector4 pressedColor = { 0.1f, 0.1f, 0.1f, 1.0f };
		PROPERTY() std::string sheet;	// Asset path of a sprite sheet (Sprites\SpriteSheet.h), or empty.
		PROPERTY() std::string frame;	// Name of the frame in the sheet; empty without a sheet.

		ButtonState GetState() const { return m_state; }
		// The color of the state.
		const Math::Vector4& GetColor() const;

	private:
		friend class UIModule;

		UIModule* m_ui = nullptr;	// Set by Start.
		ButtonState m_state = ButtonState::Normal;
	};

	// What the UI module and the graphics module need of a button: the rectangle and the order of its ScreenRect.
	struct CheckedButton
	{
		Rect rect;
		int32_t order;
	};

	// Checks the button and its ScreenRect for a window of this client size. Throws std::runtime_error, naming the game object, for
	// a game object without a ScreenRect, what ScreenRect::GetRect rejects, a color outside 0 to 1, a sheet path that
	// Scene::AssetFilePath rejects and a frame without a sheet.
	CheckedButton CheckButton(const Button& button, uint32_t windowWidth, uint32_t windowHeight);
}
