#pragma once

#include "Scene\GameObject.h"
#include "Scene\Level.h"
#include "UI\Button.h"
#include "UI\ButtonListener.h"
#include "UI\Text.h"

namespace CustomEngine
{
	// Parts of a HUD. A game object with a ScreenRect whose pivot is the corner of the window that it keeps its place to.
	Scene::GameObject& AddPlaced(Scene::Level& level, const char* name, const Math::Vector2& corner, const Math::Vector2& offset,
		const Math::Vector2& box);
	// In the font of the demo.
	UI::Text& AddText(Scene::GameObject& gameObject, const char* text, float size, const Math::Vector4& color, const Math::Vector2& alignment);
	UI::Button& AddButton(Scene::GameObject& gameObject, const Math::Vector4& normal, const Math::Vector4& hover, const Math::Vector4& pressed);

	// A HUD placed by the corners of the window: the frame rate and the frame time at the top left, below the panel of the sprite
	// demo, a guide to the controls at the bottom left, and two buttons at the top right, one that mutes and unmutes the music
	// (MusicMuteButton) and one that drops the falling boxes again (BoxDropButton). Font: Assets\Fonts. Returns the guide.
	Scene::GameObject& CreateUIDemo(Scene::Level& level);

	// Shows the frames per second, the mean frame time and the mean physics time per frame over each half second in the UI::Text of
	// its game object, of the game objects that draw how many the camera pass of the last frame drew, of the meshlets of the meshes
	// how many a recent camera pass drew, whether meshlet culling is on, which L turns on and off (GraphicsModule::SetMeshletCulling),
	// and whether IK is on, which K turns on and off (Animation::AnimationModule::SetInverseKinematics).
	CLASS()
	class FrameStats : public Scene::Component
	{
		GENERATED_BODY()
	public:
		void Update(float deltaSeconds) override;

	private:
		STATE() float m_seconds = 0.0f;	// Since the text last changed.
		STATE() uint32_t m_frames = 0;
		STATE() float m_physicsMilliseconds = 0.0f;
	};

	// Mutes the music group on a click of the button of its game object and unmutes it on the next, and labels the button with
	// what a click does. Updates after every other group, so that the label follows the key of MusicMuteToggle in the same frame.
	CLASS()
	class MusicMuteButton : public Scene::Component, public UI::ButtonListener
	{
		GENERATED_BODY()
	public:
		MusicMuteButton() : Component(Scene::TickGroup::PostUpdateWork) {}

		void Update(float deltaSeconds) override;
		void OnButtonClicked(UI::Button& button) override;
	};

	// Drops the falling boxes of the physics demo again (DropFallingBoxes, PhysicsDemo.h) on a click of the button of its game
	// object.
	CLASS()
	class BoxDropButton : public Scene::Component, public UI::ButtonListener
	{
		GENERATED_BODY()
	public:
		void OnButtonClicked(UI::Button& button) override;
	};
}
