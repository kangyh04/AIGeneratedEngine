#pragma once

#include <format>
#include <string_view>
#include <utility>

namespace CustomEngine
{
	// Writes UTF-8 text as one line to the debugger output and, once the app opened it, to the console. Lines from threads that
	// write at the same time do not mix. A failed console write leaves the line only in the debugger output.
	void LogLine(std::string_view text) noexcept;

	template <typename... TArgs>
	void Log(std::format_string<TArgs...> format, TArgs&&... args)
	{
		LogLine(std::format(format, std::forward<TArgs>(args)...));
	}

	// Opens a console window that every later line goes to as well, until the process ends. Throws std::runtime_error if the
	// process already has a console.
	void OpenLogConsole();
}
