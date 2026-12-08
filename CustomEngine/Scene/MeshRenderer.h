#pragma once

#include "Component.h"

#include <string>

namespace Scene
{
	// Draws a mesh with the world matrix of its game object: the mesh file (Meshes\MeshFile.h) at the asset path `mesh`, or while
	// the path is empty the cube, 1 unit wide around the origin. The graphics module throws std::runtime_error for a mesh file that
	// cannot be loaded.
	CLASS()
	class MeshRenderer : public Component
	{
		GENERATED_BODY()
	public:
		PROPERTY() std::string mesh;	// Like "Meshes/Pedestal.mesh", which the build converts from Assets\Meshes\Pedestal.gltf.
	};
}
