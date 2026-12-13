#pragma once

#include "Module.h"

#include "..\Sprites\Png.h"

#include <cstddef>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace Scene
{
	// A slot name has 1 to c_maxSlotNameLength ASCII letters, digits, '_' and '-', and is none of the names that Windows keeps for
	// devices in any case (CON, PRN, AUX, NUL, COM1 to COM9, LPT1 to LPT9), so that it names a file in the save folder and nothing
	// outside it: "NUL.json" is the device. The folder of a game (App.h) follows the same rule.
	constexpr size_t c_maxSlotNameLength = 64;

	// Throws std::invalid_argument naming `what` for a name that breaks the rule above.
	void CheckSlotName(std::string_view name, std::string_view what);

	// What a slot file says of itself.
	struct SlotInfo
	{
		std::string name;
		std::string savedAt;		// UTC in ISO 8601 to the second, like "2026-12-13T09:41:07Z".
		std::string summary;		// What the game gave RequestSave, like the place and the time played.
		std::string gameVersion;	// What the game gave RequestSave, which it can compare with its own before it loads the slot.
		// PNG data of the frame of the save (SaveModule::SetThumbnail), or empty for a slot without one. Not checked to be a PNG.
		std::vector<std::byte> thumbnail;
		std::string error;			// Why the file cannot be read, in UTF-8, or empty; with an error the members above but the name are empty.
	};

	enum class SaveRequest
	{
		Save,
		Load,
	};

	// How the last request ended.
	struct SaveResult
	{
		SaveRequest request;
		std::string slot;
		bool succeeded;
		std::string error;	// The message of the std::runtime_error that ended it, in UTF-8, empty if it succeeded.
	};

	// Saves the whole world into named slots and loads it back (WorldSnapshot.h). A slot is the file <slot>.json in the folder of
	// the module, with the time of the save, what the game says of it, a thumbnail and the world. A request waits for the end of the
	// frame (Module::EndFrame), so that saving and loading happen between frames: a save that fails leaves the slot file as it was,
	// and a load that fails leaves the world as it was. Neither throws then: a std::runtime_error, like a file that cannot be written or
	// read, is not a snapshot or does not fit the world, ends the request and goes to GetLastResult and the log. Other exceptions,
	// which are errors of the program, propagate from World::Update.
	class SaveModule : public Module
	{
	public:
		// Saves the world into the slot at the end of the frame. Throws std::invalid_argument for a slot name that breaks the rule,
		// and std::logic_error while a request waits.
		virtual void RequestSave(std::string_view slot, std::string_view summary, std::string_view gameVersion) = 0;
		// Replaces the levels of the world with those of the slot at the end of the frame. Throws as RequestSave.
		virtual void RequestLoad(std::string_view slot) = 0;
		// The result of the request that ended last, or nothing before the first.
		virtual const std::optional<SaveResult>& GetLastResult() const = 0;

		// Whether a save waits for the end of this frame: the graphics module then reads back what the frame shows.
		virtual bool IsSavePending() const = 0;
		// What the frame of a waiting save shows, which the save writes into the slot as its thumbnail: a PNG of its red, green and
		// blue (Sprites::EncodeOpaquePng), which needs COM on the thread and whose std::runtime_error ends the save. The module drops
		// the image at the end of every frame, so a save without one, like one requested after the graphics module drew the frame or
		// one without a GPU, has no thumbnail.
		virtual void SetThumbnail(Sprites::Image image) = 0;

		// The slots of the folder, by name: a file that cannot be read is a slot with an error. Does not read the world in a slot, so
		// that one whose world is damaged lists without an error and fails to load; only a slot in JSON text is read whole. Throws
		// std::runtime_error if the folder cannot be read; none without a folder.
		virtual std::vector<SlotInfo> ListSlots() const = 0;
		// Deletes the slot file now. Throws std::invalid_argument for a slot name that breaks the rule, and std::runtime_error for a
		// file that cannot be deleted or does not exist.
		virtual void DeleteSlot(std::string_view slot) = 0;

	protected:
		SaveModule() = default;
	};

	// The slots are files in the folder, which the first save creates.
	std::unique_ptr<SaveModule> CreateSaveModule(std::filesystem::path folder);
}
