// Writes <header name>.generated.cpp into the output folder for every header that has CLASS() classes, and deletes the other
// .generated.cpp files there. Errors are printed as "file(line): error : message" so that MSBuild lists them and stops the build.
// Usage: ReflectionGenerator <output folder> <header>...

#include "CodeWriter.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <fstream>
#include <set>
#include <sstream>

namespace
{
	constexpr std::string_view c_utf8ByteOrderMark = "\xEF\xBB\xBF";
	constexpr std::string_view c_generatedExtension = ".generated.cpp";

	std::string ReadFile(const std::filesystem::path& file)
	{
		std::ifstream stream(file, std::ios::binary);
		if (!stream)
		{
			throw std::runtime_error("cannot open " + file.string());
		}
		std::ostringstream text;
		text << stream.rdbuf();
		std::string result = text.str();
		if (result.starts_with(c_utf8ByteOrderMark))
		{
			result.erase(0, c_utf8ByteOrderMark.size());
		}
		return result;
	}

	// Rewriting a file with the same text would make it compile again.
	void WriteIfChanged(const std::filesystem::path& file, const std::string& text)
	{
		if (std::filesystem::exists(file) && ReadFile(file) == text)
		{
			return;
		}
		std::ofstream stream(file, std::ios::binary);
		stream << text;
		stream.close();
		if (!stream)
		{
			throw std::runtime_error("cannot write " + file.string());
		}
	}

	// File names compare without case, as they do on Windows.
	std::string FileKey(const std::filesystem::path& file)
	{
		std::string name = file.filename().string();
		std::ranges::transform(name, name.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
		return name;
	}
}

int wmain(int argumentCount, wchar_t* arguments[])
{
	if (argumentCount < 2)
	{
		std::printf("ReflectionGenerator : error : usage: ReflectionGenerator <output folder> <header>...\n");
		return 1;
	}

	try
	{
		const std::filesystem::path outputFolder = std::filesystem::absolute(arguments[1]);
		std::filesystem::create_directories(outputFolder);

		bool failed = false;
		std::set<std::string> written;
		for (int i = 2; i < argumentCount; i++)
		{
			const std::filesystem::path header = std::filesystem::absolute(arguments[i]);
			try
			{
				const std::vector<ReflectionGenerator::Class> classes = ReflectionGenerator::Parse(ReadFile(header));
				if (classes.empty())
				{
					continue;
				}
				const std::filesystem::path output = outputFolder / (header.stem().string() + std::string(c_generatedExtension));
				if (!written.insert(FileKey(output)).second)
				{
					throw ReflectionGenerator::ParseError(classes.front().line,
						"another header of the project with the same file name has CLASS() classes, and both would write " +
						output.filename().string());
				}
				WriteIfChanged(output, ReflectionGenerator::WriteGenerated(header, output, classes));
			}
			catch (const ReflectionGenerator::ParseError& error)
			{
				std::printf("%s(%d): error : %s\n", header.string().c_str(), error.line, error.what());
				failed = true;
			}
		}

		// The build compiles every .generated.cpp in the folder, so those of headers that lost their CLASS() or left the project go.
		for (const std::filesystem::directory_entry& entry : std::filesystem::directory_iterator(outputFolder))
		{
			if (entry.path().filename().string().ends_with(c_generatedExtension) && !written.contains(FileKey(entry.path())))
			{
				std::filesystem::remove(entry.path());
			}
		}
		return failed ? 1 : 0;
	}
	catch (const std::exception& exception)
	{
		std::printf("ReflectionGenerator : error : %s\n", exception.what());
		return 1;
	}
}
