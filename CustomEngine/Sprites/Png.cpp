#include "Png.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <objbase.h>
#include <wincodec.h>
#include <wrl/client.h>

#include <array>
#include <climits>
#include <cmath>
#include <format>
#include <fstream>
#include <source_location>
#include <stdexcept>
#include <string>
#include <string_view>

#pragma comment(lib, "windowscodecs.lib")

namespace Sprites
{
	namespace
	{
		using Microsoft::WRL::ComPtr;

		constexpr std::array<uint8_t, 8> c_signature = { 0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n' };

		// PNG 3rd edition, 5.3: a chunk is its length, its type, its data and the CRC of type and data.
		constexpr size_t c_chunkFieldSize = 4;
		constexpr size_t c_chunkOverhead = 3 * c_chunkFieldSize;
		constexpr uint32_t c_maxChunkLength = 0x7FFFFFFF;
		constexpr std::string_view c_endChunk = "IEND";

		constexpr uint32_t c_bytesPerPixel = 4;
		constexpr size_t c_alphaByte = 3;
		constexpr int c_byteValues = 256;
		constexpr double c_maxByte = 255.0;

		// Room for a PNG of the largest texture (RHI::c_maxTextureSize) whose data does not compress, with its chunks.
		constexpr uint64_t c_maxFileBytes = uint64_t{ 128 } << 20;

		// PNG 3rd edition, annex D: the CRC-32 of ISO 3309 and ITU-T V.42.
		constexpr std::array<uint32_t, 256> c_crcTable = []
		{
			constexpr uint32_t c_polynomial = 0xEDB88320;
			std::array<uint32_t, 256> table = {};
			for (uint32_t n = 0; n < table.size(); n++)
			{
				uint32_t c = n;
				for (int bit = 0; bit < 8; bit++)
				{
					c = (c & 1) != 0 ? c_polynomial ^ (c >> 1) : c >> 1;
				}
				table[n] = c;
			}
			return table;
		}();

		uint32_t Crc(std::span<const std::byte> bytes)
		{
			uint32_t c = 0xFFFFFFFF;
			for (const std::byte byte : bytes)
			{
				c = c_crcTable[(c ^ static_cast<uint32_t>(byte)) & 0xFF] ^ (c >> 8);
			}
			return c ^ 0xFFFFFFFF;
		}

		uint32_t ReadBigEndian(std::span<const std::byte> bytes)
		{
			return static_cast<uint32_t>(bytes[0]) << 24 | static_cast<uint32_t>(bytes[1]) << 16 | static_cast<uint32_t>(bytes[2]) << 8 |
				static_cast<uint32_t>(bytes[3]);
		}

		[[noreturn]] void Fail(std::string_view source, std::string_view message)
		{
			throw std::runtime_error(std::format("{}: {}.", source, message));
		}

		void Check(HRESULT hr, std::string_view source, const std::source_location& location = std::source_location::current())
		{
			if (FAILED(hr))
			{
				throw std::runtime_error(std::format("{}: cannot decode it.\nHRESULT 0x{:08X}\n{}({})\n{}", source, static_cast<uint32_t>(hr),
					location.file_name(), location.line(), location.function_name()));
			}
		}

		// WIC does not check every CRC or that the data ends, so this does: then every truncation and every change of a single
		// byte is rejected.
		void CheckChunks(std::span<const std::byte> data, std::string_view source)
		{
			if (data.size() < c_signature.size() || !std::equal(c_signature.begin(), c_signature.end(), data.begin(),
				[](uint8_t expected, std::byte actual) { return std::byte{ expected } == actual; }))
			{
				Fail(source, "it does not start with the PNG signature");
			}
			for (size_t offset = c_signature.size();;)
			{
				const size_t left = data.size() - offset;
				if (left < c_chunkOverhead || ReadBigEndian(data.subspan(offset)) > left - c_chunkOverhead)
				{
					Fail(source, std::format("the chunk at byte {} is cut short", offset));
				}
				const uint32_t length = ReadBigEndian(data.subspan(offset));
				if (length > c_maxChunkLength)
				{
					Fail(source, std::format("the chunk at byte {} is longer than PNG allows", offset));
				}
				const std::span<const std::byte> typeAndData = data.subspan(offset + c_chunkFieldSize, c_chunkFieldSize + length);
				if (Crc(typeAndData) != ReadBigEndian(data.subspan(offset + c_chunkFieldSize + typeAndData.size())))
				{
					Fail(source, std::format("the chunk at byte {} fails its CRC check", offset));
				}
				offset += c_chunkOverhead + length;
				if (std::string_view(reinterpret_cast<const char*>(typeAndData.data()), c_chunkFieldSize) == c_endChunk)
				{
					if (offset != data.size())
					{
						Fail(source, std::format("{} bytes follow the IEND chunk", data.size() - offset));
					}
					return;
				}
			}
		}

		// The sRGB transfer function (IEC 61966-2-1).
		constexpr double c_srgbEncodedLimit = 0.04045;
		constexpr double c_srgbLinearLimit = 0.0031308;
		constexpr double c_srgbLinearSlope = 12.92;
		constexpr double c_srgbScale = 1.055;
		constexpr double c_srgbOffset = 0.055;
		constexpr double c_srgbExponent = 2.4;

		double DecodeSrgb(double value)
		{
			return value <= c_srgbEncodedLimit ? value / c_srgbLinearSlope : std::pow((value + c_srgbOffset) / c_srgbScale, c_srgbExponent);
		}

		double EncodeSrgb(double value)
		{
			return value <= c_srgbLinearLimit ? value * c_srgbLinearSlope : c_srgbScale * std::pow(value, 1.0 / c_srgbExponent) - c_srgbOffset;
		}

		// [alpha][color]: the sRGB byte of the linear color times alpha, so that sampling an sRGB texture gives linear premultiplied color.
		using PremultiplyTable = std::array<std::array<uint8_t, c_byteValues>, c_byteValues>;
		const PremultiplyTable& GetPremultiplyTable()
		{
			static const PremultiplyTable table = []
			{
				PremultiplyTable values = {};
				for (int alpha = 0; alpha < c_byteValues; alpha++)
				{
					for (int color = 0; color < c_byteValues; color++)
					{
						const double linear = DecodeSrgb(color / c_maxByte) * (alpha / c_maxByte);
						values[alpha][color] = static_cast<uint8_t>(std::lround(EncodeSrgb(linear) * c_maxByte));
					}
				}
				return values;
			}();
			return table;
		}

		Image Decode(std::span<const std::byte> data, uint32_t maxSize, PngAlpha alpha, std::string_view source)
		{
			CheckChunks(data, source);

			ComPtr<IWICImagingFactory> factory;
			Check(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory)), source);
			ComPtr<IWICStream> stream;
			Check(factory->CreateStream(&stream), source);
			if (data.size() > UINT_MAX)
			{
				Fail(source, "it has more bytes than WIC reads from memory");
			}
			// WIC only reads the memory.
			Check(stream->InitializeFromMemory(const_cast<BYTE*>(reinterpret_cast<const BYTE*>(data.data())), static_cast<DWORD>(data.size())), source);

			// The PNG decoder and no other, whatever the data looks like.
			ComPtr<IWICBitmapDecoder> decoder;
			Check(factory->CreateDecoder(GUID_ContainerFormatPng, nullptr, &decoder), source);
			Check(decoder->Initialize(stream.Get(), WICDecodeMetadataCacheOnDemand), source);
			ComPtr<IWICBitmapFrameDecode> frame;
			Check(decoder->GetFrame(0, &frame), source);

			UINT width = 0;
			UINT height = 0;
			Check(frame->GetSize(&width, &height), source);
			if (width == 0 || height == 0 || width > maxSize || height > maxSize)
			{
				Fail(source, std::format("the image is {} x {} pixels, not from 1 x 1 to {} x {}", width, height, maxSize, maxSize));
			}
			const uint64_t stride = uint64_t{ width } * c_bytesPerPixel;
			const uint64_t size = stride * height;
			if (size > UINT_MAX)
			{
				Fail(source, std::format("the image is {} x {} pixels, more than WIC copies at once", width, height));
			}

			ComPtr<IWICFormatConverter> converter;
			Check(factory->CreateFormatConverter(&converter), source);
			// WIC would multiply the sRGB values by alpha, so the color comes straight and is multiplied below if it has to be.
			Check(converter->Initialize(frame.Get(), GUID_WICPixelFormat32bppRGBA, WICBitmapDitherTypeNone, nullptr, 0.0,
				WICBitmapPaletteTypeCustom), source);
			Image image = { width, height, std::vector<std::byte>(static_cast<size_t>(size)) };
			Check(converter->CopyPixels(nullptr, static_cast<UINT>(stride), static_cast<UINT>(size), reinterpret_cast<BYTE*>(image.pixels.data())),
				source);
			if (alpha == PngAlpha::Straight)
			{
				return image;
			}
			const PremultiplyTable& table = GetPremultiplyTable();
			for (size_t pixel = 0; pixel < image.pixels.size(); pixel += c_bytesPerPixel)
			{
				const std::array<uint8_t, c_byteValues>& times = table[static_cast<uint8_t>(image.pixels[pixel + c_alphaByte])];
				for (size_t channel = 0; channel < c_alphaByte; channel++)
				{
					std::byte& color = image.pixels[pixel + channel];
					color = static_cast<std::byte>(times[static_cast<uint8_t>(color)]);
				}
			}
			return image;
		}

		void CheckEncode(HRESULT hr, const std::source_location& location = std::source_location::current())
		{
			if (FAILED(hr))
			{
				throw std::runtime_error(std::format("Cannot encode a PNG image.\nHRESULT 0x{:08X}\n{}({})\n{}", static_cast<uint32_t>(hr),
					location.file_name(), location.line(), location.function_name()));
			}
		}

		std::string Utf8(const std::filesystem::path& path)
		{
			const std::u8string text = path.u8string();
			return std::string(text.begin(), text.end());
		}
	}

	Image DecodePng(std::span<const std::byte> data, uint32_t maxSize, PngAlpha alpha)
	{
		return Decode(data, maxSize, alpha, "PNG data");
	}

	Image LoadPngFile(const std::filesystem::path& path, uint32_t maxSize, PngAlpha alpha)
	{
		const std::string source = std::format("PNG file {}", Utf8(path));

		// Each step does nothing on a stream that failed before, so one check at the end covers them all.
		std::ifstream file(path, std::ios::binary | std::ios::ate);
		const std::streamoff size = file.tellg();
		if (size > static_cast<std::streamoff>(c_maxFileBytes))
		{
			Fail(source, std::format("it has {} bytes, more than the {} that a PNG of the largest texture needs", size, c_maxFileBytes));
		}
		std::vector<std::byte> data(size > 0 ? static_cast<size_t>(size) : 0);
		file.seekg(0);
		file.read(reinterpret_cast<char*>(data.data()), static_cast<std::streamsize>(data.size()));
		if (!file)
		{
			Fail(source, "cannot read it");
		}
		return Decode(data, maxSize, alpha, source);
	}

	std::vector<std::byte> EncodeOpaquePng(const Image& image)
	{
		constexpr uint32_t c_opaqueBytesPerPixel = 3;
		if (image.pixels.size() != size_t{ image.width } * image.height * c_bytesPerPixel || image.width == 0 || image.height == 0)
		{
			throw std::invalid_argument(std::format("A PNG image of {} x {} pixels needs width * height * 4 bytes, not {}.", image.width,
				image.height, image.pixels.size()));
		}
		const uint64_t stride = uint64_t{ image.width } * c_opaqueBytesPerPixel;
		const uint64_t size = stride * image.height;
		if (size > UINT_MAX)
		{
			throw std::invalid_argument(std::format("A PNG image of {} x {} pixels is more than WIC writes at once.", image.width, image.height));
		}
		// 24bppBGR, which PNG holds as 8-bit RGB.
		std::vector<BYTE> rows(static_cast<size_t>(size));
		for (size_t pixel = 0, opaque = 0; opaque < rows.size(); pixel += c_bytesPerPixel, opaque += c_opaqueBytesPerPixel)
		{
			rows[opaque] = static_cast<BYTE>(image.pixels[pixel + 2]);
			rows[opaque + 1] = static_cast<BYTE>(image.pixels[pixel + 1]);
			rows[opaque + 2] = static_cast<BYTE>(image.pixels[pixel]);
		}

		ComPtr<IWICImagingFactory> factory;
		CheckEncode(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory)));
		ComPtr<IStream> stream;
		CheckEncode(CreateStreamOnHGlobal(nullptr, TRUE, &stream));
		ComPtr<IWICBitmapEncoder> encoder;
		CheckEncode(factory->CreateEncoder(GUID_ContainerFormatPng, nullptr, &encoder));
		CheckEncode(encoder->Initialize(stream.Get(), WICBitmapEncoderNoCache));
		ComPtr<IWICBitmapFrameEncode> frame;
		ComPtr<IPropertyBag2> options;
		CheckEncode(encoder->CreateNewFrame(&frame, &options));
		CheckEncode(frame->Initialize(options.Get()));
		CheckEncode(frame->SetSize(image.width, image.height));
		// SetPixelFormat gives back the closest format that the encoder writes, which can be another one.
		WICPixelFormatGUID format = GUID_WICPixelFormat24bppBGR;
		CheckEncode(frame->SetPixelFormat(&format));
		if (!IsEqualGUID(format, GUID_WICPixelFormat24bppBGR))
		{
			throw std::runtime_error("Cannot encode a PNG image: the WIC PNG encoder does not write 24-bit BGR.");
		}
		CheckEncode(frame->WritePixels(image.height, static_cast<UINT>(stride), static_cast<UINT>(size), rows.data()));
		CheckEncode(frame->Commit());
		CheckEncode(encoder->Commit());

		STATSTG stat = {};
		CheckEncode(stream->Stat(&stat, STATFLAG_NONAME));
		HGLOBAL global = nullptr;
		CheckEncode(GetHGlobalFromStream(stream.Get(), &global));
		const void* const locked = GlobalLock(global);
		if (locked == nullptr)
		{
			CheckEncode(HRESULT_FROM_WIN32(GetLastError()));
		}
		const std::byte* const begin = static_cast<const std::byte*>(locked);
		std::vector<std::byte> png(begin, begin + static_cast<size_t>(stat.cbSize.QuadPart));
		GlobalUnlock(global);
		return png;
	}
}
