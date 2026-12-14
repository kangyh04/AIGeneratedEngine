#pragma once

#include "Scene\GameObject.h"
#include "Scene\Level.h"
#include "UI\ButtonListener.h"
#include "UI\Text.h"

#include <optional>
#include <string>
#include <vector>

namespace CustomEngine
{
	class SaveMenu;

	// Saving and loading the whole demo (Scene::SaveModule): F5 saves into a new slot, F9 loads the slot that was saved last, and F6
	// shows and hides a list of the slots below the frame stats, with a picture of each (SaveMenu). `guide` is the game object of
	// the guide to the controls (UIDemo.h), which hides while the list is there. Returns the menu.
	SaveMenu& CreateSaveDemo(Scene::Level& level, Scene::GameObject& camera, Scene::GameObject& guide);

	// The keys and the list. The list has the slots that were saved last, as many as fit, each with its thumbnail, the time of the
	// save, its summary and buttons that load and delete it; a slot that cannot be read has only the button that deletes it. How a
	// request ended shows in `status` for a few seconds and goes to the log. The list is closed before the demo saves or loads, so
	// no slot holds it, whose thumbnails are textures that end with it.
	CLASS()
	class SaveMenu : public Scene::Component
	{
		GENERATED_BODY()
	public:
		void Update(float deltaSeconds) override;
		void OnDestroy() override;

		// From a button of the list: loads or deletes the slot in the Update of this frame.
		void Choose(const std::string& slot, bool deletes);

		// Shows the text in `status` for a few seconds and logs it.
		void ShowStatus(const std::string& text);

		PROPERTY() Scene::GameObject* camera = nullptr;
		PROPERTY() Scene::GameObject* guide = nullptr;
		PROPERTY() UI::Text* status = nullptr;	// On a game object of its own, which is active while it shows something.

	private:
		struct Choice
		{
			std::string slot;
			bool deletes;
		};

		void Save();
		void Load(const std::string& slot);
		void LoadLatest();
		void Delete(const std::string& slot);
		void OpenList();
		void CloseList();
		void RemoveTextures();
		void AddThumbnail(const std::string& slot, const std::vector<std::byte>& png, float y);

		STATE() bool m_waiting = false;	// For the result of a request, so also in the world that a load brings.
		STATE() float m_statusSeconds = 0.0f;	// Until the status hides.

		std::optional<Choice> m_choice;
		// Empty while the list is closed.
		std::vector<Scene::GameObject*> m_list;
		std::vector<std::string> m_textures;
	};

	// Tells the menu of the click of the button of its game object.
	CLASS()
	class SlotButton : public Scene::Component, public UI::ButtonListener
	{
		GENERATED_BODY()
	public:
		void OnButtonClicked(UI::Button& button) override;

		PROPERTY() SaveMenu* menu = nullptr;
		PROPERTY() std::string slot;
		PROPERTY() bool deletes = false;	// Else it loads.
	};
}
