#include "Parser.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <utility>

namespace ReflectionGenerator
{
	namespace
	{
		struct Token
		{
			std::string_view text;
			int line;
		};

		constexpr std::array<std::string_view, 9> c_supportedTypes = {
			"bool", "int32_t", "uint32_t", "float", "Math::Vector2", "Math::Vector3", "Math::Vector4", "Math::Quaternion", "std::string",
		};
		constexpr std::array<std::string_view, 5> c_rawStringPrefixes = { "R", "LR", "uR", "UR", "u8R" };
		constexpr unsigned char c_firstNonAsciiByte = 0x80;

		bool IsIdentifierStart(char c)
		{
			// The bytes of UTF-8 sequences count as letters because MSVC accepts them in identifiers.
			const unsigned char byte = static_cast<unsigned char>(c);
			return std::isalpha(byte) || c == '_' || byte >= c_firstNonAsciiByte;
		}

		bool IsIdentifierCharacter(char c)
		{
			return IsIdentifierStart(c) || std::isdigit(static_cast<unsigned char>(c));
		}

		bool IsIdentifier(std::string_view text)
		{
			return !text.empty() && IsIdentifierStart(text[0]);
		}

		bool IsSupported(std::string_view type)
		{
			if (std::ranges::find(c_supportedTypes, type) != c_supportedTypes.end())
			{
				return true;
			}

			// A pointer to a named class. Whether the class is reflected is checked by the compiler, which knows the names.
			return type.size() > 1 && type.ends_with('*') &&
				std::ranges::all_of(type.substr(0, type.size() - 1), [](char c) { return IsIdentifierCharacter(c) || c == ':'; });
		}

		// A std::vector of one of c_supportedTypes, which only PROPERTY() members can be.
		bool IsSupportedArray(std::string_view type)
		{
			constexpr std::string_view c_prefix = "std::vector<";
			return type.starts_with(c_prefix) && type.ends_with('>') &&
				std::ranges::find(c_supportedTypes, type.substr(c_prefix.size(), type.size() - c_prefix.size() - 1)) != c_supportedTypes.end();
		}

		// Identifiers, numbers and punctuation with their lines. Comments, string and character literals and preprocessor
		// directives are left out.
		std::vector<Token> Tokenize(std::string_view source)
		{
			std::vector<Token> tokens;
			int line = 1;
			bool lineStart = true;	// nothing but whitespace and comments since the last newline, so '#' starts a directive
			size_t i = 0;

			const auto skipTo = [&](size_t end)
			{
				line += static_cast<int>(std::count(source.begin() + i, source.begin() + end, '\n'));
				i = end;
			};
			const auto find = [&](std::string_view text, size_t from, const std::string& what)
			{
				const size_t found = source.find(text, from);
				if (found == std::string_view::npos)
				{
					throw ParseError(line, "unterminated " + what);
				}
				return found;
			};
			const auto isContinued = [&](size_t newline)
			{
				const size_t last = newline > 0 && source[newline - 1] == '\r' ? newline - 2 : newline - 1;
				return last < newline && source[last] == '\\';
			};

			while (i < source.size())
			{
				const char c = source[i];
				const std::string_view rest = source.substr(i);
				if (c == '\n')
				{
					line++;
					lineStart = true;
					i++;
				}
				else if (std::isspace(static_cast<unsigned char>(c)))
				{
					i++;
				}
				else if (rest.starts_with("//"))
				{
					i = std::min(source.find('\n', i), source.size());
				}
				else if (rest.starts_with("/*"))
				{
					skipTo(find("*/", i + 2, "comment") + 2);
				}
				else if (c == '#' && lineStart)
				{
					size_t end = source.find('\n', i);
					while (end != std::string_view::npos && isContinued(end))
					{
						end = source.find('\n', end + 1);
					}
					skipTo(std::min(end, source.size()));
				}
				else
				{
					lineStart = false;
					if (c == '"' || c == '\'')
					{
						size_t end = i + 1;
						while (end < source.size() && source[end] != c && source[end] != '\n')
						{
							end += source[end] == '\\' ? 2 : 1;
						}
						if (end >= source.size() || source[end] != c)
						{
							throw ParseError(line, "unterminated literal");
						}
						i = end + 1;
					}
					else if (IsIdentifierStart(c))
					{
						size_t end = i;
						while (end < source.size() && IsIdentifierCharacter(source[end]))
						{
							end++;
						}
						const std::string_view word = source.substr(i, end - i);
						if (end < source.size() && source[end] == '"' && std::ranges::find(c_rawStringPrefixes, word) != c_rawStringPrefixes.end())
						{
							// R"delimiter(...)delimiter"
							const size_t open = find("(", end, "raw string");
							const std::string close = ")" + std::string(source.substr(end + 1, open - end - 1)) + "\"";
							skipTo(find(close, open, "raw string") + close.size());
						}
						else
						{
							tokens.push_back({ word, line });
							i = end;
						}
					}
					else if (std::isdigit(static_cast<unsigned char>(c)))
					{
						// Takes digit separators, as in 1'000, which would otherwise start a character literal.
						size_t end = i;
						while (end < source.size() && (IsIdentifierCharacter(source[end]) || source[end] == '.' || source[end] == '\''))
						{
							end++;
						}
						tokens.push_back({ source.substr(i, end - i), line });
						i = end;
					}
					else
					{
						const size_t length = rest.starts_with("::") ? 2 : 1;
						tokens.push_back({ source.substr(i, length), line });
						i += length;
					}
				}
			}
			return tokens;
		}

		enum class ScopeKind
		{
			Namespace,
			ReflectedClass,
			Other,	// any other braces
		};

		struct Scope
		{
			ScopeKind kind;
			std::string name;			// of a namespace, empty for an unnamed one
			bool generatedBody = false;	// of a reflected class
		};

		class Parser
		{
		public:
			explicit Parser(std::string_view source) : m_tokens(Tokenize(source)) {}

			std::vector<Class> Parse()
			{
				while (m_next < m_tokens.size())
				{
					const std::string_view text = Text(m_next);
					if (text == "namespace")
					{
						ParseNamespace();
					}
					else if (text == "CLASS")
					{
						ParseClass();
					}
					else if (text == "GENERATED_BODY")
					{
						ParseGeneratedBody();
					}
					else if (text == "PROPERTY" || text == "STATE")
					{
						ParseMember(text);
					}
					else if (text == "{")
					{
						m_scopes.push_back({ ScopeKind::Other });
						m_next++;
					}
					else if (text == "}")
					{
						CloseScope();
						m_next++;
					}
					else
					{
						m_next++;
					}
				}

				if (std::ranges::any_of(m_scopes, [](const Scope& scope) { return scope.kind == ScopeKind::ReflectedClass; }))
				{
					throw ParseError(m_classes.back().line, "the CLASS() class '" + m_classes.back().qualifiedName + "' is not closed");
				}
				return m_classes;
			}

		private:
			std::string_view Text(size_t index) const
			{
				return index < m_tokens.size() ? m_tokens[index].text : std::string_view();
			}

			// The line of the last token past the end.
			int Line(size_t index) const
			{
				return m_tokens[std::min(index, m_tokens.size() - 1)].line;
			}

			// "Name" or "A::B::Name", with or without a leading "::".
			std::string ReadQualifiedName()
			{
				std::string name;
				while (Text(m_next) == "::" || (IsIdentifier(Text(m_next)) && (name.empty() || name.ends_with("::"))))
				{
					name += Text(m_next++);
				}
				return name;
			}

			// Moves past "MARK()", the marker at m_next.
			void SkipMarker()
			{
				if (Text(m_next + 1) != "(" || Text(m_next + 2) != ")")
				{
					const std::string marker(Text(m_next));
					throw ParseError(Line(m_next), marker + " has to be written as " + marker + "() without arguments");
				}
				m_next += 3;
			}

			void CloseScope()
			{
				// More closing braces than opening ones are left to the compiler to report.
				if (m_scopes.empty())
				{
					return;
				}
				if (m_scopes.back().kind == ScopeKind::ReflectedClass && !m_scopes.back().generatedBody)
				{
					throw ParseError(m_classes.back().line, "the CLASS() class '" + m_classes.back().qualifiedName + "' has no GENERATED_BODY()");
				}
				m_scopes.pop_back();
			}

			void ParseNamespace()
			{
				m_next++;
				std::string name = ReadQualifiedName();

				// Otherwise it is an alias or a using-directive.
				if (Text(m_next) == "{")
				{
					m_scopes.push_back({ ScopeKind::Namespace, std::move(name) });
					m_next++;
				}
			}

			void ParseClass()
			{
				const int line = Line(m_next);
				const bool afterTemplateParameters = m_next > 0 && Text(m_next - 1) == ">";
				SkipMarker();

				for (const Scope& scope : m_scopes)
				{
					if (scope.kind != ScopeKind::Namespace)
					{
						throw ParseError(line, "CLASS() has to be at namespace scope; nested classes are not supported");
					}
					if (scope.name.empty())
					{
						throw ParseError(line, "CLASS() cannot be in an unnamed namespace, which the generated file cannot name");
					}
				}
				if (afterTemplateParameters || Text(m_next) == "template")
				{
					throw ParseError(line, "template classes are not supported");
				}
				if (Text(m_next) != "class" || !IsIdentifier(Text(m_next + 1)))
				{
					throw ParseError(line, "CLASS() has to be followed by 'class Name'");
				}
				const Token& name = m_tokens[m_next + 1];
				m_next += 2;

				// "public Parent", then ", public Interface" for each interface.
				std::string parent;
				std::vector<Interface> interfaces;
				if (Text(m_next) == ":")
				{
					do
					{
						m_next++;
						const bool isParent = parent.empty();
						const std::string kind = isParent ? "parent class" : "interface";
						if (Text(m_next) == "virtual" || (Text(m_next) == "public" && Text(m_next + 1) == "virtual"))
						{
							throw ParseError(Line(m_next), "virtual inheritance is not supported");
						}
						// A dynamic_cast to a base that is not public fails, so an interface has to be public too.
						if (Text(m_next) != "public")
						{
							throw ParseError(Line(m_next), "the " + kind + " has to be public: 'class Name : public Parent, public Interface'");
						}
						m_next++;
						const int baseLine = Line(m_next);
						std::string base = ReadQualifiedName();
						if (base.empty() || base.ends_with("::"))
						{
							throw ParseError(Line(m_next), "expected the name of the " + kind + " after 'public'");
						}
						if (Text(m_next) == "<")
						{
							throw ParseError(Line(m_next), isParent ? "template parent classes are not supported" : "template interfaces are not supported");
						}
						if (isParent)
						{
							parent = std::move(base);
						}
						else
						{
							interfaces.push_back({ std::move(base), baseLine });
						}
					} while (Text(m_next) == ",");
				}
				if (Text(m_next) != "{")
				{
					throw ParseError(name.line, "expected '{' after 'class " + std::string(name.text) + "' or its bases: CLASS() needs a class definition");
				}

				std::string qualifiedName;
				for (const Scope& scope : m_scopes)
				{
					qualifiedName += scope.name + "::";
				}
				m_classes.push_back({ qualifiedName + std::string(name.text), parent, std::move(interfaces), name.line, {} });
				m_scopes.push_back({ ScopeKind::ReflectedClass });
				m_next++;
			}

			void ParseGeneratedBody()
			{
				const int line = Line(m_next);
				SkipMarker();
				if (m_scopes.empty() || m_scopes.back().kind != ScopeKind::ReflectedClass)
				{
					throw ParseError(line, "GENERATED_BODY() has to be directly inside a CLASS() class");
				}
				m_scopes.back().generatedBody = true;
			}

			// PROPERTY() or STATE(), whose name is `marker`: the same declarations, kept in separate lists.
			void ParseMember(std::string_view marker)
			{
				const int line = Line(m_next);
				const std::string name(marker);
				SkipMarker();
				if (m_scopes.empty() || m_scopes.back().kind != ScopeKind::ReflectedClass)
				{
					throw ParseError(line, name + "() has to be directly inside a CLASS() class");
				}

				// The type and the name end at '=', '{', ';' or ','. A comma inside <> belongs to the type.
				const size_t start = m_next;
				int angleDepth = 0;
				while (m_next < m_tokens.size())
				{
					const std::string_view text = Text(m_next);
					if (text == "}" || text == "(" || text == ")" ||
						(angleDepth == 0 && (text == "=" || text == "{" || text == ";" || text == ",")))
					{
						break;
					}
					angleDepth += text == "<" ? 1 : text == ">" ? -1 : 0;
					m_next++;
				}
				const size_t end = m_next;
				const std::string_view terminator = Text(end);
				if (end - start < 2 || !IsIdentifier(Text(end - 1)) ||
					(terminator != "=" && terminator != "{" && terminator != ";" && terminator != ","))
				{
					throw ParseError(line, name + "() has to be followed by one member variable: 'Type name;' or 'Type name = value;'");
				}

				// The initializer ends at ';' or ',' outside brackets.
				int depth = 0;
				while (m_next < m_tokens.size())
				{
					const std::string_view text = Text(m_next);
					if (depth == 0 && (text == ";" || text == ","))
					{
						break;
					}
					if (text == "(" || text == "{" || text == "[")
					{
						depth++;
					}
					else if (text == ")" || text == "}" || text == "]")
					{
						if (depth == 0)
						{
							break;
						}
						depth--;
					}
					m_next++;
				}
				if (Text(m_next) == ",")
				{
					throw ParseError(Line(m_next), name + "() has to be followed by a single declaration; declare each member variable separately");
				}
				if (Text(m_next) != ";")
				{
					throw ParseError(line, "expected ';' at the end of the " + name + "() declaration");
				}
				m_next++;

				std::string type;
				for (size_t i = start; i + 1 < end; i++)
				{
					if (!type.empty() && IsIdentifier(Text(i)) && IsIdentifierCharacter(type.back()))
					{
						type += ' ';
					}
					type += Text(i);
				}
				const int typeLine = Line(start);
				const bool property = marker == "PROPERTY";
				if (!IsSupported(type) && !(property && IsSupportedArray(type)))
				{
					throw ParseError(typeLine, "the " + name + "() type '" + type + "' is not supported: use bool, int32_t, uint32_t, float, "
						"Math::Vector2, Math::Vector3, Math::Vector4, Math::Quaternion, std::string or a pointer to a CLASS() class" +
						(property ? ", or a std::vector of one of these but a pointer" : ""));
				}
				(property ? m_classes.back().properties : m_classes.back().states).push_back({ std::string(Text(end - 1)), type, typeLine });
			}

			const std::vector<Token> m_tokens;
			size_t m_next = 0;
			std::vector<Scope> m_scopes;
			std::vector<Class> m_classes;
		};
	}

	std::vector<Class> Parse(std::string_view source)
	{
		return Parser(source).Parse();
	}
}
