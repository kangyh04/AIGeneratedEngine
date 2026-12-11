// The kinds of tracks that clip data has from the start: "transform", "property", "event" and "skeleton".
#pragma once

#include "Clip.h"
#include "..\..\Animation\Curve.h"

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace Animation
{
	// The game object at the path below `root`: the names of game objects from child to child, separated by '/', or "" for root
	// itself. Each name takes the first child of that name in the order of Transform::GetChildren. nullptr if there is none.
	Scene::GameObject* FindTarget(Scene::GameObject& root, std::string_view path);

	// Why the path is not one that FindTarget takes, a name of which is empty, or nothing if it is.
	std::optional<std::string> CheckTarget(std::string_view path);

	// The local position, rotation or scale of the transform of its target. Data: "target", a path for FindTarget, "channel",
	// "position", "rotation" or "scale", and the members of a curve (ReadCurve) of Vector3 values, Quaternion for the rotation.
	class TransformTrack final : public Track
	{
	public:
		static constexpr std::string_view c_kind = "transform";

		// Throws std::runtime_error for a target path with an empty name or a curve of another type than the channel.
		TransformTrack(std::string target, TransformChannel channel, AnyCurve curve);

		static std::unique_ptr<Track> Read(const JsonNode& node);

		std::string_view GetKind() const override { return c_kind; }
		float GetLastKeyTime() const override;
		std::optional<std::string_view> GetTarget() const override { return m_target; }
		void Sample(float seconds, float weight, Scene::GameObject& root, Pose& pose) const override;
		void Write(Json::Object& members) const override;

	private:
		std::string m_target;
		TransformChannel m_channel;
		AnyCurve m_curve;
	};

	// The local position, rotation or scale of a joint of the Scene::SkinnedMeshRenderer of its target, which it finds by the name
	// of the joint in the skeleton that the animation module set (SkinnedMeshRenderer::skeleton); a target without that component,
	// skeleton or joint is missing. Data: "target", "joint", the name of the joint, "channel", and the members of a curve as for
	// "transform". The clips of skeleton clip files (SkeletonClipFile.h) have these tracks with the target "".
	class SkeletonTrack final : public Track
	{
	public:
		static constexpr std::string_view c_kind = "skeleton";

		// Throws std::runtime_error for a target path with an empty name, a joint name that is empty or longer than
		// Meshes::c_maxJointNameBytes, or a curve of another type than the channel.
		SkeletonTrack(std::string target, std::string joint, TransformChannel channel, AnyCurve curve);

		static std::unique_ptr<Track> Read(const JsonNode& node);

		std::string_view GetKind() const override { return c_kind; }
		float GetLastKeyTime() const override;
		std::optional<std::string_view> GetTarget() const override { return m_target; }
		void Sample(float seconds, float weight, Scene::GameObject& root, Pose& pose) const override;
		void Write(Json::Object& members) const override;

	private:
		std::string m_target;
		std::string m_joint;
		TransformChannel m_channel;
		AnyCurve m_curve;
	};

	// A reflected property of a component of its target, of a type other than String and Pointer. It animates the first component
	// of the target that is of the component type, the transform before the others, as GameObject::GetComponent finds it. Data:
	// "target", "component", the name of the component type with its namespaces, "class", the name of that type or of the parent
	// that declares the property, so that a parent and a child can have properties of the same name as in level files,
	// "property", its name, and the members of a curve of the type of the property.
	class PropertyTrack final : public Track
	{
	public:
		static constexpr std::string_view c_kind = "property";

		// Throws std::runtime_error for a target path with an empty name, a component type that is not registered or not a
		// component, a class that is not the component type or one of its parents, a property that the class does not declare or
		// that is a string or a pointer, or a curve of another type than the property.
		PropertyTrack(std::string target, std::string component, std::string declaringClass, std::string property, AnyCurve curve);

		static std::unique_ptr<Track> Read(const JsonNode& node);

		std::string_view GetKind() const override { return c_kind; }
		float GetLastKeyTime() const override;
		std::optional<std::string_view> GetTarget() const override { return m_target; }
		void Sample(float seconds, float weight, Scene::GameObject& root, Pose& pose) const override;
		void Write(Json::Object& members) const override;

	private:
		std::string m_target;
		const Reflection::TypeInfo* m_component = nullptr;
		const Reflection::TypeInfo* m_class = nullptr;
		const Reflection::PropertyInfo* m_property = nullptr;
		AnyCurve m_curve;
	};

	// Events for the components of the game object of the Animator that are Animation::AnimationEventListener. Data: "events", an
	// array of objects with "time", "name" and at most one argument: "string", "float" or "int" (from -2^31 to 2^31 - 1).
	class EventTrack final : public Track
	{
	public:
		static constexpr std::string_view c_kind = "event";

		// The times are seconds, finite, from 0 and not decreasing; a float argument is finite. Throws std::runtime_error otherwise.
		explicit EventTrack(std::vector<EventKey> keys);

		static std::unique_ptr<Track> Read(const JsonNode& node);

		std::string_view GetKind() const override { return c_kind; }
		float GetLastKeyTime() const override;
		void FindEvents(const TimeRange& range, std::vector<const EventKey*>& events) const override;
		void Write(Json::Object& members) const override;

	private:
		std::vector<EventKey> m_keys;
	};
}
