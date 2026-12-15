// Tests the parser of ReflectionGenerator on header text, the code it writes, and the type information that the build generated
// from Shapes.h, Values.h and Interfaces.h. Prints every failed check and returns 1 if there is one.

#include "Arrays.h"
#include "Interfaces.h"
#include "Values.h"

#include "..\ReflectionGenerator\CodeWriter.h"

#include <process.h>

#include <array>
#include <cstdio>
#include <cstdlib>
#include <format>
#include <initializer_list>
#include <iomanip>
#include <source_location>
#include <sstream>
#include <string>
#include <utility>

using Reflection::PropertyInfo;
using Reflection::TypeInfo;

namespace
{
	int g_checks = 0;
	int g_failures = 0;

	void Check(bool condition, const std::string& expectation, const std::source_location& location = std::source_location::current())
	{
		g_checks++;
		if (!condition)
		{
			g_failures++;
			std::printf("FAILED line %u: %s\n", location.line(), expectation.c_str());
		}
	}

	void CheckText(const std::string& name, const std::string& actual, const std::string& expected,
		const std::source_location& location = std::source_location::current())
	{
		Check(actual == expected, std::format("{} is\n{}\ninstead of\n{}", name, actual, expected), location);
	}

	// Header text whose lines are numbered as in the list: the first one is line 1.
	std::string Lines(std::initializer_list<std::string_view> lines)
	{
		std::string text;
		for (std::string_view line : lines)
		{
			text += line;
			text += '\n';
		}
		return text;
	}

	std::string WithCrLf(const std::string& text)
	{
		std::string result;
		for (char c : text)
		{
			result += c == '\n' ? "\r\n" : std::string(1, c);
		}
		return result;
	}

	// A class with GENERATED_BODY() on line 4 and `member` on line 5.
	std::string ClassWith(std::string_view member)
	{
		return Lines({ "CLASS()", "class A", "{", "\tGENERATED_BODY()", member, "};" });
	}

	// ---------------------------------------------------------------------------------------------------------------- Parser

	std::string Describe(const std::vector<ReflectionGenerator::Class>& classes)
	{
		std::string text;
		for (const ReflectionGenerator::Class& type : classes)
		{
			text += std::format("{} : {}", type.qualifiedName, type.parent);
			for (const ReflectionGenerator::Interface& base : type.interfaces)
			{
				text += std::format(" + {}@{}", base.name, base.line);
			}
			text += std::format(" @{}\n", type.line);
			for (const ReflectionGenerator::Property& property : type.properties)
			{
				text += std::format("  {} {} @{}\n", property.type, property.name, property.line);
			}
			for (const ReflectionGenerator::Property& state : type.states)
			{
				text += std::format("  state {} {} @{}\n", state.type, state.name, state.line);
			}
		}
		return text;
	}

	void TestParse()
	{
		const std::string source = Lines({
			"#pragma once",
			"#include \"..\\Reflection\\Reflection.h\"",
			"#define MARK(x) \\",
			"\tCLASS() x",
			"// CLASS() class InLineComment { GENERATED_BODY() };",
			"/* PROPERTY() float inBlockComment;",
			"   CLASS() */",
			"using namespace std;",
			"namespace fs = std::filesystem;",
			"namespace Game",
			"{",
			"\tCLASS()",
			"\tclass Shape",
			"\t{",
			"\t\tGENERATED_BODY()",
			"\tpublic:",
			"\t\tconst char* Text() const { return \"PROPERTY() float inString; }\"; }",
			"\t\tchar Quote() const { return '\"'; }",
			"\t\tconst char* Raw() const { return R\"x(CLASS() \")x\"; }",
			"\t\tint notReflected = 1'000;",
			"\t\tstruct Nested { int value; };",
			"\tprivate:",
			"\t\tPROPERTY() bool visible;",
			"\t\tPROPERTY() int32_t count = 3;",
			"\t\tPROPERTY() Math::Vector3 position{ 1.0f, 2.0f, 3.0f };",
			"\t\tPROPERTY() Math :: Vector4 color = { 1, 2, 3, 4 };",
			"\t\tPROPERTY() std::string name = \"a;b{\";",
			"\t\tPROPERTY()",
			"\t\tShape *next = nullptr;",
			"\t};",
			"",
			"\tnamespace Detail::Inner",
			"\t{",
			"\t\tCLASS() class Circle : public Shape { GENERATED_BODY() PROPERTY() float radius = 0.5f; };",
			"\t}",
			"}",
			"CLASS()",
			"class Global : public ::Game::Shape",
			"{",
			"\tGENERATED_BODY()",
			"\tPROPERTY() Game::Detail::Inner::Circle* circle;",
			"\tPROPERTY() uint32_t flags = (1u << 2) | 1u;",
			"\tPROPERTY() Math::Vector2 uv; PROPERTY() Math::Quaternion rotation; PROPERTY() float scale;",
			"};",
		});
		const std::string expected =
			"Game::Shape :  @13\n"
			"  bool visible @23\n"
			"  int32_t count @24\n"
			"  Math::Vector3 position @25\n"
			"  Math::Vector4 color @26\n"
			"  std::string name @27\n"
			"  Shape* next @29\n"
			"Game::Detail::Inner::Circle : Shape @34\n"
			"  float radius @34\n"
			"Global : ::Game::Shape @38\n"
			"  Game::Detail::Inner::Circle* circle @41\n"
			"  uint32_t flags @42\n"
			"  Math::Vector2 uv @43\n"
			"  Math::Quaternion rotation @43\n"
			"  float scale @43\n";
		CheckText("the parsed classes", Describe(ReflectionGenerator::Parse(source)), expected);
		CheckText("the parsed classes with CRLF", Describe(ReflectionGenerator::Parse(WithCrLf(source))), expected);
		CheckText("the parsed classes of a header without CLASS()", Describe(ReflectionGenerator::Parse("struct A { int b; };")), "");
	}

	void TestParseInterfaces()
	{
		const std::string source = Lines({
			"namespace Game",
			"{",
			"\tCLASS()",
			"\tclass Player : public Scene::Component, public Physics::ContactListener,",
			"\t\tpublic ::Animation::EventListener",
			"\t{",
			"\t\tGENERATED_BODY()",
			"\t\tPROPERTY() float speed;",
			"\t};",
			"}",
			"CLASS()",
			"class A : public B",
			"\t, public C",
			"{",
			"\tGENERATED_BODY()",
			"};",
		});
		const std::string expected =
			"Game::Player : Scene::Component + Physics::ContactListener@4 + ::Animation::EventListener@5 @4\n"
			"  float speed @8\n"
			"A : B + C@13 @12\n";
		CheckText("the parsed classes with interfaces", Describe(ReflectionGenerator::Parse(source)), expected);
		CheckText("the parsed classes with interfaces with CRLF", Describe(ReflectionGenerator::Parse(WithCrLf(source))), expected);
	}

	void TestParseStates()
	{
		const std::string source = Lines({
			"CLASS()",
			"class A",
			"{",
			"\tGENERATED_BODY()",
			"\tPROPERTY() float speed = 1.0f;",
			"\tSTATE() Math::Vector3 velocity{ 0.0f, 1.0f, 0.0f };",
			"\tSTATE()",
			"\tA* target = nullptr;",
			"\tPROPERTY() int32_t count;",
			"\tSTATE() std::string phase = \"a;b\";",
			"};",
		});
		const std::string expected =
			"A :  @2\n"
			"  float speed @5\n"
			"  int32_t count @9\n"
			"  state Math::Vector3 velocity @6\n"
			"  state A* target @8\n"
			"  state std::string phase @10\n";
		CheckText("the parsed class with states", Describe(ReflectionGenerator::Parse(source)), expected);
		CheckText("the parsed class with states with CRLF", Describe(ReflectionGenerator::Parse(WithCrLf(source))), expected);
	}

	void TestParseArrays()
	{
		const std::string source = Lines({
			"CLASS()",
			"class A",
			"{",
			"\tGENERATED_BODY()",
			"\tPROPERTY() std::vector<float> scalars;",
			"\tPROPERTY() std :: vector < Math::Vector3 > positions = { { 1.0f, 2.0f, 3.0f } };",
			"\tPROPERTY() std::vector<std::string> labels{ \"a;b\" };",
			"\tPROPERTY()",
			"\tstd::vector<bool> flags;",
			"};",
		});
		const std::string expected =
			"A :  @2\n"
			"  std::vector<float> scalars @5\n"
			"  std::vector<Math::Vector3> positions @6\n"
			"  std::vector<std::string> labels @7\n"
			"  std::vector<bool> flags @9\n";
		CheckText("the parsed class with arrays", Describe(ReflectionGenerator::Parse(source)), expected);
		CheckText("the parsed class with arrays with CRLF", Describe(ReflectionGenerator::Parse(WithCrLf(source))), expected);
	}

	void CheckParseError(const std::string& name, const std::string& source, int line, std::string_view message,
		const std::source_location& location = std::source_location::current())
	{
		try
		{
			ReflectionGenerator::Parse(source);
			Check(false, name + ": no error", location);
		}
		catch (const ReflectionGenerator::ParseError& error)
		{
			Check(error.line == line && std::string_view(error.what()).find(message) != std::string_view::npos,
				std::format("{}: error at line {} \"{}\" instead of at line {} with \"{}\"", name, error.line, error.what(), line, message),
				location);
		}
	}

	void TestParseErrors()
	{
		CheckParseError("double", ClassWith("\tPROPERTY() double d;"), 5, "type 'double' is not supported");
		CheckParseError("int", ClassWith("\tPROPERTY() int i;"), 5, "type 'int' is not supported");
		CheckParseError("const", ClassWith("\tPROPERTY() const float c = 1.0f;"), 5, "type 'const float' is not supported");
		CheckParseError("template type", ClassWith("\tPROPERTY() std::map<int, int> m;"), 5, "type 'std::map<int,int>' is not supported");
		CheckParseError("pointer to pointer", ClassWith("\tPROPERTY() A** p;"), 5, "type 'A**' is not supported");
		CheckParseError("reference", ClassWith("\tPROPERTY() float& r;"), 5, "type 'float&' is not supported");
		CheckParseError("type on the next line", Lines({ "CLASS()", "class A", "{", "\tGENERATED_BODY()", "\tPROPERTY()", "\tdouble d;", "};" }),
			6, "type 'double' is not supported");

		CheckParseError("template before CLASS()", Lines({ "template <typename T>", "CLASS()", "class A", "{", "\tGENERATED_BODY()", "};" }), 2,
			"template classes are not supported");
		CheckParseError("template after CLASS()", Lines({ "CLASS()", "template <typename T>", "class A {};" }), 1, "template classes are not supported");
		CheckParseError("template parent", Lines({ "CLASS()", "class A : public B<int>", "{", "\tGENERATED_BODY()", "};" }), 2,
			"template parent classes are not supported");

		CheckParseError("nested in a CLASS() class", ClassWith("\tCLASS() class B { GENERATED_BODY() };"), 5, "nested classes are not supported");
		CheckParseError("nested in another class", Lines({ "class Outer", "{", "\tCLASS()", "\tclass B { GENERATED_BODY() };", "};" }), 3,
			"nested classes are not supported");

		CheckParseError("two declarations", ClassWith("\tPROPERTY() float a, b;"), 5, "single declaration");
		CheckParseError("two declarations with initializers",
			Lines({ "CLASS()", "class A", "{", "\tGENERATED_BODY()", "\tPROPERTY() float a{ 1.0f }", "\t\t, b = 2.0f;", "};" }), 6, "single declaration");

		const std::string missingGeneratedBody = Lines({ "namespace Game", "{", "\tCLASS()", "\tclass A", "\t{", "\t\tPROPERTY() float f;", "\t};", "}" });
		CheckParseError("no GENERATED_BODY()", missingGeneratedBody, 4, "'Game::A' has no GENERATED_BODY()");
		CheckParseError("no GENERATED_BODY() with CRLF", WithCrLf(missingGeneratedBody), 4, "has no GENERATED_BODY()");
		CheckParseError("no GENERATED_BODY() after a continued directive", Lines({ "#define X \\", "\tCLASS()", "CLASS()", "class A", "{", "};" }), 4,
			"has no GENERATED_BODY()");
		CheckParseError("no GENERATED_BODY() after a block comment", Lines({ "/* one", "two", "three */ CLASS()", "class A {", "};" }), 4,
			"has no GENERATED_BODY()");

		CheckParseError("no declaration", Lines({ "CLASS()", "class A", "{", "\tGENERATED_BODY()", "\tPROPERTY()", "};" }), 5, "one member variable");
		CheckParseError("no declaration at the end of the file", "CLASS() class A { GENERATED_BODY() PROPERTY()", 1, "one member variable");
		CheckParseError("function", ClassWith("\tPROPERTY() void Update();"), 5, "one member variable");
		CheckParseError("array", ClassWith("\tPROPERTY() float a[3];"), 5, "one member variable");
		CheckParseError("marker after the marker", ClassWith("\tPROPERTY() PROPERTY() float f;"), 5, "one member variable");

		// A class with `base` as its second base, which is on line 3.
		const auto withInterface = [](std::string_view base) { return Lines({ "CLASS()", "class A : public B,", base, "{", "\tGENERATED_BODY()", "};" }); };
		CheckParseError("private interface", withInterface("\tprivate C"), 3, "the interface has to be public");
		CheckParseError("protected interface", withInterface("\tprotected C"), 3, "the interface has to be public");
		CheckParseError("interface without access", withInterface("\tC"), 3, "the interface has to be public");
		CheckParseError("virtual interface", withInterface("\tpublic virtual C"), 3, "virtual inheritance is not supported");
		CheckParseError("virtual before public", withInterface("\tvirtual public C"), 3, "virtual inheritance is not supported");
		CheckParseError("template interface", withInterface("\tpublic C<int>"), 3, "template interfaces are not supported");
		CheckParseError("no interface name", withInterface("\tpublic"), 4, "expected the name of the interface after 'public'");
		CheckParseError("virtual parent", Lines({ "CLASS()", "class A : public virtual B", "{", "\tGENERATED_BODY()", "};" }), 2,
			"virtual inheritance is not supported");
		CheckParseError("private parent", Lines({ "CLASS()", "class A : B", "{", "\tGENERATED_BODY()", "};" }), 2, "has to be public");
		CheckParseError("struct", "CLASS() struct A { GENERATED_BODY() };", 1, "'class Name'");
		CheckParseError("declaration without definition", "\nCLASS() class A;", 2, "needs a class definition");
		CheckParseError("PROPERTY() outside a CLASS() class", Lines({ "class A", "{", "\tPROPERTY() float f;", "};" }), 3,
			"PROPERTY() has to be directly inside a CLASS() class");
		CheckParseError("PROPERTY() in a member function", ClassWith("\tvoid F() { PROPERTY() float f; }"), 5,
			"PROPERTY() has to be directly inside a CLASS() class");
		CheckParseError("GENERATED_BODY() outside a CLASS() class", Lines({ "class A", "{", "\tGENERATED_BODY()", "};" }), 3,
			"GENERATED_BODY() has to be directly inside a CLASS() class");
		CheckParseError("arguments", ClassWith("\tPROPERTY(EditAnywhere) float f;"), 5, "without arguments");
		CheckParseError("STATE() of type double", ClassWith("\tSTATE() double d;"), 5, "the STATE() type 'double' is not supported");
		CheckParseError("STATE() of a template type", ClassWith("\tSTATE() std::vector<float> v;"), 5, "type 'std::vector<float>' is not supported");
		CheckParseError("STATE() outside a CLASS() class", Lines({ "class A", "{", "\tSTATE() float f;", "};" }), 3,
			"STATE() has to be directly inside a CLASS() class");
		CheckParseError("STATE() with two declarations", ClassWith("\tSTATE() float a, b;"), 5, "STATE() has to be followed by a single declaration");
		CheckParseError("STATE() of a function", ClassWith("\tSTATE() void Update();"), 5, "STATE() has to be followed by one member variable");
		CheckParseError("STATE() with arguments", ClassWith("\tSTATE(Saved) float f;"), 5, "STATE has to be written as STATE() without arguments");
		CheckParseError("STATE() without ';'", "CLASS() class A { GENERATED_BODY() STATE() float f = 1.0f }", 1, "expected ';' at the end of the STATE() declaration");
		CheckParseError("unnamed namespace", Lines({ "namespace", "{", "\tCLASS() class A { GENERATED_BODY() };", "}" }), 3, "unnamed namespace");
		CheckParseError("not closed", Lines({ "CLASS()", "class A", "{", "\tGENERATED_BODY()" }), 2, "is not closed");
		CheckParseError("unterminated comment", Lines({ "int a;", "/* comment" }), 2, "unterminated comment");
	}

	// Checks the #line directives of generated text and returns the lines of the header that they give, in order. A #line naming the
	// generated file gives the number of the line after it. Those naming the header give the declarations.
	std::vector<int> HeaderLines(const std::string& text, const std::string& header, const std::string& output)
	{
		std::istringstream lines(text);
		std::string line;
		std::vector<int> headerLines;
		for (int number = 1; std::getline(lines, line); number++)
		{
			if (line.starts_with("#line "))
			{
				std::istringstream directive(line.substr(std::string_view("#line ").size()));
				int lineNumber = 0;
				std::string file;
				directive >> lineNumber >> std::quoted(file);
				if (file == output)
				{
					Check(lineNumber == number + 1, std::format("generated line {} \"{}\" gives the number of the next line", number, line));
				}
				else
				{
					Check(file == header, std::format("generated line {} \"{}\" names the header", number, line));
					headerLines.push_back(lineNumber);
				}
			}
		}
		return headerLines;
	}

	void TestParseArrayErrors()
	{
		CheckParseError("array of pointers", ClassWith("\tPROPERTY() std::vector<A*> p;"), 5, "type 'std::vector<A*>' is not supported");
		CheckParseError("array of arrays", ClassWith("\tPROPERTY() std::vector<std::vector<float>> v;"), 5,
			"type 'std::vector<std::vector<float>>' is not supported");
		CheckParseError("array of doubles", ClassWith("\tPROPERTY() std::vector<double> d;"), 5, "type 'std::vector<double>' is not supported");
		CheckParseError("array of a class", ClassWith("\tPROPERTY() std::vector<A> a;"), 5, "type 'std::vector<A>' is not supported");
		CheckParseError("array with an allocator", ClassWith("\tPROPERTY() std::vector<float, Allocator> v;"), 5,
			"type 'std::vector<float,Allocator>' is not supported");
		CheckParseError("array without std::", ClassWith("\tPROPERTY() vector<float> v;"), 5, "type 'vector<float>' is not supported");
		CheckParseError("the types that a PROPERTY() can have", ClassWith("\tPROPERTY() double d;"), 5,
			"or a std::vector of one of these but a pointer");
		CheckParseError("STATE() array of Vector3", ClassWith("\tSTATE() std::vector<Math::Vector3> v;"), 5,
			"the STATE() type 'std::vector<Math::Vector3>' is not supported");
		try
		{
			ReflectionGenerator::Parse(ClassWith("\tSTATE() std::vector<float> v;"));
			Check(false, "a STATE() array is an error");
		}
		catch (const ReflectionGenerator::ParseError& error)
		{
			Check(std::string_view(error.what()).find("std::vector of") == std::string_view::npos,
				"the error of a STATE() does not offer arrays");
		}
	}

	void TestWriter()
	{
		const std::vector<ReflectionGenerator::Class> classes = ReflectionGenerator::Parse(Lines({
			"namespace Game",
			"{",
			"\tCLASS()",
			"\tclass Shape",
			"\t{",
			"\t\tGENERATED_BODY()",
			"\t\tPROPERTY() float radius;",
			"\t\tPROPERTY() Shape* next;",
			"\t};",
			"\tCLASS() class Empty : public Shape { GENERATED_BODY() };",
			"}",
		}));
		const std::string header = "C:/Source/Shapes.h";
		const std::string output = "C:/Build/Shapes.generated.cpp";
		const std::string text = ReflectionGenerator::WriteGenerated(header, output, classes);
		Check(HeaderLines(text, header, output) == std::vector<int>{ 7, 8 }, "the property entries point at the lines of their declarations");

		const auto contains = [&](std::string_view part) { Check(text.find(part) != std::string::npos, std::format("the generated code has \"{}\"", part)); };
		contains("#include \"C:/Source/Shapes.h\"");
		contains("const Reflection::TypeInfo& Game::Shape::StaticType()");
		contains("Reflection::MakeProperty<&Game::Shape::radius>(\"radius\"),");
		contains("Reflection::MakeProperty<&Game::Shape::next>(\"next\"),");
		contains("Reflection::MakeType<Game::Shape, void>(\"Game::Shape\", properties);");
		contains("Reflection::MakeType<Game::Empty, Shape>(\"Game::Empty\", {});");
		contains("const Reflection::TypeInfo& Game::Empty::GetType() const");
		contains("const Reflection::Registrar c_registrar{ &Game::Shape::StaticType(), &Game::Empty::StaticType() };");
	}

	void TestWriterInterfaces()
	{
		const std::vector<ReflectionGenerator::Class> classes = ReflectionGenerator::Parse(Lines({
			"namespace Game",
			"{",
			"\tCLASS()",
			"\tclass Player : public Shape, public Events::First,",
			"\t\tpublic Second",
			"\t{",
			"\t\tGENERATED_BODY()",
			"\t\tPROPERTY() float speed;",
			"\t};",
			"}",
		}));
		const std::string header = "C:/Source/Player.h";
		const std::string output = "C:/Build/Player.generated.cpp";
		const std::string text = ReflectionGenerator::WriteGenerated(header, output, classes);
		Check(HeaderLines(text, header, output) == std::vector<int>{ 4, 5, 8 },
			"the checks of the interfaces and the property entry point at the lines of their declarations");

		const auto contains = [&](std::string_view part) { Check(text.find(part) != std::string::npos, std::format("the generated code has \"{}\"", part)); };
		for (const auto& [base, line] : { std::pair{ "Events::First", 4 }, std::pair{ "Second", 5 } })
		{
			contains(std::format("#line {0} \"C:/Source/Player.h\"\n\tstatic_assert(!Reflection::Reflected<{1}>, \"{1} is a CLASS() class or derives "
				"from one, which only the first base can be\"); static_assert(Reflection::Interface<{1}>, \"{1} is not an interface: it needs virtual "
				"functions, no data members and a destructor that is not public\");\n", line, base));
		}
		contains("Reflection::MakeType<Game::Player, Shape>(\"Game::Player\", properties);");
	}

	void TestWriterStates()
	{
		const std::vector<ReflectionGenerator::Class> classes = ReflectionGenerator::Parse(Lines({
			"CLASS()",
			"class A",
			"{",
			"\tGENERATED_BODY()",
			"\tPROPERTY() float speed;",
			"\tSTATE() float time;",
			"\tSTATE() A* target;",
			"};",
			"CLASS() class B { GENERATED_BODY() STATE() bool done; };",
		}));
		const std::string header = "C:/Source/A.h";
		const std::string output = "C:/Build/A.generated.cpp";
		const std::string text = ReflectionGenerator::WriteGenerated(header, output, classes);
		Check(HeaderLines(text, header, output) == std::vector<int>{ 5, 6, 7, 9 }, "the property and state entries point at the lines of their declarations");

		const auto contains = [&](std::string_view part) { Check(text.find(part) != std::string::npos, std::format("the generated code has \"{}\"", part)); };
		contains("\tstatic const Reflection::PropertyInfo properties[] = {\n#line 5 \"C:/Source/A.h\"\n\t\tReflection::MakeProperty<&A::speed>(\"speed\"),");
		contains("\tstatic const Reflection::PropertyInfo states[] = {\n#line 6 \"C:/Source/A.h\"\n\t\tReflection::MakeProperty<&A::time>(\"time\"),");
		contains("Reflection::MakeProperty<&A::target>(\"target\"),");
		contains("Reflection::MakeType<A, void>(\"A\", properties, states);");
		contains("Reflection::MakeType<B, void>(\"B\", {}, states);");
	}

	// ---------------------------------------------------------------------------------------------------------------- Generated code

	constexpr std::array<std::string_view, 10> c_propertyTypeNames = {
		"Bool", "Int32", "UInt32", "Float", "Vector2", "Vector3", "Vector4", "Quaternion", "String", "Pointer",
	};

	std::string DescribeProperties(std::span<const PropertyInfo> properties)
	{
		std::string text;
		for (const PropertyInfo& property : properties)
		{
			text += std::format("{}{}:{}", text.empty() ? "" : " ", property.name, c_propertyTypeNames[static_cast<size_t>(property.type)]);
			if (property.type == Reflection::PropertyType::Pointer)
			{
				text += std::format("({})", property.pointeeType().name);
			}
		}
		return text;
	}

	std::string DescribeProperties(const TypeInfo& type)
	{
		return DescribeProperties(type.properties);
	}

	const PropertyInfo& FindProperty(const TypeInfo& type, std::string_view name)
	{
		for (const PropertyInfo& property : type.properties)
		{
			if (property.name == name)
			{
				return property;
			}
		}
		throw std::runtime_error(std::format("{} has no property {}", type.name, name));
	}

	void TestTypes()
	{
		const TypeInfo& shape = Game::Shape::StaticType();
		const TypeInfo& circle = Game::Circle::StaticType();
		const TypeInfo& values = Game::Testing::Values::StaticType();
		const TypeInfo& noDefault = NoDefault::StaticType();

		Check(shape.name == "Game::Shape", "the name of Shape has its namespace");
		Check(circle.name == "Game::Circle", "the name of Circle has its namespace");
		Check(values.name == "Game::Testing::Values", "the name of Values has its nested namespaces");
		Check(noDefault.name == "NoDefault", "the name of a class in the global namespace has no namespace");

		Check(Reflection::FindType("Game::Shape") == &shape, "FindType finds Shape");
		Check(Reflection::FindType("Game::Circle") == &circle, "FindType finds Circle");
		Check(Reflection::FindType("Game::Testing::Values") == &values, "FindType finds Values");
		Check(Reflection::FindType("NoDefault") == &noDefault, "FindType finds NoDefault");
		Check(Reflection::FindType("Shape") == nullptr, "FindType does not find a name without its namespace");
		Check(Reflection::FindType("Game::Missing") == nullptr, "FindType does not find a class that is not reflected");

		Check(shape.size == sizeof(Game::Shape), "the size of Shape");
		Check(circle.size == sizeof(Game::Circle), "the size of Circle");
		Check(values.size == sizeof(Game::Testing::Values), "the size of Values");
		Check(noDefault.size == sizeof(NoDefault), "the size of NoDefault");

		Check(shape.parent == nullptr && shape.toParent == nullptr, "Shape has no parent");
		Check(circle.parent == &shape, "the parent of Circle is Shape");
		Check(values.parent == &circle, "the parent of Values is Circle");
		Check(noDefault.parent == &shape, "the parent of NoDefault, written with its namespace, is Shape");
		Check(values.IsA(values) && values.IsA(circle) && values.IsA(shape), "Values is a Values, a Circle and a Shape");
		Check(!shape.IsA(circle) && !noDefault.IsA(circle), "Shape and NoDefault are not Circles");

		CheckText("the properties of Shape", DescribeProperties(shape), "visible:Bool next:Pointer(Game::Shape)");
		CheckText("the properties of Circle", DescribeProperties(circle), "radius:Float segments:Int32");
		CheckText("the properties of Values", DescribeProperties(values),
			"flag:Bool signedNumber:Int32 unsignedNumber:UInt32 scalar:Float uv:Vector2 position:Vector3 color:Vector4 "
			"rotation:Quaternion label:String target:Pointer(Game::Circle)");
		CheckText("the properties of NoDefault", DescribeProperties(noDefault), "");
	}

	void TestStates()
	{
		const TypeInfo& stateful = Game::Testing::Stateful::StaticType();
		const TypeInfo& onlyStates = Game::Testing::OnlyStates::StaticType();
		CheckText("the properties of Stateful", DescribeProperties(stateful), "speed:Float");
		CheckText("the states of Stateful", DescribeProperties(stateful.states), "velocity:Vector3 followed:Pointer(Game::Shape) m_steps:UInt32");
		CheckText("the properties of OnlyStates", DescribeProperties(onlyStates), "");
		CheckText("the states of OnlyStates", DescribeProperties(onlyStates.states), "done:Bool");
		Check(Game::Shape::StaticType().states.empty() && Game::Testing::Values::StaticType().states.empty(),
			"classes without STATE() have no states");

		// Read and written through the type information like properties.
		Game::Testing::Stateful object;
		Game::Shape other;
		void* part = Reflection::PartOf(object, stateful);
		const PropertyInfo& velocity = stateful.states[0];
		const PropertyInfo& followed = stateful.states[1];
		const PropertyInfo& steps = stateful.states[2];
		const Math::Vector3 initial = velocity.Value<Math::Vector3>(part);
		Check(initial.x == 1.0f && initial.y == 2.0f && initial.z == 3.0f, "reads velocity");
		Check(steps.Value<uint32_t>(part) == 4u, "reads the private state m_steps");
		velocity.Value<Math::Vector3>(part) = { -1.0f, 0.5f, 8.0f };
		steps.Value<uint32_t>(part) = 9u;
		followed.writePointer(part, Reflection::PartOf(other, Game::Shape::StaticType()));
		Check(object.velocity.x == -1.0f && object.velocity.y == 0.5f && object.velocity.z == 8.0f, "writes velocity");
		Check(steps.Value<uint32_t>(part) == 9u, "writes m_steps");
		Check(object.followed == &other && followed.readPointer(part) == dynamic_cast<void*>(&other), "writes and reads followed");
	}

	void TestValues()
	{
		const TypeInfo& shape = Game::Shape::StaticType();
		const TypeInfo& circle = Game::Circle::StaticType();
		const TypeInfo& values = Game::Testing::Values::StaticType();

		Game::Testing::Values object;
		Game::Circle other;
		Game::Shape& base = object;
		Check(&base.GetType() == &values, "GetType through a reference to the grandparent gives the actual type");
		Check(&static_cast<Game::Shape&>(other).GetType() == &circle, "GetType through a reference to the parent gives the actual type");

		// The initial values, read through the type information.
		void* part = Reflection::PartOf(base, values);
		const auto property = [&](std::string_view name) -> const PropertyInfo& { return FindProperty(values, name); };
		Check(property("flag").Value<bool>(part) == false, "reads flag");
		Check(property("signedNumber").Value<int32_t>(part) == -5, "reads signedNumber");
		Check(property("unsignedNumber").Value<uint32_t>(part) == 7u, "reads unsignedNumber");
		Check(property("scalar").Value<float>(part) == 0.5f, "reads scalar");
		const Math::Vector2 uv = property("uv").Value<Math::Vector2>(part);
		Check(uv.x == 1.0f && uv.y == 2.0f, "reads uv");
		const Math::Vector3 position = property("position").Value<Math::Vector3>(part);
		Check(position.x == 1.0f && position.y == 2.0f && position.z == 3.0f, "reads position");
		const Math::Vector4 color = property("color").Value<Math::Vector4>(part);
		Check(color.x == 0.1f && color.y == 0.2f && color.z == 0.3f && color.w == 0.4f, "reads color");
		const Math::Quaternion rotation = property("rotation").Value<Math::Quaternion>(part);
		Check(rotation.x == 0.0f && rotation.y == 0.0f && rotation.z == 0.0f && rotation.w == 1.0f, "reads rotation");
		Check(property("label").Value<std::string>(part) == "values", "reads label");
		Check(property("target").Value<Game::Circle*>(part) == nullptr, "reads target");

		// Written through the type information, read through the members.
		property("flag").Value<bool>(part) = true;
		property("signedNumber").Value<int32_t>(part) = -123456;
		property("unsignedNumber").Value<uint32_t>(part) = 4000000000u;
		property("scalar").Value<float>(part) = -2.25f;
		property("uv").Value<Math::Vector2>(part) = { 3.0f, 4.0f };
		property("position").Value<Math::Vector3>(part) = { 5.0f, 6.0f, 7.0f };
		property("color").Value<Math::Vector4>(part) = { 0.5f, 0.6f, 0.7f, 0.8f };
		property("rotation").Value<Math::Quaternion>(part) = { 0.5f, 0.5f, 0.5f, 0.5f };
		property("label").Value<std::string>(part) = "a label longer than the small string buffer";
		property("target").Value<Game::Circle*>(part) = &other;
		Check(object.flag, "writes flag");
		Check(object.signedNumber == -123456, "writes signedNumber");
		Check(object.unsignedNumber == 4000000000u, "writes unsignedNumber");
		Check(object.scalar == -2.25f, "writes scalar");
		Check(object.uv.x == 3.0f && object.uv.y == 4.0f, "writes uv");
		Check(object.position.x == 5.0f && object.position.y == 6.0f && object.position.z == 7.0f, "writes position");
		Check(object.color.x == 0.5f && object.color.y == 0.6f && object.color.z == 0.7f && object.color.w == 0.8f, "writes color");
		Check(object.rotation.x == 0.5f && object.rotation.y == 0.5f && object.rotation.z == 0.5f && object.rotation.w == 0.5f, "writes rotation");
		Check(object.label == "a label longer than the small string buffer", "writes label");
		Check(object.target == &other, "writes target");

		// The properties of the parents, the private ones too, through the same object.
		void* circlePart = Reflection::PartOf(base, circle);
		Check(FindProperty(circle, "radius").Value<float>(circlePart) == 1.0f, "reads the radius of the parent");
		Check(FindProperty(circle, "segments").Value<int32_t>(circlePart) == 32, "reads the private segments of the parent");
		FindProperty(circle, "radius").Value<float>(circlePart) = 2.5f;
		FindProperty(circle, "segments").Value<int32_t>(circlePart) = 64;
		Check(object.radius == 2.5f, "writes the radius of the parent");
		Check(object.Segments() == 64, "writes the private segments of the parent");

		void* shapePart = Reflection::PartOf(base, shape);
		Check(FindProperty(shape, "visible").Value<bool>(shapePart), "reads the private visible of the grandparent");
		Check(FindProperty(shape, "next").Value<Game::Shape*>(shapePart) == nullptr, "reads the private next of the grandparent");
		FindProperty(shape, "visible").Value<bool>(shapePart) = false;
		FindProperty(shape, "next").Value<Game::Shape*>(shapePart) = &other;
		Check(!object.IsVisible(), "writes the private visible of the grandparent");
		Check(object.Next() == &other, "writes the private next of the grandparent");
	}

	void TestPointers()
	{
		const TypeInfo& values = Game::Testing::Values::StaticType();
		const TypeInfo& shape = Game::Shape::StaticType();
		const PropertyInfo& target = FindProperty(values, "target");
		const PropertyInfo& next = FindProperty(shape, "next");
		const PropertyInfo& flag = FindProperty(values, "flag");
		Check(flag.readPointer == nullptr && flag.writePointer == nullptr, "a property of another type has no pointer functions");

		Game::Testing::Values object;
		Game::Testing::Values other;
		void* const part = Reflection::PartOf(object, values);
		Check(target.readPointer(part) == nullptr, "readPointer of a null pointer is nullptr");
		target.writePointer(part, Reflection::PartOf(other, Game::Circle::StaticType()));
		Check(object.target == &other, "writePointer sets the pointer");
		Check(target.readPointer(part) == dynamic_cast<void*>(&other), "readPointer returns the complete object");

		void* const shapePart = Reflection::PartOf(object, shape);
		next.writePointer(shapePart, Reflection::PartOf(other, shape));
		Check(object.Next() == &other && next.readPointer(shapePart) == dynamic_cast<void*>(&other),
			"the private pointer of the grandparent, which points to a grandchild");
		target.writePointer(part, nullptr);
		Check(object.target == nullptr, "writePointer with nullptr clears the pointer");
	}

	// The reflected parts of an object with interfaces are those that the compiler gives, also when it is reached through an interface.
	void TestInterfaces()
	{
		const TypeInfo& button = Game::Button::StaticType();
		const TypeInfo& circle = Game::Circle::StaticType();
		const TypeInfo& shape = Game::Shape::StaticType();
		Check(Reflection::FindType("Game::Button") == &button, "FindType finds a class with interfaces");
		Check(button.size == sizeof(Game::Button), "the size of a class with interfaces");
		Check(button.parent == &circle && circle.parent == &shape, "the parents of a class with interfaces follow its first base");
		Check(button.IsA(circle) && button.IsA(shape), "a class with interfaces is a Circle and a Shape");
		CheckText("the properties of Button", DescribeProperties(button), "layer:Int32 text:String");

		Game::Button object;
		Game::Shape& base = object;
		Game::Drawable* const drawable = &object;
		Game::Clickable* const clickable = &object;
		void* const buttonPart = Reflection::PartOf(base, button);
		void* const circlePart = Reflection::PartOf(base, circle);
		void* const shapePart = Reflection::PartOf(base, shape);
		Check(buttonPart == &object, "PartOf with the type of the object gives the object");
		Check(circlePart == static_cast<Game::Circle*>(&object), "PartOf with the parent gives the parent part");
		Check(shapePart == static_cast<Game::Shape*>(&object), "PartOf with the grandparent gives the grandparent part");
		Check(static_cast<void*>(drawable) != circlePart && static_cast<void*>(clickable) != circlePart &&
			static_cast<void*>(drawable) != static_cast<void*>(clickable), "the interfaces are other parts of the object than its parent");

		// From an interface, dynamic_cast<void*> gives the complete object, which is where Upcast starts.
		void* const complete = dynamic_cast<void*>(clickable);
		Check(complete == buttonPart, "dynamic_cast<void*> of an interface gives the complete object");
		Check(Reflection::Upcast(complete, button, circle) == circlePart && Reflection::Upcast(complete, button, shape) == shapePart,
			"Upcast from the complete object of an interface gives the parts of the parents");
		Check(dynamic_cast<Game::Shape*>(clickable) == &base, "dynamic_cast from an interface to the reflected grandparent");

		const PropertyInfo& layer = FindProperty(button, "layer");
		Check(layer.Value<int32_t>(buttonPart) == 2 && FindProperty(button, "text").Value<std::string>(buttonPart) == "button",
			"reads the properties of a class with interfaces");
		layer.Value<int32_t>(buttonPart) = 5;
		FindProperty(button, "text").Value<std::string>(buttonPart) = "a text longer than the small string buffer";
		FindProperty(circle, "radius").Value<float>(circlePart) = 3.0f;
		FindProperty(circle, "segments").Value<int32_t>(circlePart) = 8;
		FindProperty(shape, "visible").Value<bool>(shapePart) = false;
		Check(object.layer == 5 && object.text == "a text longer than the small string buffer", "writes the properties of a class with interfaces");
		Check(object.radius == 3.0f && object.Segments() == 8 && !object.IsVisible(), "writes the properties of its parents");

		Check(dynamic_cast<Game::Drawable*>(&base) == drawable && dynamic_cast<Game::Drawable*>(&base)->Layer() == 5,
			"dynamic_cast from the reflected grandparent finds an interface");
		Check(dynamic_cast<Game::Clickable*>(&base) == clickable && dynamic_cast<Game::Clickable*>(&base)->Click() && object.clicks == 1,
			"dynamic_cast from the reflected grandparent finds the other interface");
		Game::Circle plain;
		Check(dynamic_cast<Game::Drawable*>(static_cast<Game::Shape*>(&plain)) == nullptr, "dynamic_cast finds no interface that the object does not have");

		// A pointer property set to the object as Level files set it: through the complete object and Upcast.
		Game::Testing::Values values;
		const PropertyInfo& target = FindProperty(Game::Testing::Values::StaticType(), "target");
		void* const valuesPart = Reflection::PartOf(values, Game::Testing::Values::StaticType());
		target.writePointer(valuesPart, Reflection::Upcast(complete, button, target.pointeeType()));
		Check(values.target == &object && target.readPointer(valuesPart) == complete, "a pointer property to an object with interfaces");
	}

	// FindType for a test that goes on with the type.
	const TypeInfo& FindRegistered(std::string_view name)
	{
		const TypeInfo* type = Reflection::FindType(name);
		if (type == nullptr)
		{
			throw std::runtime_error(std::format("{} is not registered", name));
		}
		return *type;
	}

	void TestArrays()
	{
		using Reflection::PropertyType;
		const TypeInfo& arrays = Game::Testing::Arrays::StaticType();
		std::string described;
		for (const PropertyInfo& property : arrays.properties)
		{
			const bool array = property.type == PropertyType::Array && property.element < PropertyType::Pointer;
			described += std::format("{}{}:{}", described.empty() ? "" : " ", property.name,
				array ? std::format("Array({})", c_propertyTypeNames[static_cast<size_t>(property.element)]) : "not an array");
			Check(property.pointeeType == nullptr && property.readPointer == nullptr && property.writePointer == nullptr,
				std::format("the array {} has no pointer functions", property.name));
		}
		CheckText("the properties of Arrays", described,
			"flags:Array(Bool) signedNumbers:Array(Int32) unsignedNumbers:Array(UInt32) scalars:Array(Float) uvs:Array(Vector2) "
			"positions:Array(Vector3) colors:Array(Vector4) rotations:Array(Quaternion) labels:Array(String)");
		for (const PropertyInfo& property : Game::Testing::Values::StaticType().properties)
		{
			Check(property.element == property.type, std::format("the element type of {}, which is not an array, is its type", property.name));
		}

		Check(Reflection::Internal::TypeOf<std::vector<float>>() == PropertyType::Array, "a std::vector of floats is an array");
		Check(!Reflection::Internal::TypeOf<std::vector<Game::Shape*>>().has_value(), "a std::vector of pointers is not a property type");
		Check(!Reflection::Internal::TypeOf<std::vector<std::vector<float>>>().has_value(), "a std::vector of arrays is not a property type");
		Check(!Reflection::Internal::TypeOf<std::vector<double>>().has_value(), "a std::vector of doubles is not a property type");

		// Read and written through the type information.
		Game::Testing::Arrays object;
		void* part = Reflection::PartOf(object, arrays);
		const auto property = [&](std::string_view name) -> const PropertyInfo& { return FindProperty(arrays, name); };
		const std::vector<Math::Vector3>& positions = property("positions").Value<std::vector<Math::Vector3>>(part);
		Check(positions.size() == 2 && positions[1].x == 4.0f && positions[1].y == 5.0f && positions[1].z == 6.0f, "reads positions");
		Check(property("flags").Value<std::vector<bool>>(part) == std::vector<bool>{ true, false }, "reads flags");
		Check(property("unsignedNumbers").Value<std::vector<uint32_t>>(part).empty(), "reads the empty unsignedNumbers");
		property("labels").Value<std::vector<std::string>>(part).push_back("d");
		property("signedNumbers").Value<std::vector<int32_t>>(part) = { 7 };
		Check(object.labels == std::vector<std::string>{ "a", "b", "c", "d" }, "writes labels");
		Check(object.signedNumbers == std::vector<int32_t>{ 7 }, "writes signedNumbers");
	}

	void TestCreate()
	{
		const TypeInfo& values = FindRegistered("Game::Testing::Values");
		const std::unique_ptr<Game::Shape> created = values.Create<Game::Shape>();
		Check(&created->GetType() == &values, "an object created by name through its grandparent has the type of the name");
		const auto* createdValues = dynamic_cast<const Game::Testing::Values*>(created.get());
		Check(createdValues != nullptr && createdValues->label == "values" && createdValues->Segments() == 32 && createdValues->IsVisible(),
			"an object created by name has its initial values");

		const std::unique_ptr<Game::Circle> circle = FindRegistered("Game::Circle").Create<Game::Circle>();
		Check(&circle->GetType() == &Game::Circle::StaticType() && circle->radius == 1.0f, "creates a Circle by name");

		const std::unique_ptr<Game::Shape> button = FindRegistered("Game::Button").Create<Game::Shape>();
		const auto* const drawable = dynamic_cast<const Game::Drawable*>(button.get());
		Check(&button->GetType() == &Game::Button::StaticType() && drawable != nullptr && drawable->Layer() == 2,
			"creates a class with interfaces by name and finds its interface");

		Check(Game::Shape::StaticType().create != nullptr, "a class with a default constructor can be created");
		Check(NoDefault::StaticType().create == nullptr, "a class without a default constructor cannot be created");
	}

#if !defined(NDEBUG)
	struct InvalidInput
	{
		const char* Name;
		void (*Call)();
	};

	const InvalidInput c_invalidInputs[] =
	{
		{ "Value with another type asserts", []
			{
				Game::Circle circle;
				FindProperty(Game::Circle::StaticType(), "radius").Value<int32_t>(Reflection::PartOf(circle, Game::Circle::StaticType()));
			} },
		{ "Value with a pointer to another class asserts", []
			{
				Game::Shape shape;
				FindProperty(Game::Shape::StaticType(), "next").Value<Game::Circle*>(Reflection::PartOf(shape, Game::Shape::StaticType()));
			} },
		{ "PartOf with a class that is not a parent of the object asserts", []
			{
				Game::Shape shape;
				Reflection::PartOf(shape, Game::Circle::StaticType());
			} },
		{ "Create without a default constructor asserts", [] { NoDefault::StaticType().Create<Game::Shape>(); } },
		{ "Create through a class that is not a parent asserts", [] { Game::Shape::StaticType().Create<Game::Circle>(); } },
		{ "Value with an array of other elements asserts", []
			{
				Game::Testing::Arrays arrays;
				FindProperty(Game::Testing::Arrays::StaticType(), "scalars").Value<std::vector<int32_t>>(
					Reflection::PartOf(arrays, Game::Testing::Arrays::StaticType()));
			} },
		{ "Value with an array of a property that is not one asserts", []
			{
				Game::Circle circle;
				FindProperty(Game::Circle::StaticType(), "radius").Value<std::vector<float>>(Reflection::PartOf(circle, Game::Circle::StaticType()));
			} },
	};

	// A failed assert ends the process, so every input gets its own one.
	void TestInvalidInput()
	{
		constexpr intptr_t c_abortExitCode = 3;
		char* path = nullptr;
		_get_pgmptr(&path);
		for (size_t i = 0; i < std::size(c_invalidInputs); i++)
		{
			Check(_spawnl(_P_WAIT, path, "ReflectionTests", std::to_string(i).c_str(), nullptr) == c_abortExitCode, c_invalidInputs[i].Name);
		}
	}
#endif
}

// In Debug, the argument is the index of an invalid input that has to end the process.
int main(int argumentCount, char* arguments[])
{
	// A failed assert writes to the console and does not open a window.
	_set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);

#if !defined(NDEBUG)
	if (argumentCount == 2)
	{
		FILE* ignored = nullptr;
		freopen_s(&ignored, "NUL", "w", stderr);
		c_invalidInputs[std::stoul(arguments[1])].Call();
		return EXIT_SUCCESS;
	}
	TestInvalidInput();
#endif

	try
	{
		TestParse();
		TestParseInterfaces();
		TestParseStates();
		TestParseArrays();
		TestParseErrors();
		TestParseArrayErrors();
		TestWriter();
		TestWriterInterfaces();
		TestWriterStates();
		TestTypes();
		TestStates();
		TestValues();
		TestPointers();
		TestInterfaces();
		TestCreate();
		TestArrays();
	}
	catch (const std::exception& exception)
	{
		std::printf("FAILED with an exception: %s\n", exception.what());
		return 1;
	}

	std::printf("%d checks, %d failed\n", g_checks, g_failures);
	return g_failures == 0 ? 0 : 1;
}
