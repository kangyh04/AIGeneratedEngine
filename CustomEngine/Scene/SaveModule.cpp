#include "SaveModule.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <wrl/wrappers/corewrappers.h>

#include "SceneJson.h"
#include "World.h"
#include "WorldSnapshot.h"

#include "..\Common\Base64.h"
#include "..\Common\Log.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <format>
#include <stdexcept>
#include <system_error>
#include <utility>

// A slot file is a JSON object, written as binary data and read as that or as text (Json.h):
//   "format": "CustomEngine.SaveSlot", "version": 1
//   "savedAt": the UTC time of the save (SlotInfo::savedAt)
//   "summary", "gameVersion": strings that the game gave
//   "thumbnail": PNG data in base64 (Common\Base64.h), or null
//   "world": the snapshot of the world (WorldSnapshot.cpp), last, so that listing the slots can stop before it

namespace Scene
{
	namespace
	{
		constexpr std::string_view c_format = "CustomEngine.SaveSlot";
		constexpr uint32_t c_version = 1;
		constexpr std::string_view c_worldMember = "world";
		constexpr std::wstring_view c_slotExtension = L".json";
		// Beside the slot file, on the same volume as ReplaceFileW needs: the new file before it takes the place of the slot file,
		// and the slot file while it does.
		constexpr std::wstring_view c_newExtension = L".json.tmp";
		constexpr std::wstring_view c_backupExtension = L".json.bak";

		using FileHandle = Microsoft::WRL::Wrappers::FileHandle;

		// The names that Windows keeps for devices, also before an extension (https://learn.microsoft.com/en-us/windows/win32/fileio/naming-a-file).
		constexpr std::string_view c_deviceNames[] = { "CON", "PRN", "AUX", "NUL", "COM1", "COM2", "COM3", "COM4", "COM5", "COM6", "COM7",
			"COM8", "COM9", "LPT1", "LPT2", "LPT3", "LPT4", "LPT5", "LPT6", "LPT7", "LPT8", "LPT9" };

		bool IsDeviceName(std::string_view name)
		{
			return std::ranges::any_of(c_deviceNames, [&](std::string_view device)
				{
					return std::ranges::equal(name, device, [](char c, char upper) { return std::toupper(static_cast<unsigned char>(c)) == upper; });
				});
		}

		bool IsSlotName(std::string_view name)
		{
			return !name.empty() && name.size() <= c_maxSlotNameLength && !IsDeviceName(name) && std::ranges::all_of(name, [](char c)
				{
					return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-';
				});
		}

		std::string_view RequestName(SaveRequest request)
		{
			return request == SaveRequest::Save ? "save" : "load";
		}

		[[noreturn]] void ThrowFileError(std::string_view action, const std::filesystem::path& path, std::string_view call, DWORD error)
		{
			throw std::runtime_error(std::format("Cannot {} the save file {}: {} failed with the Windows error {}.", action, Data::Utf8(path), call,
				error));
		}

		bool FileExists(const std::filesystem::path& path)
		{
			if (GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES)
			{
				return true;
			}
			const DWORD error = GetLastError();
			if (error != ERROR_FILE_NOT_FOUND && error != ERROR_PATH_NOT_FOUND)
			{
				ThrowFileError("find", path, "GetFileAttributesW", error);
			}
			return false;
		}

		// Into a new file, flushed to the disk, which then replaces the slot file or takes its name, so that a write that is cut
		// off leaves the slot file as it was. The new file goes away if a step fails before it is the slot file.
		void WriteNewFile(const std::filesystem::path& path, std::span<const std::byte> bytes)
		{
			FileHandle file(CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr));
			if (!file.IsValid())
			{
				ThrowFileError("create", path, "CreateFileW", GetLastError());
			}
			DWORD written = 0;
			if (!WriteFile(file.Get(), bytes.data(), static_cast<DWORD>(bytes.size()), &written, nullptr) || written != bytes.size())
			{
				ThrowFileError("write", path, "WriteFile", GetLastError());
			}
			if (!FlushFileBuffers(file.Get()))
			{
				ThrowFileError("write", path, "FlushFileBuffers", GetLastError());
			}
		}

		// Restores the slot file that ReplaceFileW left at the backup name after ERROR_UNABLE_TO_MOVE_REPLACEMENT_2.
		void RestoreBackup(const std::filesystem::path& backup, const std::filesystem::path& path, DWORD replaceError)
		{
			if (!MoveFileExW(backup.c_str(), path.c_str(), MOVEFILE_WRITE_THROUGH))
			{
				throw std::runtime_error(std::format("Cannot write the save file {}: ReplaceFileW failed with the Windows error {}, and the file "
					"that it was is left as {}, as MoveFileExW failed with the Windows error {}.", Data::Utf8(path), replaceError, Data::Utf8(backup),
					GetLastError()));
			}
		}

		void PlaceNewFile(const std::filesystem::path& path, const std::filesystem::path& newFile)
		{
			if (!FileExists(path))
			{
				if (!MoveFileExW(newFile.c_str(), path.c_str(), MOVEFILE_WRITE_THROUGH))
				{
					ThrowFileError("write", path, "MoveFileExW", GetLastError());
				}
				return;
			}
			// With a backup name, ReplaceFileW keeps both names when it cannot rename the new file, and otherwise leaves the slot file
			// at the backup name (ReplaceFileW, ERROR_UNABLE_TO_MOVE_REPLACEMENT and _2).
			std::filesystem::path backup = path;
			backup.replace_extension(c_backupExtension);
			if (FileExists(backup) && !DeleteFileW(backup.c_str()))
			{
				ThrowFileError("write", backup, "DeleteFileW", GetLastError());
			}
			if (!ReplaceFileW(path.c_str(), newFile.c_str(), backup.c_str(), 0, nullptr, nullptr))
			{
				const DWORD error = GetLastError();
				if (error == ERROR_UNABLE_TO_MOVE_REPLACEMENT_2)
				{
					RestoreBackup(backup, path, error);
				}
				ThrowFileError("write", path, "ReplaceFileW", error);
			}
			if (!DeleteFileW(backup.c_str()))
			{
				ThrowFileError("write", backup, "DeleteFileW", GetLastError());
			}
		}

		void WriteSlotFile(const std::filesystem::path& path, std::span<const std::byte> bytes)
		{
			std::filesystem::path newFile = path;
			newFile.replace_extension(c_newExtension);
			try
			{
				WriteNewFile(newFile, bytes);
				PlaceNewFile(path, newFile);
			}
			catch (const std::runtime_error& error)
			{
				if (FileExists(newFile) && !DeleteFileW(newFile.c_str()))
				{
					throw std::runtime_error(std::format("{} The new file {} is left, as DeleteFileW failed with the Windows error {}.", error.what(),
						Data::Utf8(newFile), GetLastError()));
				}
				throw;
			}
		}

		// A slot file of at most Json::c_maxTextBytes, open for reading from its start.
		class SlotReader
		{
		public:
			explicit SlotReader(const std::filesystem::path& path) :
				m_path(path),
				m_file(CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr))
			{
				if (!m_file.IsValid())
				{
					ThrowFileError("open", m_path, "CreateFileW", GetLastError());
				}
				LARGE_INTEGER size = {};
				if (!GetFileSizeEx(m_file.Get(), &size))
				{
					ThrowFileError("read", m_path, "GetFileSizeEx", GetLastError());
				}
				if (size.QuadPart > static_cast<LONGLONG>(Json::c_maxTextBytes))
				{
					throw std::runtime_error(std::format("Cannot read the save file {}: it has {} bytes, more than the {} that JSON reading allows.",
						Data::Utf8(m_path), size.QuadPart, Json::c_maxTextBytes));
				}
				m_size = static_cast<size_t>(size.QuadPart);
			}

			size_t GetSize() const { return m_size; }

			// Fills `bytes` with the next bytes of the file.
			void Read(std::span<char> bytes)
			{
				DWORD read = 0;
				if (!ReadFile(m_file.Get(), bytes.data(), static_cast<DWORD>(bytes.size()), &read, nullptr) || read != bytes.size())
				{
					ThrowFileError("read", m_path, "ReadFile", GetLastError());
				}
			}

		private:
			const std::filesystem::path& m_path;
			FileHandle m_file;
			size_t m_size = 0;
		};

		std::string SourceName(const std::filesystem::path& path)
		{
			return std::format("Save file {}", Data::Utf8(path));
		}

		// The slot file, checked to be a slot of this format and version.
		Json::Value ParseSlot(const std::filesystem::path& path, std::string_view source)
		{
			SlotReader file(path);
			std::string data(file.GetSize(), '\0');
			file.Read(data);
			Json::Value slot = Json::Parse(data, source);
			Data::CheckFormat(Data::Node(slot, source, "the root"), c_format, c_version);
			return slot;
		}

		// Like ParseSlot, but of binary data only what comes before the world.
		Json::Value ParseSlotInfo(const std::filesystem::path& path, std::string_view source)
		{
			SlotReader file(path);
			std::optional<Json::Value> info = Json::ParseBinaryUntil(c_worldMember, file.GetSize(), [&](std::span<char> bytes) { file.Read(bytes); },
				source);
			if (!info)
			{
				return ParseSlot(path, source);
			}
			Data::CheckFormat(Data::Node(*info, source, "the root"), c_format, c_version);
			return std::move(*info);
		}

		class SaveFiles final : public SaveModule
		{
		public:
			explicit SaveFiles(std::filesystem::path folder) : m_folder(std::move(folder)) {}

			void RequestSave(std::string_view slot, std::string_view summary, std::string_view gameVersion) override
			{
				Request({ SaveRequest::Save, std::string(slot), std::string(summary), std::string(gameVersion) });
			}

			void RequestLoad(std::string_view slot) override
			{
				Request({ SaveRequest::Load, std::string(slot), {}, {} });
			}

			const std::optional<SaveResult>& GetLastResult() const override
			{
				return m_lastResult;
			}

			bool IsSavePending() const override
			{
				return m_pending && m_pending->request == SaveRequest::Save;
			}

			void SetThumbnail(Sprites::Image image) override
			{
				m_thumbnail = std::move(image);
			}

			std::vector<SlotInfo> ListSlots() const override
			{
				std::vector<SlotInfo> slots;
				if (!FileExists(m_folder))
				{
					return slots;
				}
				std::error_code error;
				for (std::filesystem::directory_iterator entry(m_folder, error); !error && entry != std::filesystem::directory_iterator();
					entry.increment(error))
				{
					const std::filesystem::path& path = entry->path();
					const std::u8string stem = path.stem().u8string();
					const std::string name(stem.begin(), stem.end());
					if (path.extension() != c_slotExtension || !IsSlotName(name))
					{
						continue;
					}
					slots.push_back(ReadInfo(path, name));
				}
				ThrowIfFolderFailed("read", "directory_iterator", error);
				std::ranges::sort(slots, {}, &SlotInfo::name);
				return slots;
			}

			void DeleteSlot(std::string_view slot) override
			{
				CheckSlotName(slot, "save slot");
				const std::filesystem::path path = SlotPath(slot);
				if (!DeleteFileW(path.c_str()))
				{
					ThrowFileError("delete", path, "DeleteFileW", GetLastError());
				}
			}

			void EndFrame(World& world) override
			{
				const std::optional<Sprites::Image> thumbnail = std::exchange(m_thumbnail, std::nullopt);
				if (!m_pending)
				{
					return;
				}
				const Pending pending = std::move(*m_pending);
				m_pending.reset();
				SaveResult result = { pending.request, pending.slot, true, {} };
				try
				{
					if (pending.request == SaveRequest::Save)
					{
						Save(world, pending, thumbnail);
					}
					else
					{
						Load(world, pending.slot);
					}
				}
				catch (const std::runtime_error& error)
				{
					result.succeeded = false;
					result.error = error.what();
					CustomEngine::Log("Cannot {} the save slot \"{}\": {}", RequestName(pending.request), pending.slot, result.error);
				}
				m_lastResult = std::move(result);
			}

		private:
			struct Pending
			{
				SaveRequest request;
				std::string slot;
				std::string summary;
				std::string gameVersion;
			};

			void Request(Pending pending)
			{
				CheckSlotName(pending.slot, "save slot");
				if (m_pending)
				{
					throw std::logic_error(std::format("The {} of the save slot \"{}\" was requested while the {} of \"{}\" waits for the end of the "
						"frame.", RequestName(pending.request), pending.slot, RequestName(m_pending->request), m_pending->slot));
				}
				m_pending = std::move(pending);
			}

			// Not the std::filesystem_error, whose message is in the code page of Windows.
			void ThrowIfFolderFailed(std::string_view action, std::string_view call, const std::error_code& error) const
			{
				if (error)
				{
					throw std::runtime_error(std::format("Cannot {} the save folder {}: {} failed with the Windows error {}.", action,
						Data::Utf8(m_folder), call, error.value()));
				}
			}

			std::filesystem::path SlotPath(std::string_view slot) const
			{
				return m_folder / (std::wstring(slot.begin(), slot.end()) + std::wstring(c_slotExtension));
			}

			void Save(const World& world, const Pending& pending, const std::optional<Sprites::Image>& thumbnail) const
			{
				const auto now = std::chrono::floor<std::chrono::seconds>(std::chrono::system_clock::now());
				Json::Object slot;
				slot.push_back({ "format", std::string(c_format) });
				slot.push_back({ "version", c_version });
				slot.push_back({ "savedAt", std::format("{:%FT%TZ}", now) });
				slot.push_back({ "summary", pending.summary });
				slot.push_back({ "gameVersion", pending.gameVersion });
				slot.push_back({ "thumbnail", thumbnail ? Json::Value(Common::EncodeBase64(Sprites::EncodeOpaquePng(*thumbnail))) : Json::Value() });
				slot.push_back({ std::string(c_worldMember), WorldSnapshot::SaveValue(world) });
				const std::string data = Json::WriteBinary(slot);
				std::error_code error;
				std::filesystem::create_directories(m_folder, error);
				ThrowIfFolderFailed("create", "create_directories", error);
				WriteSlotFile(SlotPath(pending.slot), std::as_bytes(std::span(data)));
			}

			void Load(World& world, std::string_view slot) const
			{
				const std::filesystem::path path = SlotPath(slot);
				const std::string source = SourceName(path);
				const Json::Value file = ParseSlot(path, source);
				WorldSnapshot::LoadValue(world, Data::Node(file, source, "the root").Get(c_worldMember), source);
			}

			static SlotInfo ReadInfo(const std::filesystem::path& path, std::string name)
			{
				SlotInfo info = { std::move(name), {}, {}, {}, {}, {} };
				try
				{
					const std::string source = SourceName(path);
					const Json::Value file = ParseSlotInfo(path, source);
					const Data::Node node(file, source, "the root");
					info.savedAt = node.GetString("savedAt");
					info.summary = node.GetString("summary");
					info.gameVersion = node.GetString("gameVersion");
					// A thumbnail of another kind is left out, as loading leaves out values of another shape.
					const Json::Value* const thumbnail = node.Find("thumbnail");
					const std::string* const text = thumbnail != nullptr ? thumbnail->AsString() : nullptr;
					if (text != nullptr)
					{
						info.thumbnail = Common::DecodeBase64(*text).value_or(std::vector<std::byte>());
					}
				}
				catch (const std::runtime_error& error)
				{
					info = { std::move(info.name), {}, {}, {}, {}, error.what() };
				}
				return info;
			}

			const std::filesystem::path m_folder;
			std::optional<Pending> m_pending;
			std::optional<Sprites::Image> m_thumbnail;	// Of this frame.
			std::optional<SaveResult> m_lastResult;
		};
	}

	void CheckSlotName(std::string_view name, std::string_view what)
	{
		if (!IsSlotName(name))
		{
			throw std::invalid_argument(std::format("The {} name \"{}\" is not 1 to {} ASCII letters, digits, '_' and '-', or is the name of a "
				"Windows device.", what, name, c_maxSlotNameLength));
		}
	}

	std::unique_ptr<SaveModule> CreateSaveModule(std::filesystem::path folder)
	{
		return std::make_unique<SaveFiles>(std::move(folder));
	}
}
