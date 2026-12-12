#include "SaveCheck.h"

#include "World.h"
#include "WorldSnapshot.h"

#include <algorithm>
#include <format>
#include <stdexcept>
#include <string_view>

namespace Scene
{
	namespace
	{
		bool IsPlaybackPosition(std::string_view path, std::string_view member)
		{
			return path.starts_with("modules.audio.sources[") && member == "cursor";
		}

		// The type of a component or the name of a game object, or nothing for other elements of arrays.
		std::string Label(const Json::Value& element)
		{
			const Json::Value* label = element.Find("type");
			if (label == nullptr)
			{
				const Json::Value* const properties = element.Find("properties");
				const Json::Value* const gameObject = properties != nullptr ? properties->Find("Scene::GameObject") : nullptr;
				label = gameObject != nullptr ? gameObject->Find("name") : nullptr;
			}
			const std::string* const text = label != nullptr ? label->AsString() : nullptr;
			return text != nullptr ? std::format(" \"{}\"", *text) : std::string();
		}

		// The texts from where they first differ, and no more than a line of each.
		std::string Describe(std::string_view path, std::string_view first, std::string_view second)
		{
			constexpr size_t c_shownBytes = 80;
			const size_t from = static_cast<size_t>(std::ranges::mismatch(first, second).in1 - first.begin());
			return std::format("{}, from byte {} of its JSON: {} and {}", path, from, first.substr(from, c_shownBytes),
				second.substr(from, c_shownBytes));
		}

		std::optional<std::string> FindDifference(const Json::Value& first, const Json::Value& second, const std::string& path)
		{
			if (const Json::Object* const a = first.AsObject(), *const b = second.AsObject(); a != nullptr && b != nullptr)
			{
				for (size_t i = 0; i < std::min(a->size(), b->size()); i++)
				{
					const Json::Member& member = (*a)[i];
					const std::string memberPath = path.empty() ? member.name : std::format("{}.{}", path, member.name);
					if (member.name != (*b)[i].name)
					{
						return Describe(memberPath, member.name, (*b)[i].name);
					}
					if (IsPlaybackPosition(path, member.name))
					{
						continue;
					}
					if (std::optional<std::string> difference = FindDifference(member.value, (*b)[i].value, memberPath))
					{
						return difference;
					}
				}
				return a->size() == b->size() ? std::nullopt : std::optional(std::format("{} has {} and {} members", path, a->size(), b->size()));
			}
			if (const Json::Array* const a = first.AsArray(), *const b = second.AsArray(); a != nullptr && b != nullptr)
			{
				for (size_t i = 0; i < std::min(a->size(), b->size()); i++)
				{
					if (std::optional<std::string> difference = FindDifference((*a)[i], (*b)[i], std::format("{}[{}{}]", path, i, Label((*a)[i]))))
					{
						return difference;
					}
				}
				return a->size() == b->size() ? std::nullopt : std::optional(std::format("{} has {} and {} elements", path, a->size(), b->size()));
			}
			const std::string a = Json::Write(first);
			const std::string b = Json::Write(second);
			return a == b ? std::nullopt : std::optional(Describe(path, a, b));
		}
	}

	std::optional<std::string> FindSnapshotDifference(const Json::Value& first, const Json::Value& second)
	{
		return FindDifference(first, second, {});
	}

	SaveCheck::SaveCheck(uint32_t framesBefore, uint32_t framesAfter) : m_framesBefore(framesBefore), m_framesAfter(framesAfter)
	{
		if (framesBefore == 0 || framesAfter == 0)
		{
			throw std::invalid_argument(std::format("A save check runs at least one frame before and after the save, not {} and {}.", framesBefore,
				framesAfter));
		}
	}

	bool SaveCheck::FinishFrame(World& world)
	{
		m_frames++;
		if (m_frames == m_framesBefore)
		{
			m_saved = WorldSnapshot::Save(world);
		}
		else if (m_frames == m_framesBefore + m_framesAfter)
		{
			m_expected = WorldSnapshot::SaveValue(world);
			WorldSnapshot::Load(world, m_saved);
		}
		else if (m_frames == m_framesBefore + 2 * m_framesAfter)
		{
			m_difference = FindSnapshotDifference(m_expected, WorldSnapshot::SaveValue(world));
			return true;
		}
		return false;
	}
}
