// Tests reading and writing JSON: values that go through Write and Parse unchanged, the layout that Write gives, escapes and
// UTF-8, numbers at the edges of their types, and the texts that Parse rejects. Prints every failed check and returns 1 if there
// is one.

#include "..\Json\Json.h"

#include <bit>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <format>
#include <limits>
#include <random>
#include <source_location>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace
{
	using Json::Array;
	using Json::Object;
	using Json::Value;

	int g_checks = 0;
	int g_failures = 0;

	// The name of the texts in the errors of Parse.
	constexpr std::string_view c_source = "Test text";

	void Check(bool condition, const std::string& expectation, const std::source_location& location = std::source_location::current())
	{
		g_checks++;
		if (!condition)
		{
			g_failures++;
			std::printf("FAILED line %u: %s\n", location.line(), expectation.c_str());
		}
	}

	template <typename TFunction>
	void CheckThrows(TFunction function, const std::string& expectation, const std::source_location& location = std::source_location::current())
	{
		bool thrown = false;
		try
		{
			function();
		}
		catch (const std::runtime_error&)
		{
			thrown = true;
		}
		Check(thrown, expectation, location);
	}

	// The message of the std::runtime_error that parsing the text throws, or nothing if it throws none.
	std::string ParseError(std::string_view text)
	{
		try
		{
			Json::Parse(text, c_source);
		}
		catch (const std::runtime_error& error)
		{
			return error.what();
		}
		return {};
	}

	// position: like "line 1, column 3".
	void CheckRejects(std::string_view text, std::string_view position, std::string_view reason, const std::string& expectation,
		const std::source_location& location = std::source_location::current())
	{
		const std::string message = ParseError(text);
		Check(message.find(position) != std::string::npos && message.find(reason) != std::string::npos,
			std::format("parsing {} throws an error at \"{}\" about \"{}\", not \"{}\"", expectation, position, reason, message), location);
	}

	std::string Nested(std::string_view open, std::string_view inner, std::string_view close, size_t depth)
	{
		std::string text;
		for (size_t i = 0; i < depth; i++)
		{
			text += open;
		}
		text += inner;
		for (size_t i = 0; i < depth; i++)
		{
			text += close;
		}
		return text;
	}

	// ---------------------------------------------------------------------------------------------------------------- Values

	Value Sample()
	{
		Object inner;
		inner.push_back({ "a", 1 });
		Object nested;
		nested.push_back({ "inner", Array{ std::move(inner), "b" } });

		Object object;
		object.push_back({ "null", nullptr });
		object.push_back({ "true", true });
		object.push_back({ "false", false });
		object.push_back({ "integer", -42 });
		object.push_back({ "real", 0.5 });
		object.push_back({ "text", "A \"quoted\" line\nwith a tab\t, a backslash \\, a slash / and \xED\x95\x9C" });
		object.push_back({ "empty array", Array{} });
		object.push_back({ "empty object", Object{} });
		object.push_back({ "numbers", Array{ 1, 2.5f, -3, true, nullptr, "four" } });
		object.push_back({ "nested", std::move(nested) });
		return object;
	}

	constexpr std::string_view c_sampleText =
		"{\n"
		"  \"null\": null,\n"
		"  \"true\": true,\n"
		"  \"false\": false,\n"
		"  \"integer\": -42,\n"
		"  \"real\": 0.5,\n"
		"  \"text\": \"A \\\"quoted\\\" line\\nwith a tab\\t, a backslash \\\\, a slash / and \xED\x95\x9C\",\n"
		"  \"empty array\": [],\n"
		"  \"empty object\": {},\n"
		"  \"numbers\": [1, 2.5, -3, true, null, \"four\"],\n"
		"  \"nested\": {\n"
		"    \"inner\": [\n"
		"      {\n"
		"        \"a\": 1\n"
		"      },\n"
		"      \"b\"\n"
		"    ]\n"
		"  }\n"
		"}";

	void TestWriteAndParse()
	{
		const std::string text = Json::Write(Sample());
		Check(text == c_sampleText, "Write indents, puts an array of scalars on one line, escapes and uses LF:\n" + text);
		Check(Json::Write(Sample()) == text, "equal values give equal text");

		const Value parsed = Json::Parse(text, c_source);
		Check(Json::Write(parsed) == text, "the parsed text writes back the same");
		Check(parsed.Find("null") != nullptr && parsed.Find("null")->IsNull(), "null");
		Check(parsed.Find("true")->AsBool() != nullptr && *parsed.Find("true")->AsBool() && !*parsed.Find("false")->AsBool(), "the bools");
		Check(parsed.Find("integer")->AsNumber<int32_t>() == -42 && parsed.Find("real")->AsNumber<double>() == 0.5, "the numbers");
		const std::string* const string = parsed.Find("text")->AsString();
		Check(string != nullptr && *string == "A \"quoted\" line\nwith a tab\t, a backslash \\, a slash / and \xED\x95\x9C", "the string");
		const Array* const numbers = parsed.Find("numbers")->AsArray();
		Check(numbers != nullptr && numbers->size() == 6 && (*numbers)[1].AsNumber<float>() == 2.5f, "the array");
		const Object* const nested = parsed.Find("nested")->AsObject();
		Check(nested != nullptr && nested->size() == 1 && (*nested)[0].name == "inner", "the object");
		const Value* const inner = parsed.Find("nested")->Find("inner");
		Check(inner != nullptr && inner->AsArray() != nullptr && (*inner->AsArray())[0].Find("a")->AsNumber<int>() == 1,
			"a value in an object in an array in an object");

		Check(parsed.Find("missing") == nullptr && Value(1).Find("a") == nullptr, "Find without the member or on another value");
		Check(Value(1).AsString() == nullptr && Value("1").AsNumber<int>() == std::nullopt && Value(true).AsNumber<int>() == std::nullopt &&
			Value().AsBool() == nullptr && Value(1).AsArray() == nullptr && Value(1).AsObject() == nullptr, "the kinds do not convert");

		const Value whitespace = Json::Parse(" \t\r\n{ \"b\" :\r\n[ 1 ,2 ] , \"a\":{}}\n ", c_source);
		Check(Json::Write(whitespace) == "{\n  \"b\": [1, 2],\n  \"a\": {}\n}", "whitespace is skipped and the order of the members kept");
	}

	// ---------------------------------------------------------------------------------------------------------------- Strings

	void TestEscapes()
	{
		const Value escaped = Json::Parse(R"("\"\\\/\b\f\n\r\tAé€😀\u0000")", c_source);
		const std::string expected = std::string("\"\\/\b\f\n\r\tA\xC3\xA9\xE2\x82\xAC\xF0\x9F\x98\x80") + '\0';
		Check(escaped.AsString() != nullptr && *escaped.AsString() == expected, "the escapes, surrogate pairs and \\u0000");

		const std::string raw = "\xC3\xA9\xE2\x82\xAC\xF0\x9F\x98\x80";
		Check(*Json::Parse("\"" + raw + "\"", c_source).AsString() == raw, "UTF-8 of two, three and four bytes");

		std::string ascii;
		for (int c = 0; c <= std::numeric_limits<signed char>::max(); c++)
		{
			ascii += static_cast<char>(c);
		}
		const std::string written = Json::Write(ascii);
		Check(written.starts_with(R"("\u0000\u0001\u0002\u0003\u0004\u0005\u0006\u0007\b\t\n\u000b\f\r\u000e)") &&
			written.find(R"(\u001f !\"#)") != std::string::npos && written.find(R"(./0)") != std::string::npos &&
			written.find(R"([\\])") != std::string::npos && written.ends_with("}~\x7F\""), "Write escapes the control characters, quotes and backslashes: " + written);
		Check(*Json::Parse(written, c_source).AsString() == ascii, "every ASCII character goes through Write and Parse");
		Check(*Json::Parse(Json::Write(expected), c_source).AsString() == expected, "every escape goes through Write and Parse");

		CheckThrows([] { Json::Write(std::string("bad \xFF")); }, "writing a string that is not UTF-8 throws");
		CheckThrows([] { Json::Write(std::string("half \xE2\x82")); }, "writing a string that ends inside a UTF-8 sequence throws");
		Object badName;
		badName.push_back({ "\xC0\xAF", 1 });
		CheckThrows([&] { Json::Write(badName); }, "writing a name that is not UTF-8 throws");
	}

	void TestStringErrors()
	{
		CheckRejects("\"\x80\"", "line 1, column 2", "not UTF-8", "a continuation byte alone");
		CheckRejects("\"\xC0\xAF\"", "line 1, column 2", "not UTF-8", "an overlong sequence of two bytes");
		CheckRejects("\"\xE0\x80\xAF\"", "line 1, column 2", "not UTF-8", "an overlong sequence of three bytes");
		CheckRejects("\"\xF0\x80\x80\xAF\"", "line 1, column 2", "not UTF-8", "an overlong sequence of four bytes");
		CheckRejects("\"\xED\xA0\x80\"", "line 1, column 2", "not UTF-8", "a surrogate in UTF-8");
		CheckRejects("\"\xF4\x90\x80\x80\"", "line 1, column 2", "not UTF-8", "a code point above U+10FFFF");
		CheckRejects("\"\xF5\x80\x80\x80\"", "line 1, column 2", "not UTF-8", "the byte 0xF5");
		CheckRejects("\"\xFF\"", "line 1, column 2", "not UTF-8", "the byte 0xFF");
		CheckRejects("\"\xE2\x82\"", "line 1, column 2", "not UTF-8", "a sequence cut by the end of the string");
		CheckRejects("\"\xE2\x82", "line 1, column 2", "not UTF-8", "a sequence cut by the end of the text");
		CheckRejects("\xC3\xA9", "line 1, column 1", "byte 0xC3", "UTF-8 outside a string");

		CheckRejects(R"("\uD800")", "line 1, column 2", "high surrogate without a low surrogate", "a high surrogate alone");
		CheckRejects(R"("\uD800A")", "line 1, column 2", "high surrogate without a low surrogate", "a high surrogate before another escape");
		CheckRejects(R"("\uDBFF")", "line 1, column 2", "high surrogate without a low surrogate", "a high surrogate before a code point above the low surrogates");
		CheckRejects(R"("\uDC00")", "line 1, column 2", "low surrogate without a high surrogate", "a low surrogate alone");
		CheckRejects(R"("\u12G4")", "line 1, column 2", "4 hexadecimal digits", "a \\u escape with a letter that is not hexadecimal");
		CheckRejects(R"("\u12")", "line 1, column 2", "4 hexadecimal digits", "a \\u escape with too few digits");
		CheckRejects(R"("\u-123")", "line 1, column 2", "4 hexadecimal digits", "a \\u escape with a sign");
		CheckRejects(R"("\x41")", "line 1, column 2", "escape is not one of", "an unknown escape");
		CheckRejects(R"("\)", "line 1, column 1", "string does not end", "a string that ends in an escape");
		CheckRejects("\"a\tb\"", "line 1, column 3", "control character 0x09", "a tab in a string");
		CheckRejects(std::string_view("\"a\0b\"", 5), "line 1, column 3", "control character 0x00", "a NUL character in a string");
		CheckRejects("[\"abc", "line 1, column 2", "string does not end", "a string that does not end");
	}

	// ---------------------------------------------------------------------------------------------------------------- Numbers

	template <typename T>
	std::optional<T> Read(std::string_view text)
	{
		return Json::Parse(text, c_source).AsNumber<T>();
	}

	template <typename T>
	bool SameBits(std::optional<T> actual, T expected)
	{
		return actual.has_value() && std::bit_cast<std::conditional_t<sizeof(T) == sizeof(uint32_t), uint32_t, uint64_t>>(*actual) ==
			std::bit_cast<std::conditional_t<sizeof(T) == sizeof(uint32_t), uint32_t, uint64_t>>(expected);
	}

	// Write and Parse give back the same bits.
	template <typename T>
	bool RoundTrips(T number)
	{
		return SameBits(Read<T>(Json::Write(number)), number);
	}

	void TestIntegers()
	{
		using Int32 = std::numeric_limits<int32_t>;
		using UInt32 = std::numeric_limits<uint32_t>;
		using Int64 = std::numeric_limits<int64_t>;
		using UInt64 = std::numeric_limits<uint64_t>;
		Check(Read<int32_t>("2147483647") == Int32::max() && Read<int32_t>("-2147483648") == Int32::min(), "the ends of int32_t");
		Check(!Read<int32_t>("2147483648") && !Read<int32_t>("-2147483649"), "beyond the ends of int32_t");
		Check(Read<uint32_t>("4294967295") == UInt32::max() && Read<uint32_t>("0") == 0u, "the ends of uint32_t");
		Check(!Read<uint32_t>("4294967296") && !Read<uint32_t>("-1"), "beyond the ends of uint32_t");
		Check(Read<int64_t>("9223372036854775807") == Int64::max() && Read<int64_t>("-9223372036854775808") == Int64::min(), "the ends of int64_t");
		Check(!Read<int64_t>("9223372036854775808") && !Read<int64_t>("-9223372036854775809"), "beyond the ends of int64_t");
		Check(Read<uint64_t>("18446744073709551615") == UInt64::max() && !Read<uint64_t>("18446744073709551616"), "the end of uint64_t and beyond");
		Check(!Read<int32_t>("1.5") && !Read<int32_t>("1.0") && !Read<int32_t>("1e2") && !Read<int32_t>("1E2"),
			"a number with a fraction or an exponent is no integer");
		Check(Read<double>("1.5") == 1.5 && Read<double>("1.0") == 1.0 && Read<double>("1e2") == 100.0, "but it is a double");
		Check(Read<int32_t>("-0") == 0, "-0 is the integer 0");

		Check(Json::Write(Int64::min()) == "-9223372036854775808" && Json::Write(UInt64::max()) == "18446744073709551615" &&
			Json::Write(4000000000u) == "4000000000" && Json::Write(0) == "0", "integers are written exactly");
	}

	void TestReals()
	{
		using Float = std::numeric_limits<float>;
		using Double = std::numeric_limits<double>;
		Check(Json::Write(0.1f) == "0.1" && Json::Write(16.0f) == "16" && Json::Write(1e-30f) == "1e-30" && Json::Write(-2.25f) == "-2.25" &&
			Json::Write(100000.0f) == "1e+05" && Json::Write(0.1) == "0.1", "the shortest text");
		Check(Json::Write(-0.0f) == "-0" && SameBits(Read<float>("-0"), -0.0f) && SameBits(Read<double>("-0.0"), -0.0), "-0 keeps its sign");

		const float floats[] = { 0.1f, 1.0f / 3.0f, 0.6f, 1e-30f, Float::max(), -Float::max(), Float::min(), Float::denorm_min(),
			-Float::denorm_min(), Float::epsilon(), 16777216.0f, 3.14159265f };
		for (const float number : floats)
		{
			Check(RoundTrips(number), std::format("the float {} goes through Write and Parse", number));
		}
		const double doubles[] = { 0.1, 1.0 / 3.0, Double::max(), Double::min(), Double::denorm_min(), -Double::denorm_min(), 9007199254740993.0 };
		for (const double number : doubles)
		{
			Check(RoundTrips(number), std::format("the double {} goes through Write and Parse", number));
		}

		constexpr int c_randomNumbers = 5000;
		constexpr unsigned c_seed = 2468;
		std::mt19937_64 random(c_seed);
		int wrongFloats = 0;
		int wrongDoubles = 0;
		for (int i = 0; i < c_randomNumbers; i++)
		{
			const uint64_t bits = random();
			const float number = std::bit_cast<float>(static_cast<uint32_t>(bits));
			if (std::isfinite(number) && !RoundTrips(number))
			{
				wrongFloats++;
			}
			const double other = std::bit_cast<double>(bits);
			if (std::isfinite(other) && !RoundTrips(other))
			{
				wrongDoubles++;
			}
		}
		Check(wrongFloats == 0 && wrongDoubles == 0, std::format("{} floats and {} doubles of random bits change through Write and Parse",
			wrongFloats, wrongDoubles));

		Check(Read<double>("1E5") == 1e5 && Read<double>("1e+5") == 1e5 && Read<double>("1e-5") == 1e-5 && Read<double>("-1.5e-3") == -1.5e-3 &&
			Read<double>("0e0") == 0.0, "exponents");
		Check(Read<float>("2") == 2.0f && Read<double>("123456789012345678901234567890") == 123456789012345678901234567890.0,
			"integers as reals");
		Check(!Read<float>("1e39") && Read<double>("1e39") == 1e39 && !Read<double>("1e400") && !Read<double>("1e99999999999999999999"),
			"a real beyond the range of the type is nothing");

		CheckThrows([] { Value{ Float::quiet_NaN() }; }, "NaN throws");
		CheckThrows([] { Value{ Float::infinity() }; }, "infinity throws");
		CheckThrows([] { Value{ -Double::infinity() }; }, "minus infinity throws");
	}

	void TestNumberErrors()
	{
		CheckRejects("01", "line 1, column 2", "goes on after the value", "a number with a leading zero");
		CheckRejects("-", "line 1, column 2", "ends where a digit should be", "a minus without digits");
		CheckRejects("1.", "line 1, column 3", "digit of the fraction", "a point without digits after it");
		CheckRejects("1.e3", "line 1, column 3", "digit of the fraction", "a point before the exponent");
		CheckRejects(".5", "line 1, column 1", "expected a value instead of '.'", "a point without digits before it");
		CheckRejects("+1", "line 1, column 1", "expected a value instead of '+'", "a plus sign");
		CheckRejects("1e", "line 1, column 3", "digit of the exponent", "an exponent without digits");
		CheckRejects("1e+", "line 1, column 4", "digit of the exponent", "an exponent sign without digits");
		CheckRejects("0x10", "line 1, column 2", "goes on after the value", "a hexadecimal number");
		CheckRejects("--1", "line 1, column 2", "expected a digit instead of '-'", "two minus signs");
		CheckRejects("NaN", "line 1, column 1", "expected a value instead of 'N'", "NaN");
		CheckRejects("Infinity", "line 1, column 1", "expected a value instead of 'I'", "Infinity");
		CheckRejects("-Infinity", "line 1, column 2", "expected a digit instead of 'I'", "-Infinity");
	}

	// ---------------------------------------------------------------------------------------------------------------- Errors

	void TestSyntaxErrors()
	{
		CheckRejects("", "line 1, column 1", "ends where a value should be", "an empty text");
		CheckRejects(" \n ", "line 2, column 2", "ends where a value should be", "whitespace alone");
		CheckRejects("{", "line 1, column 2", "ends where a name in quotes should be", "an object that does not end");
		CheckRejects("[1", "line 1, column 3", "ends where , or ] should be", "an array that does not end");
		CheckRejects("[1,]", "line 1, column 4", "expected a value instead of ']'", "a comma at the end of an array");
		CheckRejects(R"({"a":1,})", "line 1, column 8", "expected a name in quotes instead of '}'", "a comma at the end of an object");
		CheckRejects(R"({"a" 1})", "line 1, column 6", "expected : instead of '1'", "a member without a colon");
		CheckRejects("{1:2}", "line 1, column 2", "expected a name in quotes instead of '1'", "a name without quotes");
		CheckRejects("{'a':2}", "line 1, column 2", "expected a name in quotes instead of '''", "a name in single quotes");
		CheckRejects("[1 2]", "line 1, column 4", "expected , or ] instead of '2'", "elements without a comma");
		CheckRejects(R"({"a":1 "b":2})", "line 1, column 8", "expected , or } instead of '\"'", "members without a comma");
		CheckRejects("tru", "line 1, column 1", "expected true", "a cut true");
		CheckRejects("True", "line 1, column 1", "expected a value instead of 'T'", "True");
		CheckRejects("nul", "line 1, column 1", "expected null", "a cut null");
		CheckRejects("falsey", "line 1, column 6", "goes on after the value", "false with more letters");
		CheckRejects(std::string_view("\0", 1), "line 1, column 1", "byte 0x00", "a NUL character");

		CheckRejects("// comment\n1", "line 1, column 1", "expected a value instead of '/'", "a line comment before the value");
		CheckRejects("/* comment */ 1", "line 1, column 1", "expected a value instead of '/'", "a block comment before the value");
		CheckRejects("1 // comment", "line 1, column 3", "goes on after the value", "a comment after the value");
		CheckRejects("[1, /* comment */ 2]", "line 1, column 5", "expected a value instead of '/'", "a comment inside an array");

		CheckRejects("1 2", "line 1, column 3", "goes on after the value", "two values");
		CheckRejects("{} x", "line 1, column 4", "goes on after the value", "a letter after the value");
		CheckRejects("[]]", "line 1, column 3", "goes on after the value", "a bracket after the value");

		CheckRejects(R"({"a":1,"a":2})", "line 1, column 8", "already has a member of this name", "a name twice");
		CheckRejects(R"({"a":1,"b":2,"a":3})", "line 1, column 14", "already has a member of this name", "a name twice, once escaped");
		Check(ParseError(R"({"a":{"a":1},"b":{"a":2}})").empty(), "objects inside one another may use the same names");

		CheckRejects("{\n  \"a\": 1,\n  \"\xED\x95\x9C\": tru\n}", "line 3, column 8", "expected true", "an error after a Hangul syllable on the third line");
		CheckRejects("[\r\n1,\r\n]", "line 3, column 1", "expected a value", "an error after CR LF line ends");

		const std::string named = ParseError("[1");
		Check(named.starts_with("Test text, JSON line 1, column 3: "), "the error starts with the name of the text: " + named);
	}

	void TestLimits()
	{
		using Json::c_maxDepth;
		Check(ParseError(Nested("[", "", "]", c_maxDepth)).empty(), "arrays nested as deep as the limit");
		CheckRejects(Nested("[", "", "]", c_maxDepth + 1), std::format("column {}", c_maxDepth + 1), "nest deeper than", "arrays nested deeper than the limit");
		const std::string_view objectStart = R"({"a":)";
		Check(ParseError(Nested(objectStart, "0", "}", c_maxDepth)).empty(), "objects nested as deep as the limit");
		CheckRejects(Nested(objectStart, "0", "}", c_maxDepth + 1), std::format("column {}", objectStart.size() * c_maxDepth + 1), "nest deeper than",
			"objects nested deeper than the limit");
		constexpr size_t c_deepNesting = 1000000;
		CheckRejects(std::string(c_deepNesting, '['), "line 1", "nest deeper than", "a million brackets, without overflowing the stack");

		Value deep;
		for (size_t i = 0; i < c_maxDepth; i++)
		{
			deep = Array{ std::move(deep) };
		}
		Check(Json::Parse(Json::Write(deep), c_source).AsArray() != nullptr, "Write writes arrays nested as deep as the limit");
		deep = Array{ std::move(deep) };
		CheckThrows([&] { Json::Write(deep); }, "writing arrays nested deeper than the limit throws");

		std::string longest(Json::c_maxTextBytes, ' ');
		longest[0] = '0';
		Check(ParseError(longest).empty(), "a text as long as the limit");
		longest += ' ';
		CheckRejects(longest, "line 1, column 1", "more than the", "a text longer than the limit");
	}

	void TestByteOrderMark()
	{
		const std::string_view mark = "\xEF\xBB\xBF";
		Check(ParseError(std::string(mark) + "{}").empty(), "a byte order mark at the start is skipped");
		CheckRejects(std::string(mark) + "\n x", "line 2, column 2", "expected a value instead of 'x'", "an error after a byte order mark");
		CheckRejects(std::string(mark) + std::string(mark) + "{}", "line 1, column 1", "byte 0xEF", "two byte order marks");
		CheckRejects("[" + std::string(mark) + "]", "line 1, column 2", "byte 0xEF", "a byte order mark inside");
		CheckRejects(mark, "line 1, column 1", "ends where a value should be", "a byte order mark alone");
		const std::string written = Json::Write(Sample());
		Check(!written.starts_with(mark) && written.find('\r') == std::string::npos, "Write writes no byte order mark and no CR");
	}
}

int main()
{
	try
	{
		TestWriteAndParse();
		TestEscapes();
		TestStringErrors();
		TestIntegers();
		TestReals();
		TestNumberErrors();
		TestSyntaxErrors();
		TestLimits();
		TestByteOrderMark();
	}
	catch (const std::exception& exception)
	{
		std::printf("FAILED with an exception: %s\n", exception.what());
		return 1;
	}

	std::printf("%d checks, %d failed\n", g_checks, g_failures);
	return g_failures == 0 ? 0 : 1;
}
