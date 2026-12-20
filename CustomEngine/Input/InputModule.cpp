#include "InputModule.h"

#include "..\Scene\WorldSnapshot.h"

#include <algorithm>
#include <format>
#include <string>
#include <string_view>
#include <utility>

namespace Input
{
	namespace
	{
		constexpr std::string_view c_stateName = "input";
	}

	InputModule::InputModule(ActionMap map) :
		m_actions(std::move(map))
	{
	}

	void InputModule::SaveState(Json::Object& modules, const Scene::StateWriter&) const
	{
		const InputActions::ActiveContexts& active = m_actions.GetActiveContexts();
		Json::Array contexts;
		for (size_t i = 0; i < active.size(); i++)
		{
			if (active[i])
			{
				contexts.push_back(Json::Object{ { "name", m_actions.GetMap().contexts[i].name }, { "priority", *active[i] } });
			}
		}
		if (!contexts.empty())
		{
			modules.push_back({ std::string(c_stateName), Json::Object{ { "contexts", std::move(contexts) } } });
		}
	}

	std::function<void()> InputModule::LoadState(const Json::Object& modules, const Scene::StateReader& moduleReader)
	{
		const std::vector<MappingContext>& known = m_actions.GetMap().contexts;
		InputActions::ActiveContexts active(known.size());
		if (const Json::Value* const value = Scene::StateReader::Find(modules, c_stateName))
		{
			const Scene::StateReader reader = moduleReader.At(c_stateName);
			for (const Json::Value& element : reader.GetArray(moduleReader.Object(*value, c_stateName), "contexts"))
			{
				const Json::Object& context = reader.Object(element, "contexts");
				const std::string& name = reader.GetString(context, "name");
				const auto found = std::ranges::find(known, name, &MappingContext::name);
				if (found == known.end())
				{
					reader.Fail(std::format("the action file of the game has no context \"{}\"", name));
				}
				active[static_cast<size_t>(found - known.begin())] = reader.GetNumber<int32_t>(context, "priority");
			}
		}
		return [this, active = std::move(active)] { m_actions.SetActiveContexts(active); };
	}
}
