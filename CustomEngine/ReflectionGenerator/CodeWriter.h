// Writes the registration code for the CLASS() classes of a header.
#pragma once

#include "Parser.h"

#include <filesystem>
#include <string>
#include <vector>

namespace ReflectionGenerator
{
	// The text of the .generated.cpp for the classes of `header`, which will be written to `output`. It defines what
	// GENERATED_BODY() declares and registers the classes.
	std::string WriteGenerated(const std::filesystem::path& header, const std::filesystem::path& output, const std::vector<Class>& classes);
}
