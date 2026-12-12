#pragma once

#include "Scene\GameObject.h"
#include "Scene\Level.h"
#include "UI\ButtonListener.h"

namespace CustomEngine
{
	// A HUD placed by the corners of the window: the frame rate and the frame time at the top left, below the panel of the sprite
	// demo, a guide to the controls at the bottom left, and two buttons at the top right, one that mutes and unmutes the music
	// (MusicMuteButton) and one that drops the falling boxes again (BoxDropButton). Font: Assets\Fonts.
	void CreateUIDemo(Scene::Level& level);

	// Shows the frames per second, the mean frame time and the mean physics time per frame over each half second in the UI::Text of
	// its game object, and of the game objects that draw how many the camera pass of the last frame drew.
	CLASS()
	class FrameStats : public Scene::Component
	{
		GENERATED_BODY()
	public:
		void Update(float deltaSeconds) override;

	private:
		float m_seconds = 0.0f;	// Since the text last changed.
		int m_frames = 0;
		float m_physicsMilliseconds = 0.0f;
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
