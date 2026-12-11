#include "Log.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <wrl/wrappers/corewrappers.h>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <format>
#include <mutex>
#include <source_location>
#include <stdexcept>
#include <string>
#include <vector>

#include "Win32Helper.h"

namespace CustomEngine
{
	namespace
	{
		std::mutex g_mutex;
		// Guarded by g_mutex. Never closed, so that lines written until the process ends still reach the console.
		HANDLE g_console = INVALID_HANDLE_VALUE;

		// Invalid UTF-8 becomes U+FFFD, so a broken byte in a message never loses the line.
		std::wstring ToWideLine(std::string_view text)
		{
			const int textLength = static_cast<int>(text.size());
			const int length = text.empty() ? 0 : MultiByteToWideChar(CP_UTF8, 0, text.data(), textLength, nullptr, 0);
			std::wstring line(static_cast<size_t>(length), L'\0');
			if (length != 0)
			{
				MultiByteToWideChar(CP_UTF8, 0, text.data(), textLength, line.data(), length);
			}
			line += L'\n';
			return line;
		}
	}

	void LogLine(std::string_view text) noexcept
	{
		const std::wstring line = ToWideLine(text);
		const std::scoped_lock lock(g_mutex);
		OutputDebugStringW(line.c_str());
		if (g_console != INVALID_HANDLE_VALUE)
		{
			// Not checked: the log must not end the game or replace an error it reports, and the debugger output has the line.
			DWORD written = 0;
			WriteConsoleW(g_console, line.data(), static_cast<DWORD>(line.size()), &written, nullptr);
		}
	}

	void OpenLogConsole()
	{
		if (!AllocConsole())
		{
			ThrowLastError();
		}
		// The screen buffer of the console itself, even if the standard output of the process goes elsewhere.
		const HANDLE console = CreateFileW(L"CONOUT$", GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
			OPEN_EXISTING, 0, nullptr);
		if (console == INVALID_HANDLE_VALUE)
		{
			ThrowLastError();
		}
		const std::scoped_lock lock(g_mutex);
		g_console = console;
	}
}
