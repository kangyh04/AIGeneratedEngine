// Reflected classes for the tests of the generated code: every property type, a pointer to a class of another header, a
// grandparent, a class with STATE() members, and a class in the global namespace without properties or a default constructor.
#pragma once

#include "Shapes.h"

namespace Game::Testing
{
	CLASS()
	class Values : public Circle
	{
		GENERATED_BODY()
	public:
		PROPERTY() bool flag = false;
		PROPERTY() int32_t signedNumber = -5;
		PROPERTY() uint32_t unsignedNumber = 7;
		PROPERTY() float scalar = 0.5f;
		PROPERTY() Math::Vector2 uv{ 1.0f, 2.0f };
		PROPERTY() Math::Vector3 position{ 1.0f, 2.0f, 3.0f };
		PROPERTY() Math::Vector4 color = { 0.1f, 0.2f, 0.3f, 0.4f };
		PROPERTY() Math::Quaternion rotation{ 0.0f, 0.0f, 0.0f, 1.0f };
		PROPERTY() std::string label = "values";
		PROPERTY() Circle* target = nullptr;
	};

	CLASS()
	class Stateful : public Shape
	{
		GENERATED_BODY()
	public:
		PROPERTY() float speed = 2.0f;
		STATE() Math::Vector3 velocity{ 1.0f, 2.0f, 3.0f };
		STATE() Shape* followed = nullptr;
	private:
		STATE() uint32_t m_steps = 4;
	};

	CLASS()
	class OnlyStates : public Shape
	{
		GENERATED_BODY()
	public:
		STATE() bool done = false;
	};
}

CLASS()
class NoDefault : public Game::Shape
{
	GENERATED_BODY()
public:
	explicit NoDefault(int32_t number) : number(number) {}

	int32_t number;
};
