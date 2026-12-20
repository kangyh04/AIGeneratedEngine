#pragma once

#include "Component.h"
#include "..\Math\Vector.h"

#include <string>

namespace Scene
{
	// Draws a mesh with the world matrix of its game object: the mesh file (Meshes\MeshFile.h) at the asset path `mesh`, or while
	// the path is empty the cube, 1 unit wide around the origin. The graphics module throws std::runtime_error for a mesh file that
	// cannot be loaded and for an emissive color that is not finite and at least 0.
	CLASS()
	class MeshRenderer : public Component
	{
		GENERATED_BODY()
	public:
		PROPERTY() std::string mesh;	// Like "Meshes/Pedestal.mesh", which the build converts from Assets\Meshes\Pedestal.gltf.
		// Linear, also above 1. Adds to the emissive color of each material of the mesh, which the emissive texture then multiplies,
		// and to that of the cube, which is 0. All objects of a MeshInstances have it.
		PROPERTY() Math::Vector3 emissive = { 0.0f, 0.0f, 0.0f };
	};
}
