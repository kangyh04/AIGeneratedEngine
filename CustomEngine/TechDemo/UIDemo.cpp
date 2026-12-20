#include "pch.h"
#include "UIDemo.h"

#include "PhysicsDemo.h"

#include "..\Audio\AudioModule.h"
#include "..\Input\InputModule.h"
#include "..\Physics\PhysicsModule.h"
#include "..\Plugins\Animation\AnimationModule.h"
#include "..\Renderer\GraphicsModule.h"
#include "..\Scene\World.h"
#include "..\UI\ScreenRect.h"

namespace CustomEngine
{
	namespace
	{
		constexpr char c_font[] = "Fonts/NotoSansKR-Regular.font";
		constexpr char c_buttonSheet[] = "Sprites/Hud.json";
		constexpr char c_buttonFrame[] = "panel";

		constexpr Math::Vector2 c_topLeft = { 0.0f, 0.0f };
		constexpr Math::Vector2 c_topRight = { 1.0f, 0.0f };
		constexpr Math::Vector2 c_bottomLeft = { 0.0f, 1.0f };
		constexpr Math::Vector2 c_center = { 0.5f, 0.5f };

		// In pixels of the window. The stats sit below the panel of the sprite demo, which ends 120 pixels from the top.
		constexpr Math::Vector2 c_statsOffset = { 24.0f, 132.0f };
		constexpr Math::Vector2 c_statsBox = { 800.0f, 28.0f };
		constexpr float c_statsSize = 20.0f;
		constexpr Math::Vector2 c_guideOffset = { 16.0f, -16.0f };
		constexpr Math::Vector2 c_guideBox = { 640.0f, 352.0f };
		constexpr float c_guideSize = 16.0f;
		constexpr Math::Vector2 c_muteOffset = { -16.0f, 16.0f };
		constexpr Math::Vector2 c_dropOffset = { -16.0f, 72.0f };
		constexpr Math::Vector2 c_buttonBox = { 240.0f, 48.0f };
		constexpr float c_labelSize = 20.0f;

		// Linear colors. The stats are sRGB (0.08, 0.1, 0.2), dark over the sky, and the guide (1, 0.9, 0.6), light below the floor.
		constexpr Math::Vector4 c_statsColor = { 0.00719440929f, 0.0100228256f, 0.0331047666f, 1.0f };
		constexpr Math::Vector4 c_guideColor = { 1.0f, 0.787412289f, 0.318546778f, 1.0f };
		constexpr Math::Vector4 c_labelColor = { 1.0f, 1.0f, 1.0f, 1.0f };
		// The mute button is a dark rectangle that lightens under the pointer; the drop button tints the panel frame.
		constexpr Math::Vector4 c_muteNormal = { 0.02f, 0.02f, 0.05f, 0.9f };
		constexpr Math::Vector4 c_muteHover = { 0.05f, 0.1f, 0.3f, 0.95f };
		constexpr Math::Vector4 c_mutePressed = { 0.0f, 0.0f, 0.01f, 1.0f };
		constexpr Math::Vector4 c_dropNormal = { 0.8f, 0.8f, 0.8f, 1.0f };
		constexpr Math::Vector4 c_dropHover = { 1.0f, 1.0f, 1.0f, 1.0f };
		constexpr Math::Vector4 c_dropPressed = { 0.5f, 0.5f, 0.5f, 1.0f };

		// What a click of the mute button does.
		constexpr char c_muteLabel[] = "배경음 끄기";
		constexpr char c_unmuteLabel[] = "배경음 켜기";
		constexpr char c_dropLabel[] = "상자 다시 떨어뜨리기";

		// The controls of Input\CameraControls.h, the key of MusicMuteToggle (AudioDemo.h), the buttons, the keys of CharacterDriver
		// (CharacterDemo.h), the hill next to its course (HillDemo.h), the views of the culling demo (CullingDemo.h) and of the meadow
		// demo (MeadowDemo.h), the keys of SaveMenu (SaveDemo.h), the key of PostProcessSets (PostProcessDemo.h), the key of FrameStats
		// and what the fox of the AI demo does (AIDemo.cpp).
		constexpr char c_guide[] =
			"조작\n"
			"이동: W A S D, 왼쪽 스틱\n"
			"위로/아래로: E/Q, RB/LB\n"
			"둘러보기: 마우스 오른쪽 버튼을 누른 채 움직이기, 오른쪽 스틱\n"
			"빠르게: Shift, 왼쪽 스틱 누르기\n"
			"키보드와 게임패드를 함께 쓸 수 있고, 게임패드는 창이 활성일 때만 듣는다\n"
			"배경음 끄기/켜기: M 또는 오른쪽 위 버튼\n"
			"오른쪽 위 버튼: 마우스 왼쪽 버튼으로 누른다\n"
			"캐릭터(카메라 뒤쪽): C로 조작을 켜고 끈다. 버튼 없이 마우스로 둘러보고, Space나 게임패드 A로 뛴다. Esc로 커서를 풀고 클릭하면 다시 잡힌다\n"
			"언덕(캐릭터 코스 오른쪽): 걸어 오르내리고, 가파른 둔덕은 못 오른다. 고리를 드나들면 콘솔에 남는다\n"
			"G: 물체 900개 장면을 켜고 안쪽을 보고, 바깥쪽을 보고, 끄고 돌아온다. 그린 물체 수와 물리 시간은 콘솔에도 남는다\n"
			"I: 캐릭터 코스 뒤쪽에 풀, 자갈, 바위 3만여 개를 게임오브젝트 몇 개에 둔 풀밭을 켜고 끝에서 보고, 위에서 보고, 끄고 돌아온다\n"
			"F5: 새 슬롯에 저장한다. F9: 마지막에 저장한 슬롯을 불러온다. F6: 슬롯 목록을 켜고 끈다\n"
			"P: 후처리를 바꾼다. 기본, 기본 + 피사계 심도, 기본 + 자동 노출, 모두 끔\n"
			"L: 메시렛 컬링을 켜고 끈다. 그린 메시렛 수는 FPS 줄에 나온다\n"
			"K: IK(언덕 여우의 발 맞추기와 캐릭터 쪽으로 머리 돌리기)를 켜고 끈다\n"
			"여우: 순찰하다가 앞쪽 1.5 m 안의 카메라를 보면 쫓아오고, 놓치면 마지막에 본 곳에 간다";

		constexpr char c_statsStart[] = "FPS --";
		constexpr int c_meshletCullingKey = 'L';
		constexpr int c_inverseKinematicsKey = 'K';
		constexpr float c_statsPeriodSeconds = 0.5f;
		constexpr float c_millisecondsPerSecond = 1000.0f;
	}

	Scene::GameObject& AddPlaced(Scene::Level& level, const char* name, const Math::Vector2& corner, const Math::Vector2& offset,
		const Math::Vector2& box)
	{
		Scene::GameObject& gameObject = *level.CreateGameObject(name);
		UI::ScreenRect* const rect = gameObject.AddComponent<UI::ScreenRect>();
		rect->anchor = corner;
		rect->pivot = corner;
		rect->position = offset;
		rect->size = box;
		return gameObject;
	}

	UI::Text& AddText(Scene::GameObject& gameObject, const char* text, float size, const Math::Vector4& color, const Math::Vector2& alignment)
	{
		UI::Text* const label = gameObject.AddComponent<UI::Text>();
		label->font = c_font;
		label->text = text;
		label->size = size;
		label->color = color;
		label->alignment = alignment;
		return *label;
	}

	UI::Button& AddButton(Scene::GameObject& gameObject, const Math::Vector4& normal, const Math::Vector4& hover, const Math::Vector4& pressed)
	{
		UI::Button* const button = gameObject.AddComponent<UI::Button>();
		button->normalColor = normal;
		button->hoverColor = hover;
		button->pressedColor = pressed;
		return *button;
	}

	Scene::GameObject& CreateUIDemo(Scene::Level& level)
	{
		Scene::GameObject& stats = AddPlaced(level, "Frame stats", c_topLeft, c_statsOffset, c_statsBox);
		AddText(stats, c_statsStart, c_statsSize, c_statsColor, c_topLeft);
		stats.AddComponent<FrameStats>();

		Scene::GameObject& guide = AddPlaced(level, "Controls guide", c_bottomLeft, c_guideOffset, c_guideBox);
		AddText(guide, c_guide, c_guideSize, c_guideColor, c_bottomLeft);

		Scene::GameObject& mute = AddPlaced(level, "Music button", c_topRight, c_muteOffset, c_buttonBox);
		AddButton(mute, c_muteNormal, c_muteHover, c_mutePressed);
		AddText(mute, c_muteLabel, c_labelSize, c_labelColor, c_center);
		mute.AddComponent<MusicMuteButton>();

		Scene::GameObject& drop = AddPlaced(level, "Drop button", c_topRight, c_dropOffset, c_buttonBox);
		UI::Button& dropButton = AddButton(drop, c_dropNormal, c_dropHover, c_dropPressed);
		dropButton.sheet = c_buttonSheet;
		dropButton.frame = c_buttonFrame;
		AddText(drop, c_dropLabel, c_labelSize, c_labelColor, c_center);
		drop.AddComponent<BoxDropButton>();

		return guide;
	}

	void FrameStats::Update(float deltaSeconds)
	{
		Scene::World& world = GetGameObject().GetLevel().GetWorld();
		GraphicsModule& graphics = world.GetModule<GraphicsModule>();
		Animation::AnimationModule& animation = world.GetModule<Animation::AnimationModule>();
		const Input::InputModule& input = world.GetModule<Input::InputModule>();
		if (input.WasKeyPressed(c_meshletCullingKey))
		{
			graphics.SetMeshletCulling(!graphics.GetMeshletCulling());
		}
		if (input.WasKeyPressed(c_inverseKinematicsKey))
		{
			animation.SetInverseKinematics(!animation.GetInverseKinematics());
		}
		m_seconds += deltaSeconds;
		m_frames++;
		m_physicsMilliseconds += world.GetModule<Physics::PhysicsModule>().GetStats().stepMilliseconds;
		if (m_seconds >= c_statsPeriodSeconds)
		{
			const float frames = static_cast<float>(m_frames);
			const DrawStats draws = graphics.GetDrawStats();
			GetGameObject().GetComponent<UI::Text>()->text = std::format("FPS {:.0f}  {:.2f} ms  그린 물체 {}/{}  물리 {:.2f} ms  "
				"메시렛 {}/{}  컬링 {}  IK {}", frames / m_seconds, c_millisecondsPerSecond * m_seconds / frames, draws.drawnGameObjects,
				draws.gameObjects, m_physicsMilliseconds / frames, draws.drawnMeshlets, draws.meshlets, graphics.GetMeshletCulling() ? "켬" : "끔",
				animation.GetInverseKinematics() ? "켬" : "끔");
			m_seconds = 0.0f;
			m_frames = 0;
			m_physicsMilliseconds = 0.0f;
		}
	}

	void MusicMuteButton::Update(float)
	{
		const bool muted = GetGameObject().GetLevel().GetWorld().GetModule<Audio::AudioModule>().IsGroupMuted(Audio::AudioGroup::Music);
		GetGameObject().GetComponent<UI::Text>()->text = muted ? c_unmuteLabel : c_muteLabel;
	}

	void MusicMuteButton::OnButtonClicked(UI::Button&)
	{
		Audio::AudioModule& audio = GetGameObject().GetLevel().GetWorld().GetModule<Audio::AudioModule>();
		audio.SetGroupMuted(Audio::AudioGroup::Music, !audio.IsGroupMuted(Audio::AudioGroup::Music));
	}

	void BoxDropButton::OnButtonClicked(UI::Button&)
	{
		DropFallingBoxes(GetGameObject().GetLevel());
	}
}
