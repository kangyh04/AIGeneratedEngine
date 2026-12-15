#include "Tracks.h"

#include "Pose.h"

#include "..\..\Meshes\Skeleton.h"
#include "..\..\Scene\GameObject.h"
#include "..\..\Scene\SkinnedMeshRenderer.h"

#include <algorithm>
#include <array>
#include <cfloat>
#include <cmath>
#include <format>
#include <limits>
#include <optional>
#include <stdexcept>
#include <type_traits>
#include <utility>

namespace Animation
{
	namespace
	{
		using Reflection::PropertyInfo;
		using Reflection::PropertyType;
		using Reflection::TypeInfo;

		// The names in clip data, in the order of TransformChannel.
		constexpr std::array<std::string_view, 3> c_channelNames = { "position", "rotation", "scale" };

		PropertyType ChannelType(TransformChannel channel)
		{
			return channel == TransformChannel::Rotation ? PropertyType::Quaternion : PropertyType::Vector3;
		}

		float LastTime(const AnyCurve& curve)
		{
			return std::visit([](const auto& typed) { return typed.GetTimes().back(); }, curve);
		}

		std::optional<std::string> CheckChannelCurve(TransformChannel channel, const AnyCurve& curve)
		{
			if (TypeOf(curve) != ChannelType(channel))
			{
				return std::format("the {} takes a curve of {}", c_channelNames[static_cast<size_t>(channel)],
					channel == TransformChannel::Rotation ? "quaternions" : "Vector3 values");
			}
			return std::nullopt;
		}

		std::optional<std::string> CheckJointName(std::string_view joint)
		{
			if (joint.empty() || joint.size() > Meshes::c_maxJointNameBytes)
			{
				return std::format("the joint name has {} bytes instead of 1 to {}", joint.size(), Meshes::c_maxJointNameBytes);
			}
			return std::nullopt;
		}

		TransformChannel ReadChannel(const JsonNode& node)
		{
			const std::string& channelName = node.GetString("channel");
			const auto found = std::ranges::find(c_channelNames, channelName);
			if (found == c_channelNames.end())
			{
				node.Fail(std::format("the channel \"{}\" is not position, rotation or scale", channelName));
			}
			return static_cast<TransformChannel>(found - c_channelNames.begin());
		}

		// Adds the value of the curve at the time to the pose for the target of the channel.
		void AddChannel(Math::Vector3& position, Math::Quaternion& rotation, Math::Vector3& scale, TransformChannel channel, const AnyCurve& curve,
			float seconds, float weight, Pose& pose)
		{
			switch (channel)
			{
			case TransformChannel::Position:
				pose.Add(position, std::get<Curve<Math::Vector3>>(curve).Sample(seconds), weight);
				break;
			case TransformChannel::Rotation:
				pose.Add(rotation, std::get<Curve<Math::Quaternion>>(curve).Sample(seconds), weight);
				break;
			case TransformChannel::Scale:
				pose.Add(scale, std::get<Curve<Math::Vector3>>(curve).Sample(seconds), weight);
				break;
			}
		}

		struct ResolvedProperty
		{
			const TypeInfo* component = nullptr;
			const TypeInfo* declaring = nullptr;
			const PropertyInfo* property = nullptr;
		};

		std::optional<std::string> ResolveProperty(std::string_view component, std::string_view declaringClass, std::string_view property,
			ResolvedProperty& resolved)
		{
			resolved.component = Reflection::FindType(component);
			if (resolved.component == nullptr || !resolved.component->IsA(Scene::Component::StaticType()))
			{
				return std::format("there is no component type {}", component);
			}
			resolved.declaring = Reflection::FindType(declaringClass);
			if (resolved.declaring == nullptr || !resolved.component->IsA(*resolved.declaring))
			{
				return std::format("{} is not {} or one of its parents", declaringClass, component);
			}
			const auto found = std::ranges::find(resolved.declaring->properties, property, &PropertyInfo::name);
			if (found == resolved.declaring->properties.end())
			{
				return std::format("{} declares no property {}", declaringClass, property);
			}
			if (found->type == PropertyType::String || found->type == PropertyType::Pointer || found->type == PropertyType::Array)
			{
				return std::format("{}::{} is {}, which tracks do not animate", declaringClass, property,
					found->type == PropertyType::String ? "a string" : found->type == PropertyType::Pointer ? "a pointer" : "an array");
			}
			resolved.property = &*found;
			return std::nullopt;
		}

		// The transform or the first component that is of the type, like GameObject::GetComponent.
		Scene::Component* FindComponent(Scene::GameObject& gameObject, const TypeInfo& type)
		{
			if (gameObject.transform.GetType().IsA(type))
			{
				return &gameObject.transform;
			}
			for (const std::unique_ptr<Scene::Component>& component : gameObject.GetComponents())
			{
				if (component->GetType().IsA(type))
				{
					return component.get();
				}
			}
			return nullptr;
		}

		std::optional<std::string> CheckEvents(const std::vector<EventKey>& keys)
		{
			for (size_t i = 0; i < keys.size(); i++)
			{
				if (!(keys[i].time >= 0.0f && keys[i].time <= FLT_MAX))
				{
					return std::format("events[{}] is at {} s, which is not a finite time from 0", i, keys[i].time);
				}
				if (i > 0 && keys[i].time < keys[i - 1].time)
				{
					return std::format("events[{}] is at {} s, before events[{}]", i, keys[i].time, i - 1);
				}
				if (const float* const number = std::get_if<float>(&keys[i].argument); number != nullptr && !std::isfinite(*number))
				{
					return std::format("events[{}] has the argument {}, which is not finite", i, *number);
				}
			}
			return std::nullopt;
		}

		[[noreturn]] void FailToMake(std::string_view kind, std::string_view error)
		{
			throw std::runtime_error(std::format("Cannot make the {} track: {}.", kind, error));
		}
	}

	std::optional<std::string> CheckTarget(std::string_view target)
	{
		for (size_t start = 0; start < target.size();)
		{
			const size_t end = std::min(target.find('/', start), target.size());
			if (end == start || end + 1 == target.size())
			{
				return std::format("the target \"{}\" has an empty name", target);
			}
			start = end + 1;
		}
		return std::nullopt;
	}

	// shortcut: walks the children by name at every sample, so tracks hold no pointer that a destroyed game object would leave;
	// keep the targets of each Animator and drop them when the hierarchy changes once clips have many tracks.
	Scene::GameObject* FindTarget(Scene::GameObject& root, std::string_view path)
	{
		Scene::GameObject* current = &root;
		for (size_t start = 0; start < path.size();)
		{
			const size_t end = std::min(path.find('/', start), path.size());
			const std::string_view name = path.substr(start, end - start);
			const std::span<Scene::Transform* const> children = current->transform.GetChildren();
			const auto found = std::ranges::find_if(children, [&](const Scene::Transform* child) { return child->GetGameObject().name == name; });
			if (found == children.end())
			{
				return nullptr;
			}
			current = &(*found)->GetGameObject();
			start = end + 1;
		}
		return current;
	}

	// ---------------------------------------------------------------------------------------------------------------- Transform

	TransformTrack::TransformTrack(std::string target, TransformChannel channel, AnyCurve curve) :
		m_target(std::move(target)),
		m_channel(channel),
		m_curve(std::move(curve))
	{
		if (const std::optional<std::string> error = CheckTarget(m_target))
		{
			FailToMake(c_kind, *error);
		}
		if (const std::optional<std::string> error = CheckChannelCurve(m_channel, m_curve))
		{
			FailToMake(c_kind, *error);
		}
	}

	std::unique_ptr<Track> TransformTrack::Read(const JsonNode& node)
	{
		std::string target = node.GetString("target");
		if (const std::optional<std::string> error = CheckTarget(target))
		{
			node.Fail(*error);
		}
		const TransformChannel channel = ReadChannel(node);
		return std::make_unique<TransformTrack>(std::move(target), channel, ReadCurve(node, ChannelType(channel)));
	}

	float TransformTrack::GetLastKeyTime() const
	{
		return LastTime(m_curve);
	}

	void TransformTrack::Sample(float seconds, float weight, Scene::GameObject& root, Pose& pose) const
	{
		Scene::GameObject* const target = FindTarget(root, m_target);
		if (target == nullptr)
		{
			return;
		}
		Scene::Transform& transform = target->transform;
		AddChannel(transform.position, transform.rotation, transform.scale, m_channel, m_curve, seconds, weight, pose);
	}

	void TransformTrack::Write(Json::Object& members) const
	{
		members.push_back({ "target", m_target });
		members.push_back({ "channel", std::string(c_channelNames[static_cast<size_t>(m_channel)]) });
		WriteCurve(m_curve, members);
	}

	// ---------------------------------------------------------------------------------------------------------------- Skeleton

	SkeletonTrack::SkeletonTrack(std::string target, std::string joint, TransformChannel channel, AnyCurve curve) :
		m_target(std::move(target)),
		m_joint(std::move(joint)),
		m_channel(channel),
		m_curve(std::move(curve))
	{
		for (const std::optional<std::string>& error : { CheckTarget(m_target), CheckJointName(m_joint), CheckChannelCurve(m_channel, m_curve) })
		{
			if (error)
			{
				FailToMake(c_kind, *error);
			}
		}
	}

	std::unique_ptr<Track> SkeletonTrack::Read(const JsonNode& node)
	{
		std::string target = node.GetString("target");
		std::string joint = node.GetString("joint");
		for (const std::optional<std::string>& error : { CheckTarget(target), CheckJointName(joint) })
		{
			if (error)
			{
				node.Fail(*error);
			}
		}
		const TransformChannel channel = ReadChannel(node);
		return std::make_unique<SkeletonTrack>(std::move(target), std::move(joint), channel, ReadCurve(node, ChannelType(channel)));
	}

	float SkeletonTrack::GetLastKeyTime() const
	{
		return LastTime(m_curve);
	}

	void SkeletonTrack::Sample(float seconds, float weight, Scene::GameObject& root, Pose& pose) const
	{
		Scene::GameObject* const target = FindTarget(root, m_target);
		Scene::SkinnedMeshRenderer* const renderer = target == nullptr ? nullptr : target->GetComponent<Scene::SkinnedMeshRenderer>();
		if (renderer == nullptr || renderer->skeleton == nullptr || renderer->poses.size() != renderer->skeleton->joints.size())
		{
			return;
		}
		// shortcut: finds the joint by its name at every sample, like FindTarget; keep the index with the skeleton once clips have
		// many tracks.
		const std::optional<uint32_t> joint = Meshes::FindJoint(*renderer->skeleton, m_joint);
		if (!joint)
		{
			return;
		}
		Meshes::JointPose& jointPose = renderer->poses[*joint];
		AddChannel(jointPose.translation, jointPose.rotation, jointPose.scale, m_channel, m_curve, seconds, weight, pose);
	}

	void SkeletonTrack::Write(Json::Object& members) const
	{
		members.push_back({ "target", m_target });
		members.push_back({ "joint", m_joint });
		members.push_back({ "channel", std::string(c_channelNames[static_cast<size_t>(m_channel)]) });
		WriteCurve(m_curve, members);
	}

	// ---------------------------------------------------------------------------------------------------------------- Property

	PropertyTrack::PropertyTrack(std::string target, std::string component, std::string declaringClass, std::string property, AnyCurve curve) :
		m_target(std::move(target)),
		m_curve(std::move(curve))
	{
		if (const std::optional<std::string> error = CheckTarget(m_target))
		{
			FailToMake(c_kind, *error);
		}
		ResolvedProperty resolved;
		if (const std::optional<std::string> error = ResolveProperty(component, declaringClass, property, resolved))
		{
			FailToMake(c_kind, *error);
		}
		if (TypeOf(m_curve) != resolved.property->type)
		{
			FailToMake(c_kind, std::format("the curve has values of another type than {}::{}", declaringClass, property));
		}
		m_component = resolved.component;
		m_class = resolved.declaring;
		m_property = resolved.property;
	}

	std::unique_ptr<Track> PropertyTrack::Read(const JsonNode& node)
	{
		std::string target = node.GetString("target");
		if (const std::optional<std::string> error = CheckTarget(target))
		{
			node.Fail(*error);
		}
		const std::string& component = node.GetString("component");
		const std::string& declaringClass = node.GetString("class");
		const std::string& property = node.GetString("property");
		ResolvedProperty resolved;
		if (const std::optional<std::string> error = ResolveProperty(component, declaringClass, property, resolved))
		{
			node.Fail(*error);
		}
		return std::make_unique<PropertyTrack>(std::move(target), component, declaringClass, property, ReadCurve(node, resolved.property->type));
	}

	float PropertyTrack::GetLastKeyTime() const
	{
		return LastTime(m_curve);
	}

	void PropertyTrack::Sample(float seconds, float weight, Scene::GameObject& root, Pose& pose) const
	{
		Scene::GameObject* const target = FindTarget(root, m_target);
		if (target == nullptr)
		{
			return;
		}
		Scene::Component* const component = FindComponent(*target, *m_component);
		if (component == nullptr)
		{
			return;
		}
		void* const address = m_property->address(Reflection::PartOf(*component, *m_class));
		std::visit([&](const auto& curve)
		{
			using Value = decltype(curve.Sample(seconds));
			pose.Add(*static_cast<Value*>(address), curve.Sample(seconds), weight);
		}, m_curve);
	}

	void PropertyTrack::Write(Json::Object& members) const
	{
		members.push_back({ "target", m_target });
		members.push_back({ "component", std::string(m_component->name) });
		members.push_back({ "class", std::string(m_class->name) });
		members.push_back({ "property", std::string(m_property->name) });
		WriteCurve(m_curve, members);
	}

	// ---------------------------------------------------------------------------------------------------------------- Event

	EventTrack::EventTrack(std::vector<EventKey> keys) :
		m_keys(std::move(keys))
	{
		if (const std::optional<std::string> error = CheckEvents(m_keys))
		{
			FailToMake(c_kind, *error);
		}
	}

	std::unique_ptr<Track> EventTrack::Read(const JsonNode& node)
	{
		const Json::Array& events = node.GetArray("events");
		std::vector<EventKey> keys;
		keys.reserve(events.size());
		for (size_t i = 0; i < events.size(); i++)
		{
			const JsonNode event = node.Element("events", i);
			EventKey key = { event.GetFloat("time"), event.GetString("name"), std::monostate() };
			int arguments = 0;
			if (const Json::Value* const text = event.Find("string"))
			{
				arguments++;
				if (text->AsString() == nullptr)
				{
					event.Fail("\"string\" is not a string");
				}
				key.argument = *text->AsString();
			}
			if (const Json::Value* const number = event.Find("float"))
			{
				arguments++;
				const std::optional<float> value = number->AsNumber<float>();
				if (!value)
				{
					event.Fail("\"float\" is not a number that a float holds");
				}
				key.argument = *value;
			}
			if (const Json::Value* const integer = event.Find("int"))
			{
				arguments++;
				const std::optional<int32_t> value = integer->AsNumber<int32_t>();
				if (!value)
				{
					event.Fail(std::format("\"int\" is not an integer from {} to {}", std::numeric_limits<int32_t>::min(),
						std::numeric_limits<int32_t>::max()));
				}
				key.argument = *value;
			}
			if (arguments > 1)
			{
				event.Fail("there is more than one of \"string\", \"float\" and \"int\"");
			}
			keys.push_back(std::move(key));
		}
		if (const std::optional<std::string> error = CheckEvents(keys))
		{
			node.Fail(*error);
		}
		return std::make_unique<EventTrack>(std::move(keys));
	}

	float EventTrack::GetLastKeyTime() const
	{
		return m_keys.empty() ? 0.0f : m_keys.back().time;
	}

	void EventTrack::FindEvents(const TimeRange& range, std::vector<const EventKey*>& events) const
	{
		// The end of the range nearer to 0 belongs to it backwards, the farther one forwards, and `from` only if includeFrom.
		const bool forward = range.from <= range.to;
		const float low = forward ? range.from : range.to;
		const float high = forward ? range.to : range.from;
		const bool includeLow = forward ? range.includeFrom : true;
		const bool includeHigh = forward ? true : range.includeFrom;
		const auto first = includeLow ? std::ranges::lower_bound(m_keys, low, {}, &EventKey::time) : std::ranges::upper_bound(m_keys, low, {}, &EventKey::time);
		const auto last = includeHigh ? std::ranges::upper_bound(m_keys, high, {}, &EventKey::time) : std::ranges::lower_bound(m_keys, high, {}, &EventKey::time);
		for (auto key = first; key < last; ++key)
		{
			events.push_back(&*key);
		}
	}

	void EventTrack::Write(Json::Object& members) const
	{
		Json::Array events;
		for (const EventKey& key : m_keys)
		{
			Json::Object event;
			event.push_back({ "time", key.time });
			event.push_back({ "name", key.name });
			if (const std::string* const text = std::get_if<std::string>(&key.argument))
			{
				event.push_back({ "string", *text });
			}
			else if (const float* const number = std::get_if<float>(&key.argument))
			{
				event.push_back({ "float", *number });
			}
			else if (const int32_t* const integer = std::get_if<int32_t>(&key.argument))
			{
				event.push_back({ "int", *integer });
			}
			events.push_back(std::move(event));
		}
		members.push_back({ "events", std::move(events) });
	}
}
