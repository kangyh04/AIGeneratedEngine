// Tests the Direct3D 12 backend without a window. Needs a GPU that the backend supports.
// Prints every failed check and returns 1 if there is one.

#include "..\RHID3D12\BindlessIndexAllocator.h"
#include "..\RHID3D12\CreateD3D12Device.h"
#include "..\RHID3D12\D3D12Device.h"
#include "..\RHID3D12\D3D12Resources.h"

#include "SpriteMeshShader.h"
#include "SpritePixelShader.h"

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>
#include <exception>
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
		return device.CreateTexture(1, 1, Pixels(1, 1), "Test texture");
	}

	void TestTextureArguments(RHI::Device& device)
	{
		constexpr uint32_t c_max = RHI::c_maxTextureSize;
		const std::vector<std::byte> pixels = Pixels(c_max + 1, 1);
		const std::span<const std::byte> bytes(pixels);

		CheckThrows<std::invalid_argument>([&] { device.CreateTexture(0, 1, {}, "Test"); }, "a width of 0 throws");
		CheckThrows<std::invalid_argument>([&] { device.CreateTexture(1, 0, {}, "Test"); }, "a height of 0 throws");
		CheckThrows<std::invalid_argument>([&] { device.CreateTexture(c_max + 1, 1, bytes, "Test"); }, "a width above the limit throws");
		CheckThrows<std::invalid_argument>([&] { device.CreateTexture(1, c_max + 1, bytes, "Test"); }, "a height above the limit throws");
		CheckThrows<std::invalid_argument>([&] { device.CreateTexture(2, 2, bytes.first(15), "Test"); }, "too few pixels throw");
		CheckThrows<std::invalid_argument>([&] { device.CreateTexture(2, 2, bytes.first(20), "Test"); }, "too many pixels throw");
		CheckThrows<std::invalid_argument>([&] { device.CreateTexture(2, 2, {}, "Test"); }, "no pixels throw");
		Check(device.CreateTexture(c_max, 1, bytes.first(c_max * c_bytesPerPixel), "Test") != nullptr, "the largest width works");
		Check(device.CreateTexture(1, c_max, bytes.first(c_max * c_bytesPerPixel), "Test") != nullptr, "the largest height works");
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
		const std::unique_ptr<RHI::SampledTexture> texture = device.CreateTexture(c_width, c_height, pixels, "Test readback texture");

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
