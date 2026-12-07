// Reflected classes for the tests of the generated code: a parent and a child, private properties and a pointer to the own class.
#pragma once

#include "..\Reflection\Reflection.h"

namespace Game
{
	CLASS()
	class Shape
	{
		GENERATED_BODY()
	public:
		virtual ~Shape() = default;

		bool IsVisible() const { return visible; }
		Shape* Next() const { return next; }

	private:
		PROPERTY() bool visible = true;
		PROPERTY() Shape* next = nullptr;
	};

	CLASS()
	class Circle : public Shape
	{
		GENERATED_BODY()
	public:
		int32_t Segments() const { return segments; }

		PROPERTY() float radius = 1.0f;

	private:
		PROPERTY() int32_t segments = 32;
	};
}
