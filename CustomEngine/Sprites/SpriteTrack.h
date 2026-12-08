#pragma once

#include "..\Animation\Clip.h"

namespace Sprites
{
	// The frame of the first Sprite component (Sprite.h) of its target, as GameObject::GetComponent finds it, a world or a screen
	// sprite. Each key holds its frame until the next one, and the first key also holds before it. Like bools and integers, frames
	// blend by taking the frame of the largest weight, an override layer takes its frame from the weight 0.5 on, and an additive
	// layer does not write it (Animation\Pose.h). Data: "target", a path for Animation::FindTarget, and "keys", an array of at
	// least one object with "time", seconds that are finite, from 0 and increasing, and "frame", a name that is not empty.
	// Not one of the kinds that clip data has from the start: Animation::RegisterTrackKind(c_kind, &Read) adds it.
	class SpriteTrack final : public Animation::Track
	{
	public:
		static constexpr std::string_view c_kind = "sprite";

		struct Key
		{
			float time;
			std::string frame;
		};

		// Throws std::runtime_error for a target path with an empty name or keys that the data could not have.
		SpriteTrack(std::string target, std::vector<Key> keys);

		static std::unique_ptr<Track> Read(const Animation::JsonNode& node);

		std::string_view GetKind() const override { return c_kind; }
		float GetLastKeyTime() const override { return m_keys.back().time; }
		std::optional<std::string_view> GetTarget() const override { return m_target; }
		void Sample(float seconds, float weight, Scene::GameObject& root, Animation::Pose& pose) const override;
		void Write(Json::Object& members) const override;

	private:
		std::string m_target;
		std::vector<Key> m_keys;
	};
}
