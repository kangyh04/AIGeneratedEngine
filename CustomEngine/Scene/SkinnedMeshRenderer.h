#pragma once

#include "Component.h"

#include "..\Meshes\Skeleton.h"

#include <string>
#include <vector>

namespace Scene
{
	// Draws a skinned mesh with the world matrix of its game object: the mesh file (Meshes\MeshFile.h) with a skeleton at the asset
	// path `mesh`, nothing while the path is empty. Its joints are not game objects: skeleton tracks (Plugins\Animation\Tracks.h)
	// animate them by name, and a joint that no track animates in a frame has its bind pose. The graphics module throws
	// std::runtime_error for a mesh file that cannot be loaded or has no skeleton.
	CLASS()
	class SkinnedMeshRenderer : public Component
	{
		GENERATED_BODY()
	public:
		PROPERTY() std::string mesh;	// Like "Meshes/Fox/Fox.mesh", which the build converts from Assets\Meshes\Fox\Fox.gltf.
		PROPERTY() bool castShadows = true;	// Whether the mesh is drawn into shadow maps.

		// Not saved in levels. The animation module sets them for the game objects below an Animator before it plays its clips:
		// `poseMesh` is the mesh path whose skeleton `skeleton` is, which the module owns, and `poses` the local pose of each of its
		// joints in its order, set to the bind pose in every frame before the clips play. The graphics module draws the bind pose
		// while they do not belong to `mesh`.
		std::string poseMesh;
		const Meshes::Skeleton* skeleton = nullptr;
		std::vector<Meshes::JointPose> poses;
	};
}
