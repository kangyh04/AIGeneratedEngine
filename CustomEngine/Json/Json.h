// Reads and writes JSON text (RFC 8259) in UTF-8, and the same values as binary data, which reads faster and in part.
#pragma once

#include <charconv>
#include <cmath>
#include <concepts>
#include <cstddef>
#include <format>
#include <functional>
#include <iterator>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

namespace Json
{
	// Parse rejects longer data and deeper nesting, so that untrusted data takes bounded memory and stack. Parsing takes up to
	// about 90 times the size of a text, for arrays of one element nested in one another, and up to about 50 times that of binary
	// data, for an array of nulls, so that the longest data stays under 1 GiB.
	constexpr size_t c_maxTextBytes = size_t{ 8 } << 20;	// 8 MiB, also of binary data.
	constexpr size_t c_maxDepth = 64;	// Arrays and objects inside one another.

	class Value;
	struct Member;
	using Array = std::vector<Value>;
	using Object = std::vector<Member>;	// In order. Parse rejects a name that repeats.

	template <typename T>
	concept Number = std::is_arithmetic_v<T> && !std::same_as<T, bool>;

	// null, a bool, a number, a string, an array or an object. A number keeps its text, so that it converts exactly to each type.
	class Value
	{
	public:
		Value() = default;	// null
		Value(std::nullptr_t) {}
		// A template, so that pointers and numbers do not convert to a bool.
		template <std::same_as<bool> T>
		Value(T boolean) : m_value(boolean) {}
		// The shortest text that reads back as the same number. Throws std::runtime_error for NaN and infinity, which JSON lacks.
		template <Number T>
		Value(T number);
		Value(std::string text) : m_value(std::move(text)) {}
		Value(const char* text) : m_value(std::string(text)) {}
		Value(Array array) : m_value(std::move(array)) {}
		Value(Object object) : m_value(std::move(object)) {}

		bool IsNull() const { return std::holds_alternative<std::nullptr_t>(m_value); }
		const bool* AsBool() const { return std::get_if<bool>(&m_value); }
		const std::string* AsString() const { return std::get_if<std::string>(&m_value); }
		const Array* AsArray() const { return std::get_if<Array>(&m_value); }
		const Object* AsObject() const { return std::get_if<Object>(&m_value); }

		// The number as a T if T holds it: for an integer type, written without fraction or exponent and in the range of T; for a
		// floating-point type, rounded to the nearest T and in its range (std::from_chars). Nothing for another value.
		template <Number T>
		std::optional<T> AsNumber() const;

		// The value of the member with this name if this is an object that has one, nullptr otherwise.
		const Value* Find(std::string_view name) const;

	private:
		friend class Parser;
		friend class Writer;
		friend class BinaryParser;
		friend class BinaryWriter;

		struct NumberText
		{
			std::string text;
		};

		std::variant<std::nullptr_t, bool, NumberText, std::string, Array, Object> m_value;
	};

	struct Member
	{
		std::string name;
		Value value;
	};

	// What Parse throws for a text. The message has the line and the column too.
	struct TextError : std::runtime_error
	{
		TextError(const std::string& message, size_t lineOfError, size_t columnOfError) :
			std::runtime_error(message), line(lineOfError), column(columnOfError) {}

		size_t line;	// From 1.
		size_t column;	// From 1, in code points.
	};

	// Reads a JSON text or the data of WriteBinary, which the first byte tells apart. A UTF-8 byte order mark at the start of a text
	// is skipped. Throws std::runtime_error with `source`, which names the text or the data (like a file), and the line and the
	// column of a text (TextError) or the byte of binary data, for what is not JSON, is not UTF-8, has an object with a name that
	// repeats, or exceeds c_maxTextBytes or c_maxDepth.
	Value Parse(std::string_view text, std::string_view source);

	// Copies the next bytes of data into all of `bytes`.
	using ReadBytes = std::function<void(std::span<char> bytes)>;

	// The members before the one named `member` of the object that the data of WriteBinary holds, of which it reads only the bytes
	// before the value of that member, or nothing if the data is not binary. Checks what it reads and the size of the data as Parse
	// does. size: of the data.
	std::optional<Value> ParseBinaryUntil(std::string_view member, size_t size, const ReadBytes& read, std::string_view source);

	// Writes the value indented, with LF line ends and no byte order mark; equal values give equal text. An array of numbers,
	// bools, strings and nulls takes one line. Throws std::runtime_error for a string or a name that is not UTF-8, and for nesting
	// deeper than c_maxDepth, so that Parse reads back every text it writes.
	std::string Write(const Value& value);

	// Writes the value as binary data, whose layout is in Json.cpp. Parse reads back exactly the same value, with the text of its
	// numbers, and equal values give equal data. Throws as Write does, and for data of more than c_maxTextBytes.
	std::string WriteBinary(const Value& value);

	template <Number T>
	Value::Value(T number)
	{
		if constexpr (std::is_floating_point_v<T>)
		{
			if (!std::isfinite(number))
			{
				throw std::runtime_error(std::format("JSON has no number for {}.", number));
			}
		}
		// Holds the longest shortest text of every arithmetic type, like "-2.2250738585072014e-308".
		constexpr size_t c_bufferSize = 32;
		char buffer[c_bufferSize];
		const std::to_chars_result written = std::to_chars(std::begin(buffer), std::end(buffer), number);
		m_value = NumberText{ std::string(std::begin(buffer), written.ptr) };
	}

	template <Number T>
	std::optional<T> Value::AsNumber() const
	{
		const NumberText* const number = std::get_if<NumberText>(&m_value);
		if (number == nullptr)
		{
			return std::nullopt;
		}
		const char* const end = number->text.data() + number->text.size();
		T result{};
		const std::from_chars_result parsed = std::from_chars(number->text.data(), end, result);
		if (parsed.ec != std::errc{} || parsed.ptr != end)
		{
			return std::nullopt;
		}
		return result;
	}
}
