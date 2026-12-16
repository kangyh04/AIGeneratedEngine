#pragma once

#include "..\..\Meshes\Skeleton.h"
#include "..\..\Scene\Module.h"

#include <cstddef>
#include <filesystem>
#include <memory>
#include <string_view>

namespace Animation
{
	class Animator;
	class Clip;
	class Controller;

	// A looping clip sends the events of at most this many passes over it in a frame. Its time still moves on fully, so that a
	// slow frame does not send a burst of events.
	constexpr size_t c_maxLapsPerFrame = 4;

	// A crossfade of an Animator (Fade.h) keeps at most this many clips or states of a layer playing. Past it, the one with the
	// smallest weight stops.
	constexpr size_t c_maxCrossFadeClips = 4;

	// A clip that the module loaded, and its asset path. Both live as long as the module.
	struct LoadedClip
	{
		std::string_view path;
		const Clip* clip;
	};

	// The animation of a world, as its components see it: World::GetModule<Animation::AnimationModule>(). In Animate, after the
	// updates of the DuringPhysics group, it plays each Animator that World would update (Scene::World::CanTick), in the order
	// they started: it sets the skeletons of the Scene::SkinnedMeshRenderer components of its game object and the ones below it
	// and their poses to the bind pose (SkinnedMeshRenderer.h), takes the transitions of its controller, moves the time of its clips
	// and writes the pose they give, solves the IK constraints of its game object (InverseKinematics.h) and then sends the events of
	// the clips (AnimationEventListener.h). The same world with the same frame times gives the same results.
	class AnimationModule : public Scene::Module
	{
	public:
		// Whether Animate solves the IK constraints, true at first. A snapshot of the world does not keep it.
		void SetInverseKinematics(bool enabled) { m_inverseKinematics = enabled; }
		bool GetInverseKinematics() const { return m_inverseKinematics; }

		// The clip at the asset path (Scene::AssetFilePath) below the asset root of the module, loaded once and then shared.
		// Throws std::runtime_error for a path that Scene::AssetFilePath rejects, a file that cannot be read, or data that
		// Clip::Load rejects.
		virtual LoadedClip LoadClip(std::string_view path) = 0;

		// The animator controller at the asset path, loaded once with its clips and then shared; it lives as long as the module.
		// Throws std::runtime_error like LoadClip, with Controller::Load for the data.
		virtual const Controller& LoadController(std::string_view path) = 0;

		// The skeleton of the mesh file at the asset path, loaded once and then shared; it lives as long as the module and has no
		// joints for a static mesh. Throws std::runtime_error like LoadClip, with Meshes::LoadMeshFile for the file.
		virtual const Meshes::Skeleton& LoadSkeleton(std::string_view path) = 0;

	private:
		friend class Animator;

		// From Start and OnDestroy of the animators.
		virtual void AddAnimator(Animator& animator) = 0;
		virtual void RemoveAnimator(Animator& animator) = 0;

		bool m_inverseKinematics = true;
	};

	// Plays clips of keyframes and events (Clip.h) whose files are below the folder assetRoot.
	std::unique_ptr<AnimationModule> CreateKeyframeAnimationModule(std::filesystem::path assetRoot);
}
