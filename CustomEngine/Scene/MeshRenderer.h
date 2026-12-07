#pragma once

#include "Component.h"

namespace Scene
{
	// Draws a mesh with the world matrix of its game object.
	// shortcut: every MeshRenderer draws the cube, the only mesh there is; give it the mesh to draw when there is a second one.
	CLASS()
	class MeshRenderer : public Component
	{
		GENERATED_BODY()
	};
}
