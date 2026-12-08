#pragma once

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

namespace Scene
{
	// The file of an asset, whose path is relative to the asset root, with '/' between the names of its folders and its file, in
	// UTF-8. Apart from letter case, which Windows ignores, a file has one path, so the path can be the key of a cache; and it
	// cannot leave the root. Throws std::runtime_error for a path that is empty, starts with '/', has an empty name, a name that
	// ends with a period or a space (which Windows drops, as in "." and ".."), a name that Windows reserves for a device (CON,
	// PRN, AUX, NUL, COM1 to COM9, LPT1 to LPT9 and COM or LPT with a superscript digit, also with an extension), a character
	// from 0 to 31, one of \ : * ? " < > | (so no drive, UNC name or alternate data stream), or is not UTF-8.
	std::filesystem::path AssetFilePath(const std::filesystem::path& root, std::string_view path);

	// Why AssetFilePath rejects the path, as the end of a sentence that starts with the path, like "has an empty name"; nothing if
	// it accepts the path. For readers of files that hold asset paths, so that their errors name the file.
	std::optional<std::string> FindAssetPathError(std::string_view path);
}
