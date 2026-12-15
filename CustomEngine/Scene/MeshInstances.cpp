#include "MeshInstances.h"

#include "GameObject.h"

#include <format>
#include <limits>
#include <stdexcept>

namespace Scene
{
	uint32_t MeshInstances::GetCount() const
	{
		if (positions.size() != rotations.size() || positions.size() != scales.size() ||
			positions.size() > std::numeric_limits<uint32_t>::max())
		{
			throw std::logic_error(std::format("The MeshInstances of the game object \"{}\" has {} positions, {} rotations and {} scales "
				"instead of as many of each.", GetGameObject().name, positions.size(), rotations.size(), scales.size()));
		}
		return static_cast<uint32_t>(positions.size());
	}

	Math::Matrix4x4 MeshInstances::GetLocalMatrix(uint32_t index) const
	{
		return Math::Scaling(scales[index]) * Math::ToMatrix(rotations[index]) * Math::Translation(positions[index]);
	}
}
