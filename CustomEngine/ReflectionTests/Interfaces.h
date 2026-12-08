// Reflected classes for the tests of the generated code: a class with a reflected parent and grandparent and two interfaces.
#pragma once

#include "Shapes.h"

namespace Game
{
	class Drawable
	{
	public:
		virtual int32_t Layer() const = 0;

	protected:
		~Drawable() = default;
	};

	class Clickable
	{
	public:
		virtual bool Click() { return false; }

	protected:
		~Clickable() = default;
	};

	CLASS()
	class Button : public Circle, public Drawable, public Clickable
	{
		GENERATED_BODY()
	public:
		int32_t Layer() const override { return layer; }
		bool Click() override
		{
			clicks++;
			return true;
		}

		PROPERTY() int32_t layer = 2;
		PROPERTY() std::string text = "button";
		int32_t clicks = 0;
	};
}
