#include "AnimationModule.h"

#include "AnimationEventListener.h"
#include "Animator.h"
#include "Clip.h"
#include "Controller.h"
#include "InverseKinematics.h"
#include "Pose.h"

#include "..\..\Meshes\MeshFile.h"
#include "..\..\Scene\AssetPath.h"
#include "..\..\Scene\SkinnedMeshRenderer.h"
#include "..\..\Scene\World.h"
#include "..\..\Scene\WorldSnapshot.h"

#include <algorithm>
#include <cassert>
#include <cmath>
#include <format>
#include <functional>
#include <iterator>
#include <map>
#include <span>
#include <stdexcept>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace Animation
{
	namespace
	{
		// The length of a state in normalized time, over which its clips play together.
		constexpr float c_normalizedLength = 1.0f;

		// Moves the time over a clip of the length by delta and adds the ranges of time that it passes, in the order passed.
		void Advance(float& time, bool& firstEvaluation, float delta, float length, bool looping, std::vector<TimeRange>& ranges)
		{
			bool includeFrom = std::exchange(firstEvaluation, false);
			if (!looping)
			{
				const float end = std::clamp(time + delta, 0.0f, length);
				ranges.push_back({ time, end, includeFrom });
				time = end;
				return;
			}

			// The time stays below the length, which is more than 0. Each pass that reaches the end starts the next one there.
			const bool forward = delta >= 0.0f;
			float remaining = std::abs(delta);
			for (;;)
			{
				const float end = forward ? time + remaining : time - remaining;
				if (forward ? end < length : end > 0.0f)
				{
					ranges.push_back({ time, end, includeFrom });
					time = end;
					break;
				}
				const float boundary = forward ? length : 0.0f;
				ranges.push_back({ time, boundary, includeFrom });
				remaining = std::max(remaining - std::abs(boundary - time), 0.0f);
				// The moment of the boundary belongs to the next pass too, unless the frame starts there and leaves it out.
				includeFrom = includeFrom || time != boundary;
				time = forward ? 0.0f : length;
				if (ranges.size() == c_maxLapsPerFrame)
				{
					const float rest = std::fmod(remaining, length);
					time = forward ? rest : length - rest;
					break;
				}
			}
			if (time == length)
			{
				time = 0.0f;
			}
		}

		bool Holds(const Condition& condition, const ParameterValue& value)
		{
			switch (condition.mode)
			{
			case ConditionMode::True:
			case ConditionMode::Set:
				return std::get<bool>(value);
			case ConditionMode::False:
				return !std::get<bool>(value);
			case ConditionMode::Greater:
				return std::holds_alternative<int32_t>(value) ? std::get<int32_t>(value) > std::get<int32_t>(condition.threshold) :
					std::get<float>(value) > std::get<float>(condition.threshold);
			case ConditionMode::Less:
				return std::holds_alternative<int32_t>(value) ? std::get<int32_t>(value) < std::get<int32_t>(condition.threshold) :
					std::get<float>(value) < std::get<float>(condition.threshold);
			case ConditionMode::Equals:
				return std::get<int32_t>(value) == std::get<int32_t>(condition.threshold);
			case ConditionMode::NotEquals:
				return std::get<int32_t>(value) != std::get<int32_t>(condition.threshold);
			}
			return false;
		}
	}

	// Not in an unnamed namespace, so that Animator can name it as a friend.
	class KeyframeAnimation final : public AnimationModule
	{
	public:
		explicit KeyframeAnimation(std::filesystem::path assetRoot) : m_assetRoot(std::move(assetRoot)) {}

		LoadedClip LoadClip(std::string_view path) override
		{
			auto found = m_clips.find(path);
			if (found == m_clips.end())
			{
				Clip clip = Clip::LoadFile(Scene::AssetFilePath(m_assetRoot, path));
				found = m_clips.emplace(std::string(path), std::move(clip)).first;
			}
			return { found->first, &found->second };
		}

		const Controller& LoadController(std::string_view path) override
		{
			auto found = m_controllers.find(path);
			if (found == m_controllers.end())
			{
				Controller controller = Controller::LoadFile(Scene::AssetFilePath(m_assetRoot, path), *this);
				found = m_controllers.emplace(std::string(path), std::move(controller)).first;
			}
			return found->second;
		}

		const Meshes::Skeleton& LoadSkeleton(std::string_view path) override
		{
			auto found = m_skeletons.find(path);
			if (found == m_skeletons.end())
			{
				Meshes::Skeleton skeleton = Meshes::LoadMeshFile(Scene::AssetFilePath(m_assetRoot, path)).skeleton;
				found = m_skeletons.emplace(std::string(path), std::move(skeleton)).first;
			}
			return found->second;
		}

		// World adds and removes animators only in Start and OnDestroy, outside Animate, so the list stays as it is meanwhile.
		void Animate(float deltaSeconds) override
		{
			for (Animator* const animator : m_animators)
			{
				if (Scene::World::CanTick(*animator))
				{
					AnimateOne(*animator, deltaSeconds);
				}
			}
		}

		// The order of the animators, in which they play and send their events; the animators keep what they play.
		void SaveState(Json::Object& modules, const Scene::StateWriter& writer) const override
		{
			Json::Array animators;
			for (const Animator* const animator : m_animators)
			{
				animators.push_back(writer.Reference(animator));
			}
			Json::Object state;
			state.push_back({ "animators", std::move(animators) });
			modules.push_back({ std::string(c_stateName), std::move(state) });
		}

		std::function<void()> LoadState(const Json::Object& modules, const Scene::StateReader& reader) override
		{
			const Json::Value* const value = Scene::StateReader::Find(modules, c_stateName);
			const Json::Object empty;
			std::vector<Animator*> animators = reader.At(c_stateName).GetStartedList<Animator>(
				value != nullptr ? reader.Object(*value, c_stateName) : empty, "animators");
			return [this, animators = std::move(animators)]
				{
					assert(m_animators.empty() && "the animators of the levels that a load replaces are removed first");
					m_animators = animators;
				};
		}

	private:
		static constexpr std::string_view c_stateName = "animation";

		struct PendingEvent
		{
			const EventKey* key;
			std::string_view clipPath;
			float weight;
			std::string_view layer;
			std::string_view state;
		};

		void AddAnimator(Animator& animator) override
		{
			m_animators.push_back(&animator);
		}

		void RemoveAnimator(Animator& animator) override
		{
			std::erase(m_animators, &animator);
		}

		void AnimateOne(Animator& animator, float deltaSeconds)
		{
			const bool hasController = animator.m_controllerPlayback.controller != nullptr;
			const bool playing = hasController || !animator.m_clips.entries.empty();
			const float delta = deltaSeconds * animator.speed;
			if (playing && !std::isfinite(delta))
			{
				throw std::invalid_argument(std::format("The Animator of the game object \"{}\" cannot move its clips by the frame time {} s times "
					"its speed {}, which is not finite.", animator.GetGameObject().name, deltaSeconds, animator.speed));
			}

			// Also without clips, so that the IK constraints start from the bind pose and not from what they solved the frame before.
			SetSkeletons(animator.GetGameObject());

			// Cleared first, so that nothing is left of a frame that threw.
			m_pose.Clear();
			m_events.clear();
			m_result.clear();
			if (hasController)
			{
				AnimateController(animator, delta);
			}
			else if (playing)
			{
				AnimateClips(animator, delta);
			}
			if (GetInverseKinematics())
			{
				SolveConstraints(animator.GetGameObject(), deltaSeconds);
			}
			SendEvents(animator);
		}

		// The FootPlacement first, so that the others take the hips that it lowered, like a LookAtIK on the neck.
		static void SolveConstraints(Scene::GameObject& gameObject, float deltaSeconds)
		{
			FootPlacement* placement = nullptr;
			for (const std::unique_ptr<Scene::Component>& component : gameObject.GetComponents())
			{
				FootPlacement* const found = dynamic_cast<FootPlacement*>(component.get());
				if (found != nullptr && Solves(*found))
				{
					if (placement != nullptr)
					{
						throw std::logic_error(std::format("The game object \"{}\" has more than one FootPlacement, which would place its feet "
							"twice.", gameObject.name));
					}
					placement = found;
				}
			}
			if (placement != nullptr)
			{
				placement->Solve(deltaSeconds);
			}
			for (const std::unique_ptr<Scene::Component>& component : gameObject.GetComponents())
			{
				IKConstraint* const constraint = dynamic_cast<IKConstraint*>(component.get());
				if (constraint != nullptr && component.get() != placement && Solves(*component))
				{
					constraint->Solve(deltaSeconds);
				}
			}
		}

		static bool Solves(const Scene::Component& component)
		{
			return component.HasStarted() && Scene::World::CanTick(component);
		}

		// Sets the joints of each SkinnedMeshRenderer to the bind pose, so that a joint that no track animates in the frame has it,
		// after taking the skeleton of a mesh path that changed.
		// shortcut: walks the game objects below each Animator every frame to find the renderers; let them register with the module
		// when animators have large hierarchies.
		void SetSkeletons(Scene::GameObject& gameObject)
		{
			if (Scene::SkinnedMeshRenderer* const renderer = gameObject.GetComponent<Scene::SkinnedMeshRenderer>(); renderer != nullptr)
			{
				renderer->poses.clear();
				if (renderer->poseMesh != renderer->mesh || renderer->skeleton == nullptr)
				{
					renderer->skeleton = nullptr;
					renderer->poseMesh.clear();
					if (!renderer->mesh.empty())
					{
						renderer->skeleton = &LoadSkeleton(renderer->mesh);
						renderer->poseMesh = renderer->mesh;
					}
				}
				if (renderer->skeleton != nullptr)
				{
					for (const Meshes::Joint& joint : renderer->skeleton->joints)
					{
						renderer->poses.push_back(joint.bind);
					}
				}
			}
			for (Scene::Transform* const child : gameObject.transform.GetChildren())
			{
				SetSkeletons(child->GetGameObject());
			}
		}

		void AnimateClips(Animator& animator, float delta)
		{
			Fade<Animator::Playing>& clips = animator.m_clips;
			clips.Advance(std::abs(delta));
			for (size_t i = 0; i < clips.entries.size(); i++)
			{
				const float weight = clips.GetWeight(i);
				if (!(weight >= c_minWeight))
				{
					continue;
				}
				Animator::Playing& playing = clips.entries[i];
				const Clip& clip = *playing.clip.clip;
				m_ranges.clear();
				Advance(playing.time, playing.firstEvaluation, delta, clip.GetLength(), clip.IsLooping(), m_ranges);
				FindEvents(playing.clip, m_ranges, weight, {}, {});
				for (const std::unique_ptr<Track>& track : clip.GetTracks())
				{
					track->Sample(playing.time, weight, animator.GetGameObject(), m_pose);
				}
			}
			m_pose.Apply();
		}

		// Each layer plays its states into the pose, which then goes onto the result of the layers below it.
		void AnimateController(Animator& animator, float delta)
		{
			Animator::ControllerPlayback& playback = animator.m_controllerPlayback;
			const std::span<const ControllerLayer> layers = playback.controller->GetLayers();
			for (size_t i = 0; i < layers.size(); i++)
			{
				const ControllerLayer& layer = layers[i];
				Animator::LayerPlayback& layerPlayback = playback.layers[i];
				Fade<Animator::PlayingState>& states = layerPlayback.states;
				// shortcut: a transition or a crossfade is not interrupted by the transitions of the layer; let transitions interrupt
				// it, like the interruption sources of Unity, when a state machine needs to react before a crossfade ends.
				if (states.entries.size() == 1)
				{
					TakeTransition(layer, states, playback.parameters);
				}
				states.Advance(std::abs(delta));

				const float layerWeight = i == 0 ? 1.0f : layerPlayback.weight;
				for (size_t j = 0; j < states.entries.size(); j++)
				{
					const float weight = states.GetWeight(j);
					if (weight >= c_minWeight)
					{
						PlayState(animator, layer, states.entries[j], weight, layerWeight, delta, playback.parameters);
					}
				}
				if (layerWeight >= c_minWeight)
				{
					m_pose.Blend(m_layerValues);
					CombineLayer(m_result, m_layerValues, layer.blending, layerWeight, m_combined);
					std::swap(m_result, m_combined);
				}
			}
			WritePose(m_result);
		}

		// Takes the first transition that passes, those from Any State before those of the state, each in the order of the data.
		static void TakeTransition(const ControllerLayer& layer, Fade<Animator::PlayingState>& states, std::vector<ParameterValue>& parameters)
		{
			const Animator::PlayingState& current = states.entries.back();
			const auto passes = [&](const Transition& transition)
			{
				return (!transition.exitTime || current.normalizedTime >= *transition.exitTime) &&
					std::ranges::all_of(transition.conditions, [&](const Condition& condition) { return Holds(condition, parameters[condition.parameter]); });
			};
			const Transition* chosen = nullptr;
			for (const Transition& transition : layer.anyStateTransitions)
			{
				if ((transition.destination != current.state || transition.canTransitionToSelf) && passes(transition))
				{
					chosen = &transition;
					break;
				}
			}
			if (chosen == nullptr)
			{
				const std::vector<Transition>& transitions = layer.states[current.state].transitions;
				const auto found = std::ranges::find_if(transitions, passes);
				chosen = found == transitions.end() ? nullptr : &*found;
			}
			if (chosen == nullptr)
			{
				return;
			}

			for (const Condition& condition : chosen->conditions)
			{
				if (condition.mode == ConditionMode::Set)
				{
					parameters[condition.parameter] = false;
				}
			}
			const Animator::PlayingState destination = { chosen->destination, 0.0f, 0.0, 0.0f, true };
			if (chosen->duration == 0.0f)
			{
				states.Play(destination);
			}
			else
			{
				states.CrossFade(destination, chosen->duration);
			}
		}

		// Moves the normalized time of the state, which its clips share, sends the events of its clips and adds their values to
		// the pose with its weight in the layer times their weights in the state.
		void PlayState(Animator& animator, const ControllerLayer& layer, Animator::PlayingState& playing, float weight, float layerWeight,
			float delta, const std::vector<ParameterValue>& parameters)
		{
			const State& state = layer.states[playing.state];
			BlendChild single = {};
			std::span<const BlendChild> children;
			if (const LoadedClip* const clip = std::get_if<LoadedClip>(&state.motion))
			{
				single = { *clip, { 0.0f, 0.0f } };
				children = { &single, 1 };
				m_childWeights.assign(1, 1.0f);
			}
			else
			{
				const BlendTree& tree = std::get<BlendTree>(state.motion);
				children = tree.children;
				m_childWeights.resize(children.size());
				const float x = std::get<float>(parameters[tree.parameters[0]]);
				if (tree.type == BlendTreeType::Simple1D)
				{
					BlendWeights1D(children, x, m_childWeights);
				}
				else
				{
					BlendWeights2D(children, { x, std::get<float>(parameters[tree.parameters[1]]) }, m_childWeights);
				}
			}

			float length = 0.0f;
			for (size_t i = 0; i < children.size(); i++)
			{
				length += m_childWeights[i] * children[i].clip.clip->GetLength();
			}
			const bool looping = children[0].clip.clip->IsLooping();
			const float stateDelta = delta * state.speed;
			// A state of length 0 does not loop, so moving it by a whole length in the direction of play reaches its end.
			const float normalizedDelta = length > 0.0f ? stateDelta / length : stateDelta > 0.0f ? c_normalizedLength :
				stateDelta < 0.0f ? -c_normalizedLength : 0.0f;
			if (!std::isfinite(normalizedDelta))
			{
				throw std::invalid_argument(std::format("The Animator of the game object \"{}\" cannot move the state \"{}\" of the layer \"{}\" by {} s "
					"times its speed {} over its length {} s, which is not finite.", animator.GetGameObject().name, state.name, layer.name, delta,
					state.speed, length));
			}
			m_ranges.clear();
			Advance(playing.time, playing.firstEvaluation, normalizedDelta, c_normalizedLength, looping, m_ranges);
			playing.normalizedTime += normalizedDelta;

			for (size_t i = 0; i < children.size(); i++)
			{
				const float childWeight = weight * m_childWeights[i];
				if (!(childWeight >= c_minWeight))
				{
					continue;
				}
				const LoadedClip& loaded = children[i].clip;
				const float clipLength = loaded.clip->GetLength();
				const float eventWeight = childWeight * layerWeight;
				if (eventWeight >= c_minWeight)
				{
					m_childRanges.clear();
					for (const TimeRange& range : m_ranges)
					{
						m_childRanges.push_back({ range.from * clipLength, range.to * clipLength, range.includeFrom });
					}
					FindEvents(loaded, m_childRanges, eventWeight, layer.name, state.name);
				}
				if (layerWeight >= c_minWeight)
				{
					SampleClip(*loaded.clip, playing.time * clipLength, childWeight, layer, animator.GetGameObject());
				}
			}
		}

		// Adds the values of the tracks that the mask of the layer covers, as differences from those at 0 s for an additive layer.
		void SampleClip(const Clip& clip, float seconds, float weight, const ControllerLayer& layer, Scene::GameObject& root)
		{
			for (const std::unique_ptr<Track>& track : clip.GetTracks())
			{
				if (!MaskCovers(layer.mask, track->GetTarget()))
				{
					continue;
				}
				const size_t first = m_pose.GetSize();
				track->Sample(seconds, weight, root, m_pose);
				if (layer.blending == LayerBlending::Additive && m_pose.GetSize() > first)
				{
					// For a curve, the value at 0 s is that of its first key.
					m_reference.Clear();
					track->Sample(0.0f, weight, root, m_reference);
					m_pose.Subtract(first, m_reference);
				}
			}
		}

		void FindEvents(const LoadedClip& clip, std::span<const TimeRange> ranges, float weight, std::string_view layer, std::string_view state)
		{
			const auto earlier = [](const EventKey* a, const EventKey* b) { return a->time < b->time; };
			const auto add = [&](const EventKey* key) { m_events.push_back({ key, clip.path, weight, layer, state }); };
			for (const TimeRange& range : ranges)
			{
				m_found.clear();
				for (const std::unique_ptr<Track>& track : clip.clip->GetTracks())
				{
					track->FindEvents(range, m_found);
				}
				// Each track adds its events in order, so inserting each after the earlier and equal ones orders them by time and,
				// at the same time, by track, without the allocation of std::stable_sort.
				for (auto key = m_found.begin(); key != m_found.end(); ++key)
				{
					std::rotate(std::upper_bound(m_found.begin(), key, *key, earlier), key, std::next(key));
				}
				if (range.to < range.from)
				{
					std::for_each(m_found.rbegin(), m_found.rend(), add);
				}
				else
				{
					std::ranges::for_each(m_found, add);
				}
			}
		}

		void SendEvents(Animator& animator)
		{
			for (const PendingEvent& event : m_events)
			{
				// Gathered before the first call, so that a listener that adds components does not change the list being walked.
				m_listeners.clear();
				for (const std::unique_ptr<Scene::Component>& component : animator.GetGameObject().GetComponents())
				{
					if (AnimationEventListener* const listener = dynamic_cast<AnimationEventListener*>(component.get()))
					{
						m_listeners.push_back({ component.get(), listener });
					}
				}
				for (const auto& [component, listener] : m_listeners)
				{
					// Checked at each call, because a listener can deactivate or destroy the game object, the animator or another listener.
					if (component->HasStarted() && Scene::World::CanTick(*component) && Scene::World::CanTick(animator))
					{
						listener->OnAnimationEvent({ *event.key, event.clipPath, event.weight, event.layer, event.state });
					}
				}
			}
		}

		std::filesystem::path m_assetRoot;
		std::map<std::string, Clip, std::less<>> m_clips;	// By asset path. LoadedClip holds the key and the clip, whose nodes stay put.
		std::map<std::string, Controller, std::less<>> m_controllers;	// By asset path. They hold clips, so they go first.
		std::map<std::string, Meshes::Skeleton, std::less<>> m_skeletons;	// By asset path. Components hold pointers to them.
		std::vector<Animator*> m_animators;	// In the order they started.

		// Lists of one animator in a frame, kept so that their memory is reused.
		Pose m_pose;
		Pose m_reference;
		std::vector<PoseValue> m_layerValues;
		std::vector<PoseValue> m_result;
		std::vector<PoseValue> m_combined;
		std::vector<float> m_childWeights;
		std::vector<TimeRange> m_ranges;
		std::vector<TimeRange> m_childRanges;
		std::vector<const EventKey*> m_found;
		std::vector<PendingEvent> m_events;
		std::vector<std::pair<Scene::Component*, AnimationEventListener*>> m_listeners;
	};

	std::unique_ptr<AnimationModule> CreateKeyframeAnimationModule(std::filesystem::path assetRoot)
	{
		return std::make_unique<KeyframeAnimation>(std::move(assetRoot));
	}
}
