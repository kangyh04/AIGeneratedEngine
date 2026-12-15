// A reflected class for the tests of array properties: a std::vector of each type that an array can hold.
#pragma once

#include "Shapes.h"

#include <vector>

namespace Game::Testing
{
	CLASS()
	class Arrays : public Shape
	{
		GENERATED_BODY()
	public:
		PROPERTY() std::vector<bool> flags = { true, false };
		PROPERTY() std::vector<int32_t> signedNumbers = { -1, 2 };
		PROPERTY() std::vector<uint32_t> unsignedNumbers;
		PROPERTY() std::vector<float> scalars = { 0.5f };
		PROPERTY() std::vector<Math::Vector2> uvs;
		PROPERTY() std::vector<Math::Vector3> positions = { { 1.0f, 2.0f, 3.0f }, { 4.0f, 5.0f, 6.0f } };
		PROPERTY() std::vector<Math::Vector4> colors;
		PROPERTY() std::vector<Math::Quaternion> rotations;
		PROPERTY() std::vector< std::string > labels = { "a", "b", "c" };
	};
}
