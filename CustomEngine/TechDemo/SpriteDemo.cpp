#include "pch.h"
#include "SpriteDemo.h"

#include "..\Plugins\Animation\Animator.h"
#include "..\Physics\Collider.h"
#include "..\Scene\GameObject.h"
#include "..\Sprites\Sprite.h"

namespace CustomEngine
{
	namespace
	{
		constexpr char c_worldSheet[] = "Sprites/WorldSprites.json";
		constexpr char c_bubbleSheet[] = "Sprites/Bubbles.json";
		constexpr char c_hudSheet[] = "Sprites/Hud.json";
		constexpr char c_controllerPath[] = "Sprites/SpriteDemoController.json";

		// The frames of the world sheet are 16 pixels, so the figure and the sign are 0.5 m tall; the bubbles are 32 pixels.
		constexpr float c_worldPixelsPerUnit = 32.0f;
		constexpr float c_bubblePixelsPerUnit = 64.0f;

		// On the top of the floor, out of the reach of the corners of the cube (0.71 m from its axis) and of the falling boxes.
		constexpr Math::Vector3 c_walkerPosition = { -0.7f, -0.51f, 0.45f };
		constexpr Math::Vector3 c_signPosition = { 0.95f, -0.51f, 0.35f };
		constexpr float c_signTurnRadians = -0.6f;
		// Around their origins on the floor, as tall above the floor as they are: about as wide as the figure, and as wide as the sign
		// and thin.
		constexpr Math::Vector3 c_walkerColliderSize = { 0.3f, 1.0f, 0.3f };
		constexpr Math::Vector3 c_signColliderSize = { 0.5f, 1.0f, 0.04f };

		struct Bubble
		{
			const char* name;
			const char* frame;
			Math::Vector3 position;
			Math::Vector4 color;
		};

		// In front of the right side of the cube, each overlapping the next. The colors are sRGB (0.4, 0.9, 1), (1, 0.5, 0.9) and
		// (1, 0.85, 0.3) decoded to linear.
		constexpr Bubble c_bubbles[] = {
			{ "Bubble 1", "bubble", { 0.35f, 0.05f, 0.75f }, { 0.132868320f, 0.787412286f, 1.0f, 1.0f } },
			{ "Bubble 2", "bubble", { 0.55f, 0.2f, 0.6f }, { 1.0f, 0.214041144f, 0.787412286f, 1.0f } },
			{ "Pane", "pane", { 0.45f, 0.35f, 0.65f }, { 1.0f, 0.692071080f, 0.0732389539f, 0.8f } },
		};

		// In pixels of the window: the panel at the top left, the heart over its middle.
		constexpr Math::Vector2 c_panelPosition = { 24.0f, 24.0f };
		constexpr float c_panelScale = 6.0f;
		constexpr Math::Vector2 c_heartPosition = { 120.0f, 72.0f };
		constexpr float c_heartScale = 8.0f;

		Sprites::SpriteRenderer* AddWorldSprite(Scene::GameObject& gameObject, const char* sheet, const char* frame, float pixelsPerUnit)
		{
			Sprites::SpriteRenderer* const sprite = gameObject.AddComponent<Sprites::SpriteRenderer>();
			sprite->sheet = sheet;
			sprite->frame = frame;
			sprite->pixelsPerUnit = pixelsPerUnit;
			return sprite;
		}

		void AddScreenSprite(Scene::GameObject& gameObject, const char* frame, const Math::Vector2& position, float scale, int32_t order)
		{
			Sprites::ScreenSprite* const sprite = gameObject.AddComponent<Sprites::ScreenSprite>();
			sprite->sheet = c_hudSheet;
			sprite->frame = frame;
			sprite->position = position;
			sprite->scale = scale;
			sprite->order = order;
		}
	}

	void CreateSpriteDemo(Scene::Level& level)
	{
		Scene::GameObject* const walker = level.CreateGameObject("Walker");
		walker->transform.position = c_walkerPosition;
		AddWorldSprite(*walker, c_worldSheet, "walk0", c_worldPixelsPerUnit)->billboard = true;
		walker->AddComponent<Animation::Animator>()->controller = c_controllerPath;
		walker->AddComponent<Physics::BoxCollider>()->size = c_walkerColliderSize;

		// Created before the panel and drawn over it, by its order.
		Scene::GameObject* const heart = level.CreateGameObject("Heart");
		heart->transform.SetParent(&walker->transform);
		AddScreenSprite(*heart, "heart_full", c_heartPosition, c_heartScale, 1);
		AddScreenSprite(*level.CreateGameObject("Panel"), "panel", c_panelPosition, c_panelScale, 0);

		Scene::GameObject* const sign = level.CreateGameObject("Sign");
		sign->transform.position = c_signPosition;
		sign->transform.rotation = Math::QuaternionFromAxisAngle({ 0.0f, 1.0f, 0.0f }, c_signTurnRadians);
		AddWorldSprite(*sign, c_worldSheet, "sign", c_worldPixelsPerUnit);
		sign->AddComponent<Physics::BoxCollider>()->size = c_signColliderSize;

		for (const Bubble& bubble : c_bubbles)
		{
			Scene::GameObject* const gameObject = level.CreateGameObject(bubble.name);
			gameObject->transform.position = bubble.position;
			Sprites::SpriteRenderer* const sprite = AddWorldSprite(*gameObject, c_bubbleSheet, bubble.frame, c_bubblePixelsPerUnit);
			sprite->color = bubble.color;
			sprite->translucent = true;
			sprite->billboard = true;
		}
	}
}
