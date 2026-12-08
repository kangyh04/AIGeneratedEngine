#pragma once

namespace CustomEngine
{
	// For Win32 calls. The message carries the error as an HRESULT and the failing call site.
	[[noreturn]] inline void ThrowWin32Error(DWORD error, const std::source_location& location = std::source_location::current())
	{
		throw std::runtime_error(std::format("HRESULT 0x{:08X}\n{}({})\n{}",
			static_cast<uint32_t>(HRESULT_FROM_WIN32(error)), location.file_name(), location.line(), location.function_name()));
	}

	// For calls that return an HRESULT. The message carries it and the failing call site.
	inline void ThrowIfFailed(HRESULT hr, const std::source_location& location = std::source_location::current())
	{
		if (FAILED(hr))
		{
			throw std::runtime_error(std::format("HRESULT 0x{:08X}\n{}({})\n{}", static_cast<uint32_t>(hr), location.file_name(),
				location.line(), location.function_name()));
		}
	}

	// For Win32 calls that report failure through GetLastError.
	[[noreturn]] inline void ThrowLastError(const std::source_location& location = std::source_location::current())
	{
		ThrowWin32Error(GetLastError(), location);
	}

	// Directory that contains the running executable.
	inline std::filesystem::path GetExecutableDirectory()
	{
		// Win32 long-path limit, so the module path is never truncated.
		constexpr DWORD c_maxPathLength = 32768;

		std::wstring path(c_maxPathLength, L'\0');
		const DWORD length = GetModuleFileNameW(nullptr, path.data(), c_maxPathLength);
		if (length == 0 || length == c_maxPathLength)
		{
			ThrowLastError();
		}
		path.resize(length);
		return std::filesystem::path(path).parent_path();
	}

	// Reads a whole binary file located next to the executable.
	inline std::vector<std::byte> ReadData(const std::wstring& filename)
	{
		const std::filesystem::path path = GetExecutableDirectory() / filename;

		Microsoft::WRL::Wrappers::FileHandle file(CreateFile2(path.c_str(), GENERIC_READ, FILE_SHARE_READ, OPEN_EXISTING, nullptr));
		if (!file.IsValid())
		{
			ThrowLastError();
		}

		FILE_STANDARD_INFO fileInfo = {};
		if (!GetFileInformationByHandleEx(file.Get(), FileStandardInfo, &fileInfo, sizeof(fileInfo)))
		{
			ThrowLastError();
		}
		if (fileInfo.EndOfFile.HighPart != 0)
		{
			ThrowWin32Error(ERROR_FILE_TOO_LARGE);
		}

		std::vector<std::byte> data(fileInfo.EndOfFile.LowPart);
		DWORD bytesRead = 0;
		if (!ReadFile(file.Get(), data.data(), fileInfo.EndOfFile.LowPart, &bytesRead, nullptr))
		{
			ThrowLastError();
		}
		if (bytesRead != fileInfo.EndOfFile.LowPart)
		{
			ThrowWin32Error(ERROR_HANDLE_EOF);
		}
		return data;
	}
}
