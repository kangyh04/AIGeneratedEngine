#include "Animator.h"

#include "Clip.h"

#include "..\..\Scene\World.h"
#include "..\..\Scene\WorldSnapshot.h"

#include <algorithm>
#include <array>
#include <cfloat>
#include <cmath>
#include <format>
#include <stdexcept>

namespace Animation
{
	namespace
	{
		constexpr std::array<std::string_view, 4> c_parameterTypeNames = { "bool", "int", "float", "trigger" };

		void CheckCrossFadeSeconds(float seconds)
		{
			if (!(seconds >= 0.0f && seconds <= FLT_MAX))
			{
				throw std::invalid_argument(std::format("A crossfade cannot take {} s, which is not a finite time from 0.", seconds));
			}
		}
	}

	void Animator::Start()
	{
		AnimationModule& animation = GetModule();
		if (!controller.empty())
		{
			UseController();
		}
		animation.AddAnimator(*this);
		m_animation = &animation;
	}

	// The world calls it also when Start threw before the animator was added.
	void Animator::OnDestroy()
	{
		if (m_animation != nullptr)
		{
			m_animation->RemoveAnimator(*this);
			m_animation = nullptr;
		}
	}

	void Animator::Play(std::string_view clipPath)
	{
		RejectController();
		m_clips.Play({ GetModule().LoadClip(clipPath), 0.0f, 1.0f, true });
	}

	void Animator::CrossFade(std::string_view clipPath, float seconds)
	{
		RejectController();
		CheckCrossFadeSeconds(seconds);
		if (seconds == 0.0f || m_clips.entries.empty())
		{
			Play(clipPath);
			return;
		}
		m_clips.CrossFade({ GetModule().LoadClip(clipPath), 0.0f, 0.0f, true }, seconds);
	}

	std::string_view Animator::GetClipPath() const
	{
		RejectController();
		return m_clips.entries.empty() ? std::string_view() : m_clips.entries.back().clip.path;
	}

	float Animator::GetTime() const
	{
		RejectController();
		if (m_clips.entries.empty())
		{
			ThrowNothingPlays();
		}
		return m_clips.entries.back().time;
	}

	void Animator::SetTime(float seconds)
	{
		RejectController();
		if (m_clips.entries.empty())
		{
			ThrowNothingPlays();
		}
		Playing& playing = m_clips.entries.back();
		const Clip& clip = *playing.clip.clip;
		if (!(seconds >= 0.0f && seconds <= clip.GetLength()))
		{
			throw std::invalid_argument(std::format("The clip \"{}\" has no time {} s: it is {} s long.", playing.clip.path, seconds, clip.GetLength()));
		}
		// The end of a looping clip is its start.
		playing.time = clip.IsLooping() && seconds == clip.GetLength() ? 0.0f : seconds;
		playing.firstEvaluation = true;
	}

	void Animator::SetBool(std::string_view name, bool value)
	{
		FindParameter(name, ParameterType::Bool) = value;
	}

	void Animator::SetInteger(std::string_view name, int32_t value)
	{
		FindParameter(name, ParameterType::Int) = value;
	}

	void Animator::SetFloat(std::string_view name, float value)
	{
		ParameterValue& parameter = FindParameter(name, ParameterType::Float);
		if (!std::isfinite(value))
		{
			throw std::invalid_argument(std::format("The float parameter \"{}\" cannot take {}, which is not finite.", name, value));
		}
		parameter = value;
	}

	void Animator::SetTrigger(std::string_view name)
	{
		FindParameter(name, ParameterType::Trigger) = true;
	}

	void Animator::ResetTrigger(std::string_view name)
	{
		FindParameter(name, ParameterType::Trigger) = false;
	}

	bool Animator::GetBool(std::string_view name) const
	{
		return std::get<bool>(FindParameter(name, ParameterType::Bool));
	}

	int32_t Animator::GetInteger(std::string_view name) const
	{
		return std::get<int32_t>(FindParameter(name, ParameterType::Int));
	}

	float Animator::GetFloat(std::string_view name) const
	{
		return std::get<float>(FindParameter(name, ParameterType::Float));
	}

	bool Animator::GetTrigger(std::string_view name) const
	{
		return std::get<bool>(FindParameter(name, ParameterType::Trigger));
	}

	void Animator::PlayState(std::string_view stateName, size_t layer)
	{
		const PlayingState state = StartState(stateName, layer);
		FindLayer(layer).states.Play(state);
	}

	void Animator::CrossFadeState(std::string_view stateName, float seconds, size_t layer)
	{
		const PlayingState state = StartState(stateName, layer);
		CheckCrossFadeSeconds(seconds);
		Fade<PlayingState>& states = FindLayer(layer).states;
		if (seconds == 0.0f)
		{
			states.Play(state);
			return;
		}
		states.CrossFade(state, seconds);
	}

	void Animator::SetLayerWeight(size_t layer, float weight)
	{
		LayerPlayback& playback = FindLayer(layer);
		if (!(weight >= 0.0f && weight <= 1.0f))
		{
			throw std::invalid_argument(std::format("A layer cannot have the weight {}, which is not from 0 to 1.", weight));
		}
		playback.weight = weight;
	}

	float Animator::GetLayerWeight(size_t layer) const
	{
		return FindLayer(layer).weight;
	}

	std::string_view Animator::GetStateName(size_t layer) const
	{
		const LayerPlayback& playback = FindLayer(layer);
		return m_controllerPlayback.controller->GetLayers()[layer].states[playback.states.entries.back().state].name;
	}

	float Animator::GetNormalizedTime(size_t layer) const
	{
		return static_cast<float>(FindLayer(layer).states.entries.back().normalizedTime);
	}

	AnimationModule& Animator::GetModule() const
	{
		return GetGameObject().GetLevel().GetWorld().GetModule<AnimationModule>();
	}

	void Animator::ThrowNothingPlays() const
	{
		throw std::logic_error(std::format("The Animator of the game object \"{}\" plays no clip: Play or CrossFade has not chosen one.",
			GetGameObject().name));
	}

	void Animator::RejectController() const
	{
		if (!controller.empty() || m_controllerPlayback.controller != nullptr)
		{
			throw std::logic_error(std::format("The Animator of the game object \"{}\" plays the controller \"{}\", so it plays no clips of its own.",
				GetGameObject().name, controller));
		}
	}

	Animator::ControllerPlayback& Animator::UseController() const
	{
		ControllerPlayback& playback = m_controllerPlayback;
		if (playback.controller != nullptr)
		{
			return playback;
		}
		if (controller.empty())
		{
			throw std::logic_error(std::format("The Animator of the game object \"{}\" has no controller.", GetGameObject().name));
		}
		const Controller& loaded = GetModule().LoadController(controller);
		playback.path = controller;
		playback.parameters.clear();
		for (const Parameter& parameter : loaded.GetParameters())
		{
			playback.parameters.push_back(parameter.initialValue);
		}
		playback.layers.clear();
		for (const ControllerLayer& layer : loaded.GetLayers())
		{
			LayerPlayback& layerPlayback = playback.layers.emplace_back();
			layerPlayback.states.Play({ layer.defaultState, 0.0f, 0.0, 1.0f, true });
			layerPlayback.weight = layer.weight;
		}
		playback.controller = &loaded;
		return playback;
	}

	ParameterValue& Animator::FindParameter(std::string_view name, ParameterType type) const
	{
		ControllerPlayback& playback = UseController();
		const std::span<const Parameter> parameters = playback.controller->GetParameters();
		const auto found = std::ranges::find(parameters, name, &Parameter::name);
		if (found == parameters.end())
		{
			throw std::invalid_argument(std::format("The controller \"{}\" has no parameter \"{}\".", controller, name));
		}
		if (found->type != type)
		{
			throw std::invalid_argument(std::format("The parameter \"{}\" of the controller \"{}\" is a {}, not a {}.", name, controller,
				c_parameterTypeNames[static_cast<size_t>(found->type)], c_parameterTypeNames[static_cast<size_t>(type)]));
		}
		return playback.parameters[static_cast<size_t>(found - parameters.begin())];
	}

	Animator::LayerPlayback& Animator::FindLayer(size_t layer) const
	{
		ControllerPlayback& playback = UseController();
		if (layer >= playback.layers.size())
		{
			throw std::invalid_argument(std::format("The controller \"{}\" has {} layers, so none at the index {}.", controller,
				playback.layers.size(), layer));
		}
		return playback.layers[layer];
	}

	Animator::PlayingState Animator::StartState(std::string_view stateName, size_t layer) const
	{
		FindLayer(layer);
		const ControllerLayer& layerData = m_controllerPlayback.controller->GetLayers()[layer];
		const auto found = std::ranges::find(layerData.states, stateName, &State::name);
		if (found == layerData.states.end())
		{
			throw std::invalid_argument(std::format("The layer \"{}\" of the controller \"{}\" has no state \"{}\".", layerData.name, controller,
				stateName));
		}
		return { static_cast<size_t>(found - layerData.states.begin()), 0.0f, 0.0, 1.0f, true };
	}
}

namespace Animation
{
	namespace
	{
		template <typename TEntry, typename TWrite>
		Json::Object WriteFade(const Fade<TEntry>& fade, TWrite writeEntry)
		{
			Json::Array entries;
			for (const TEntry& entry : fade.entries)
			{
				Json::Object written = writeEntry(entry);
				written.push_back({ "startWeight", entry.startWeight });
				written.push_back({ "firstEvaluation", entry.firstEvaluation });
				entries.push_back(std::move(written));
			}
			Json::Object object;
			object.push_back({ "entries", std::move(entries) });
			object.push_back({ "seconds", fade.seconds });
			object.push_back({ "elapsed", fade.elapsed });
			return object;
		}

		// Whether each entry fits (readEntry), into the fade, which a crossfade with more than one entry needs.
		template <typename TEntry, typename TRead>
		bool ReadFade(const Json::Object& object, const Scene::StateReader& reader, Fade<TEntry>& fade, TRead readEntry)
		{
			const Json::Array& entries = reader.GetArray(object, "entries");
			if (entries.size() > c_maxCrossFadeClips)
			{
				reader.Fail(std::format("there are {} entries, more than {}", entries.size(), c_maxCrossFadeClips));
			}
			fade.entries.clear();
			for (size_t i = 0; i < entries.size(); i++)
			{
				const Scene::StateReader at = reader.At(std::format("entries[{}]", i));
				const Json::Object& entry = at.Object(entries[i], "entry");
				std::optional<TEntry> read = readEntry(entry, at);
				if (!read)
				{
					return false;
				}
				read->startWeight = at.GetNumber<float>(entry, "startWeight");
				read->firstEvaluation = at.GetBool(entry, "firstEvaluation");
				fade.entries.push_back(*read);
			}
			fade.seconds = reader.GetNumber<float>(object, "seconds");
			fade.elapsed = reader.GetNumber<float>(object, "elapsed");
			if (fade.entries.size() > 1 && !(fade.seconds > 0.0f))
			{
				reader.Fail(std::format("a crossfade takes {} s instead of more than 0", fade.seconds));
			}
			return true;
		}
	}

	void Animator::SaveState(Json::Object& state, const Scene::StateWriter&) const
	{
		state.push_back({ "clips", WriteFade(m_clips, [](const Playing& playing)
			{
				Json::Object entry;
				entry.push_back({ "path", std::string(playing.clip.path) });
				entry.push_back({ "time", playing.time });
				return entry;
			}) });

		const ControllerPlayback& playback = m_controllerPlayback;
		if (playback.controller == nullptr)
		{
			state.push_back({ "controller", nullptr });
			return;
		}
		Json::Array parameters;
		for (const ParameterValue& parameter : playback.parameters)
		{
			parameters.push_back(std::visit([](auto value) { return Json::Value(value); }, parameter));
		}
		Json::Array layers;
		for (const LayerPlayback& layer : playback.layers)
		{
			Json::Object entry;
			entry.push_back({ "weight", layer.weight });
			entry.push_back({ "states", WriteFade(layer.states, [](const PlayingState& playing)
				{
					Json::Object written;
					written.push_back({ "state", playing.state });
					written.push_back({ "time", playing.time });
					written.push_back({ "normalizedTime", playing.normalizedTime });
					return written;
				}) });
			layers.push_back(std::move(entry));
		}
		Json::Object controllerState;
		controllerState.push_back({ "path", playback.path });
		controllerState.push_back({ "fingerprint", playback.controller->GetFingerprint() });
		controllerState.push_back({ "parameters", std::move(parameters) });
		controllerState.push_back({ "layers", std::move(layers) });
		state.push_back({ "controller", std::move(controllerState) });
	}

	void Animator::LoadState(const Json::Object& state, const Scene::StateReader& reader)
	{
		m_animation = HasStarted() ? &GetModule() : nullptr;
		if (state.empty())
		{
			Restart();
			return;
		}
		m_clips = {};
		m_controllerPlayback = {};
		const Json::Value& playback = reader.Get(state, "controller");
		const bool fits = LoadClips(reader.GetChild(state, "clips"), reader.At("clips")) &&
			(playback.IsNull() || LoadController(reader.Object(playback, "controller"), reader.At("controller")));
		if (!fits)
		{
			Restart();
		}
	}

	void Animator::Restart()
	{
		m_clips = {};
		m_controllerPlayback = {};
		if (HasStarted() && !controller.empty())
		{
			UseController();
		}
	}

	bool Animator::LoadClips(const Json::Object& clips, const Scene::StateReader& reader)
	{
		return ReadFade(clips, reader, m_clips, [this](const Json::Object& entry, const Scene::StateReader& at) -> std::optional<Playing>
			{
				const LoadedClip loaded = GetModule().LoadClip(at.GetString(entry, "path"));
				const float time = at.GetNumber<float>(entry, "time");
				const float length = loaded.clip->GetLength();
				if (!(time >= 0.0f && (loaded.clip->IsLooping() ? time < length : time <= length)))
				{
					return std::nullopt;
				}
				return Playing{ loaded, time, 0.0f, false };
			});
	}

	bool Animator::LoadController(const Json::Object& state, const Scene::StateReader& reader)
	{
		const std::string& path = reader.GetString(state, "path");
		const Controller& loaded = GetModule().LoadController(path);
		if (reader.GetNumber<uint64_t>(state, "fingerprint") != loaded.GetFingerprint())
		{
			return false;
		}
		ControllerPlayback& playback = m_controllerPlayback;
		const std::span<const Parameter> parameters = loaded.GetParameters();
		const Json::Array& values = reader.Array(reader.Get(state, "parameters"), parameters.size(), "parameters");
		for (size_t i = 0; i < parameters.size(); i++)
		{
			switch (parameters[i].type)
			{
			case ParameterType::Bool:
			case ParameterType::Trigger:
				playback.parameters.push_back(reader.Bool(values[i], parameters[i].name));
				break;
			case ParameterType::Int:
				playback.parameters.push_back(reader.Number<int32_t>(values[i], parameters[i].name));
				break;
			case ParameterType::Float:
				playback.parameters.push_back(reader.Number<float>(values[i], parameters[i].name));
				break;
			}
		}
		const std::span<const ControllerLayer> layers = loaded.GetLayers();
		const Json::Array& layerStates = reader.Array(reader.Get(state, "layers"), layers.size(), "layers");
		for (size_t i = 0; i < layers.size(); i++)
		{
			const Scene::StateReader at = reader.At(std::format("layers[{}]", i));
			const Json::Object& entry = at.Object(layerStates[i], "layer");
			LayerPlayback& layer = playback.layers.emplace_back();
			layer.weight = at.GetNumber<float>(entry, "weight");
			if (!(layer.weight >= 0.0f && layer.weight <= 1.0f))
			{
				at.Fail(std::format("the weight is {} instead of from 0 to 1", layer.weight));
			}
			const size_t stateCount = layers[i].states.size();
			ReadFade(at.GetChild(entry, "states"), at.At("states"), layer.states,
				[stateCount](const Json::Object& playing, const Scene::StateReader& stateReader) -> std::optional<PlayingState>
				{
					const size_t index = stateReader.GetNumber<size_t>(playing, "state");
					if (index >= stateCount)
					{
						stateReader.Fail(std::format("the state {} is not one of the {} of the layer", index, stateCount));
					}
					return PlayingState{ index, stateReader.GetNumber<float>(playing, "time"), stateReader.GetNumber<double>(playing, "normalizedTime"),
						0.0f, false };
				});
			if (layer.states.entries.empty())
			{
				at.Fail("the layer plays no state");
			}
		}
		playback.path = path;
		playback.controller = &loaded;
		return true;
	}
}
