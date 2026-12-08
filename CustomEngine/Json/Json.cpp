#include "Json.h"

#include <algorithm>
#include <cstdint>
#include <numeric>
#include <span>
#include <tuple>

namespace Json
{
	namespace
	{
		constexpr std::string_view c_byteOrderMark = "\xEF\xBB\xBF";
		constexpr std::string_view c_whitespace = " \t\n\r";	// RFC 8259 section 2.
		constexpr unsigned char c_firstNonControl = 0x20;	// A string holds the characters below it only escaped.
		constexpr unsigned char c_firstNonAscii = 0x80;
		constexpr size_t c_hexDigitsOfEscape = 4;	// \uXXXX
		constexpr int c_hexBase = 16;
		constexpr size_t c_indentSpaces = 2;
		// Room for the elements of an array or the members of an object from the first one: most are as few, and each regrowth
		// moves them.
		constexpr size_t c_initialCapacity = 4;

		// The well-formed UTF-8 sequences of more than one byte (RFC 3629 section 4): the range of the first byte, the range of
		// the second byte, and the length. The bytes after the second are continuation bytes.
		struct Utf8Sequence
		{
			unsigned char firstMin;
			unsigned char firstMax;
			unsigned char secondMin;
			unsigned char secondMax;
			size_t length;
		};

		constexpr Utf8Sequence c_utf8Sequences[] =
		{
			{ 0xC2, 0xDF, 0x80, 0xBF, 2 },
			{ 0xE0, 0xE0, 0xA0, 0xBF, 3 },
			{ 0xE1, 0xEC, 0x80, 0xBF, 3 },
			{ 0xED, 0xED, 0x80, 0x9F, 3 },
			{ 0xEE, 0xEF, 0x80, 0xBF, 3 },
			{ 0xF0, 0xF0, 0x90, 0xBF, 4 },
			{ 0xF1, 0xF3, 0x80, 0xBF, 4 },
			{ 0xF4, 0xF4, 0x80, 0x8F, 4 },
		};
		constexpr unsigned char c_continuationMin = 0x80;
		constexpr unsigned char c_continuationMax = 0xBF;

		// UTF-16 surrogates, which a \u escape uses for a code point above U+FFFF (RFC 8259 section 7).
		constexpr char32_t c_highSurrogateMin = 0xD800;
		constexpr char32_t c_lowSurrogateMin = 0xDC00;
		constexpr char32_t c_lowSurrogateMax = 0xDFFF;
		constexpr char32_t c_firstSupplementary = 0x10000;
		constexpr unsigned c_bitsPerSurrogate = 10;

		bool IsContinuation(unsigned char byte)
		{
			return byte >= c_continuationMin && byte <= c_continuationMax;
		}

		bool IsDigit(char c)
		{
			return c >= '0' && c <= '9';
		}

		// A character that a string holds as it is.
		bool IsPlain(unsigned char c)
		{
			return c >= c_firstNonControl && c < c_firstNonAscii && c != '"' && c != '\\';
		}

		// The length of the well-formed UTF-8 sequence that starts the text, whose first byte is not ASCII, or 0 if there is none.
		size_t SequenceLength(std::string_view text)
		{
			const auto byte = [&](size_t index) { return static_cast<unsigned char>(text[index]); };
			for (const Utf8Sequence& sequence : c_utf8Sequences)
			{
				if (byte(0) < sequence.firstMin || byte(0) > sequence.firstMax)
				{
					continue;
				}
				if (text.size() < sequence.length || byte(1) < sequence.secondMin || byte(1) > sequence.secondMax)
				{
					return 0;
				}
				for (size_t i = 2; i < sequence.length; i++)
				{
					if (!IsContinuation(byte(i)))
					{
						return 0;
					}
				}
				return sequence.length;
			}
			return 0;
		}

		// RFC 3629 section 3. The code point is not a surrogate and at most U+10FFFF.
		void AppendUtf8(std::string& text, char32_t codePoint)
		{
			constexpr char32_t c_maxOneByte = 0x7F;
			constexpr char32_t c_maxTwoBytes = 0x7FF;
			constexpr char32_t c_maxThreeBytes = 0xFFFF;
			constexpr char32_t c_twoBytesLead = 0xC0;
			constexpr char32_t c_threeBytesLead = 0xE0;
			constexpr char32_t c_fourBytesLead = 0xF0;
			constexpr char32_t c_continuationLead = 0x80;
			constexpr char32_t c_continuationMask = 0x3F;
			constexpr unsigned c_bitsPerContinuation = 6;

			// The first byte, with the bits above those of the continuation bytes that follow it.
			const auto first = [&](char32_t lead, unsigned continuations)
			{
				return static_cast<char>(lead | (codePoint >> (c_bitsPerContinuation * continuations)));
			};
			// The continuation byte with `index` continuation bytes after it.
			const auto continuation = [&](unsigned index)
			{
				return static_cast<char>(c_continuationLead | ((codePoint >> (c_bitsPerContinuation * index)) & c_continuationMask));
			};
			if (codePoint <= c_maxOneByte)
			{
				text += static_cast<char>(codePoint);
			}
			else if (codePoint <= c_maxTwoBytes)
			{
				text += { first(c_twoBytesLead, 1), continuation(0) };
			}
			else if (codePoint <= c_maxThreeBytes)
			{
				text += { first(c_threeBytesLead, 2), continuation(1), continuation(0) };
			}
			else
			{
				text += { first(c_fourBytesLead, 3), continuation(2), continuation(1), continuation(0) };
			}
		}
	}

	// Reads by recursive descent, which c_maxDepth keeps from overflowing the stack.
	class Parser
	{
	public:
		Parser(std::string_view text, std::string_view source) : m_text(text), m_source(source) {}

		Value Document()
		{
			if (m_text.size() > c_maxTextBytes)
			{
				Fail(std::format("the text has {} bytes, more than the {} allowed", m_text.size(), c_maxTextBytes));
			}
			if (m_text.starts_with(c_byteOrderMark))
			{
				m_text.remove_prefix(c_byteOrderMark.size());
			}
			SkipWhitespace();
			Value value;
			ParseValue(value, 0);
			SkipWhitespace();
			if (!AtEnd())
			{
				Fail("the text goes on after the value");
			}
			return value;
		}

	private:
		[[noreturn]] void Fail(std::string_view message) const
		{
			FailAt(m_position, message);
		}

		// The column counts code points, as editors do.
		[[noreturn]] void FailAt(size_t position, std::string_view message) const
		{
			size_t line = 1;
			size_t column = 1;
			for (size_t i = 0; i < position; i++)
			{
				if (m_text[i] == '\n')
				{
					line++;
					column = 1;
				}
				else if (!IsContinuation(static_cast<unsigned char>(m_text[i])))
				{
					column++;
				}
			}
			throw std::runtime_error(std::format("{}, JSON line {}, column {}: {}.", m_source, line, column, message));
		}

		// The message for what is at the position, where `expected` should be.
		std::string Expected(std::string_view expected) const
		{
			if (AtEnd())
			{
				return std::format("the text ends where {} should be", expected);
			}
			const unsigned char c = static_cast<unsigned char>(m_text[m_position]);
			if (c >= c_firstNonControl && c < c_firstNonAscii)
			{
				return std::format("expected {} instead of '{}'", expected, static_cast<char>(c));
			}
			return std::format("expected {} instead of the byte 0x{:02X}", expected, c);
		}

		bool AtEnd() const
		{
			return m_position == m_text.size();
		}

		// Consumes the character if it is next.
		bool Consume(char c)
		{
			if (AtEnd() || m_text[m_position] != c)
			{
				return false;
			}
			m_position++;
			return true;
		}

		// Returns whether there was a digit.
		bool SkipDigits()
		{
			const size_t start = m_position;
			while (!AtEnd() && IsDigit(m_text[m_position]))
			{
				m_position++;
			}
			return m_position > start;
		}

		void SkipWhitespace()
		{
			m_position = std::min(m_text.find_first_not_of(c_whitespace, m_position), m_text.size());
		}

		void CheckDepth(size_t depth) const
		{
			if (depth > c_maxDepth)
			{
				Fail(std::format("arrays and objects nest deeper than {}", c_maxDepth));
			}
		}

		// Reads into a value that is null. depth: of the arrays and objects that hold the value.
		void ParseValue(Value& value, size_t depth)
		{
			if (!AtEnd())
			{
				switch (m_text[m_position])
				{
				case '{':
					ParseObject(value.m_value.emplace<Object>(), depth + 1);
					return;
				case '[':
					ParseArray(value.m_value.emplace<Array>(), depth + 1);
					return;
				case '"':
					ParseString(value.m_value.emplace<std::string>());
					return;
				case 't':
					ExpectWord("true");
					value.m_value = true;
					return;
				case 'f':
					ExpectWord("false");
					value.m_value = false;
					return;
				case 'n':
					ExpectWord("null");
					return;
				default:
					if (m_text[m_position] == '-' || IsDigit(m_text[m_position]))
					{
						ParseNumber(value.m_value.emplace<Value::NumberText>().text);
						return;
					}
				}
			}
			Fail(Expected("a value"));
		}

		void ExpectWord(std::string_view word)
		{
			if (m_text.substr(m_position, word.size()) != word)
			{
				Fail(std::format("expected {}", word));
			}
			m_position += word.size();
		}

		// RFC 8259 section 6. The number keeps its text.
		void ParseNumber(std::string& text)
		{
			const size_t start = m_position;
			Consume('-');
			if (!Consume('0') && !SkipDigits())
			{
				Fail(Expected("a digit"));
			}
			if (Consume('.') && !SkipDigits())
			{
				Fail(Expected("a digit of the fraction"));
			}
			if (Consume('e') || Consume('E'))
			{
				if (!Consume('+'))
				{
					Consume('-');
				}
				if (!SkipDigits())
				{
					Fail(Expected("a digit of the exponent"));
				}
			}
			text = m_text.substr(start, m_position - start);
		}

		// The values are read where they stay, which saves moving them.
		void ParseArray(Array& array, size_t depth)
		{
			CheckDepth(depth);
			m_position++;	// [
			SkipWhitespace();
			if (Consume(']'))
			{
				return;
			}
			array.reserve(c_initialCapacity);
			while (true)
			{
				ParseValue(array.emplace_back(), depth);
				SkipWhitespace();
				if (Consume(']'))
				{
					return;
				}
				if (!Consume(','))
				{
					Fail(Expected(", or ]"));
				}
				SkipWhitespace();
			}
		}

		void ParseObject(Object& object, size_t depth)
		{
			CheckDepth(depth);
			m_position++;	// {
			// The positions of the names of this object follow those of the objects that hold it.
			const size_t firstName = m_namePositions.size();
			SkipWhitespace();
			if (!Consume('}'))
			{
				object.reserve(c_initialCapacity);
				while (true)
				{
					if (AtEnd() || m_text[m_position] != '"')
					{
						Fail(Expected("a name in quotes"));
					}
					m_namePositions.push_back(m_position);
					Member& member = object.emplace_back();
					ParseString(member.name);
					SkipWhitespace();
					if (!Consume(':'))
					{
						Fail(Expected(":"));
					}
					SkipWhitespace();
					ParseValue(member.value, depth);
					SkipWhitespace();
					if (Consume('}'))
					{
						break;
					}
					if (!Consume(','))
					{
						Fail(Expected(", or }"));
					}
					SkipWhitespace();
				}
			}
			CheckNames(object, std::span(m_namePositions).subspan(firstName));
			m_namePositions.resize(firstName);
		}

		// Throws for a name that repeats. Sorts instead of hashing, so that many names take n log n time whatever they are.
		// positions: of the names.
		void CheckNames(const Object& object, std::span<const size_t> positions)
		{
			m_order.resize(object.size());
			std::iota(m_order.begin(), m_order.end(), size_t{ 0 });
			// The index breaks ties, so that the later of two equal names comes second.
			std::ranges::sort(m_order, [&](size_t a, size_t b) { return std::tie(object[a].name, a) < std::tie(object[b].name, b); });
			for (size_t i = 1; i < m_order.size(); i++)
			{
				if (object[m_order[i]].name == object[m_order[i - 1]].name)
				{
					FailAt(positions[m_order[i]], "the object already has a member of this name");
				}
			}
		}

		// Reads into an empty string.
		void ParseString(std::string& text)
		{
			const size_t start = m_position;
			m_position++;	// "
			while (true)
			{
				if (AtEnd())
				{
					FailAt(start, "the string does not end");
				}
				const unsigned char c = static_cast<unsigned char>(m_text[m_position]);
				if (c == '"')
				{
					m_position++;
					return;
				}
				if (c == '\\')
				{
					ParseEscape(text, start);
				}
				else if (c < c_firstNonControl)
				{
					Fail(std::format("the control character 0x{:02X} is in a string without an escape", c));
				}
				else if (c < c_firstNonAscii)
				{
					// The characters up to the next one that needs a check, at once.
					const size_t run = m_position;
					while (!AtEnd() && IsPlain(static_cast<unsigned char>(m_text[m_position])))
					{
						m_position++;
					}
					text.append(m_text.substr(run, m_position - run));
				}
				else
				{
					const size_t length = SequenceLength(m_text.substr(m_position));
					if (length == 0)
					{
						Fail("the text is not UTF-8 here");
					}
					text.append(m_text.substr(m_position, length));
					m_position += length;
				}
			}
		}

		// stringStart: of the string, for the error when it ends in the escape.
		void ParseEscape(std::string& text, size_t stringStart)
		{
			const size_t start = m_position;
			m_position++;	// backslash
			if (AtEnd())
			{
				FailAt(stringStart, "the string does not end");
			}
			switch (m_text[m_position++])
			{
			case '"':
				text += '"';
				return;
			case '\\':
				text += '\\';
				return;
			case '/':
				text += '/';
				return;
			case 'b':
				text += '\b';
				return;
			case 'f':
				text += '\f';
				return;
			case 'n':
				text += '\n';
				return;
			case 'r':
				text += '\r';
				return;
			case 't':
				text += '\t';
				return;
			case 'u':
				break;
			default:
				FailAt(start, "the escape is not one of \\\" \\\\ \\/ \\b \\f \\n \\r \\t \\u");
			}

			char32_t codePoint = ParseHexDigits(start);
			if (codePoint >= c_lowSurrogateMin && codePoint <= c_lowSurrogateMax)
			{
				FailAt(start, "the escape is a low surrogate without a high surrogate before it");
			}
			if (codePoint >= c_highSurrogateMin && codePoint < c_lowSurrogateMin)
			{
				const size_t lowStart = m_position;
				if (!Consume('\\') || !Consume('u'))
				{
					FailAt(start, "the escape is a high surrogate without a low surrogate after it");
				}
				const char32_t low = ParseHexDigits(lowStart);
				if (low < c_lowSurrogateMin || low > c_lowSurrogateMax)
				{
					FailAt(start, "the escape is a high surrogate without a low surrogate after it");
				}
				codePoint = c_firstSupplementary + ((codePoint - c_highSurrogateMin) << c_bitsPerSurrogate) + (low - c_lowSurrogateMin);
			}
			AppendUtf8(text, codePoint);
		}

		// The digits after \u. escapeStart: of the backslash.
		char32_t ParseHexDigits(size_t escapeStart)
		{
			const std::string_view digits = m_text.substr(m_position, c_hexDigitsOfEscape);
			uint32_t value = 0;
			const std::from_chars_result parsed = std::from_chars(digits.data(), digits.data() + digits.size(), value, c_hexBase);
			if (digits.size() != c_hexDigitsOfEscape || parsed.ec != std::errc{} || parsed.ptr != digits.data() + digits.size())
			{
				FailAt(escapeStart, "\\u needs 4 hexadecimal digits");
			}
			m_position += c_hexDigitsOfEscape;
			return value;
		}

		std::string_view m_text;
		std::string_view m_source;
		size_t m_position = 0;
		std::vector<size_t> m_namePositions;	// Of the objects that are open, the outermost first.
		std::vector<size_t> m_order;	// For CheckNames, kept to save allocations.
	};

	class Writer
	{
	public:
		// depth: of the arrays and objects that hold the value.
		void Write(const Value& value, size_t depth)
		{
			if (value.IsNull())
			{
				m_text += "null";
			}
			else if (const bool* const boolean = value.AsBool())
			{
				m_text += *boolean ? "true" : "false";
			}
			else if (const Value::NumberText* const number = std::get_if<Value::NumberText>(&value.m_value))
			{
				m_text += number->text;
			}
			else if (const std::string* const text = value.AsString())
			{
				String(*text);
			}
			else if (const Array* const array = value.AsArray())
			{
				WriteArray(*array, depth + 1);
			}
			else
			{
				WriteObject(*value.AsObject(), depth + 1);
			}
		}

		std::string Take()
		{
			return std::move(m_text);
		}

	private:
		static void CheckDepth(size_t depth)
		{
			if (depth > c_maxDepth)
			{
				throw std::runtime_error(std::format("JSON cannot hold arrays and objects nested deeper than {}.", c_maxDepth));
			}
		}

		// Starts a line indented for the depth.
		void NewLine(size_t depth)
		{
			m_text += '\n';
			m_text.append(depth * c_indentSpaces, ' ');
		}

		void WriteArray(const Array& array, size_t depth)
		{
			CheckDepth(depth);
			if (array.empty())
			{
				m_text += "[]";
				return;
			}
			const bool oneLine = std::ranges::none_of(array, [](const Value& element) { return element.AsArray() != nullptr ||
				element.AsObject() != nullptr; });
			m_text += '[';
			for (size_t i = 0; i < array.size(); i++)
			{
				if (i > 0)
				{
					m_text += oneLine ? ", " : ",";
				}
				if (!oneLine)
				{
					NewLine(depth);
				}
				Write(array[i], depth);
			}
			if (!oneLine)
			{
				NewLine(depth - 1);
			}
			m_text += ']';
		}

		void WriteObject(const Object& object, size_t depth)
		{
			CheckDepth(depth);
			if (object.empty())
			{
				m_text += "{}";
				return;
			}
			m_text += '{';
			for (size_t i = 0; i < object.size(); i++)
			{
				if (i > 0)
				{
					m_text += ',';
				}
				NewLine(depth);
				String(object[i].name);
				m_text += ": ";
				Write(object[i].value, depth);
			}
			NewLine(depth - 1);
			m_text += '}';
		}

		void String(std::string_view text)
		{
			m_text += '"';
			for (size_t i = 0; i < text.size();)
			{
				const unsigned char c = static_cast<unsigned char>(text[i]);
				if (c >= c_firstNonAscii)
				{
					const size_t length = SequenceLength(text.substr(i));
					if (length == 0)
					{
						throw std::runtime_error(std::format("JSON cannot hold the string that starts with \"{}\": it is not UTF-8 after that.",
							text.substr(0, i)));
					}
					m_text.append(text.substr(i, length));
					i += length;
					continue;
				}
				switch (c)
				{
				case '"':
					m_text += "\\\"";
					break;
				case '\\':
					m_text += "\\\\";
					break;
				case '\b':
					m_text += "\\b";
					break;
				case '\f':
					m_text += "\\f";
					break;
				case '\n':
					m_text += "\\n";
					break;
				case '\r':
					m_text += "\\r";
					break;
				case '\t':
					m_text += "\\t";
					break;
				default:
					if (c < c_firstNonControl)
					{
						m_text += std::format("\\u{:0{}x}", c, c_hexDigitsOfEscape);
					}
					else
					{
						m_text += static_cast<char>(c);
					}
				}
				i++;
			}
			m_text += '"';
		}

		std::string m_text;
	};

	const Value* Value::Find(std::string_view name) const
	{
		if (const Object* const object = AsObject())
		{
			for (const Member& member : *object)
			{
				if (member.name == name)
				{
					return &member.value;
				}
			}
		}
		return nullptr;
	}

	Value Parse(std::string_view text, std::string_view source)
	{
		return Parser(text, source).Document();
	}

	std::string Write(const Value& value)
	{
		Writer writer;
		writer.Write(value, 0);
		return writer.Take();
	}
}
