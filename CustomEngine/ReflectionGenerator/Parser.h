// Finds the declarations marked with CLASS(), GENERATED_BODY(), PROPERTY() and STATE() in the text of a header. It does not parse C++:
// it skips comments, literals and preprocessor directives, follows namespaces and braces, and reads only the marked declarations.
// shortcut: macros are not expanded and #if is not evaluated, so a marked class inside #if 0 is still generated; evaluate #if
// when a marked declaration first has to depend on it.
#pragma once

#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace ReflectionGenerator
{
	struct Property
	{
		std::string name;
		std::string type;	// as written without spaces around "::" and "*", like "Math::Vector3" or "Game::Shape*"
		int line;
	};

	// A base after the parent, which has to be an interface (Reflection::Interface).
	struct Interface
	{
		std::string name;	// as written after "public"
		int line;
	};

	struct Class
	{
		std::string qualifiedName;	// with the enclosing namespaces, like "Game::Player"
		std::string parent;			// as written after "public", empty for a class without a parent
		std::vector<Interface> interfaces;
		int line;					// of the class name
		std::vector<Property> properties;
		std::vector<Property> states;	// marked with STATE()
	};

	// A marked declaration in a form the generator does not recognize.
	struct ParseError : std::runtime_error
	{
		ParseError(int line, const std::string& message) : std::runtime_error(message), line(line) {}

		int line;
	};

	// The CLASS() classes of a header in the order they appear. Throws ParseError at the first marked declaration it cannot read.
	std::vector<Class> Parse(std::string_view source);
}
