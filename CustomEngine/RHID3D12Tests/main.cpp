// Tests the Direct3D 12 backend without a window. Needs a GPU that the backend supports.
// Prints every failed check and returns 1 if there is one.

#include "..\RHID3D12\BindlessIndexAllocator.h"
#include "..\RHID3D12\CreateD3D12Device.h"
#include "..\RHID3D12\D3D12Device.h"
#include "..\RHID3D12\D3D12Resources.h"

#include "..\Environments\Half.h"

#include "SampleDepthPixelShader.h"
#include "SampleTexturePixelShader.h"
#include "SpriteMeshShader.h"
#include "SpritePixelShader.h"

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <optional>
#include <set>
#include <source_location>
#include <stdexcept>
#include <vector>

namespace
{
	int g_checks = 0;
	int g_failures = 0;

	void Check(bool condition, const char* expectation, const std::source_location& location = std::source_location::current())
	{
		g_checks++;
		if (!condition)
		{
			g_failures++;
			std::printf("FAILED line %u: %s\n", location.line(), expectation);
		}
	}

	template <typename TException, typename TFunction>
	void CheckThrows(TFunction function, const char* expectation, const std::source_location& location = std::source_location::current())
	{
		bool thrown = false;
		try
		{
			function();
		}
		catch (const TException&)
		{
			thrown = true;
		}
		Check(thrown, expectation, location);
	}

	std::unique_ptr<RHI::Buffer> CreateBuffer(RHI::Device& device)
	{
		constexpr std::array<uint32_t, 4> data = { 1, 2, 3, 4 };
		return device.CreateBuffer(std::as_bytes(std::span(data)), sizeof(uint32_t), "Test buffer");
	}

	void TestIndexAllocator()
	{
		constexpr uint32_t c_capacity = 3;
		RHI::BindlessIndexAllocator allocator(c_capacity);

		std::set<uint32_t> indices;
		for (uint32_t i = 0; i < c_capacity; i++)
		{
			indices.insert(allocator.Allocate());
		}
		Check(indices.size() == c_capacity && *indices.rbegin() < c_capacity, "every index is handed out once and below the capacity");
		CheckThrows<std::runtime_error>([&] { allocator.Allocate(); }, "a full list throws");

		allocator.Free(1);
		Check(allocator.Allocate() == 1, "a freed index is handed out again");
		CheckThrows<std::runtime_error>([&] { allocator.Allocate(); }, "the list is full again");
	}

	void TestArguments(RHI::Device& device)
	{
		const std::array<std::byte, 4096> data = {};
		const std::span<const std::byte> bytes(data);

		CheckThrows<std::invalid_argument>([&] { device.CreateBuffer(bytes.first(8), 0, "Test"); }, "a stride of 0 throws");
		CheckThrows<std::invalid_argument>([&] { device.CreateBuffer(bytes.first(12), 6, "Test"); }, "a stride that is no multiple of 4 throws");
		CheckThrows<std::invalid_argument>([&] { device.CreateBuffer(bytes.first(RHI::c_maxBufferStride + 4), RHI::c_maxBufferStride + 4, "Test"); },
			"a stride above the limit throws");
		CheckThrows<std::invalid_argument>([&] { device.CreateBuffer({}, 4, "Test"); }, "an empty buffer throws");
		CheckThrows<std::invalid_argument>([&] { device.CreateBuffer(bytes.first(20), 8, "Test"); }, "half an element throws");
		CheckThrows<std::invalid_argument>([&] { device.CreatePerFrameBuffer(RHI::c_maxBufferStride + 4, 1, "Test"); },
			"a per-frame buffer above the limit throws");
		Check(device.CreateBuffer(bytes.first(RHI::c_maxBufferStride), RHI::c_maxBufferStride, "Test") != nullptr, "the largest stride works");

		const std::unique_ptr<RHI::PerFrameBuffer> perFrame = device.CreatePerFrameBuffer(16, 1, "Test per-frame buffer");
		CheckThrows<std::invalid_argument>([&] { perFrame->Write(bytes.first(16)); }, "writing outside of a frame throws");

		RHI::CommandList& commandList = device.BeginFrame();
		CheckThrows<std::invalid_argument>([&] { perFrame->Write(bytes.first(12)); }, "writing another size throws");
		CheckThrows<std::invalid_argument>([&] { commandList.SetDrawConstants(bytes.first(6)); }, "draw constants that are no multiple of 4 throw");
		CheckThrows<std::invalid_argument>([&] { commandList.SetDrawConstants(bytes.first(RHI::c_maxDrawConstantsSize + 4)); },
			"draw constants above the limit throw");
		CheckThrows<std::invalid_argument>([&] { commandList.DispatchMesh(RHI::c_maxMeshGroupCount + 1); }, "a group count above the limit throws");
		commandList.SetDrawConstants(bytes.first(RHI::c_maxDrawConstantsSize));
		device.SubmitFrame();
	}

	void TestPerFrameBuffer(RHI::Device& device)
	{
		const std::unique_ptr<RHI::PerFrameBuffer> buffer = device.CreatePerFrameBuffer(16, 1, "Test per-frame buffer");
		const std::array<std::byte, 16> data = {};

		std::array<uint32_t, RHI::c_frameCount * 2> indices;
		for (uint32_t& index : indices)
		{
			device.BeginFrame();
			index = buffer->Write(data);
			device.SubmitFrame();
		}
		Check(std::set<uint32_t>(indices.begin(), indices.begin() + RHI::c_frameCount).size() == RHI::c_frameCount,
			"frames in progress together use different copies");
		Check(std::equal(indices.begin(), indices.begin() + RHI::c_frameCount, indices.begin() + RHI::c_frameCount), "the copies are used in turn");
	}

	// A buffer of several elements: each frame in progress writes all of them into its own copy, which has its own index.
	void TestPerFrameBufferElements(RHI::Device& device)
	{
		constexpr uint32_t c_stride = 16;
		constexpr uint32_t c_count = 3;
		constexpr uint32_t c_size = c_stride * c_count;
		CheckThrows<std::invalid_argument>([&] { device.CreatePerFrameBuffer(c_stride, 0, "Test"); }, "a count of 0 throws");
		constexpr uint32_t c_largestCount = RHI::c_maxPerFrameBufferSize / RHI::c_maxBufferStride;
		CheckThrows<std::invalid_argument>([&] { device.CreatePerFrameBuffer(RHI::c_maxBufferStride, c_largestCount + 1, "Test"); },
			"a per-frame buffer above the size limit throws");
		CheckThrows<std::invalid_argument>([&] { device.CreatePerFrameBuffer(4, UINT32_MAX, "Test"); }, "a size beyond 32 bits throws");
		Check(device.CreatePerFrameBuffer(RHI::c_maxBufferStride, c_largestCount, "Test") != nullptr, "the largest per-frame buffer works");

		RHI::D3D12Device& native = static_cast<RHI::D3D12Device&>(device);
		const std::unique_ptr<RHI::PerFrameBuffer> buffer = device.CreatePerFrameBuffer(c_stride, c_count, "Test per-frame buffer of elements");
		std::array<std::array<std::byte, c_size>, RHI::c_frameCount> written;
		std::array<uint32_t, RHI::c_frameCount> frames;
		std::array<uint32_t, RHI::c_frameCount> indices;
		for (uint32_t i = 0; i < RHI::c_frameCount; i++)
		{
			written[i].fill(static_cast<std::byte>(i + 1));
			device.BeginFrame();
			if (i == 0)
			{
				CheckThrows<std::invalid_argument>([&] { buffer->Write(std::span(written[i]).first(c_stride)); }, "writing one element of three throws");
			}
			frames[i] = native.GetFrameIndex();
			indices[i] = buffer->Write(written[i]);
			device.SubmitFrame();
		}
		Check(std::set<uint32_t>(indices.begin(), indices.end()).size() == RHI::c_frameCount &&
			std::set<uint32_t>(frames.begin(), frames.end()).size() == RHI::c_frameCount, "frames in progress together use different copies");

		// The copies as the GPU sees them, through a readback buffer.
		constexpr uint64_t c_copiesSize = uint64_t{ c_size } * RHI::c_frameCount;
		const RHI::ComPtr<ID3D12Resource> readback = native.CreateBufferResource(D3D12_HEAP_TYPE_READBACK, c_copiesSize, "Test readback buffer");
		RHI::ComPtr<ID3D12CommandAllocator> allocator;
		RHI::ThrowIfFailed(native.GetNative().CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&allocator)));
		RHI::ComPtr<ID3D12GraphicsCommandList> list;
		RHI::ThrowIfFailed(native.GetNative().CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, allocator.Get(), nullptr, IID_PPV_ARGS(&list)));
		list->CopyBufferRegion(readback.Get(), 0, &static_cast<RHI::D3D12PerFrameBuffer&>(*buffer).GetResource(), 0, c_copiesSize);
		RHI::ThrowIfFailed(list->Close());
		ID3D12CommandList* const lists[] = { list.Get() };
		native.GetQueue().ExecuteCommandLists(1, lists);
		device.WaitForGpu();

		void* mapped = nullptr;
		const D3D12_RANGE readRange = { 0, static_cast<SIZE_T>(c_copiesSize) };
		RHI::ThrowIfFailed(readback->Map(0, &readRange, &mapped));
		bool own = true;
		for (uint32_t i = 0; i < RHI::c_frameCount; i++)
		{
			own = own && std::memcmp(static_cast<const std::byte*>(mapped) + size_t{ frames[i] } * c_size, written[i].data(), c_size) == 0;
		}
		const D3D12_RANGE noWrite = {};
		readback->Unmap(0, &noWrite);
		Check(own, "each frame writes all the elements into the copy of its frame");
	}

	// Indices are kept and released together with the native objects, so they show when that happens.
	void TestDeferredRelease(RHI::Device& device)
	{
		device.WaitForGpu();

		std::unique_ptr<RHI::Buffer> buffer = CreateBuffer(device);
		const uint32_t index = buffer->GetBindlessIndex();
		buffer.reset();
		device.WaitForGpu();
		buffer = CreateBuffer(device);
		Check(buffer->GetBindlessIndex() == index, "an object destroyed between frames is released after the GPU is done");

		device.BeginFrame();
		buffer.reset();
		const uint32_t temporaryIndex = CreateBuffer(device)->GetBindlessIndex();
		device.WaitForGpu();
		buffer = CreateBuffer(device);
		const uint32_t newIndex = buffer->GetBindlessIndex();
		Check(newIndex != index && newIndex != temporaryIndex,
			"objects destroyed while a frame is recorded are kept, even if everything submitted before is done");
		device.SubmitFrame();

		buffer.reset();
		device.WaitForGpu();
		const std::array<std::unique_ptr<RHI::Buffer>, 3> reused = { CreateBuffer(device), CreateBuffer(device), CreateBuffer(device) };
		const std::set<uint32_t> reusedIndices = { reused[0]->GetBindlessIndex(), reused[1]->GetBindlessIndex(), reused[2]->GetBindlessIndex() };
		Check(reusedIndices == std::set<uint32_t>{ index, temporaryIndex, newIndex }, "all of them are released once the frame is done");
	}

	constexpr uint32_t c_bytesPerPixel = 4;

	// Every byte different from its neighbors, so that a shifted or padded row shows.
	std::vector<std::byte> Pixels(uint32_t width, uint32_t height)
	{
		std::vector<std::byte> pixels(size_t{ width } * height * c_bytesPerPixel);
		for (size_t i = 0; i < pixels.size(); i++)
		{
			pixels[i] = static_cast<std::byte>(i * 7 + 1);
		}
		return pixels;
	}

	std::unique_ptr<RHI::SampledTexture> CreateTexture(RHI::Device& device)
	{
		return device.CreateTexture(1, 1, RHI::Format::R8G8B8A8Unorm, Pixels(1, 1), "Test texture");
	}

	void TestTextureArguments(RHI::Device& device)
	{
		constexpr uint32_t c_max = RHI::c_maxTextureSize;
		const std::vector<std::byte> pixels = Pixels(c_max + 1, 1);
		const std::span<const std::byte> bytes(pixels);

		CheckThrows<std::invalid_argument>([&] { device.CreateTexture(0, 1, RHI::Format::R8G8B8A8Unorm, {}, "Test"); }, "a width of 0 throws");
		CheckThrows<std::invalid_argument>([&] { device.CreateTexture(1, 0, RHI::Format::R8G8B8A8Unorm, {}, "Test"); }, "a height of 0 throws");
		CheckThrows<std::invalid_argument>([&] { device.CreateTexture(c_max + 1, 1, RHI::Format::R8G8B8A8Unorm, bytes, "Test"); }, "a width above the limit throws");
		CheckThrows<std::invalid_argument>([&] { device.CreateTexture(1, c_max + 1, RHI::Format::R8G8B8A8Unorm, bytes, "Test"); }, "a height above the limit throws");
		CheckThrows<std::invalid_argument>([&] { device.CreateTexture(2, 2, RHI::Format::R8G8B8A8Unorm, bytes.first(15), "Test"); }, "too few pixels throw");
		CheckThrows<std::invalid_argument>([&] { device.CreateTexture(2, 2, RHI::Format::R8G8B8A8Unorm, bytes.first(20), "Test"); }, "too many pixels throw");
		CheckThrows<std::invalid_argument>([&] { device.CreateTexture(2, 2, RHI::Format::R8G8B8A8Unorm, {}, "Test"); }, "no pixels throw");
		Check(device.CreateTexture(c_max, 1, RHI::Format::R8G8B8A8Unorm, bytes.first(c_max * c_bytesPerPixel), "Test") != nullptr, "the largest width works");
		Check(device.CreateTexture(1, c_max, RHI::Format::R8G8B8A8Unorm, bytes.first(c_max * c_bytesPerPixel), "Test") != nullptr, "the largest height works");
	}

	void TestTextureIndices(RHI::Device& device)
	{
		device.WaitForGpu();
		std::unique_ptr<RHI::SampledTexture> texture = CreateTexture(device);
		const uint32_t index = texture->GetBindlessIndex();
		texture.reset();
		device.WaitForGpu();
		texture = CreateTexture(device);
		Check(texture->GetBindlessIndex() == index, "a texture destroyed between frames gives its index back after the GPU is done");

		device.BeginFrame();
		texture.reset();
		const uint32_t temporaryIndex = CreateTexture(device)->GetBindlessIndex();
		device.WaitForGpu();
		texture = CreateTexture(device);
		Check(texture->GetBindlessIndex() != index && texture->GetBindlessIndex() != temporaryIndex,
			"textures destroyed while a frame is recorded keep their indices, even if everything submitted before is done");
		device.SubmitFrame();
		device.WaitForGpu();
		const std::array<std::unique_ptr<RHI::SampledTexture>, 2> reused = { CreateTexture(device), CreateTexture(device) };
		Check(std::set<uint32_t>{ reused[0]->GetBindlessIndex(), reused[1]->GetBindlessIndex() } == std::set<uint32_t>{ index, temporaryIndex },
			"the indices come back once the frame is done");
	}

	// Copies the texture that CreateTexture made back to the CPU, outside of the RHI.
	void TestTextureContents(RHI::Device& device)
	{
		// A row of 12 bytes, which the upload pads to D3D12_TEXTURE_DATA_PITCH_ALIGNMENT.
		constexpr uint32_t c_width = 3;
		constexpr uint32_t c_height = 2;
		const std::vector<std::byte> pixels = Pixels(c_width, c_height);
		const std::unique_ptr<RHI::SampledTexture> texture = device.CreateTexture(c_width, c_height, RHI::Format::R8G8B8A8Unorm, pixels, "Test readback texture");

		RHI::D3D12Device& native = static_cast<RHI::D3D12Device&>(device);
		ID3D12Resource& resource = static_cast<RHI::D3D12SampledTexture&>(*texture).GetResource();
		RHI::ComPtr<ID3D12Resource2> resource2;
		RHI::ThrowIfFailed(resource.QueryInterface(IID_PPV_ARGS(&resource2)));
		const D3D12_RESOURCE_DESC1 desc = resource2->GetDesc1();
		Check(desc.Dimension == D3D12_RESOURCE_DIMENSION_TEXTURE2D && desc.Format == DXGI_FORMAT_R8G8B8A8_UNORM && desc.Width == c_width &&
			desc.Height == c_height && desc.MipLevels == 1 && desc.DepthOrArraySize == 1, "the texture is R8G8B8A8 of the size, without mips");

		D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint = {};
		UINT rowCount = 0;
		UINT64 rowSize = 0;
		UINT64 totalSize = 0;
		native.GetNative().GetCopyableFootprints1(&desc, 0, 1, 0, &footprint, &rowCount, &rowSize, &totalSize);
		Check(footprint.Footprint.RowPitch > rowSize, "the rows of the copy are padded");
		const RHI::ComPtr<ID3D12Resource> readback = native.CreateBufferResource(D3D12_HEAP_TYPE_READBACK, totalSize, "Test readback buffer");

		RHI::ComPtr<ID3D12CommandAllocator> allocator;
		RHI::ThrowIfFailed(native.GetNative().CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&allocator)));
		RHI::ComPtr<ID3D12GraphicsCommandList> list;
		RHI::ThrowIfFailed(native.GetNative().CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, allocator.Get(), nullptr, IID_PPV_ARGS(&list)));
		D3D12_TEXTURE_COPY_LOCATION destination = {};
		destination.pResource = readback.Get();
		destination.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
		destination.PlacedFootprint = footprint;
		D3D12_TEXTURE_COPY_LOCATION source = {};
		source.pResource = &resource;
		source.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
		source.SubresourceIndex = 0;
		list->CopyTextureRegion(&destination, 0, 0, 0, &source, nullptr);
		RHI::ThrowIfFailed(list->Close());
		ID3D12CommandList* const lists[] = { list.Get() };
		native.GetQueue().ExecuteCommandLists(1, lists);
		device.WaitForGpu();

		void* mapped = nullptr;
		const D3D12_RANGE readRange = { 0, static_cast<SIZE_T>(totalSize) };
		RHI::ThrowIfFailed(readback->Map(0, &readRange, &mapped));
		bool same = true;
		for (uint32_t row = 0; row < c_height; row++)
		{
			const std::byte* const copied = static_cast<const std::byte*>(mapped) + footprint.Offset + size_t{ row } * footprint.Footprint.RowPitch;
			same = same && std::memcmp(copied, pixels.data() + size_t{ row } * c_width * c_bytesPerPixel, c_width * c_bytesPerPixel) == 0;
		}
		const D3D12_RANGE noWrite = {};
		readback->Unmap(0, &noWrite);
		Check(same, "the texture holds the pixels row by row");
	}

	void TestTextureFormats(RHI::Device& device)
	{
		const std::vector<std::byte> pixels = Pixels(1, 1);
		constexpr int c_unknown = static_cast<int>(RHI::Format::D32Float) + 1;	// D32Float is the last format.
		for (const RHI::Format format : { RHI::Format::B8G8R8A8Unorm, RHI::Format::B8G8R8A8Srgb, RHI::Format::D32Float, static_cast<RHI::Format>(c_unknown) })
		{
			CheckThrows<std::invalid_argument>([&] { device.CreateTexture(1, 1, format, pixels, "Test"); },
				"a format that textures do not take throws");
		}
		const std::unique_ptr<RHI::SampledTexture> texture = device.CreateTexture(1, 1, RHI::Format::R8G8B8A8Srgb, pixels, "Test sRGB texture");
		Check(static_cast<RHI::D3D12SampledTexture&>(*texture).GetResource().GetDesc().Format == DXGI_FORMAT_R8G8B8A8_UNORM_SRGB,
			"an R8G8B8A8Srgb texture is R8G8B8A8_UNORM_SRGB");

		const std::vector<std::byte> halves(8);
		const std::unique_ptr<RHI::SampledTexture> rgba = device.CreateTexture(1, 1, RHI::Format::R16G16B16A16Float, halves, "Test RGBA texture");
		Check(static_cast<RHI::D3D12SampledTexture&>(*rgba).GetResource().GetDesc().Format == DXGI_FORMAT_R16G16B16A16_FLOAT,
			"an R16G16B16A16Float texture is R16G16B16A16_FLOAT");
		const std::unique_ptr<RHI::SampledTexture> rg = device.CreateTexture(2, 1, RHI::Format::R16G16Float, halves, "Test RG texture");
		Check(static_cast<RHI::D3D12SampledTexture&>(*rg).GetResource().GetDesc().Format == DXGI_FORMAT_R16G16_FLOAT,
			"an R16G16Float texture is R16G16_FLOAT");
		CheckThrows<std::invalid_argument>([&] { device.CreateTexture(2, 1, RHI::Format::R16G16B16A16Float, halves, "Test"); },
			"an R16G16B16A16Float texture needs 8 bytes for each texel");
	}

	// Copies a subresource of a texture in the layout COMMON back to the CPU, outside of the RHI, and returns its rows without padding.
	std::vector<std::byte> ReadTexture(RHI::D3D12Device& device, ID3D12Resource& resource, UINT subresource = 0)
	{
		RHI::ComPtr<ID3D12Resource2> resource2;
		RHI::ThrowIfFailed(resource.QueryInterface(IID_PPV_ARGS(&resource2)));
		const D3D12_RESOURCE_DESC1 desc = resource2->GetDesc1();
		D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint = {};
		UINT rowCount = 0;
		UINT64 rowSize = 0;
		UINT64 totalSize = 0;
		device.GetNative().GetCopyableFootprints1(&desc, subresource, 1, 0, &footprint, &rowCount, &rowSize, &totalSize);
		const RHI::ComPtr<ID3D12Resource> readback = device.CreateBufferResource(D3D12_HEAP_TYPE_READBACK, totalSize, "Test readback buffer");

		RHI::ComPtr<ID3D12CommandAllocator> allocator;
		RHI::ThrowIfFailed(device.GetNative().CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&allocator)));
		RHI::ComPtr<ID3D12GraphicsCommandList> list;
		RHI::ThrowIfFailed(device.GetNative().CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, allocator.Get(), nullptr, IID_PPV_ARGS(&list)));
		D3D12_TEXTURE_COPY_LOCATION destination = {};
		destination.pResource = readback.Get();
		destination.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
		destination.PlacedFootprint = footprint;
		D3D12_TEXTURE_COPY_LOCATION source = {};
		source.pResource = &resource;
		source.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
		source.SubresourceIndex = subresource;
		list->CopyTextureRegion(&destination, 0, 0, 0, &source, nullptr);
		RHI::ThrowIfFailed(list->Close());
		ID3D12CommandList* const lists[] = { list.Get() };
		device.GetQueue().ExecuteCommandLists(1, lists);
		device.WaitForGpu();

		void* mapped = nullptr;
		const D3D12_RANGE readRange = { 0, static_cast<SIZE_T>(totalSize) };
		RHI::ThrowIfFailed(readback->Map(0, &readRange, &mapped));
		std::vector<std::byte> rows(static_cast<size_t>(rowSize * rowCount));
		for (UINT row = 0; row < rowCount; row++)
		{
			std::memcpy(rows.data() + row * rowSize, static_cast<const std::byte*>(mapped) + footprint.Offset + uint64_t{ row } * footprint.Footprint.RowPitch,
				static_cast<size_t>(rowSize));
		}
		const D3D12_RANGE noWrite = {};
		readback->Unmap(0, &noWrite);
		return rows;
	}

	// Matches SpriteDrawConstants in Sprite.hlsli.
	struct SpriteDrawConstants
	{
		float transform[4][4];	// Transposed, because shaders read matrices column by column.
		float uvRect[4];
		float color[4];
		uint32_t texture;
		uint32_t textureSampler;
		float alphaCutoff;
		uint32_t cutout;
	};

	// A texel, a clear value and what the sRGB transfer function (IEC 61966-2-1) makes of them, rounded to bytes.
	constexpr uint8_t c_texel = 188;
	constexpr uint8_t c_texelDecoded = 128;	// 188 decoded from sRGB is the linear 0.5029.
	constexpr uint8_t c_texelEncoded = 223;	// 188 / 255 encoded to sRGB.
	constexpr uint8_t c_texelAlpha = 128;	// Never converted.
	constexpr float c_clearValue = 0.25f;
	constexpr uint8_t c_clearUnorm = 64;
	constexpr uint8_t c_clearEncoded = 137;
	constexpr uint8_t c_opaque = 255;

	// Conversions may be off by part of a step: D3D12_FLOAT32_TO_INTEGER_TOLERANCE_IN_ULP, D3D12_SRGB_TO_FLOAT_TOLERANCE_IN_ULP.
	constexpr int c_conversionTolerance = 1;

	// Clears a render target of 2 x 1 pixels and draws a texture of one texel into its first pixel with the sprite shaders,
	// through the RHI, then returns the pixels of the render target.
	std::vector<std::byte> DrawTexel(RHI::Device& device, RHI::Format textureFormat, RHI::Format targetFormat)
	{
		constexpr uint32_t c_width = 2;
		constexpr uint32_t c_height = 1;
		RHI::D3D12Device& native = static_cast<RHI::D3D12Device&>(device);
		const std::array<std::byte, c_bytesPerPixel> texel = { std::byte{ c_texel }, std::byte{ c_texel }, std::byte{ c_texel }, std::byte{ c_texelAlpha } };
		const std::unique_ptr<RHI::SampledTexture> texture = device.CreateTexture(1, 1, textureFormat, texel, "Test texel");

		D3D12_HEAP_PROPERTIES heap = {};
		heap.Type = D3D12_HEAP_TYPE_DEFAULT;
		D3D12_RESOURCE_DESC1 desc = {};
		desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
		desc.Width = c_width;
		desc.Height = c_height;
		desc.DepthOrArraySize = 1;
		desc.MipLevels = 1;
		desc.Format = RHI::ToNative(targetFormat);
		desc.SampleDesc.Count = 1;
		desc.Flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
		const RHI::Color clearColor = { c_clearValue, c_clearValue, c_clearValue, 1.0f };
		D3D12_CLEAR_VALUE clearValue = { desc.Format, { clearColor.Red, clearColor.Green, clearColor.Blue, clearColor.Alpha } };
		RHI::ComPtr<ID3D12Resource> resource;
		RHI::ThrowIfFailed(native.GetNative().CreateCommittedResource3(&heap, D3D12_HEAP_FLAG_NONE, &desc, D3D12_BARRIER_LAYOUT_UNDEFINED,
			&clearValue, nullptr, 0, nullptr, IID_PPV_ARGS(&resource)));
		const RHI::ComPtr<ID3D12DescriptorHeap> viewHeap = RHI::CreateViewHeap(native.GetNative(), D3D12_DESCRIPTOR_HEAP_TYPE_RTV, 1);
		const D3D12_CPU_DESCRIPTOR_HANDLE view = viewHeap->GetCPUDescriptorHandleForHeapStart();
		native.GetNative().CreateRenderTargetView(resource.Get(), nullptr, view);
		RHI::D3D12Texture target(resource, view);

		const std::unique_ptr<RHI::Texture> depthBuffer = device.CreateDepthBuffer(c_width, c_height, RHI::Format::D32Float, "Test depth buffer");
		const std::unique_ptr<RHI::GraphicsPipeline> pipeline = device.CreateGraphicsPipeline({ {}, std::as_bytes(std::span(g_SpriteMeshShader)),
			std::as_bytes(std::span(g_SpritePixelShader)), targetFormat, RHI::Format::D32Float, RHI::BlendMode::None, RHI::DepthMode::Off,
			RHI::CullMode::None }, "Test texel pipeline");

		// The quad covers the viewport, and the opaque white color leaves the texel as it is.
		const SpriteDrawConstants constants =
		{
			.transform = { { 2.0f, 0.0f, 0.0f, -1.0f }, { 0.0f, -2.0f, 0.0f, 1.0f }, { 0.0f, 0.0f, 1.0f, 0.0f }, { 0.0f, 0.0f, 0.0f, 1.0f } },
			.uvRect = { 0.0f, 0.0f, 1.0f, 1.0f },
			.color = { 1.0f, 1.0f, 1.0f, 1.0f },
			.texture = texture->GetBindlessIndex(),
			.textureSampler = RHI::c_pointClampSampler,
			.alphaCutoff = 0.0f,
			.cutout = 0,
		};
		RHI::CommandList& commandList = device.BeginFrame();
		commandList.TextureBarrier(target, RHI::TextureState::Undefined, RHI::TextureState::RenderTarget);
		commandList.TextureBarrier(*depthBuffer, RHI::TextureState::Undefined, RHI::TextureState::DepthWrite);
		commandList.BeginRendering(target, clearColor, *depthBuffer);
		commandList.SetViewport({ 0.0f, 0.0f, static_cast<float>(c_width), static_cast<float>(c_height) });
		commandList.SetScissorRect({ 0, 0, 1, c_height });	// The second pixel keeps the clear color.
		commandList.SetPipeline(*pipeline);
		commandList.SetDrawConstants(std::as_bytes(std::span(&constants, 1)));
		commandList.DispatchMesh(1);
		commandList.EndRendering();
		// The layout PRESENT is COMMON, which a later ExecuteCommandLists call can copy from without a barrier.
		commandList.TextureBarrier(target, RHI::TextureState::RenderTarget, RHI::TextureState::Present);
		device.SubmitFrame();
		return ReadTexture(native, *resource.Get());
	}

	bool PixelsAre(std::span<const std::byte> pixels, std::span<const uint8_t> expected)
	{
		return pixels.size() == expected.size() && std::equal(pixels.begin(), pixels.end(), expected.begin(),
			[](std::byte actual, uint8_t value) { return std::abs(static_cast<int>(actual) - static_cast<int>(value)) <= c_conversionTolerance; });
	}

	// Sampling an sRGB texture gives linear values, an sRGB render target encodes what shaders write and the clear color, and
	// alpha stays as it is.
	void TestSrgbConversion(RHI::Device& device)
	{
		const std::vector<std::byte> decoded = DrawTexel(device, RHI::Format::R8G8B8A8Srgb, RHI::Format::R8G8B8A8Unorm);
		const uint8_t expectedDecoded[] = { c_texelDecoded, c_texelDecoded, c_texelDecoded, c_texelAlpha, c_clearUnorm, c_clearUnorm, c_clearUnorm, c_opaque };
		Check(PixelsAre(decoded, expectedDecoded), "an sRGB texture is read as linear, and alpha as it is");

		const std::vector<std::byte> encoded = DrawTexel(device, RHI::Format::R8G8B8A8Unorm, RHI::Format::R8G8B8A8Srgb);
		const uint8_t expectedEncoded[] = { c_texelEncoded, c_texelEncoded, c_texelEncoded, c_texelAlpha, c_clearEncoded, c_clearEncoded, c_clearEncoded, c_opaque };
		Check(PixelsAre(encoded, expectedEncoded), "an sRGB render target encodes the shader output and the linear clear color, but not alpha");
	}

	// The cube of the tests below: faces of 2 x 2 texels and 2 mips. Red tells the face, green the texel of mip 0, row by row, and
	// green and blue are 1 in mip 1.
	constexpr uint32_t c_cubeSize = 2;
	constexpr uint32_t c_cubeMips = 2;
	constexpr uint32_t c_halvesPerTexel = 4;
	constexpr uint32_t c_cubeTexelsPerFace = c_cubeSize * c_cubeSize + 1;
	constexpr float c_faceStep = 0.125f;
	constexpr float c_texelStep = 0.25f;

	float FaceRed(uint32_t face)
	{
		return (face + 1) * c_faceStep;
	}

	std::vector<uint16_t> CubeTexels()
	{
		std::vector<uint16_t> halves;
		for (uint32_t face = 0; face < RHI::c_cubeFaces; face++)
		{
			for (uint32_t texel = 0; texel < c_cubeSize * c_cubeSize; texel++)
			{
				halves.insert(halves.end(), { Environments::ToHalf(FaceRed(face)), Environments::ToHalf(texel * c_texelStep), 0, Environments::ToHalf(1.0f) });
			}
			const uint16_t one = Environments::ToHalf(1.0f);
			halves.insert(halves.end(), { Environments::ToHalf(FaceRed(face)), one, one, one });
		}
		return halves;
	}

	void TestCubeTextureArguments(RHI::Device& device)
	{
		const std::vector<uint16_t> halves = CubeTexels();
		const std::span<const std::byte> texels = std::as_bytes(std::span(halves));
		const std::vector<std::byte> bytes(RHI::c_cubeFaces * 21 * 8);	// A cube of 4 x 4, 2 x 2 and 1 x 1 texels of 8 bytes.
		constexpr RHI::Format c_format = RHI::Format::R16G16B16A16Float;
		CheckThrows<std::invalid_argument>([&] { device.CreateCubeTexture(0, 1, c_format, {}, "Test"); }, "a cube size of 0 throws");
		CheckThrows<std::invalid_argument>([&] { device.CreateCubeTexture(RHI::c_maxTextureSize + 1, 1, c_format, bytes, "Test"); },
			"a cube size above the limit throws");
		CheckThrows<std::invalid_argument>([&] { device.CreateCubeTexture(c_cubeSize, 0, c_format, texels, "Test"); }, "a cube without mips throws");
		CheckThrows<std::invalid_argument>([&] { device.CreateCubeTexture(4, 4, c_format, bytes, "Test"); }, "more mips than the full chain throw");
		CheckThrows<std::invalid_argument>([&] { device.CreateCubeTexture(c_cubeSize, c_cubeMips, c_format, texels.first(texels.size() - 8), "Test"); },
			"too few texels throw");
		CheckThrows<std::invalid_argument>([&] { device.CreateCubeTexture(c_cubeSize, 1, c_format, texels, "Test"); }, "too many texels throw");
		for (const RHI::Format format : { RHI::Format::B8G8R8A8Unorm, RHI::Format::D32Float })
		{
			CheckThrows<std::invalid_argument>([&] { device.CreateCubeTexture(1, 1, format, texels.first(RHI::c_cubeFaces * 4), "Test"); },
				"a format that textures do not take throws for a cube");
		}
		Check(device.CreateCubeTexture(4, 3, c_format, bytes, "Test") != nullptr, "a cube with the full chain of mips works");
		Check(device.CreateCubeTexture(3, 2, c_format, std::span(bytes).first(RHI::c_cubeFaces * (9 + 1) * 8), "Test") != nullptr,
			"a cube of 3 x 3 texels has 2 mips, the second 1 x 1");
		Check(device.CreateCubeTexture(1, 1, RHI::Format::R8G8B8A8Unorm, std::span(bytes).first(RHI::c_cubeFaces * 4), "Test") != nullptr,
			"a cube of one texel per face works");
	}

	// Each face is an array slice whose mips follow one another in the subresource indices.
	void TestCubeTextureContents(RHI::Device& device)
	{
		const std::vector<uint16_t> halves = CubeTexels();
		const std::unique_ptr<RHI::SampledTexture> cube = device.CreateCubeTexture(c_cubeSize, c_cubeMips, RHI::Format::R16G16B16A16Float,
			std::as_bytes(std::span(halves)), "Test cube");
		ID3D12Resource& resource = static_cast<RHI::D3D12SampledTexture&>(*cube).GetResource();
		const D3D12_RESOURCE_DESC desc = resource.GetDesc();
		Check(desc.Dimension == D3D12_RESOURCE_DIMENSION_TEXTURE2D && desc.DepthOrArraySize == RHI::c_cubeFaces && desc.MipLevels == c_cubeMips &&
			desc.Width == c_cubeSize && desc.Height == c_cubeSize && desc.Format == DXGI_FORMAT_R16G16B16A16_FLOAT,
			"a cube is a 2D texture with an array slice per face and the mips");

		RHI::D3D12Device& native = static_cast<RHI::D3D12Device&>(device);
		constexpr uint32_t c_face = 3;
		const std::vector<std::byte> mip0 = ReadTexture(native, resource, c_face * c_cubeMips);
		const std::vector<std::byte> mip1 = ReadTexture(native, resource, c_face * c_cubeMips + 1);
		const std::span<const std::byte> expected = std::as_bytes(std::span(halves).subspan(c_face * c_cubeTexelsPerFace * c_halvesPerTexel));
		Check(mip0.size() == c_cubeSize * c_cubeSize * c_halvesPerTexel * sizeof(uint16_t) && std::ranges::equal(mip0, expected.first(mip0.size())),
			"mip 0 of a face holds its texels");
		Check(mip1.size() == c_halvesPerTexel * sizeof(uint16_t) && std::ranges::equal(mip1, expected.subspan(mip0.size(), mip1.size())),
			"mip 1 of a face holds the texels that follow mip 0");
	}

	// Matches SampleDrawConstants in SampleTexturePixelShader.hlsl.
	struct SampleDrawConstants
	{
		float transform[4][4];	// Transposed, because shaders read matrices column by column.
		float uvRect[4];
		float coordinates[4];
		uint32_t texture;
		uint32_t textureSampler;
		float mipLevel;
		uint32_t cube;
	};

	struct Sample
	{
		std::array<float, 3> coordinates;
		float mipLevel;
		uint32_t textureSampler;
		std::array<uint8_t, c_bytesPerPixel> expected;
	};

	// Draws one sample of the texture into each pixel of a row of an R8G8B8A8Unorm render target, through the RHI, and checks the
	// pixels.
	void CheckSamples(RHI::Device& device, const RHI::SampledTexture& texture, bool cube, std::span<const Sample> samples, const char* expectation)
	{
		const uint32_t width = static_cast<uint32_t>(samples.size());
		constexpr uint32_t c_height = 1;
		constexpr RHI::Format c_targetFormat = RHI::Format::R8G8B8A8Unorm;
		RHI::D3D12Device& native = static_cast<RHI::D3D12Device&>(device);

		D3D12_HEAP_PROPERTIES heap = {};
		heap.Type = D3D12_HEAP_TYPE_DEFAULT;
		D3D12_RESOURCE_DESC1 desc = {};
		desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
		desc.Width = width;
		desc.Height = c_height;
		desc.DepthOrArraySize = 1;
		desc.MipLevels = 1;
		desc.Format = RHI::ToNative(c_targetFormat);
		desc.SampleDesc.Count = 1;
		desc.Flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
		const RHI::Color clearColor = { 0.0f, 0.0f, 0.0f, 0.0f };
		D3D12_CLEAR_VALUE clearValue = { desc.Format, { clearColor.Red, clearColor.Green, clearColor.Blue, clearColor.Alpha } };
		RHI::ComPtr<ID3D12Resource> resource;
		RHI::ThrowIfFailed(native.GetNative().CreateCommittedResource3(&heap, D3D12_HEAP_FLAG_NONE, &desc, D3D12_BARRIER_LAYOUT_UNDEFINED,
			&clearValue, nullptr, 0, nullptr, IID_PPV_ARGS(&resource)));
		const RHI::ComPtr<ID3D12DescriptorHeap> viewHeap = RHI::CreateViewHeap(native.GetNative(), D3D12_DESCRIPTOR_HEAP_TYPE_RTV, 1);
		const D3D12_CPU_DESCRIPTOR_HANDLE view = viewHeap->GetCPUDescriptorHandleForHeapStart();
		native.GetNative().CreateRenderTargetView(resource.Get(), nullptr, view);
		RHI::D3D12Texture target(resource, view);

		const std::unique_ptr<RHI::Texture> depthBuffer = device.CreateDepthBuffer(width, c_height, RHI::Format::D32Float, "Test depth buffer");
		const std::unique_ptr<RHI::GraphicsPipeline> pipeline = device.CreateGraphicsPipeline({ {}, std::as_bytes(std::span(g_SpriteMeshShader)),
			std::as_bytes(std::span(g_SampleTexturePixelShader)), c_targetFormat, RHI::Format::D32Float, RHI::BlendMode::None, RHI::DepthMode::Off,
			RHI::CullMode::None }, "Test sample pipeline");

		RHI::CommandList& commandList = device.BeginFrame();
		commandList.TextureBarrier(target, RHI::TextureState::Undefined, RHI::TextureState::RenderTarget);
		commandList.TextureBarrier(*depthBuffer, RHI::TextureState::Undefined, RHI::TextureState::DepthWrite);
		commandList.BeginRendering(target, clearColor, *depthBuffer);
		commandList.SetViewport({ 0.0f, 0.0f, static_cast<float>(width), static_cast<float>(c_height) });
		commandList.SetPipeline(*pipeline);
		for (uint32_t pixel = 0; pixel < width; pixel++)
		{
			const Sample& sample = samples[pixel];
			// The quad covers the viewport, and the scissor rectangle keeps one pixel of it.
			const SampleDrawConstants constants =
			{
				.transform = { { 2.0f, 0.0f, 0.0f, -1.0f }, { 0.0f, -2.0f, 0.0f, 1.0f }, { 0.0f, 0.0f, 1.0f, 0.0f }, { 0.0f, 0.0f, 0.0f, 1.0f } },
				.uvRect = { 0.0f, 0.0f, 1.0f, 1.0f },
				.coordinates = { sample.coordinates[0], sample.coordinates[1], sample.coordinates[2], 0.0f },
				.texture = texture.GetBindlessIndex(),
				.textureSampler = sample.textureSampler,
				.mipLevel = sample.mipLevel,
				.cube = cube ? 1u : 0u,
			};
			commandList.SetScissorRect({ pixel, 0, 1, c_height });
			commandList.SetDrawConstants(std::as_bytes(std::span(&constants, 1)));
			commandList.DispatchMesh(1);
		}
		commandList.EndRendering();
		// The layout PRESENT is COMMON, which a later ExecuteCommandLists call can copy from without a barrier.
		commandList.TextureBarrier(target, RHI::TextureState::RenderTarget, RHI::TextureState::Present);
		device.SubmitFrame();

		const std::vector<std::byte> pixels = ReadTexture(native, *resource.Get());
		std::vector<uint8_t> expected;
		for (const Sample& sample : samples)
		{
			expected.insert(expected.end(), sample.expected.begin(), sample.expected.end());
		}
		Check(PixelsAre(pixels, expected), expectation);
	}

	// Bytes of R8G8B8A8Unorm for the values of the cube: the faces, the texels of mip 0, and halfway between mips 0 and 1.
	constexpr uint8_t c_byteZero = 0;
	constexpr uint8_t c_byteOne = 255;
	constexpr std::array<uint8_t, RHI::c_cubeFaces> c_faceBytes = { 32, 64, 96, 128, 159, 191 };	// (face + 1) / 8.
	constexpr std::array<uint8_t, c_cubeSize * c_cubeSize> c_texelBytes = { 0, 64, 128, 191 };		// texel / 4.
	constexpr uint8_t c_halfwayGreen = 175;	// The average of mip 0, 0.375, halfway to the 1 of mip 1: 0.6875.
	constexpr uint8_t c_halfwayBlue = 128;	// Halfway from 0 to 1.

	// A direction takes the face of its largest coordinate, and the other two give the texel by the table of Vulkan's cube map face
	// selection: s = (sc / |rc| + 1) / 2 to the right and t = (tc / |rc| + 1) / 2 down. Each direction below has the coordinates
	// 0.5 off its axis, so s and t are 0.25 or 0.75, the centers of the texels.
	void TestCubeSampling(RHI::Device& device)
	{
		const std::vector<uint16_t> halves = CubeTexels();
		const std::unique_ptr<RHI::SampledTexture> cube = device.CreateCubeTexture(c_cubeSize, c_cubeMips, RHI::Format::R16G16B16A16Float,
			std::as_bytes(std::span(halves)), "Test cube");
		constexpr uint32_t c_point = RHI::c_pointClampSampler;
		const auto texel = [](uint32_t face, uint32_t index) -> std::array<uint8_t, c_bytesPerPixel>
		{
			return { c_faceBytes[face], c_texelBytes[index], c_byteZero, c_byteOne };
		};
		const Sample faces[] =
		{
			{ { 1.0f, 0.5f, -0.5f }, 0.0f, c_point, texel(0, 1) },		// +x: sc = -z, tc = -y.
			{ { -1.0f, 0.5f, -0.5f }, 0.0f, c_point, texel(1, 0) },		// -x: sc = z, tc = -y.
			{ { 0.5f, 1.0f, -0.5f }, 0.0f, c_point, texel(2, 1) },		// +y: sc = x, tc = z.
			{ { 0.5f, -1.0f, -0.5f }, 0.0f, c_point, texel(3, 3) },		// -y: sc = x, tc = -z.
			{ { 0.5f, 0.5f, 1.0f }, 0.0f, c_point, texel(4, 1) },		// +z: sc = x, tc = -y.
			{ { 0.5f, 0.5f, -1.0f }, 0.0f, c_point, texel(5, 0) },		// -z: sc = -x, tc = -y.
		};
		CheckSamples(device, *cube, true, faces, "a direction samples the face and texel of the cube map face selection table");

		const Sample mips[] =
		{
			{ { 0.0f, 0.0f, -1.0f }, 1.0f, c_point, { c_faceBytes[5], c_byteOne, c_byteOne, c_byteOne } },
			{ { 1.0f, 0.0f, 0.0f }, 0.5f, RHI::c_linearClampSampler, { c_faceBytes[0], c_halfwayGreen, c_halfwayBlue, c_byteOne } },
		};
		CheckSamples(device, *cube, true, mips, "the point sampler reads a mip, and the linear sampler blends the texels and the mips");

		// Two texels of R16G16Float; sampling gives 0 for blue and 1 for alpha.
		const uint16_t rg[] = { Environments::ToHalf(0.25f), Environments::ToHalf(0.75f), Environments::ToHalf(0.5f), Environments::ToHalf(1.0f) };
		const std::unique_ptr<RHI::SampledTexture> texture = device.CreateTexture(2, 1, RHI::Format::R16G16Float, std::as_bytes(std::span(rg)), "Test RG");
		const Sample texels[] =
		{
			{ { 0.25f, 0.5f, 0.0f }, 0.0f, c_point, { c_texelBytes[1], c_texelBytes[3], c_byteZero, c_byteOne } },
			{ { 0.75f, 0.5f, 0.0f }, 0.0f, c_point, { c_texelBytes[2], c_byteOne, c_byteZero, c_byteOne } },
		};
		CheckSamples(device, *texture, false, texels, "an R16G16Float texture reads red and green, 0 for blue and 1 for alpha");
	}

	// A row of an R8Unorm texture is one byte per texel, which the upload pads to D3D12_TEXTURE_DATA_PITCH_ALIGNMENT when the width
	// is not a multiple of it.
	void TestR8Texture(RHI::Device& device)
	{
		constexpr uint32_t c_width = 300;
		constexpr uint32_t c_height = 3;
		static_assert(c_width % D3D12_TEXTURE_DATA_PITCH_ALIGNMENT != 0);
		std::vector<std::byte> pixels(size_t{ c_width } * c_height);
		for (size_t i = 0; i < pixels.size(); i++)
		{
			pixels[i] = static_cast<std::byte>(i * 7 + 1);
		}
		CheckThrows<std::invalid_argument>([&] { device.CreateTexture(c_width, c_height, RHI::Format::R8Unorm, std::span(pixels).first(pixels.size() - 1), "Test"); },
			"an R8Unorm texture needs 1 byte for each texel");
		const std::unique_ptr<RHI::SampledTexture> texture = device.CreateTexture(c_width, c_height, RHI::Format::R8Unorm, pixels, "Test R8 texture");
		ID3D12Resource& resource = static_cast<RHI::D3D12SampledTexture&>(*texture).GetResource();
		Check(resource.GetDesc().Format == DXGI_FORMAT_R8_UNORM, "an R8Unorm texture is R8_UNORM");
		Check(ReadTexture(static_cast<RHI::D3D12Device&>(device), resource) == pixels, "an R8Unorm texture holds the pixels row by row");

		constexpr uint32_t c_point = RHI::c_pointClampSampler;
		constexpr std::array<uint8_t, 2> c_reds = { 64, 191 };
		const std::unique_ptr<RHI::SampledTexture> pair = device.CreateTexture(2, 1, RHI::Format::R8Unorm, std::as_bytes(std::span(c_reds)), "Test R8 pair");
		const Sample texels[] =
		{
			{ { 0.25f, 0.5f, 0.0f }, 0.0f, c_point, { c_reds[0], c_byteZero, c_byteZero, c_byteOne } },
			{ { 0.75f, 0.5f, 0.0f }, 0.0f, c_point, { c_reds[1], c_byteZero, c_byteZero, c_byteOne } },
		};
		CheckSamples(device, *pair, false, texels, "an R8Unorm texture reads red, 0 for green and blue and 1 for alpha");
	}

	void TestDepthTextureArguments(RHI::Device& device)
	{
		constexpr uint32_t c_max = RHI::c_maxTextureSize;
		constexpr RHI::Format c_format = RHI::Format::D32Float;
		CheckThrows<std::invalid_argument>([&] { device.CreateDepthTexture(0, 1, 1, c_format, "Test"); }, "a depth texture with a width of 0 throws");
		CheckThrows<std::invalid_argument>([&] { device.CreateDepthTexture(1, 0, 1, c_format, "Test"); }, "a depth texture with a height of 0 throws");
		CheckThrows<std::invalid_argument>([&] { device.CreateDepthTexture(c_max + 1, 1, 1, c_format, "Test"); },
			"a depth texture with a width above the limit throws");
		CheckThrows<std::invalid_argument>([&] { device.CreateDepthTexture(1, c_max + 1, 1, c_format, "Test"); },
			"a depth texture with a height above the limit throws");
		CheckThrows<std::invalid_argument>([&] { device.CreateDepthTexture(1, 1, 0, c_format, "Test"); }, "a depth texture without slices throws");
		CheckThrows<std::invalid_argument>([&] { device.CreateDepthTexture(1, 1, RHI::c_maxTextureSlices + 1, c_format, "Test"); },
			"a depth texture with more slices than the limit throws");
		CheckThrows<std::invalid_argument>([&] { device.CreateDepthTexture(1, 1, 1, RHI::Format::R8G8B8A8Unorm, "Test"); },
			"a depth texture of a color format throws");
		Check(device.CreateDepthTexture(1, 1, RHI::c_maxTextureSlices, c_format, "Test") != nullptr, "a depth texture with the most slices works");

		RHI::GraphicsPipelineDesc withoutPixelShader = { {}, std::as_bytes(std::span(g_SpriteMeshShader)), {}, RHI::Format::R8G8B8A8Unorm,
			c_format, RHI::BlendMode::None, RHI::DepthMode::TestAndWrite, RHI::CullMode::None };
		CheckThrows<std::invalid_argument>([&] { device.CreateGraphicsPipeline(withoutPixelShader, "Test"); },
			"a pipeline with a render target and without a pixel shader throws");

		const std::unique_ptr<RHI::DepthTexture> depthTexture = device.CreateDepthTexture(1, 1, 2, c_format, "Test depth texture");
		const std::unique_ptr<RHI::Texture> depthBuffer = device.CreateDepthBuffer(1, 1, c_format, "Test depth buffer");
		RHI::CommandList& commandList = device.BeginFrame();
		CheckThrows<std::invalid_argument>([&] { commandList.TextureBarrier(*depthTexture, RHI::TextureState::Undefined, RHI::TextureState::RenderTarget); },
			"a depth texture that becomes a render target throws");
		CheckThrows<std::invalid_argument>([&] { commandList.TextureBarrier(*depthBuffer, RHI::TextureState::Undefined, RHI::TextureState::PixelShaderRead); },
			"a depth buffer that pixel shaders read throws");
		commandList.TextureBarrier(*depthTexture, RHI::TextureState::Undefined, RHI::TextureState::DepthWrite);
		CheckThrows<std::invalid_argument>([&] { commandList.BeginRendering(*depthTexture, 2); }, "rendering into a slice past the last throws");
		// The last slice works, and clearing it gives the frame work besides barriers, which the debug layer warns about.
		commandList.BeginRendering(*depthTexture, 1);
		commandList.EndRendering();
		device.SubmitFrame();
	}

	// Matches DepthSampleDrawConstants in SampleDepthPixelShader.hlsl.
	struct DepthSampleDrawConstants
	{
		float transform[4][4];	// Transposed, because shaders read matrices column by column.
		float uvRect[4];
		float coordinates[4];
		uint32_t texture;
		uint32_t textureSampler;
	};

	struct DepthSample
	{
		float u;
		float slice;
		float depth;		// To compare with.
		uint8_t expected;	// Red of R8G8B8A8Unorm: the part of the 2 x 2 texels around u that are at least as far as the depth.
	};

	// A depth texture of 2 x 1 texels and 2 slices gets a depth in each texel of each slice from a pipeline without a render target or
	// pixel shader, and then pixel shaders compare depths with it through the comparison sampler.
	void TestDepthTexture(RHI::Device& device)
	{
		constexpr uint32_t c_width = 2;
		constexpr uint32_t c_height = 1;
		constexpr uint32_t c_slices = 2;
		constexpr RHI::Format c_depthFormat = RHI::Format::D32Float;
		// The texels of slice 1 have the depths of slice 0 the other way around, so a sample that reads the wrong slice fails.
		constexpr float c_depths[c_slices][c_width] = { { 0.25f, 0.75f }, { 0.75f, 0.25f } };
		constexpr float c_firstTexel = 0.25f;
		constexpr float c_secondTexel = 0.75f;
		constexpr float c_betweenTexels = 0.5f;
		constexpr uint8_t c_none = 0;
		constexpr uint8_t c_half = 128;
		constexpr uint8_t c_all = 255;
		const DepthSample samples[] =
		{
			{ c_firstTexel, 0.0f, 0.2f, c_all },
			{ c_firstTexel, 0.0f, 0.3f, c_none },
			{ c_secondTexel, 0.0f, 0.5f, c_all },
			{ c_firstTexel, 1.0f, 0.5f, c_all },
			{ c_secondTexel, 1.0f, 0.5f, c_none },
			{ c_betweenTexels, 0.0f, 0.5f, c_half },	// Linear filtering weighs the two texels equally.
			{ c_betweenTexels, 1.0f, 0.8f, c_none },
		};
		const uint32_t width = static_cast<uint32_t>(std::size(samples));
		constexpr RHI::Format c_targetFormat = RHI::Format::R8G8B8A8Unorm;
		RHI::D3D12Device& native = static_cast<RHI::D3D12Device&>(device);

		D3D12_HEAP_PROPERTIES heap = {};
		heap.Type = D3D12_HEAP_TYPE_DEFAULT;
		D3D12_RESOURCE_DESC1 desc = {};
		desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
		desc.Width = width;
		desc.Height = c_height;
		desc.DepthOrArraySize = 1;
		desc.MipLevels = 1;
		desc.Format = RHI::ToNative(c_targetFormat);
		desc.SampleDesc.Count = 1;
		desc.Flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
		const RHI::Color clearColor = { 0.0f, 0.0f, 0.0f, 0.0f };
		D3D12_CLEAR_VALUE clearValue = { desc.Format, { clearColor.Red, clearColor.Green, clearColor.Blue, clearColor.Alpha } };
		RHI::ComPtr<ID3D12Resource> resource;
		RHI::ThrowIfFailed(native.GetNative().CreateCommittedResource3(&heap, D3D12_HEAP_FLAG_NONE, &desc, D3D12_BARRIER_LAYOUT_UNDEFINED,
			&clearValue, nullptr, 0, nullptr, IID_PPV_ARGS(&resource)));
		const RHI::ComPtr<ID3D12DescriptorHeap> viewHeap = RHI::CreateViewHeap(native.GetNative(), D3D12_DESCRIPTOR_HEAP_TYPE_RTV, 1);
		const D3D12_CPU_DESCRIPTOR_HANDLE view = viewHeap->GetCPUDescriptorHandleForHeapStart();
		native.GetNative().CreateRenderTargetView(resource.Get(), nullptr, view);
		RHI::D3D12Texture target(resource, view);

		const std::unique_ptr<RHI::DepthTexture> depthTexture = device.CreateDepthTexture(c_width, c_height, c_slices, c_depthFormat,
			"Test depth texture");
		const std::unique_ptr<RHI::GraphicsPipeline> depthPipeline = device.CreateGraphicsPipeline({ {}, std::as_bytes(std::span(g_SpriteMeshShader)),
			{}, std::nullopt, c_depthFormat, RHI::BlendMode::None, RHI::DepthMode::TestAndWrite, RHI::CullMode::None }, "Test depth pipeline");
		const std::unique_ptr<RHI::Texture> depthBuffer = device.CreateDepthBuffer(width, c_height, c_depthFormat, "Test depth buffer");
		const std::unique_ptr<RHI::GraphicsPipeline> samplePipeline = device.CreateGraphicsPipeline({ {}, std::as_bytes(std::span(g_SpriteMeshShader)),
			std::as_bytes(std::span(g_SampleDepthPixelShader)), c_targetFormat, c_depthFormat, RHI::BlendMode::None, RHI::DepthMode::Off,
			RHI::CullMode::None }, "Test depth sample pipeline");

		RHI::CommandList& commandList = device.BeginFrame();
		commandList.TextureBarrier(*depthTexture, RHI::TextureState::Undefined, RHI::TextureState::DepthWrite);
		for (uint32_t slice = 0; slice < c_slices; slice++)
		{
			commandList.BeginRendering(*depthTexture, slice);
			commandList.SetViewport({ 0.0f, 0.0f, static_cast<float>(c_width), static_cast<float>(c_height) });
			commandList.SetPipeline(*depthPipeline);
			for (uint32_t texel = 0; texel < c_width; texel++)
			{
				// The quad covers the viewport at the depth of the texel, and the scissor rectangle keeps the texel.
				const SpriteDrawConstants constants =
				{
					.transform = { { 2.0f, 0.0f, 0.0f, -1.0f }, { 0.0f, -2.0f, 0.0f, 1.0f }, { 0.0f, 0.0f, 0.0f, c_depths[slice][texel] },
						{ 0.0f, 0.0f, 0.0f, 1.0f } },
					.uvRect = { 0.0f, 0.0f, 1.0f, 1.0f },
				};
				commandList.SetScissorRect({ texel, 0, 1, c_height });
				commandList.SetDrawConstants(std::as_bytes(std::span(&constants, 1)));
				commandList.DispatchMesh(1);
			}
			commandList.EndRendering();
		}
		commandList.TextureBarrier(*depthTexture, RHI::TextureState::DepthWrite, RHI::TextureState::PixelShaderRead);

		commandList.TextureBarrier(target, RHI::TextureState::Undefined, RHI::TextureState::RenderTarget);
		commandList.TextureBarrier(*depthBuffer, RHI::TextureState::Undefined, RHI::TextureState::DepthWrite);
		commandList.BeginRendering(target, clearColor, *depthBuffer);
		commandList.SetViewport({ 0.0f, 0.0f, static_cast<float>(width), static_cast<float>(c_height) });
		commandList.SetPipeline(*samplePipeline);
		for (uint32_t pixel = 0; pixel < width; pixel++)
		{
			const DepthSample& sample = samples[pixel];
			const DepthSampleDrawConstants constants =
			{
				.transform = { { 2.0f, 0.0f, 0.0f, -1.0f }, { 0.0f, -2.0f, 0.0f, 1.0f }, { 0.0f, 0.0f, 1.0f, 0.0f }, { 0.0f, 0.0f, 0.0f, 1.0f } },
				.uvRect = { 0.0f, 0.0f, 1.0f, 1.0f },
				.coordinates = { sample.u, 0.5f, sample.slice, sample.depth },
				.texture = depthTexture->GetBindlessIndex(),
				.textureSampler = RHI::c_depthCompareSampler,
			};
			commandList.SetScissorRect({ pixel, 0, 1, c_height });
			commandList.SetDrawConstants(std::as_bytes(std::span(&constants, 1)));
			commandList.DispatchMesh(1);
		}
		commandList.EndRendering();
		// The layout PRESENT is COMMON, which a later ExecuteCommandLists call can copy from without a barrier.
		commandList.TextureBarrier(target, RHI::TextureState::RenderTarget, RHI::TextureState::Present);
		device.SubmitFrame();

		const std::vector<std::byte> pixels = ReadTexture(native, *resource.Get());
		std::vector<uint8_t> expected;
		for (const DepthSample& sample : samples)
		{
			expected.insert(expected.end(), { sample.expected, c_none, c_none, c_all });
		}
		Check(PixelsAre(pixels, expected), "each slice of a depth texture keeps the depths drawn into it, and the comparison sampler compares "
			"them with a depth, blended between texels");
	}

	void TestPipelines(RHI::Device& device)
	{
		const RHI::GraphicsPipelineDesc base = { {}, std::as_bytes(std::span(g_SpriteMeshShader)), std::as_bytes(std::span(g_SpritePixelShader)),
			RHI::Format::B8G8R8A8Unorm, RHI::Format::D32Float, RHI::BlendMode::None, RHI::DepthMode::TestAndWrite, RHI::CullMode::Back };
		int created = 0;
		for (const RHI::BlendMode blend : { RHI::BlendMode::None, RHI::BlendMode::PremultipliedAlpha })
		{
			for (const RHI::DepthMode depth : { RHI::DepthMode::TestAndWrite, RHI::DepthMode::TestOnly, RHI::DepthMode::Off })
			{
				for (const RHI::CullMode cull : { RHI::CullMode::Back, RHI::CullMode::None })
				{
					RHI::GraphicsPipelineDesc desc = base;
					desc.Blend = blend;
					desc.Depth = depth;
					desc.Cull = cull;
					created += device.CreateGraphicsPipeline(desc, "Test pipeline") != nullptr ? 1 : 0;
				}
			}
		}
		Check(created == 12, "every blend, depth and cull mode makes a pipeline with the sprite shaders, which sample a texture");

		constexpr int c_unknown = 7;
		RHI::GraphicsPipelineDesc desc = base;
		desc.Blend = static_cast<RHI::BlendMode>(c_unknown);
		CheckThrows<std::invalid_argument>([&] { device.CreateGraphicsPipeline(desc, "Test"); }, "an unknown blend mode throws");
		desc = base;
		desc.Depth = static_cast<RHI::DepthMode>(c_unknown);
		CheckThrows<std::invalid_argument>([&] { device.CreateGraphicsPipeline(desc, "Test"); }, "an unknown depth mode throws");
		desc = base;
		desc.Cull = static_cast<RHI::CullMode>(c_unknown);
		CheckThrows<std::invalid_argument>([&] { device.CreateGraphicsPipeline(desc, "Test"); }, "an unknown cull mode throws");
	}

	void TestIndicesDoNotGrow(RHI::Device& device)
	{
		constexpr int c_frames = 500;
		device.WaitForGpu();
		const uint32_t start = CreateBuffer(device)->GetBindlessIndex();

		uint32_t highest = 0;
		for (int frame = 0; frame < c_frames; frame++)
		{
			device.BeginFrame();
			highest = std::max(highest, CreateBuffer(device)->GetBindlessIndex());
			device.SubmitFrame();
		}

		// One per frame in progress, plus the buffer created above.
		Check(highest <= start + RHI::c_frameCount + 1, "creating and destroying a buffer in every frame reuses indices");
	}
}

int main()
{
	try
	{
		TestIndexAllocator();

		const std::unique_ptr<RHI::Device> device = RHI::CreateD3D12Device();
		TestArguments(*device);
		TestPerFrameBuffer(*device);
		TestPerFrameBufferElements(*device);
		TestDeferredRelease(*device);
		TestIndicesDoNotGrow(*device);
		TestTextureArguments(*device);
		TestTextureIndices(*device);
		TestTextureContents(*device);
		TestTextureFormats(*device);
		TestSrgbConversion(*device);
		TestCubeTextureArguments(*device);
		TestCubeTextureContents(*device);
		TestCubeSampling(*device);
		TestR8Texture(*device);
		TestDepthTextureArguments(*device);
		TestDepthTexture(*device);
		TestPipelines(*device);

		Check(!device->IsLost(), "the device is not lost");
#if defined(_DEBUG)
		device->WaitForGpu();
		for (const std::string& message : device->GetValidationMessages())
		{
			Check(false, message.c_str());
		}
#endif
	}
	catch (const std::exception& exception)
	{
		std::printf("FAILED with an exception: %s\n", exception.what());
		return 1;
	}

	std::printf("%d checks, %d failed\n", g_checks, g_failures);
	return g_failures == 0 ? 0 : 1;
}
