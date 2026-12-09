#include "UIModule.h"

#include "Button.h"
#include "ButtonListener.h"

#include "..\Input\InputModule.h"
#include "..\Scene\World.h"

#include <optional>
#include <utility>
#include <vector>

namespace UI
{
	void UIModule::SetState(Button& button, ButtonState state)
	{
		button.m_state = state;
	}

	namespace
	{
		bool Holds(const Rect& rect, const Math::Vector2& point)
		{
			return point.x >= rect.x && point.x < rect.x + rect.width && point.y >= rect.y && point.y < rect.y + rect.height;
		}

		class PointerUIModule final : public UIModule
		{
		public:
			// The world owns the module.
			explicit PointerUIModule(const Scene::World& world) :
				m_world(world)
			{
			}

			void Simulate(float) override
			{
				if (m_shown != nullptr)
				{
					SetState(*std::exchange(m_shown, nullptr), ButtonState::Normal);
				}
				if (m_held != nullptr && !Scene::World::CanTick(*m_held))
				{
					m_held = nullptr;
				}
				const std::optional<Input::Pointer> pointer = m_world.GetModule<Input::InputModule>().GetPointer();
				if (!pointer)
				{
					m_held = nullptr;
					return;
				}

				Button* const target = FindTarget(*pointer);
				if (pointer->released && pointer->down)
				{
					Release(target);	// Then pressed again.
				}
				if (pointer->pressed)
				{
					m_held = target;
				}
				if (pointer->released && !pointer->down)
				{
					Release(target);
				}

				// A listener of a click can have deactivated or destroyed the target.
				Button* const shown = m_held != nullptr ? (m_held == target ? target : nullptr) : (pointer->down ? nullptr : target);
				if (shown != nullptr && Scene::World::CanTick(*shown))
				{
					SetState(*shown, m_held != nullptr ? ButtonState::Pressed : ButtonState::Hover);
					m_shown = shown;
				}
			}

		private:
			void RemoveButton(Button& button) override
			{
				if (m_held == &button)
				{
					m_held = nullptr;
				}
				if (m_shown == &button)
				{
					m_shown = nullptr;
				}
			}

			Button* FindTarget(const Input::Pointer& pointer) const
			{
				Button* target = nullptr;
				int32_t targetOrder = 0;
				for (const std::unique_ptr<Scene::Level>& level : m_world.GetLevels())
				{
					for (const std::unique_ptr<Scene::GameObject>& gameObject : level->GetGameObjects())
					{
						for (const std::unique_ptr<Scene::Component>& component : gameObject->GetComponents())
						{
							Button* const button = dynamic_cast<Button*>(component.get());
							if (button == nullptr || !button->HasStarted() || !Scene::World::CanTick(*button))
							{
								continue;
							}
							const CheckedButton checked = CheckButton(*button, pointer.windowWidth, pointer.windowHeight);
							// Of equal orders, the later one draws over the earlier one.
							if (Holds(checked.rect, pointer.position) && (target == nullptr || checked.order >= targetOrder))
							{
								target = button;
								targetOrder = checked.order;
							}
						}
					}
				}
				return target;
			}

			void Release(Button* target)
			{
				Button* const held = std::exchange(m_held, nullptr);
				if (held != nullptr && held == target)
				{
					SendClick(*held);
				}
			}

			// Gathers the listeners first, because a listener can add components to the game object.
			void SendClick(Button& button)
			{
				m_listeners.clear();
				for (const std::unique_ptr<Scene::Component>& component : button.GetGameObject().GetComponents())
				{
					if (ButtonListener* const listener = dynamic_cast<ButtonListener*>(component.get()))
					{
						m_listeners.emplace_back(component.get(), listener);
					}
				}
				for (const auto& [component, listener] : m_listeners)
				{
					if (component->HasStarted() && Scene::World::CanTick(*component) && Scene::World::CanTick(button))
					{
						listener->OnButtonClicked(button);
					}
				}
			}

			const Scene::World& m_world;
			Button* m_held = nullptr;	// The button that holds the press of the left button.
			Button* m_shown = nullptr;	// The button whose state is not Normal.
			std::vector<std::pair<Scene::Component*, ButtonListener*>> m_listeners;	// Of the click being sent.
		};
	}

	std::unique_ptr<UIModule> CreateUIModule(const Scene::World& world)
	{
		return std::make_unique<PointerUIModule>(world);
	}
}
