#include "pch.h"
#include "SaveDemo.h"

#include "CharacterDemo.h"
#include "UIDemo.h"

#include "..\Common\Log.h"
#include "..\Input\InputModule.h"
#include "..\Renderer\GraphicsModule.h"
#include "..\Scene\SaveModule.h"
#include "..\Scene\World.h"
#include "..\Sprites\Sprite.h"
#include "..\UI\Button.h"
#include "..\UI\ScreenRect.h"

#include <chrono>
#include <tuple>
#include <utility>

namespace CustomEngine
{
	namespace
	{
		constexpr int c_saveKey = VK_F5;
		constexpr int c_listKey = VK_F6;
		constexpr int c_loadKey = VK_F9;

		// What the slots say the game is.
		constexpr char c_gameVersion[] = "TechDemo 1";

		constexpr Math::Vector2 c_topLeft = { 0.0f, 0.0f };
		constexpr Math::Vector2 c_left = { 0.0f, 0.5f };
		constexpr Math::Vector2 c_center = { 0.5f, 0.5f };

		// In pixels of the window from its top left corner: the status below the frame stats, the title of the list below it, then
		// the rows, each with the thumbnail, a panel of what the slot is, and the two buttons.
		constexpr Math::Vector2 c_statusOffset = { 24.0f, 168.0f };
		constexpr Math::Vector2 c_statusBox = { 752.0f, 72.0f };
		constexpr Math::Vector2 c_titleOffset = { 24.0f, 248.0f };
		constexpr Math::Vector2 c_titleBox = { 752.0f, 28.0f };
		constexpr float c_firstRow = 284.0f;
		constexpr float c_rowHeight = 72.0f;
		constexpr float c_rowPitch = 80.0f;
		constexpr float c_thumbnailLeft = 24.0f;
		constexpr float c_thumbnailWidth = 128.0f;
		constexpr float c_panelLeft = 160.0f;
		constexpr float c_panelWidth = 392.0f;
		constexpr float c_loadLeft = 560.0f;
		constexpr float c_loadWidth = 128.0f;
		constexpr float c_deleteLeft = 696.0f;
		constexpr float c_deleteWidth = 80.0f;
		constexpr float c_textSize = 16.0f;
		constexpr size_t c_maxRows = 5;	// Ends 676 pixels from the top.

		// Of a thumbnail that the list decodes. The engine writes thumbnails 320 pixels wide, but a slot file can hold any.
		constexpr uint32_t c_maxThumbnailSize = 4096;

		constexpr float c_statusSeconds = 4.0f;

		// Linear colors.
		constexpr Math::Vector4 c_textColor = { 1.0f, 1.0f, 1.0f, 1.0f };
		constexpr Math::Vector4 c_panelColor = { 0.01f, 0.01f, 0.03f, 0.85f };
		constexpr Math::Vector4 c_buttonNormal = { 0.02f, 0.05f, 0.15f, 0.95f };
		constexpr Math::Vector4 c_buttonHover = { 0.05f, 0.15f, 0.4f, 1.0f };
		constexpr Math::Vector4 c_buttonPressed = { 0.0f, 0.0f, 0.01f, 1.0f };

		// A button that looks the same in every state and that nothing listens to is a plain rectangle behind its text.
		Scene::GameObject& AddPanel(Scene::Level& level, const char* name, const Math::Vector2& offset, const Math::Vector2& box, const char* text)
		{
			Scene::GameObject& panel = AddPlaced(level, name, c_topLeft, offset, box);
			AddButton(panel, c_panelColor, c_panelColor, c_panelColor);
			AddText(panel, text, c_textSize, c_textColor, c_left).wrap = true;
			return panel;
		}

		// A new name for each save: the UTC time to the millisecond, so that a second save in the same second is a slot of its own.
		std::string NewSlotName()
		{
			const auto now = std::chrono::floor<std::chrono::milliseconds>(std::chrono::system_clock::now());
			const auto seconds = std::chrono::floor<std::chrono::seconds>(now);
			return std::format("quick-{:%Y%m%d-%H%M%S}-{:03}", seconds, (now - seconds).count());
		}

		// Who the player moves and where it is.
		std::string Summary(Scene::GameObject& camera)
		{
			const OrbitCamera* const orbit = camera.GetComponent<OrbitCamera>();
			const Math::Vector3& position = orbit != nullptr ? orbit->target->transform.position : camera.transform.position;
			return std::format("{} ({:.1f}, {:.1f}, {:.1f})", orbit != nullptr ? "캐릭터 조작" : "자유 카메라", position.x, position.y, position.z);
		}

		bool IsEarlier(const Scene::SlotInfo& a, const Scene::SlotInfo& b)
		{
			return std::tie(a.savedAt, a.name) < std::tie(b.savedAt, b.name);
		}
	}

	SaveMenu& CreateSaveDemo(Scene::Level& level, Scene::GameObject& camera, Scene::GameObject& guide)
	{
		Scene::GameObject& status = AddPanel(level, "Save status", c_statusOffset, c_statusBox, "");
		status.active = false;

		SaveMenu* const menu = level.CreateGameObject("Save menu")->AddComponent<SaveMenu>();
		menu->camera = &camera;
		menu->guide = &guide;
		menu->status = status.GetComponent<UI::Text>();
		return *menu;
	}

	void SaveMenu::Update(float deltaSeconds)
	{
		const Scene::World& world = GetGameObject().GetLevel().GetWorld();
		if (m_statusSeconds > 0.0f)
		{
			m_statusSeconds -= deltaSeconds;
			status->GetGameObject().active = m_statusSeconds > 0.0f;
		}
		if (m_waiting)
		{
			m_waiting = false;
			const Scene::SaveResult& result = *world.GetModule<Scene::SaveModule>().GetLastResult();
			const char* const request = result.request == Scene::SaveRequest::Save ? "저장" : "불러오기";
			ShowStatus(result.succeeded ? std::format("{} 완료: {}", request, result.slot) : std::format("{} 실패: {}", request, result.error));
		}

		// One of them in a frame, as the save module takes one request.
		const Input::InputModule& input = world.GetModule<Input::InputModule>();
		if (const std::optional<Choice> choice = std::exchange(m_choice, std::nullopt))
		{
			choice->deletes ? Delete(choice->slot) : Load(choice->slot);
		}
		else if (input.WasKeyPressed(c_saveKey))
		{
			Save();
		}
		else if (input.WasKeyPressed(c_loadKey))
		{
			LoadLatest();
		}
		else if (input.WasKeyPressed(c_listKey))
		{
			m_list.empty() ? OpenList() : CloseList();
		}
	}

	void SaveMenu::OnDestroy()
	{
		RemoveTextures();
	}

	void SaveMenu::RemoveTextures()
	{
		GraphicsModule& graphics = GetGameObject().GetLevel().GetWorld().GetModule<GraphicsModule>();
		for (const std::string& texture : m_textures)
		{
			graphics.RemoveTexture(texture);
		}
		m_textures.clear();
	}

	void SaveMenu::Choose(const std::string& slot, bool deletes)
	{
		m_choice = { slot, deletes };
	}

	void SaveMenu::Save()
	{
		CloseList();
		GetGameObject().GetLevel().GetWorld().GetModule<Scene::SaveModule>().RequestSave(NewSlotName(), Summary(*camera), c_gameVersion);
		m_waiting = true;
	}

	void SaveMenu::Load(const std::string& slot)
	{
		CloseList();
		GetGameObject().GetLevel().GetWorld().GetModule<Scene::SaveModule>().RequestLoad(slot);
		m_waiting = true;
	}

	void SaveMenu::LoadLatest()
	{
		std::vector<Scene::SlotInfo> slots;
		try
		{
			slots = GetGameObject().GetLevel().GetWorld().GetModule<Scene::SaveModule>().ListSlots();
		}
		catch (const std::runtime_error& error)
		{
			ShowStatus(std::format("슬롯을 찾을 수 없음: {}", error.what()));
			return;
		}
		std::erase_if(slots, [](const Scene::SlotInfo& slot) { return !slot.error.empty(); });
		const auto latest = std::ranges::max_element(slots, IsEarlier);
		if (latest == slots.end())
		{
			ShowStatus("불러올 슬롯이 없다. F5로 저장한다");
			return;
		}
		Load(latest->name);
	}

	void SaveMenu::Delete(const std::string& slot)
	{
		try
		{
			GetGameObject().GetLevel().GetWorld().GetModule<Scene::SaveModule>().DeleteSlot(slot);
			ShowStatus(std::format("삭제 완료: {}", slot));
		}
		catch (const std::runtime_error& error)
		{
			ShowStatus(std::format("삭제 실패: {}", error.what()));
		}
		CloseList();
		OpenList();
	}

	void SaveMenu::OpenList()
	{
		Scene::Level& level = GetGameObject().GetLevel();
		std::vector<Scene::SlotInfo> slots;
		try
		{
			slots = level.GetWorld().GetModule<Scene::SaveModule>().ListSlots();
		}
		catch (const std::runtime_error& error)
		{
			ShowStatus(std::format("슬롯을 찾을 수 없음: {}", error.what()));
			return;
		}
		// The last save first; those that cannot be read have no time and come last.
		std::ranges::sort(slots, [](const Scene::SlotInfo& a, const Scene::SlotInfo& b) { return IsEarlier(b, a); });
		const size_t rows = std::min(slots.size(), c_maxRows);

		guide->active = false;
		const std::string title = slots.empty() ? "저장한 슬롯이 없다. F5로 저장한다" :
			std::format("저장 슬롯 {}개{}. F6으로 닫는다", slots.size(), rows < slots.size() ? std::format(" 중 최근 {}개", rows) : "");
		m_list.push_back(&AddPanel(level, "Slot list title", c_titleOffset, c_titleBox, title.c_str()));

		const auto addSlotButton = [&](const std::string& slot, const char* label, bool deletes, float x, float y, float width)
			{
				Scene::GameObject& button = AddPlaced(level, label, c_topLeft, { x, y }, { width, c_rowHeight });
				AddButton(button, c_buttonNormal, c_buttonHover, c_buttonPressed);
				AddText(button, label, c_textSize, c_textColor, c_center);
				SlotButton* const listener = button.AddComponent<SlotButton>();
				listener->menu = this;
				listener->slot = slot;
				listener->deletes = deletes;
				m_list.push_back(&button);
			};
		for (size_t row = 0; row < rows; row++)
		{
			const Scene::SlotInfo& slot = slots[row];
			const float y = c_firstRow + static_cast<float>(row) * c_rowPitch;
			const bool readable = slot.error.empty();
			if (!readable)
			{
				Log("{}", slot.error);
			}
			const std::string text = std::format("{}\n{}\n{}", slot.name, readable ? slot.savedAt : "읽을 수 없는 슬롯", slot.summary);
			m_list.push_back(&AddPanel(level, "Slot", { c_panelLeft, y }, { c_panelWidth, c_rowHeight }, text.c_str()));
			if (!slot.thumbnail.empty())
			{
				AddThumbnail(slot.name, slot.thumbnail, y);
			}
			if (readable)
			{
				addSlotButton(slot.name, "불러오기", false, c_loadLeft, y, c_loadWidth);
			}
			addSlotButton(slot.name, "삭제", true, c_deleteLeft, y, c_deleteWidth);
		}
	}

	void SaveMenu::CloseList()
	{
		for (Scene::GameObject* const gameObject : m_list)
		{
			gameObject->Destroy();
		}
		m_list.clear();
		RemoveTextures();
		guide->active = true;
	}

	void SaveMenu::AddThumbnail(const std::string& slot, const std::vector<std::byte>& png, float y)
	{
		Sprites::Image image;
		try
		{
			image = Sprites::DecodePng(png, c_maxThumbnailSize, Sprites::PngAlpha::Premultiplied);
		}
		catch (const std::runtime_error& error)
		{
			// The slot still loads.
			Log("슬롯 {}의 썸네일: {}", slot, error.what());
			return;
		}
		Scene::Level& level = GetGameObject().GetLevel();
		Scene::GameObject& gameObject = *level.CreateGameObject("Slot thumbnail");
		Sprites::ScreenSprite* const sprite = gameObject.AddComponent<Sprites::ScreenSprite>();
		sprite->sheet = std::format("{}slot {}", c_texturePrefix, slot);
		sprite->frame = c_textureFrame;
		sprite->position = { c_thumbnailLeft, y };
		sprite->scale = std::min(c_thumbnailWidth / static_cast<float>(image.width), c_rowHeight / static_cast<float>(image.height));
		m_list.push_back(&gameObject);

		level.GetWorld().GetModule<GraphicsModule>().AddTexture(sprite->sheet, std::move(image));
		m_textures.push_back(sprite->sheet);
	}

	void SaveMenu::ShowStatus(const std::string& text)
	{
		Log("{}", text);
		status->text = text;
		status->GetGameObject().active = true;
		m_statusSeconds = c_statusSeconds;
	}

	void SlotButton::OnButtonClicked(UI::Button&)
	{
		menu->Choose(slot, deletes);
	}
}
