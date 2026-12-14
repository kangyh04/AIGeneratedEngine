#include "SpriteSheet.h"

#include "..\Animation\JsonNode.h"
#include "..\RHI\TextureLayout.h"

#include <algorithm>
#include <array>
#include <format>
#include <optional>
#include <stdexcept>
#include <utility>

// The data is a JSON object (Json.h):
//   "format": "CustomEngine.SpriteSheet", "version": 1
//   "image": the asset path of a PNG file, which is drawn without mips, or of the .texture file that the build makes from a PNG file
//     with this sheet (Textures\TextureConversion.props), with mips and each frame apart from the others; the frames are in
//     pixels of the PNG file either way
//   "filter": "point" or "linear", how the image is sampled between its pixels; linear also samples the pixels around the edge of
//     a frame, so frames of a PNG file that touch show a line of their neighbor. Point needs a PNG file.
//   "frames": an array of objects, each with "name", a string that is not empty and that no other frame has, "x", "y", "width" and
//     "height", integers from 0 to 2^32 - 1 in pixels of the image, the width and the height not 0, and "pivot", an array of
//     two numbers from 0 to 1 (SpriteFrame)
// Members of other names are ignored. Whether the frames are inside the image is known once it is loaded (CheckImageSize).

namespace Sprites
{
	namespace
	{
		constexpr std::string_view c_format = "CustomEngine.SpriteSheet";
		constexpr uint32_t c_version = 1;
		constexpr std::string_view c_dataSource = "Sprite sheet data";

		// In the order of SpriteFilter.
		constexpr std::array<std::string_view, 2> c_filterNames = { "point", "linear" };

		uint32_t GetUInt32(const Animation::JsonNode& node, std::string_view name)
		{
			const std::optional<uint32_t> value = node.Get(name).AsNumber<uint32_t>();
			if (!value)
			{
				node.Fail(std::format("\"{}\" is not an integer from 0 to {}", name, UINT32_MAX));
			}
			return *value;
		}

		Math::Vector2 GetPivot(const Animation::JsonNode& node)
		{
			const Json::Array& array = node.GetArray("pivot");
			const auto element = [&](size_t i) { return array.size() == 2 ? array[i].AsNumber<float>() : std::nullopt; };
			const auto inRange = [](const std::optional<float>& value) { return value && *value >= 0.0f && *value <= 1.0f; };
			const std::optional<float> x = element(0);
			const std::optional<float> y = element(1);
			if (!inRange(x) || !inRange(y))
			{
				node.Fail("\"pivot\" is not an array of two numbers from 0 to 1");
			}
			return { *x, *y };
		}

		std::string Utf8(const std::filesystem::path& path)
		{
			const std::u8string text = path.u8string();
			return std::string(text.begin(), text.end());
		}
	}

	SpriteSheet SpriteSheet::Load(std::span<const std::byte> data)
	{
		return Load(data, std::string(c_dataSource));
	}

	SpriteSheet SpriteSheet::WholeImage(std::string image, uint32_t width, uint32_t height, std::string frame)
	{
		SpriteSheet sheet;
		sheet.m_source = image;
		sheet.m_image = std::move(image);
		sheet.m_filter = SpriteFilter::Linear;
		sheet.m_frames.emplace(std::move(frame), SpriteFrame{ 0, 0, width, height, { 0.0f, 0.0f }, 0 });
		return sheet;
	}

	SpriteSheet SpriteSheet::LoadFile(const std::filesystem::path& path)
	{
		return Load(Animation::ReadJsonFile(path, "sprite sheet"), std::format("Sprite sheet file {}", Utf8(path)));
	}

	SpriteSheet SpriteSheet::Load(std::span<const std::byte> data, std::string source)
	{
		SpriteSheet sheet;
		sheet.m_source = std::move(source);
		const Json::Value root = Json::Parse(std::string_view(reinterpret_cast<const char*>(data.data()), data.size()), sheet.m_source);
		const Animation::JsonNode file(root, sheet.m_source, "the root");
		if (file.GetString("format") != c_format)
		{
			file.Fail(std::format("the format is not \"{}\"", c_format));
		}
		const std::optional<uint32_t> version = file.Get("version").AsNumber<uint32_t>();
		if (version != c_version)
		{
			file.Fail(version ? std::format("the version is {} instead of {}", *version, c_version) : std::format("the version is not {}", c_version));
		}
		sheet.m_image = file.GetString("image");
		const std::string& filter = file.GetString("filter");
		const auto foundFilter = std::ranges::find(c_filterNames, filter);
		if (foundFilter == c_filterNames.end())
		{
			file.Fail(std::format("the filter \"{}\" is not point or linear", filter));
		}
		sheet.m_filter = static_cast<SpriteFilter>(foundFilter - c_filterNames.begin());

		const Json::Array& frames = file.GetArray("frames");
		for (size_t i = 0; i < frames.size(); i++)
		{
			const Animation::JsonNode node(frames[i], sheet.m_source, std::format("frames[{}]", i));
			const std::string& name = node.GetString("name");
			if (name.empty())
			{
				node.Fail("the name is empty");
			}
			const SpriteFrame frame = { GetUInt32(node, "x"), GetUInt32(node, "y"), GetUInt32(node, "width"), GetUInt32(node, "height"), GetPivot(node),
				static_cast<uint32_t>(i) };
			if (frame.width == 0 || frame.height == 0)
			{
				node.Fail(std::format("the frame is {} x {} pixels, which is empty", frame.width, frame.height));
			}
			if (!sheet.m_frames.try_emplace(name, frame).second)
			{
				node.Fail(std::format("another frame is named \"{}\"", name));
			}
		}
		return sheet;
	}

	const SpriteFrame* SpriteSheet::FindFrame(std::string_view name) const
	{
		const auto found = m_frames.find(name);
		return found == m_frames.end() ? nullptr : &found->second;
	}

	ImageSize SpriteSheet::GetSliceSize() const
	{
		constexpr uint32_t c_blockSize = RHI::GetTexelBlock(RHI::Format::BC7Srgb).size;
		ImageSize size = { 0, 0 };
		for (const auto& [name, frame] : m_frames)
		{
			size.width = std::max(size.width, frame.width);
			size.height = std::max(size.height, frame.height);
		}
		return { (size.width + c_blockSize - 1) / c_blockSize * c_blockSize, (size.height + c_blockSize - 1) / c_blockSize * c_blockSize };
	}

	void SpriteSheet::CheckImageSize(uint32_t width, uint32_t height) const
	{
		for (const auto& [name, frame] : m_frames)
		{
			if (uint64_t{ frame.x } + frame.width > width || uint64_t{ frame.y } + frame.height > height)
			{
				throw std::runtime_error(std::format("{}, frames[{}]: the frame \"{}\" at ({}, {}) of {} x {} pixels reaches past the image of "
					"{} x {} pixels.", m_source, frame.index, name, frame.x, frame.y, frame.width, frame.height, width, height));
			}
		}
	}
}
