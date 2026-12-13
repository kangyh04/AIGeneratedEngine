#include "Json.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <numeric>
#include <span>
#include <tuple>

// Binary data, little-endian, with no padding:
//   byte 0xC1, char[3] "JSN", uint32 version, uint32 size of the whole data in bytes, value
// where each value is
//   'n' (null), 'f' (false) or 't' (true)
//   '#', string: a number as its JSON text
//   '"', string
//   '[', uint32 count, count values: an array
//   '{', uint32 count, count times a string, the name, and a value: an object
// and each string is uint32 length in bytes and that much UTF-8.
// No UTF-8 text has the byte 0xC1 (RFC 3629 section 1), so that the first byte tells binary data from a text.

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

		constexpr char c_binaryMark = '\xC1';
		constexpr std::string_view c_binarySignature = "JSN";	// After the mark.
		constexpr uint32_t c_binaryVersion = 1;
		constexpr char c_nullTag = 'n';
		constexpr char c_falseTag = 'f';
		constexpr char c_trueTag = 't';
		constexpr char c_numberTag = '#';
		constexpr char c_stringTag = '"';
		constexpr char c_arrayTag = '[';
		constexpr char c_objectTag = '{';
		constexpr size_t c_minValueBytes = 1;	// null
		constexpr size_t c_minMemberBytes = sizeof(uint32_t) + c_minValueBytes;	// An empty name and null.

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

		// Where the text stops being UTF-8, or its size.
		size_t Utf8End(std::string_view text)
		{
			size_t position = 0;
			while (position < text.size())
			{
				const size_t length = static_cast<unsigned char>(text[position]) < c_firstNonAscii ? 1 : SequenceLength(text.substr(position));
				if (length == 0)
				{
					break;
				}
				position += length;
			}
			return position;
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

		struct NumberScan
		{
			size_t length;	// Of the number, or up to what is missing.
			std::string_view missing;	// What a number would have there, empty if it is one.
		};

		// The number that starts the text (RFC 8259 section 6).
		NumberScan ScanNumber(std::string_view text)
		{
			size_t position = 0;
			const auto consume = [&](char c)
			{
				const bool found = position < text.size() && text[position] == c;
				position += found;
				return found;
			};
			// Returns whether there was a digit.
			const auto skipDigits = [&]
			{
				const size_t start = position;
				while (position < text.size() && IsDigit(text[position]))
				{
					position++;
				}
				return position > start;
			};
			consume('-');
			if (!consume('0') && !skipDigits())
			{
				return { position, "a digit" };
			}
			if (consume('.') && !skipDigits())
			{
				return { position, "a digit of the fraction" };
			}
			if (consume('e') || consume('E'))
			{
				if (!consume('+'))
				{
					consume('-');
				}
				if (!skipDigits())
				{
					return { position, "a digit of the exponent" };
				}
			}
			return { position, {} };
		}

		// The index of the later of two members with the same name. Sorts instead of hashing, so that many names take n log n time
		// whatever they are. order: kept by the caller to save allocations.
		std::optional<size_t> FindRepeatedName(const Object& object, std::vector<size_t>& order)
		{
			order.resize(object.size());
			std::iota(order.begin(), order.end(), size_t{ 0 });
			// The index breaks ties, so that the later of two equal names comes second.
			std::ranges::sort(order, [&](size_t a, size_t b) { return std::tie(object[a].name, a) < std::tie(object[b].name, b); });
			for (size_t i = 1; i < order.size(); i++)
			{
				if (object[order[i]].name == object[order[i - 1]].name)
				{
					return order[i];
				}
			}
			return std::nullopt;
		}

		void CheckWrittenDepth(size_t depth)
		{
			if (depth > c_maxDepth)
			{
				throw std::runtime_error(std::format("JSON cannot hold arrays and objects nested deeper than {}.", c_maxDepth));
			}
		}

		// end: where the text stops being UTF-8.
		[[noreturn]] void FailNotUtf8(std::string_view text, size_t end)
		{
			throw std::runtime_error(std::format("JSON cannot hold the string that starts with \"{}\": it is not UTF-8 after that.",
				text.substr(0, end)));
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
			throw TextError(std::format("{}, JSON line {}, column {}: {}.", m_source, line, column, message), line, column);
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

		// The number keeps its text.
		void ParseNumber(std::string& text)
		{
			const size_t start = m_position;
			const NumberScan number = ScanNumber(m_text.substr(start));
			m_position += number.length;
			if (!number.missing.empty())
			{
				Fail(Expected(number.missing));
			}
			text = m_text.substr(start, number.length);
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
			if (const std::optional<size_t> repeated = FindRepeatedName(object, m_order))
			{
				FailAt(m_namePositions[firstName + *repeated], "the object already has a member of this name");
			}
			m_namePositions.resize(firstName);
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
		std::vector<size_t> m_order;	// For FindRepeatedName.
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
		// Starts a line indented for the depth.
		void NewLine(size_t depth)
		{
			m_text += '\n';
			m_text.append(depth * c_indentSpaces, ' ');
		}

		void WriteArray(const Array& array, size_t depth)
		{
			CheckWrittenDepth(depth);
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
			CheckWrittenDepth(depth);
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
						FailNotUtf8(text, i);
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

	// Reads binary data by recursive descent, which c_maxDepth keeps from overflowing the stack.
	class BinaryParser
	{
	public:
		// size: of the data. read: gives the data after the mark, with which it starts.
		BinaryParser(size_t size, const ReadBytes& read, std::string_view source) : m_size(size), m_read(read), m_source(source)
		{
			if (m_size > c_maxTextBytes)
			{
				FailAt(0, std::format("the data has {} bytes, more than the {} allowed", m_size, c_maxTextBytes));
			}
			std::array<char, c_binarySignature.size()> signature;
			Read(signature);
			if (!std::ranges::equal(signature, c_binarySignature))
			{
				FailAt(0, "the data has the first byte of binary JSON but not its signature");
			}
			const uint32_t version = ReadInteger();
			if (version != c_binaryVersion)
			{
				FailAt(0, std::format("the version is {} instead of {}", version, c_binaryVersion));
			}
			const uint32_t writtenSize = ReadInteger();
			if (writtenSize != m_size)
			{
				FailAt(0, std::format("the data has {} bytes instead of the {} that were written", m_size, writtenSize));
			}
		}

		Value Document()
		{
			Value value;
			ParseValue(value, 0);
			if (m_position != m_size)
			{
				FailAt(m_position, "the data goes on after the value");
			}
			return value;
		}

		// The members of the object before the one with this name.
		Value ObjectUntil(std::string_view name)
		{
			const size_t start = m_position;
			if (ReadTag() != c_objectTag)
			{
				FailAt(start, "the value is not an object");
			}
			Value value;
			ParseObject(value.m_value.emplace<Object>(), 1, name);
			return value;
		}

	private:
		[[noreturn]] void FailAt(size_t position, std::string_view message) const
		{
			throw std::runtime_error(std::format("{}, binary JSON byte {}: {}.", m_source, position, message));
		}

		// The bytes left for what is read next.
		size_t Available() const
		{
			return m_size - m_position - m_owed;
		}

		void Read(std::span<char> bytes)
		{
			if (bytes.size() > Available())
			{
				FailAt(m_position, "the data is too short for what should be here");
			}
			m_read(bytes);
			m_position += bytes.size();
		}

		char ReadTag()
		{
			char tag = 0;
			Read(std::span(&tag, 1));
			return tag;
		}

		uint32_t ReadInteger()
		{
			uint32_t integer = 0;
			Read(std::span(reinterpret_cast<char*>(&integer), sizeof(integer)));
			return integer;
		}

		// A count of things that follow and take at least minBytes each, for which there is room in the data.
		size_t ReadCount(size_t minBytes)
		{
			const size_t start = m_position;
			const uint32_t count = ReadInteger();
			if (count > Available() / minBytes)
			{
				FailAt(start, std::format("the data is too short for the count {}", count));
			}
			return count;
		}

		void ReadString(std::string& text)
		{
			text.resize(ReadCount(1));
			const size_t start = m_position;
			Read(text);
			const size_t end = Utf8End(text);
			if (end != text.size())
			{
				FailAt(start + end, "the text is not UTF-8 here");
			}
		}

		// Reads into a value that is null. depth: of the arrays and objects that hold the value.
		void ParseValue(Value& value, size_t depth)
		{
			const size_t start = m_position;
			const char tag = ReadTag();
			switch (tag)
			{
			case c_nullTag:
				return;
			case c_falseTag:
				value.m_value = false;
				return;
			case c_trueTag:
				value.m_value = true;
				return;
			case c_numberTag:
				ParseNumber(value.m_value.emplace<Value::NumberText>().text);
				return;
			case c_stringTag:
				ReadString(value.m_value.emplace<std::string>());
				return;
			case c_arrayTag:
				ParseArray(value.m_value.emplace<Array>(), depth + 1);
				return;
			case c_objectTag:
				ParseObject(value.m_value.emplace<Object>(), depth + 1, std::nullopt);
				return;
			default:
				FailAt(start, std::format("no value starts with the byte 0x{:02X}", static_cast<unsigned char>(tag)));
			}
		}

		void ParseNumber(std::string& text)
		{
			const size_t start = m_position;
			ReadString(text);
			const NumberScan number = ScanNumber(text);
			if (!number.missing.empty() || number.length != text.size())
			{
				FailAt(start, std::format("\"{}\" is not a JSON number", text));
			}
		}

		// start: of the count of the array or the object, whose elements or members take at least minBytes each. The bytes that the
		// later ones take at least are owed to them, so that all counts together stay below the size of the data and no false count
		// takes much memory.
		size_t Open(size_t depth, size_t minBytes)
		{
			if (depth > c_maxDepth)
			{
				FailAt(m_position, std::format("arrays and objects nest deeper than {}", c_maxDepth));
			}
			const size_t count = ReadCount(minBytes);
			m_owed += count * minBytes;
			return count;
		}

		void ParseArray(Array& array, size_t depth)
		{
			array.resize(Open(depth, c_minValueBytes));
			for (Value& element : array)
			{
				m_owed -= c_minValueBytes;
				ParseValue(element, depth);
			}
		}

		// until: the name of the member before which reading stops.
		void ParseObject(Object& object, size_t depth, std::optional<std::string_view> until)
		{
			const size_t start = m_position;
			object.resize(Open(depth, c_minMemberBytes));
			for (auto member = object.begin(); member != object.end(); ++member)
			{
				m_owed -= c_minMemberBytes;
				ReadString(member->name);
				if (member->name == until)
				{
					object.erase(member, object.end());
					break;
				}
				ParseValue(member->value, depth);
			}
			if (const std::optional<size_t> repeated = FindRepeatedName(object, m_order))
			{
				FailAt(start, std::format("the object has two members of the name \"{}\"", object[*repeated].name));
			}
		}

		const size_t m_size;
		const ReadBytes& m_read;
		const std::string_view m_source;
		size_t m_position = 1;	// After the mark.
		size_t m_owed = 0;	// Bytes after the position that the open arrays and objects still take at least.
		std::vector<size_t> m_order;	// For FindRepeatedName.
	};

	class BinaryWriter
	{
	public:
		std::string Document(const Value& value)
		{
			m_data = c_binaryMark;
			m_data += c_binarySignature;
			Integer(c_binaryVersion);
			const size_t sizePosition = m_data.size();
			Integer(0);
			Write(value, 0);
			// Above the limit, sizes and counts may not fit their 32 bits.
			if (m_data.size() > c_maxTextBytes)
			{
				throw std::runtime_error(std::format("The binary JSON would have {} bytes, more than the {} that reading allows.", m_data.size(),
					c_maxTextBytes));
			}
			const uint32_t size = static_cast<uint32_t>(m_data.size());
			std::memcpy(m_data.data() + sizePosition, &size, sizeof(size));
			return std::move(m_data);
		}

	private:
		void Integer(size_t value)
		{
			const uint32_t integer = static_cast<uint32_t>(value);
			m_data.append(reinterpret_cast<const char*>(&integer), sizeof(integer));
		}

		void String(std::string_view text)
		{
			const size_t end = Utf8End(text);
			if (end != text.size())
			{
				FailNotUtf8(text, end);
			}
			Integer(text.size());
			m_data += text;
		}

		// depth: of the arrays and objects that hold the value.
		void Write(const Value& value, size_t depth)
		{
			if (value.IsNull())
			{
				m_data += c_nullTag;
			}
			else if (const bool* const boolean = value.AsBool())
			{
				m_data += *boolean ? c_trueTag : c_falseTag;
			}
			else if (const Value::NumberText* const number = std::get_if<Value::NumberText>(&value.m_value))
			{
				m_data += c_numberTag;
				String(number->text);
			}
			else if (const std::string* const text = value.AsString())
			{
				m_data += c_stringTag;
				String(*text);
			}
			else if (const Array* const array = value.AsArray())
			{
				CheckWrittenDepth(depth + 1);
				m_data += c_arrayTag;
				Integer(array->size());
				for (const Value& element : *array)
				{
					Write(element, depth + 1);
				}
			}
			else
			{
				const Object& object = *value.AsObject();
				CheckWrittenDepth(depth + 1);
				m_data += c_objectTag;
				Integer(object.size());
				for (const Member& member : object)
				{
					String(member.name);
					Write(member.value, depth + 1);
				}
			}
		}

		std::string m_data;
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
		if (text.starts_with(c_binaryMark))
		{
			std::string_view rest = text.substr(1);
			const ReadBytes read = [&rest](std::span<char> bytes)
			{
				rest.copy(bytes.data(), bytes.size());
				rest.remove_prefix(bytes.size());
			};
			return BinaryParser(text.size(), read, source).Document();
		}
		return Parser(text, source).Document();
	}

	std::optional<Value> ParseBinaryUntil(std::string_view member, size_t size, const ReadBytes& read, std::string_view source)
	{
		char first = 0;
		if (size > 0)
		{
			read(std::span(&first, 1));
		}
		if (first != c_binaryMark)
		{
			return std::nullopt;
		}
		return BinaryParser(size, read, source).ObjectUntil(member);
	}

	std::string Write(const Value& value)
	{
		Writer writer;
		writer.Write(value, 0);
		return writer.Take();
	}

	std::string WriteBinary(const Value& value)
	{
		return BinaryWriter().Document(value);
	}
}
