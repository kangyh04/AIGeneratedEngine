#include "SpriteTrack.h"

#include "Sprite.h"

#include "..\Animation\Pose.h"
#include "..\Animation\Tracks.h"
#include "..\Scene\GameObject.h"

#include <algorithm>
#include <cfloat>
#include <format>
#include <optional>
#include <stdexcept>
#include <utility>

namespace Sprites
{
	namespace
	{
		std::optional<std::string> CheckKeys(const std::vector<SpriteTrack::Key>& keys)
		{
			if (keys.empty())
			{
				return "there are no keys";
			}
			for (size_t i = 0; i < keys.size(); i++)
			{
				if (!(keys[i].time >= 0.0f && keys[i].time <= FLT_MAX))
				{
					return std::format("keys[{}] is at {} s, which is not a finite time from 0", i, keys[i].time);
				}
				if (i > 0 && !(keys[i].time > keys[i - 1].time))
				{
					return std::format("keys[{}] is at {} s, not after keys[{}]", i, keys[i].time, i - 1);
				}
				if (keys[i].frame.empty())
				{
					return std::format("keys[{}] has an empty frame name", i);
				}
			}
			return std::nullopt;
		}

		[[noreturn]] void FailToMake(std::string_view error)
		{
			throw std::runtime_error(std::format("Cannot make the {} track: {}.", SpriteTrack::c_kind, error));
		}
	}

	SpriteTrack::SpriteTrack(std::string target, std::vector<Key> keys) :
		m_target(std::move(target)),
		m_keys(std::move(keys))
	{
		if (const std::optional<std::string> error = Animation::CheckTarget(m_target))
		{
			FailToMake(*error);
		}
		if (const std::optional<std::string> error = CheckKeys(m_keys))
		{
			FailToMake(*error);
		}
	}

	std::unique_ptr<Animation::Track> SpriteTrack::Read(const Animation::JsonNode& node)
	{
		std::string target = node.GetString("target");
		if (const std::optional<std::string> error = Animation::CheckTarget(target))
		{
			node.Fail(*error);
		}
		const Json::Array& array = node.GetArray("keys");
		std::vector<Key> keys;
		keys.reserve(array.size());
		for (size_t i = 0; i < array.size(); i++)
		{
			const Animation::JsonNode key = node.Element("keys", i);
			keys.push_back({ key.GetFloat("time"), key.GetString("frame") });
		}
		if (const std::optional<std::string> error = CheckKeys(keys))
		{
			node.Fail(*error);
		}
		return std::make_unique<SpriteTrack>(std::move(target), std::move(keys));
	}

	void SpriteTrack::Sample(float seconds, float weight, Scene::GameObject& root, Animation::Pose& pose) const
	{
		Scene::GameObject* const target = Animation::FindTarget(root, m_target);
		Sprite* const sprite = target == nullptr ? nullptr : target->GetComponent<Sprite>();
		if (sprite == nullptr)
		{
			return;
		}
		// The last key at or before the time, or the first one before it.
		const auto next = std::ranges::upper_bound(m_keys, seconds, {}, &Key::time);
		const Key& key = next == m_keys.begin() ? m_keys.front() : *std::prev(next);
		pose.Add(sprite->frame, key.frame, weight);
	}

	void SpriteTrack::Write(Json::Object& members) const
	{
		Json::Array keys;
		for (const Key& key : m_keys)
		{
			Json::Object object;
			object.push_back({ "time", key.time });
			object.push_back({ "frame", key.frame });
			keys.push_back(std::move(object));
		}
		members.push_back({ "target", m_target });
		members.push_back({ "keys", std::move(keys) });
	}
}
