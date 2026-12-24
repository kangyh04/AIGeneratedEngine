// Tests the Direct3D 12 backend without a window, and the particle simulation and the world renderer on it. Needs a GPU that the
// backend supports. Prints every failed check and returns 1 if there is one.

#include "..\RHID3D12\BindlessIndexAllocator.h"
#include "..\RHID3D12\CreateD3D12Device.h"
#include "..\RHID3D12\D3D12Device.h"
#include "..\RHID3D12\D3D12Resources.h"

#include "..\Plugins\Particles\ParticleModule.h"
#include "..\Plugins\Particles\ParticlePass.h"
#include "..\Plugins\Particles\ParticleSimulation.h"
#include "..\Plugins\Particles\ParticleSystem.h"
#include "..\Physics\TriangleMesh.h"
#include "..\Environments\EnvironmentFile.h"
#include "..\Environments\Half.h"
#include "..\Fonts\FontFile.h"
#include "..\Meshes\MeshFile.h"
#include "..\Modules\AppModule.h"
#include "..\Renderer\InstanceCulling.h"
#include "..\Renderer\MeshPass.h"
#include "..\Renderer\SpritePass.h"
#include "..\Renderer\WorldRenderer.h"
#include "..\Scene\CameraComponent.h"
#include "..\Scene\EnvironmentComponent.h"
#include "..\Scene\LightComponents.h"
#include "..\Scene\MeshInstances.h"
#include "..\Scene\MeshRenderer.h"
#include "..\Scene\PostProcessComponent.h"
#include "..\Scene\SkinnedMeshRenderer.h"
#include "..\Scene\World.h"
#include "..\Scene\WorldSnapshot.h"
#include "..\Spatial\SpatialModule.h"
#include "..\Sprites\Billboard.h"
#include "..\Sprites\Sprite.h"
#include "..\Sprites\Png.h"
#include "..\Sprites\Srgb.h"
#include "..\TextureConverter\ImageConverter.h"
#include "..\TextureTests\DecodeTexture.h"
#include "..\Textures\TextureBuilder.h"
#include "..\UI\Button.h"
#include "..\UI\Text.h"
#include "..\UI\UIModule.h"

#include <objbase.h>

#include "BackgroundMeshShader.h"
#include "BufferQuadMeshShader.h"
#include "DepthReadPixelShader.h"
#include "GroupGridMeshShader.h"
#include "KeptCellsMeshShader.h"
#include "KeptCellsTaskShader.h"
#include "MultisampledDepthReadPixelShader.h"
#include "ParticleMeshShader.h"
#include "ParticlePixelShader.h"
#include "ParticleShadowPixelShader.h"
#include "ParticleSimulateComputeShader.h"
#include "ParticleSortKeysComputeShader.h"
#include "ParticleSortStepComputeShader.h"
#include "ParticleSpawnComputeShader.h"
#include "ReadTextureComputeShader.h"
#include "ResolvePixelShader.h"
#include "ReverseAddComputeShader.h"
#include "SampleDepthPixelShader.h"
#include "SampleTextureArrayPixelShader.h"
#include "SampleTexturePixelShader.h"
#include "SpriteMeshShader.h"
#include "SpritePixelShader.h"
#include "VertexColorPixelShader.h"
#include "WriteArgumentsComputeShader.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <filesystem>
#include <format>
#include <fstream>
#include <functional>
#include <limits>
#include <memory>
#include <mutex>
#include <numbers>
#include <optional>
#include <random>
#include <set>
#include <source_location>
#include <stdexcept>
#include <type_traits>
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

	void TestAdapterName(RHI::Device& device)
	{
		Check(!device.GetAdapterName().empty(), "the device names its GPU");
	}

#if defined(_DEBUG)
	std::mutex g_reportedMutex;
	std::vector<std::string> g_reportedMessages;

	void RecordValidationMessage(std::string_view message) noexcept
	{
		const std::scoped_lock lock(g_reportedMutex);
		g_reportedMessages.emplace_back(message);
	}

	size_t CountReportedMessages()
	{
		const std::scoped_lock lock(g_reportedMutex);
		return g_reportedMessages.size();
	}

	// The debug layer warns about a buffer created in a state other than COMMON (CREATERESOURCE_STATE_IGNORED).
	void MakeWarning(RHI::Device& device)
	{
		D3D12_HEAP_PROPERTIES heap = {};
		heap.Type = D3D12_HEAP_TYPE_DEFAULT;
		D3D12_RESOURCE_DESC desc = {};
		desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
		desc.Width = D3D12_DEFAULT_RESOURCE_PLACEMENT_ALIGNMENT;
		desc.Height = 1;
		desc.DepthOrArraySize = 1;
		desc.MipLevels = 1;
		desc.SampleDesc.Count = 1;
		desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
		RHI::ComPtr<ID3D12Resource> buffer;
		RHI::ThrowIfFailed(static_cast<RHI::D3D12Device&>(device).GetNative().CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc,
			D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&buffer)));
	}

	// Each device of its own, so that the warnings stay out of the device of the other tests.
	void TestValidationMessageFunction()
	{
		{
			const std::unique_ptr<RHI::Device> device = RHI::CreateD3D12Device(RecordValidationMessage);
			MakeWarning(*device);
			const std::vector<std::string> kept = device->GetValidationMessages();
			const std::scoped_lock lock(g_reportedMutex);
			Check(g_reportedMessages.size() == 1 && kept.size() == 1 && g_reportedMessages[0] == kept[0] &&
				g_reportedMessages[0].starts_with("WARNING #"), "the function gets the warning as the device keeps it");
		}
		{
			const std::unique_ptr<RHI::Device> device = RHI::CreateD3D12Device(nullptr);
			MakeWarning(*device);
			Check(device->GetValidationMessages().size() == 1 && CountReportedMessages() == 1,
				"the function of a destroyed device gets no messages of a later device");
		}
	}
#endif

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
		const RHI::ComPtr<ID3D12Resource> readback = native.CreateBufferResource(D3D12_HEAP_TYPE_READBACK, c_copiesSize, D3D12_RESOURCE_FLAG_NONE,
			"Test readback buffer");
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
		const RHI::ComPtr<ID3D12Resource> readback = native.CreateBufferResource(D3D12_HEAP_TYPE_READBACK, totalSize, D3D12_RESOURCE_FLAG_NONE,
			"Test readback buffer");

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
		const RHI::ComPtr<ID3D12Resource> readback = device.CreateBufferResource(D3D12_HEAP_TYPE_READBACK, totalSize, D3D12_RESOURCE_FLAG_NONE,
			"Test readback buffer");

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
		uint32_t slice;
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
		const std::unique_ptr<RHI::SampledTexture> texture = device.CreateTextureArray(1, 1, 1, 1, textureFormat, texel, "Test texel");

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

		const std::unique_ptr<RHI::DepthBuffer> depthBuffer = device.CreateDepthBuffer(c_width, c_height, RHI::Format::D32Float, 1, "Test depth buffer");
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

		const std::unique_ptr<RHI::DepthBuffer> depthBuffer = device.CreateDepthBuffer(width, c_height, RHI::Format::D32Float, 1, "Test depth buffer");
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
		const std::unique_ptr<RHI::DepthBuffer> depthBuffer = device.CreateDepthBuffer(1, 1, c_format, 1, "Test depth buffer");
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
		const std::unique_ptr<RHI::DepthBuffer> depthBuffer = device.CreateDepthBuffer(width, c_height, c_depthFormat, 1, "Test depth buffer");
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

	// An R8G8B8A8Unorm render target outside of the RHI, which a frame leaves in TextureState::Present for ReadTexture.
	struct TestRenderTarget
	{
		RHI::ComPtr<ID3D12Resource> Resource;
		RHI::ComPtr<ID3D12DescriptorHeap> ViewHeap;
		std::unique_ptr<RHI::D3D12Texture> Texture;
	};

	constexpr RHI::Format c_testTargetFormat = RHI::Format::R8G8B8A8Unorm;

	TestRenderTarget CreateRenderTarget(RHI::D3D12Device& device, uint32_t width, uint32_t height, const RHI::Color& clearColor,
		RHI::Format format = c_testTargetFormat)
	{
		D3D12_HEAP_PROPERTIES heap = {};
		heap.Type = D3D12_HEAP_TYPE_DEFAULT;
		D3D12_RESOURCE_DESC1 desc = {};
		desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
		desc.Width = width;
		desc.Height = height;
		desc.DepthOrArraySize = 1;
		desc.MipLevels = 1;
		desc.Format = RHI::ToNative(format);
		desc.SampleDesc.Count = 1;
		desc.Flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
		D3D12_CLEAR_VALUE clearValue = { desc.Format, { clearColor.Red, clearColor.Green, clearColor.Blue, clearColor.Alpha } };

		TestRenderTarget target;
		RHI::ThrowIfFailed(device.GetNative().CreateCommittedResource3(&heap, D3D12_HEAP_FLAG_NONE, &desc, D3D12_BARRIER_LAYOUT_UNDEFINED,
			&clearValue, nullptr, 0, nullptr, IID_PPV_ARGS(&target.Resource)));
		target.ViewHeap = RHI::CreateViewHeap(device.GetNative(), D3D12_DESCRIPTOR_HEAP_TYPE_RTV, 1);
		const D3D12_CPU_DESCRIPTOR_HANDLE view = target.ViewHeap->GetCPUDescriptorHandleForHeapStart();
		device.GetNative().CreateRenderTargetView(target.Resource.Get(), nullptr, view);
		target.Texture = std::make_unique<RHI::D3D12Texture>(target.Resource, view);
		return target;
	}

	// Matches ArraySampleDrawConstants in SampleTextureArrayPixelShader.hlsl.
	struct ArraySampleDrawConstants
	{
		float transform[4][4];	// Transposed, because shaders read matrices column by column.
		float uvRect[4];
		float coordinates[4];
		float gradients[4];
		uint32_t texture;
		uint32_t textureSampler;
		uint32_t useGradients;
	};

	struct ArraySample
	{
		float u;
		float v;
		uint32_t slice;
		float mipLevel;
		uint32_t textureSampler;
		std::optional<std::array<float, 4>> gradients;	// Instead of the mip level.
	};

	using PixelBytes = std::array<uint8_t, c_bytesPerPixel>;

	// Reads one sample of the texture array into each pixel of a row of an R8G8B8A8Unorm render target, through the RHI, and returns
	// the pixels.
	std::vector<PixelBytes> SampleArray(RHI::Device& device, const RHI::SampledTexture& texture, std::span<const ArraySample> samples)
	{
		const uint32_t width = static_cast<uint32_t>(samples.size());
		constexpr uint32_t c_height = 1;
		constexpr RHI::Color c_clearColor = { 0.0f, 0.0f, 0.0f, 0.0f };
		RHI::D3D12Device& native = static_cast<RHI::D3D12Device&>(device);
		const TestRenderTarget target = CreateRenderTarget(native, width, c_height, c_clearColor);
		const std::unique_ptr<RHI::DepthBuffer> depthBuffer = device.CreateDepthBuffer(width, c_height, RHI::Format::D32Float, 1, "Test depth buffer");
		const std::unique_ptr<RHI::GraphicsPipeline> pipeline = device.CreateGraphicsPipeline({ {}, std::as_bytes(std::span(g_SpriteMeshShader)),
			std::as_bytes(std::span(g_SampleTextureArrayPixelShader)), c_testTargetFormat, RHI::Format::D32Float, RHI::BlendMode::None,
			RHI::DepthMode::Off, RHI::CullMode::None }, "Test array sample pipeline");

		RHI::CommandList& commandList = device.BeginFrame();
		commandList.TextureBarrier(*target.Texture, RHI::TextureState::Undefined, RHI::TextureState::RenderTarget);
		commandList.TextureBarrier(*depthBuffer, RHI::TextureState::Undefined, RHI::TextureState::DepthWrite);
		commandList.BeginRendering(*target.Texture, c_clearColor, *depthBuffer);
		commandList.SetViewport({ 0.0f, 0.0f, static_cast<float>(width), static_cast<float>(c_height) });
		commandList.SetPipeline(*pipeline);
		for (uint32_t pixel = 0; pixel < width; pixel++)
		{
			const ArraySample& sample = samples[pixel];
			const std::array<float, 4> gradients = sample.gradients.value_or(std::array<float, 4>{});
			// The quad covers the viewport, and the scissor rectangle keeps one pixel of it.
			const ArraySampleDrawConstants constants =
			{
				.transform = { { 2.0f, 0.0f, 0.0f, -1.0f }, { 0.0f, -2.0f, 0.0f, 1.0f }, { 0.0f, 0.0f, 1.0f, 0.0f }, { 0.0f, 0.0f, 0.0f, 1.0f } },
				.uvRect = { 0.0f, 0.0f, 1.0f, 1.0f },
				.coordinates = { sample.u, sample.v, static_cast<float>(sample.slice), sample.mipLevel },
				.gradients = { gradients[0], gradients[1], gradients[2], gradients[3] },
				.texture = texture.GetBindlessIndex(),
				.textureSampler = sample.textureSampler,
				.useGradients = sample.gradients ? 1u : 0u,
			};
			commandList.SetScissorRect({ pixel, 0, 1, c_height });
			commandList.SetDrawConstants(std::as_bytes(std::span(&constants, 1)));
			commandList.DispatchMesh(1);
		}
		commandList.EndRendering();
		commandList.TextureBarrier(*target.Texture, RHI::TextureState::RenderTarget, RHI::TextureState::Present);
		device.SubmitFrame();

		const std::vector<std::byte> bytes = ReadTexture(native, *target.Resource.Get());
		std::vector<PixelBytes> pixels(width);
		std::memcpy(pixels.data(), bytes.data(), bytes.size());
		return pixels;
	}

	bool Near(const PixelBytes& actual, const std::array<double, c_bytesPerPixel>& expected)
	{
		for (size_t channel = 0; channel < expected.size(); channel++)
		{
			if (std::abs(actual[channel] - expected[channel]) > c_conversionTolerance)
			{
				return false;
			}
		}
		return true;
	}

	void TestTextureArrayArguments(RHI::Device& device)
	{
		constexpr RHI::Format c_rgba = RHI::Format::R8G8B8A8Unorm;
		constexpr RHI::Format c_bc7 = RHI::Format::BC7Srgb;
		const std::vector<std::byte> bytes(size_t{ RHI::c_maxTextureSize + 4 } * 16);
		const std::span<const std::byte> texels(bytes);
		const auto throws = [&](uint32_t width, uint32_t height, uint32_t slices, uint32_t mips, RHI::Format format, size_t size, const char* expectation,
			const std::source_location& location = std::source_location::current())
		{
			CheckThrows<std::invalid_argument>([&] { device.CreateTextureArray(width, height, slices, mips, format, texels.first(size), "Test"); },
				expectation, location);
		};
		throws(0, 1, 1, 1, c_rgba, 0, "a texture array with a width of 0 throws");
		throws(1, 0, 1, 1, c_rgba, 0, "a texture array with a height of 0 throws");
		throws(RHI::c_maxTextureSize + 1, 1, 1, 1, c_rgba, size_t{ RHI::c_maxTextureSize + 1 } * 4, "a texture array with a width above the limit throws");
		throws(1, RHI::c_maxTextureSize + 1, 1, 1, c_rgba, size_t{ RHI::c_maxTextureSize + 1 } * 4, "a texture array with a height above the limit throws");
		throws(1, 1, 0, 1, c_rgba, 0, "a texture array without slices throws");
		throws(1, 1, RHI::c_maxTextureSlices + 1, 1, c_rgba, size_t{ RHI::c_maxTextureSlices + 1 } * 4, "a texture array with slices above the limit throws");
		throws(4, 4, 1, 0, c_rgba, 0, "a texture array without mips throws");
		throws(4, 2, 1, 4, c_rgba, (8 + 2 + 1 + 1) * 4, "a texture array with more mips than the full chain throws");
		throws(4, 2, 2, 3, c_rgba, 2 * (8 + 2 + 1) * 4 - 1, "a texture array with too few texels throws");
		throws(4, 2, 2, 3, c_rgba, 2 * (8 + 2 + 1) * 4 + 4, "a texture array with too many texels throws");
		throws(1, 1, 1, 1, RHI::Format::B8G8R8A8Unorm, 4, "a format that textures do not take throws for a texture array");
		throws(1, 1, 1, 1, RHI::Format::D32Float, 4, "a depth format throws for a texture array");
		throws(6, 4, 1, 1, c_bc7, 2 * 16, "a BC texture with a width that is not a multiple of 4 throws");
		throws(4, 2, 1, 1, c_bc7, 16, "a BC texture with a height that is not a multiple of 4 throws");
		throws(8, 4, 1, 1, c_bc7, 16, "a BC texture with too few blocks throws");
		for (const RHI::Format format : { RHI::Format::BC7Srgb, RHI::Format::BC7Unorm, RHI::Format::BC5Unorm })
		{
			CheckThrows<std::invalid_argument>([&] { device.CreateTexture(5, 4, format, texels.first(2 * 16), "Test"); },
				"a 2D texture of a BC format with a width that is not a multiple of 4 throws");
			CheckThrows<std::invalid_argument>([&] { device.CreateCubeTexture(2, 1, format, texels.first(6 * 16), "Test"); },
				"a cube of a BC format with a size that is not a multiple of 4 throws");
			Check(device.CreateTexture(8, 4, format, texels.first(2 * 16), "Test") != nullptr, "a 2D texture of a BC format works");
			Check(device.CreateCubeTexture(4, 3, format, texels.first(6 * 3 * 16), "Test") != nullptr, "a cube of a BC format with mips works");
		}
		Check(device.CreateTextureArray(1, 1, RHI::c_maxTextureSlices, 1, c_rgba, texels.first(RHI::c_maxTextureSlices * 4), "Test") != nullptr,
			"a texture array of the most slices works");
		Check(device.CreateTextureArray(RHI::c_maxTextureSize, 4, 1, 1, c_bc7, texels.first(RHI::c_maxTextureSize / 4 * 16), "Test") != nullptr,
			"a BC texture of the largest width works");
	}

	// The texels of every mip of every slice are where the shader and the API expect them, also those of mips smaller than a block and
	// of 6 slices, which are not a cube.
	void TestTextureArrayContents(RHI::Device& device)
	{
		RHI::D3D12Device& native = static_cast<RHI::D3D12Device&>(device);
		struct Case
		{
			RHI::Format format;
			DXGI_FORMAT native;
			uint32_t width;
			uint32_t height;
			uint32_t slices;
			uint32_t mips;
		};
		const Case cases[] =
		{
			{ RHI::Format::R8G8B8A8Srgb, DXGI_FORMAT_R8G8B8A8_UNORM_SRGB, 5, 3, 1, 3 },
			{ RHI::Format::R8Unorm, DXGI_FORMAT_R8_UNORM, 7, 2, 2, 2 },
			{ RHI::Format::BC7Srgb, DXGI_FORMAT_BC7_UNORM_SRGB, 12, 20, 2, 5 },
			{ RHI::Format::BC7Unorm, DXGI_FORMAT_BC7_UNORM, 8, 8, 1, 4 },
			{ RHI::Format::BC5Unorm, DXGI_FORMAT_BC5_UNORM, 16, 4, 6, 5 },
		};
		for (const Case& test : cases)
		{
			std::vector<std::byte> texels(static_cast<size_t>(RHI::TextureBytes(test.format, test.width, test.height, test.slices, test.mips)));
			for (size_t i = 0; i < texels.size(); i++)
			{
				texels[i] = static_cast<std::byte>(i * 7 + i / 256);
			}
			const std::unique_ptr<RHI::SampledTexture> texture = device.CreateTextureArray(test.width, test.height, test.slices, test.mips, test.format,
				texels, "Test texture array");
			ID3D12Resource& resource = static_cast<RHI::D3D12SampledTexture&>(*texture).GetResource();
			const D3D12_RESOURCE_DESC desc = resource.GetDesc();
			Check(desc.Dimension == D3D12_RESOURCE_DIMENSION_TEXTURE2D && desc.Format == test.native && desc.Width == test.width &&
				desc.Height == test.height && desc.DepthOrArraySize == test.slices && desc.MipLevels == test.mips,
				"a texture array has the format, the size, the slices and the mips");
			std::vector<std::byte> read;
			for (UINT subresource = 0; subresource < test.slices * test.mips; subresource++)
			{
				const std::vector<std::byte> mip = ReadTexture(native, resource, subresource);
				read.insert(read.end(), mip.begin(), mip.end());
			}
			Check(read == texels, "a texture array holds the texels slice by slice and mip by mip");
		}
	}

	void TestTextureArraySampling(RHI::Device& device)
	{
		// 8 x 8 texels, each mip of each slice in one color.
		constexpr uint32_t c_size = 8;
		constexpr uint32_t c_slices = RHI::c_cubeFaces;
		constexpr uint32_t c_mips = 4;
		const auto color = [](uint32_t slice, uint32_t mip) -> PixelBytes
		{
			return { static_cast<uint8_t>(20 + slice * 40), static_cast<uint8_t>(240 - mip * 60), static_cast<uint8_t>(mip * 10), c_opaque };
		};
		std::vector<PixelBytes> texels;
		for (uint32_t slice = 0; slice < c_slices; slice++)
		{
			for (uint32_t mip = 0; mip < c_mips; mip++)
			{
				texels.insert(texels.end(), size_t{ RHI::MipSize(c_size, mip) } * RHI::MipSize(c_size, mip), color(slice, mip));
			}
		}
		const std::unique_ptr<RHI::SampledTexture> texture = device.CreateTextureArray(c_size, c_size, c_slices, c_mips, RHI::Format::R8G8B8A8Unorm,
			std::as_bytes(std::span(texels)), "Test colored mips");

		std::vector<ArraySample> samples;
		std::vector<std::array<double, c_bytesPerPixel>> expected;
		for (uint32_t slice = 0; slice < c_slices; slice++)
		{
			for (uint32_t mip = 0; mip < c_mips; mip++)
			{
				const PixelBytes exact = color(slice, mip);
				samples.push_back({ 0.3f, 0.7f, slice, static_cast<float>(mip), RHI::c_pointClampSampler, {} });
				expected.push_back({ double(exact[0]), double(exact[1]), double(exact[2]), double(exact[3]) });
				if (mip + 1 < c_mips)
				{
					const PixelBytes next = color(slice, mip + 1);
					samples.push_back({ 0.3f, 0.7f, slice, mip + 0.5f, RHI::c_linearClampSampler, {} });
					expected.push_back({ (exact[0] + next[0]) / 2.0, (exact[1] + next[1]) / 2.0, (exact[2] + next[2]) / 2.0, double(c_opaque) });
				}
			}
		}
		const std::vector<PixelBytes> pixels = SampleArray(device, *texture, samples);
		Check(std::ranges::equal(pixels, expected, [](const PixelBytes& a, const auto& b) { return Near(a, b); }),
			"shaders read each mip of each slice, and the linear sampler blends two mips");

		// Texture coordinates that change by a texel from pixel to pixel read mip 0, and by 4 texels mip 2.
		const float texel = 1.0f / c_size;
		const ArraySample gradients[] =
		{
			{ 0.5f, 0.5f, 1, 0.0f, RHI::c_linearClampSampler, std::array{ texel, 0.0f, 0.0f, texel } },
			{ 0.5f, 0.5f, 1, 0.0f, RHI::c_linearClampSampler, std::array{ 4.0f * texel, 0.0f, 0.0f, 4.0f * texel } },
		};
		const std::vector<PixelBytes> chosen = SampleArray(device, *texture, gradients);
		Check(chosen[0] == color(1, 0) && chosen[1] == color(1, 2), "the gradients pick the mip whose texels are as large as the pixels");
	}

	// What the GPU reads from blocks is what the tests of the encoder decode on the CPU: exactly for BC7, and for BC5 within 0.03 times
	// the distance of the two end values of a block (Direct3D 11.3 functional specification, 19.5.2 "Error Tolerance").
	void TestCompressedTextures(RHI::Device& device)
	{
		constexpr double c_bc5Tolerance = 0.03 * TextureTests::c_maxByte;
		constexpr uint32_t c_width = 16;
		constexpr uint32_t c_height = 12;
		constexpr uint32_t c_seed = 5;
		std::mt19937 random(c_seed);
		// Rows of a gradient and rows of noise, with alpha, for blocks of different modes.
		std::array<Sprites::Image, 2> images;
		for (Sprites::Image& image : images)
		{
			image = { c_width, c_height, {} };
			for (uint32_t i = 0; i < c_width * c_height; i++)
			{
				const uint32_t noise = random();
				const bool smooth = i / c_width < c_height / 2;
				const uint32_t step = i % c_width * 16;
				for (uint32_t channel = 0; channel < c_bytesPerPixel; channel++)
				{
					image.pixels.push_back(static_cast<std::byte>(smooth ? (channel == 3 ? 255 : step / (channel + 1)) : noise >> (channel * 8)));
				}
			}
		}
		for (const Textures::TextureUse use : { Textures::TextureUse::Color, Textures::TextureUse::Data, Textures::TextureUse::Normal })
		{
			const Textures::TextureData data = Textures::BuildTexture(images, use);
			const std::unique_ptr<RHI::SampledTexture> texture = device.CreateTextureArray(data.width, data.height, data.sliceCount, data.mipCount,
				data.format, data.texels, "Test compressed texture");
			std::vector<ArraySample> samples;
			std::vector<std::array<double, c_bytesPerPixel>> expected;
			for (uint32_t slice = 0; slice < data.sliceCount; slice++)
			{
				for (uint32_t mip = 0; mip < data.mipCount; mip++)
				{
					const uint32_t width = RHI::MipSize(data.width, mip);
					const uint32_t height = RHI::MipSize(data.height, mip);
					const std::vector<TextureTests::Texel> texels = TextureTests::DecodeMip(data, slice, mip);
					for (uint32_t i = 0; i < texels.size(); i++)
					{
						samples.push_back({ (i % width + 0.5f) / width, (i / width + 0.5f) / height, slice, static_cast<float>(mip),
							RHI::c_pointClampSampler, {} });
						TextureTests::Texel texel = texels[i];
						for (size_t channel = 0; channel < texel.size(); channel++)
						{
							const bool decode = use == Textures::TextureUse::Color && channel < 3;
							texel[channel] = (decode ? Sprites::DecodeSrgb(texel[channel]) : texel[channel]) * TextureTests::c_maxByte;
						}
						expected.push_back(texel);
					}
				}
			}
			const std::vector<PixelBytes> pixels = SampleArray(device, *texture, samples);
			const bool bc5 = use == Textures::TextureUse::Normal;
			const size_t channels = bc5 ? 2 : c_bytesPerPixel;
			double greatest = 0.0;
			for (size_t i = 0; i < pixels.size() * channels; i++)
			{
				const size_t pixel = i / channels;
				greatest = std::max(greatest, std::abs(pixels[pixel][i % channels] - expected[pixel][i % channels]));
			}
			Check(greatest <= c_conversionTolerance + (bc5 ? c_bc5Tolerance : 0.0), std::format("the GPU decodes the blocks of use {} as the CPU does (greatest difference {:.2f})",
				static_cast<int>(use), greatest).c_str());
		}
	}

	void TestWrapSamplers(RHI::Device& device)
	{
		// 4 x 4 texels with the column in red and the row in green.
		constexpr uint32_t c_size = 4;
		constexpr uint32_t c_step = 60;
		std::vector<PixelBytes> texels;
		for (uint32_t i = 0; i < c_size * c_size; i++)
		{
			texels.push_back({ static_cast<uint8_t>(i % c_size * c_step), static_cast<uint8_t>(i / c_size * c_step), 0, c_opaque });
		}
		const std::unique_ptr<RHI::SampledTexture> texture = device.CreateTextureArray(c_size, c_size, 1, 1, RHI::Format::R8G8B8A8Unorm,
			std::as_bytes(std::span(texels)), "Test wraps");

		// The centers of texels left of the image, right of it and one copy further, and the column that each wrap reads there. The
		// same holds for the rows.
		struct Case
		{
			float coordinate;
			std::array<uint32_t, RHI::c_textureWrapCount> texels;	// In the order of TextureWrap: repeat, clamp, mirror.
		};
		constexpr Case c_cases[] =
		{
			{ -0.375f, { 2, 0, 1 } },
			{ 1.125f, { 0, 3, 3 } },
			{ 2.375f, { 1, 3, 1 } },
			{ 0.625f, { 2, 2, 2 } },
		};
		std::vector<ArraySample> samples;
		std::vector<std::array<double, c_bytesPerPixel>> expected;
		std::set<uint32_t> indices = { RHI::c_pointClampSampler, RHI::c_linearClampSampler, RHI::c_depthCompareSampler };
		for (uint32_t wrapU = 0; wrapU < RHI::c_textureWrapCount; wrapU++)
		{
			for (uint32_t wrapV = 0; wrapV < RHI::c_textureWrapCount; wrapV++)
			{
				const uint32_t sampler = RHI::AnisotropicSampler(RHI::TextureWrap{ wrapU }, RHI::TextureWrap{ wrapV });
				indices.insert(sampler);
				for (const Case& u : c_cases)
				{
					for (const Case& v : c_cases)
					{
						samples.push_back({ u.coordinate, v.coordinate, 0, 0.0f, sampler, {} });
						expected.push_back({ double(u.texels[wrapU] * c_step), double(v.texels[wrapV] * c_step), 0.0, double(c_opaque) });
					}
				}
			}
		}
		const std::vector<PixelBytes> pixels = SampleArray(device, *texture, samples);
		Check(std::ranges::equal(pixels, expected, [](const PixelBytes& a, const auto& b) { return Near(a, b); }),
			"each anisotropic sampler wraps along u and v in its own way");
		constexpr size_t c_samplers = 12;
		Check(indices.size() == c_samplers && *indices.rbegin() == c_samplers - 1, "every sampler has its own index, without gaps");
	}

	// Stripes of 4 rows, seen stretched: from one pixel to the next the texture coordinates change by 16 texels along the stripes and
	// by one across them. The linear sampler reads the mip of the larger change, where the stripes are gone, and the anisotropic one
	// the mip of the smaller.
	void TestAnisotropy(RHI::Device& device)
	{
		constexpr uint32_t c_size = 64;
		constexpr uint32_t c_stripe = 4;
		for (const bool columns : { false, true })
		{
			Sprites::Image image = { c_size, c_size, {} };
			for (uint32_t i = 0; i < c_size * c_size; i++)
			{
				const bool white = (columns ? i % c_size : i / c_size) / c_stripe % 2 != 0;
				image.pixels.insert(image.pixels.end(), 3, static_cast<std::byte>(white ? c_opaque : 0));
				image.pixels.push_back(static_cast<std::byte>(c_opaque));
			}
			const Textures::TextureData data = Textures::BuildTexture(std::span(&image, 1), Textures::TextureUse::Data);
			const std::unique_ptr<RHI::SampledTexture> texture = device.CreateTextureArray(data.width, data.height, 1, data.mipCount, data.format,
				data.texels, "Test stripes");

			constexpr float c_along = 16.0f / c_size;
			constexpr float c_across = 1.0f / c_size;
			const std::array<float, 4> gradients = columns ? std::array{ c_across, 0.0f, 0.0f, c_along } : std::array{ c_along, 0.0f, 0.0f, c_across };
			constexpr uint32_t c_anisotropic = RHI::AnisotropicSampler(RHI::TextureWrap::Repeat, RHI::TextureWrap::Repeat);
			std::vector<ArraySample> samples;
			for (const uint32_t sampler : { RHI::c_linearClampSampler, c_anisotropic })
			{
				for (const float stripe : { 8.0f, 9.0f })	// A black and a white one.
				{
					const float center = (stripe + 0.5f) * c_stripe / c_size;
					samples.push_back({ columns ? center : 0.5f, columns ? 0.5f : center, 0, 0.0f, sampler, gradients });
				}
			}
			const std::vector<PixelBytes> pixels = SampleArray(device, *texture, samples);
			std::printf("Stripes of 0 and 255: %d and %d with the linear sampler, %d and %d with the anisotropic one\n", pixels[0][0], pixels[1][0],
				pixels[2][0], pixels[3][0]);
			constexpr int c_gone = 10;
			constexpr int c_kept = 200;
			Check(std::abs(pixels[1][0] - pixels[0][0]) <= c_gone, "the linear sampler blurs stripes that are stretched along their length");
			Check(pixels[3][0] - pixels[2][0] >= c_kept, "the anisotropic sampler keeps them");
		}
	}

	// Copies a buffer back to the CPU, outside of the RHI, in an ExecuteCommandLists call after the frames that wrote it.
	std::vector<uint32_t> ReadBuffer(RHI::D3D12Device& device, ID3D12Resource& resource)
	{
		const uint64_t size = resource.GetDesc().Width;
		const RHI::ComPtr<ID3D12Resource> readback = device.CreateBufferResource(D3D12_HEAP_TYPE_READBACK, size, D3D12_RESOURCE_FLAG_NONE,
			"Test readback buffer");
		RHI::ComPtr<ID3D12CommandAllocator> allocator;
		RHI::ThrowIfFailed(device.GetNative().CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&allocator)));
		RHI::ComPtr<ID3D12GraphicsCommandList> list;
		RHI::ThrowIfFailed(device.GetNative().CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, allocator.Get(), nullptr, IID_PPV_ARGS(&list)));
		list->CopyBufferRegion(readback.Get(), 0, &resource, 0, size);
		RHI::ThrowIfFailed(list->Close());
		ID3D12CommandList* const lists[] = { list.Get() };
		device.GetQueue().ExecuteCommandLists(1, lists);
		device.WaitForGpu();

		void* mapped = nullptr;
		const D3D12_RANGE readRange = { 0, static_cast<SIZE_T>(size) };
		RHI::ThrowIfFailed(readback->Map(0, &readRange, &mapped));
		std::vector<uint32_t> elements(static_cast<size_t>(size / sizeof(uint32_t)));
		std::memcpy(elements.data(), mapped, elements.size() * sizeof(uint32_t));
		const D3D12_RANGE noWrite = {};
		readback->Unmap(0, &noWrite);
		return elements;
	}

	ID3D12Resource& NativeResource(RHI::WritableBuffer& buffer)
	{
		return static_cast<RHI::D3D12WritableBuffer&>(buffer).GetResource();
	}

	// Matches ReverseAddConstants and c_groupSize in ReverseAddComputeShader.hlsl.
	struct ReverseAddConstants
	{
		uint32_t source;
		uint32_t sourceWritable;
		uint32_t destination;
		uint32_t count;
		uint32_t add;
	};
	constexpr uint32_t c_reverseAddGroupSize = 64;

	std::unique_ptr<RHI::ComputePipeline> CreateReverseAddPipeline(RHI::Device& device)
	{
		return device.CreateComputePipeline(std::as_bytes(std::span(g_ReverseAddComputeShader)), "Test reverse add pipeline");
	}

	// Element i of the first `count` elements of the destination becomes element count - 1 - i of the source plus `add`.
	void ReverseAdd(RHI::CommandList& commandList, uint32_t source, bool sourceWritable, uint32_t destination, uint32_t count, uint32_t add)
	{
		const ReverseAddConstants constants = { source, sourceWritable ? 1u : 0u, destination, count, add };
		commandList.SetComputeConstants(std::as_bytes(std::span(&constants, 1)));
		commandList.Dispatch((count + c_reverseAddGroupSize - 1) / c_reverseAddGroupSize, 1, 1);
	}

	// Fails a check for each message of the validation layer. For the tests with a device of their own.
	void CheckNoValidationMessages([[maybe_unused]] RHI::Device& device)
	{
#if defined(_DEBUG)
		device.WaitForGpu();
		for (const std::string& message : device.GetValidationMessages())
		{
			Check(false, message.c_str());
		}
#endif
	}

	// A device of its own, as the time is 0 only until its first frame is finished, and as it loses the device at the end.
	void TestGpuFrameTime()
	{
		constexpr uint32_t c_count = 1u << 20;
		const std::unique_ptr<RHI::Device> device = RHI::CreateD3D12Device(nullptr);
		const std::unique_ptr<RHI::WritableBuffer> source = device->CreateWritableBuffer(sizeof(uint32_t), c_count, {}, "Test source buffer");
		const std::unique_ptr<RHI::WritableBuffer> destination = device->CreateWritableBuffer(sizeof(uint32_t), c_count, {}, "Test destination buffer");
		const std::unique_ptr<RHI::ComputePipeline> pipeline = CreateReverseAddPipeline(*device);

		bool zero = device->GetGpuFrameSeconds() == 0.0f;
		for (uint32_t frame = 0; frame < RHI::c_frameCount; frame++)
		{
			RHI::CommandList& commandList = device->BeginFrame();
			zero = zero && device->GetGpuFrameSeconds() == 0.0f;
			commandList.SetPipeline(*pipeline);
			ReverseAdd(commandList, source->GetBindlessIndex(), false, destination->GetWritableIndex(), c_count, 1);
			device->SubmitFrame();
		}
		Check(zero, "the GPU time is 0 until BeginFrame finds a finished frame");

		bool positive = true;
		for (uint32_t frame = 0; frame < RHI::c_frameCount; frame++)
		{
			device->BeginFrame();
			const float seconds = device->GetGpuFrameSeconds();
			positive = positive && seconds > 0.0f && std::isfinite(seconds);
			device->SubmitFrame();
		}
		Check(positive, "a finished frame that dispatched has a GPU time");

		bool valid = true;
		for (uint32_t frame = 0; frame < RHI::c_frameCount; frame++)
		{
			device->BeginFrame();
			const float seconds = device->GetGpuFrameSeconds();
			valid = valid && seconds >= 0.0f && std::isfinite(seconds);
			device->SubmitFrame();
		}
		Check(valid, "an empty frame has a GPU time that is not negative");
		CheckNoValidationMessages(*device);

		const float last = device->GetGpuFrameSeconds();
		static_cast<RHI::D3D12Device&>(*device).GetNative().RemoveDevice();
		for (uint32_t frame = 0; frame <= RHI::c_frameCount; frame++)
		{
			device->BeginFrame();
			device->SubmitFrame();
		}
		Check(device->GetGpuFrameSeconds() == last, "the frames of a lost device leave the GPU time as it was");
	}

	// Frames with and without vsync, in turn and across a Resize, in a window that is never shown.
	void TestPresent()
	{
		constexpr uint32_t c_size = 64;
		struct WindowDeleter
		{
			void operator()(HWND window) const noexcept { DestroyWindow(window); }
		};
		const std::unique_ptr<std::remove_pointer_t<HWND>, WindowDeleter> window(CreateWindowExW(0, L"STATIC", L"Test window", WS_OVERLAPPEDWINDOW,
			0, 0, c_size, c_size, nullptr, nullptr, nullptr, nullptr));
		if (!window)
		{
			throw std::runtime_error("The test window cannot be created.");
		}
		const std::unique_ptr<RHI::Device> device = RHI::CreateD3D12Device(nullptr);
		const std::unique_ptr<RHI::SwapChain> swapChain = device->CreateSwapChain(window.get(), c_size, c_size, RHI::Format::B8G8R8A8Srgb);
		const auto present = [&](bool vsync)
		{
			RHI::Texture* const image = swapChain->AcquireNextImage();
			if (image == nullptr)
			{
				return false;
			}
			RHI::CommandList& commandList = device->BeginFrame();
			commandList.TextureBarrier(*image, RHI::TextureState::Undefined, RHI::TextureState::RenderTarget);
			commandList.BeginRendering(*image);
			commandList.EndRendering();
			commandList.TextureBarrier(*image, RHI::TextureState::RenderTarget, RHI::TextureState::Present);
			device->SubmitFrame();
			swapChain->Present(vsync);
			return true;
		};

		bool presented = true;
		for (uint32_t size = c_size; size <= 3 * c_size; size += c_size)
		{
			swapChain->Resize(size, size);
			for (const bool vsync : { false, true, false, false, true, true, false })
			{
				presented = present(vsync) && presented;
			}
		}
		Check(presented && !device->IsLost(), "frames present with and without vsync, also after a Resize");
		CheckNoValidationMessages(*device);
	}

	void TestComputeArguments(RHI::Device& device)
	{
		constexpr uint32_t c_stride = sizeof(uint32_t);
		const std::array<std::byte, 64> data = {};
		const std::span<const std::byte> bytes(data);
		CheckThrows<std::invalid_argument>([&] { device.CreateWritableBuffer(0, 1, {}, "Test"); }, "a writable buffer with a stride of 0 throws");
		CheckThrows<std::invalid_argument>([&] { device.CreateWritableBuffer(6, 1, {}, "Test"); },
			"a writable buffer with a stride that is no multiple of 4 throws");
		CheckThrows<std::invalid_argument>([&] { device.CreateWritableBuffer(RHI::c_maxBufferStride + 4, 1, {}, "Test"); },
			"a writable buffer with a stride above the limit throws");
		CheckThrows<std::invalid_argument>([&] { device.CreateWritableBuffer(c_stride, 0, {}, "Test"); }, "a writable buffer without elements throws");
		constexpr uint32_t c_largestCount = RHI::c_maxWritableBufferSize / RHI::c_maxBufferStride;
		CheckThrows<std::invalid_argument>([&] { device.CreateWritableBuffer(RHI::c_maxBufferStride, c_largestCount + 1, {}, "Test"); },
			"a writable buffer above the size limit throws");
		CheckThrows<std::invalid_argument>([&] { device.CreateWritableBuffer(c_stride, UINT32_MAX, {}, "Test"); },
			"a writable buffer of a size beyond 32 bits throws");
		CheckThrows<std::invalid_argument>([&] { device.CreateWritableBuffer(c_stride, 4, bytes.first(12), "Test"); },
			"a writable buffer with too little data throws");
		CheckThrows<std::invalid_argument>([&] { device.CreateWritableBuffer(c_stride, 4, bytes.first(20), "Test"); },
			"a writable buffer with too much data throws");
		Check(device.CreateWritableBuffer(RHI::c_maxBufferStride, c_largestCount, {}, "Test") != nullptr, "the largest writable buffer works");
		CheckThrows<std::invalid_argument>([&] { device.CreateComputePipeline({}, "Test"); }, "a compute pipeline without a shader throws");
		CheckThrows<std::invalid_argument>([&] { device.CreateDepthBuffer(1, 1, RHI::Format::R8G8B8A8Unorm, 1, "Test"); },
			"a depth buffer of a color format throws");

		const std::unique_ptr<RHI::WritableBuffer> buffer = device.CreateWritableBuffer(c_stride, 1, {}, "Test writable buffer");
		Check(buffer->GetWritableIndex() != buffer->GetBindlessIndex(), "the writable index and the bindless index of a buffer differ");
		const std::unique_ptr<RHI::ComputePipeline> pipeline = CreateReverseAddPipeline(device);
		RHI::CommandList& commandList = device.BeginFrame();
		CheckThrows<std::invalid_argument>([&] { commandList.SetComputeConstants(bytes.first(6)); }, "compute constants that are no multiple of 4 throw");
		CheckThrows<std::invalid_argument>([&] { std::array<std::byte, RHI::c_maxDrawConstantsSize + 4> tooMany = {};
			commandList.SetComputeConstants(tooMany); }, "compute constants above the limit throw");
		constexpr uint32_t c_tooMany = RHI::c_maxComputeGroupCount + 1;
		CheckThrows<std::invalid_argument>([&] { commandList.Dispatch(c_tooMany, 1, 1); }, "a dispatch of too many groups in x throws");
		CheckThrows<std::invalid_argument>([&] { commandList.Dispatch(1, c_tooMany, 1); }, "a dispatch of too many groups in y throws");
		CheckThrows<std::invalid_argument>([&] { commandList.Dispatch(1, 1, c_tooMany); }, "a dispatch of too many groups in z throws");
		constexpr int c_unknown = 7;
		CheckThrows<std::invalid_argument>([&] { commandList.BufferBarrier(*buffer, static_cast<RHI::BufferState>(c_unknown), RHI::BufferState::ShaderRead); },
			"an unknown buffer state throws");
		commandList.SetPipeline(*pipeline);
		ReverseAdd(commandList, buffer->GetWritableIndex(), true, buffer->GetWritableIndex(), 1, 1);
		device.SubmitFrame();
	}

	// A compute shader reads one buffer through its bindless index and writes another through its writable index, both used for the
	// first time in the frame, without barriers.
	void TestComputeWrite(RHI::Device& device)
	{
		constexpr uint32_t c_count = 1000;	// Not a multiple of the group size, so the last group has threads past the end.
		constexpr uint32_t c_written = c_count / 2;
		constexpr uint32_t c_add = 7;
		std::vector<uint32_t> source(c_count);
		for (uint32_t i = 0; i < c_count; i++)
		{
			source[i] = i * 3 + 1;
		}
		const std::unique_ptr<RHI::WritableBuffer> sourceBuffer = device.CreateWritableBuffer(sizeof(uint32_t), c_count,
			std::as_bytes(std::span(source)), "Test source buffer");
		const std::unique_ptr<RHI::WritableBuffer> destination = device.CreateWritableBuffer(sizeof(uint32_t), c_count, {}, "Test destination buffer");
		const std::unique_ptr<RHI::ComputePipeline> pipeline = CreateReverseAddPipeline(device);

		RHI::CommandList& commandList = device.BeginFrame();
		commandList.SetPipeline(*pipeline);
		ReverseAdd(commandList, sourceBuffer->GetBindlessIndex(), false, destination->GetWritableIndex(), c_written, c_add);
		device.SubmitFrame();

		RHI::D3D12Device& native = static_cast<RHI::D3D12Device&>(device);
		Check(ReadBuffer(native, NativeResource(*sourceBuffer)) == source, "a writable buffer starts as its data");
		std::vector<uint32_t> expected(c_count);
		for (uint32_t i = 0; i < c_written; i++)
		{
			expected[i] = source[c_written - 1 - i] + c_add;
		}
		Check(ReadBuffer(native, NativeResource(*destination)) == expected,
			"a compute shader writes what it read through the bindless index, and the rest of a buffer without data stays zero");
	}

	// Dispatches that each read what the one before wrote in other groups, through writable indices, with barriers between them. Then
	// dispatches of one thread that each add to the same element, which lose additions if they overlap.
	void TestDispatchBarriers(RHI::Device& device)
	{
		constexpr uint32_t c_count = 1u << 20;
		constexpr uint32_t c_steps = 8;	// Even, so the last step writes the first buffer.
		constexpr uint32_t c_additions = 64;
		std::vector<uint32_t> initial(c_count);
		for (uint32_t i = 0; i < c_count; i++)
		{
			initial[i] = i;
		}
		const std::unique_ptr<RHI::WritableBuffer> first = device.CreateWritableBuffer(sizeof(uint32_t), c_count,
			std::as_bytes(std::span(initial)), "Test first buffer");
		const std::unique_ptr<RHI::WritableBuffer> second = device.CreateWritableBuffer(sizeof(uint32_t), c_count, {}, "Test second buffer");
		const std::unique_ptr<RHI::WritableBuffer> counter = device.CreateWritableBuffer(sizeof(uint32_t), 1, {}, "Test counter");
		const std::unique_ptr<RHI::ComputePipeline> pipeline = CreateReverseAddPipeline(device);

		RHI::CommandList& commandList = device.BeginFrame();
		commandList.SetPipeline(*pipeline);
		for (uint32_t step = 0; step < c_steps; step++)
		{
			if (step > 0)
			{
				commandList.BufferBarrier(*first, RHI::BufferState::ComputeReadWrite, RHI::BufferState::ComputeReadWrite);
				commandList.BufferBarrier(*second, RHI::BufferState::ComputeReadWrite, RHI::BufferState::ComputeReadWrite);
			}
			const RHI::WritableBuffer& source = step % 2 == 0 ? *first : *second;
			const RHI::WritableBuffer& destination = step % 2 == 0 ? *second : *first;
			ReverseAdd(commandList, source.GetWritableIndex(), true, destination.GetWritableIndex(), c_count, 1);
		}
		for (uint32_t addition = 0; addition < c_additions; addition++)
		{
			if (addition > 0)
			{
				commandList.BufferBarrier(*counter, RHI::BufferState::ComputeReadWrite, RHI::BufferState::ComputeReadWrite);
			}
			ReverseAdd(commandList, counter->GetWritableIndex(), true, counter->GetWritableIndex(), 1, 1);
		}
		device.SubmitFrame();

		RHI::D3D12Device& native = static_cast<RHI::D3D12Device&>(device);
		const std::vector<uint32_t> result = ReadBuffer(native, NativeResource(*first));
		bool same = true;
		for (uint32_t i = 0; i < c_count; i++)
		{
			same = same && result[i] == initial[i] + c_steps;
		}
		Check(same, "a barrier from compute read and write to itself makes the writes of a dispatch visible to the next");
		Check(ReadBuffer(native, NativeResource(*counter))[0] == c_additions, "a barrier from compute read and write to itself orders dispatches");
	}

	// Matches BufferQuadConstants in BufferQuadMeshShader.hlsl.
	struct BufferQuadConstants
	{
		uint32_t colors;
		uint32_t columns;
	};

	// The bytes of an RGBA8 color with red in the lowest byte, as BufferQuadMeshShader reads it.
	std::array<uint8_t, c_bytesPerPixel> ColorBytes(uint32_t color)
	{
		return { static_cast<uint8_t>(color), static_cast<uint8_t>(color >> 8), static_cast<uint8_t>(color >> 16), static_cast<uint8_t>(color >> 24) };
	}

	// A compute shader writes colors that a mesh shader reads to draw the first row, then writes them again for the second row,
	// which a second rendering draws over the first while the depth buffer is read only.
	void TestComputeToMesh(RHI::Device& device)
	{
		constexpr uint32_t c_columns = 4;
		constexpr uint32_t c_rows = 2;
		constexpr std::array<uint32_t, c_columns> c_source = { 0xFF102030, 0xFF405060, 0xFF708090, 0xFFA0B0C0 };
		constexpr uint32_t c_secondAdd = 0x00040404;	// Adds 4 to red, green and blue, without a carry.
		const std::unique_ptr<RHI::WritableBuffer> source = device.CreateWritableBuffer(sizeof(uint32_t), c_columns,
			std::as_bytes(std::span(c_source)), "Test source colors");
		const std::unique_ptr<RHI::WritableBuffer> colors = device.CreateWritableBuffer(sizeof(uint32_t), c_columns, {}, "Test colors");
		const std::unique_ptr<RHI::ComputePipeline> computePipeline = CreateReverseAddPipeline(device);
		const std::unique_ptr<RHI::GraphicsPipeline> drawPipeline = device.CreateGraphicsPipeline({ {}, std::as_bytes(std::span(g_BufferQuadMeshShader)),
			std::as_bytes(std::span(g_VertexColorPixelShader)), c_testTargetFormat, RHI::Format::D32Float, RHI::BlendMode::None, RHI::DepthMode::Off,
			RHI::CullMode::None }, "Test buffer quad pipeline");

		RHI::D3D12Device& native = static_cast<RHI::D3D12Device&>(device);
		const RHI::Color clearColor = { 0.0f, 0.0f, 0.0f, 0.0f };
		const TestRenderTarget target = CreateRenderTarget(native, c_columns, c_rows, clearColor);
		const std::unique_ptr<RHI::DepthBuffer> depthBuffer = device.CreateDepthBuffer(c_columns, c_rows, RHI::Format::D32Float, 1, "Test depth buffer");
		const BufferQuadConstants drawConstants = { colors->GetBindlessIndex(), c_columns };

		RHI::CommandList& commandList = device.BeginFrame();
		commandList.TextureBarrier(*target.Texture, RHI::TextureState::Undefined, RHI::TextureState::RenderTarget);
		commandList.TextureBarrier(*depthBuffer, RHI::TextureState::Undefined, RHI::TextureState::DepthWrite);
		for (uint32_t row = 0; row < c_rows; row++)
		{
			if (row > 0)
			{
				commandList.BufferBarrier(*colors, RHI::BufferState::ShaderRead, RHI::BufferState::ComputeReadWrite);
			}
			commandList.SetPipeline(*computePipeline);
			ReverseAdd(commandList, source->GetBindlessIndex(), false, colors->GetWritableIndex(), c_columns, row == 0 ? 0 : c_secondAdd);
			commandList.BufferBarrier(*colors, RHI::BufferState::ComputeReadWrite, RHI::BufferState::ShaderRead);
			if (row == 0)
			{
				commandList.BeginRendering(*target.Texture, clearColor, *depthBuffer);
			}
			else
			{
				commandList.TextureBarrier(*depthBuffer, RHI::TextureState::DepthWrite, RHI::TextureState::DepthRead);
				commandList.BeginRendering(*target.Texture, *depthBuffer);
			}
			commandList.SetViewport({ 0.0f, static_cast<float>(row), static_cast<float>(c_columns), 1.0f });
			commandList.SetScissorRect({ 0, 0, c_columns, c_rows });
			commandList.SetPipeline(*drawPipeline);
			commandList.SetDrawConstants(std::as_bytes(std::span(&drawConstants, 1)));
			commandList.DispatchMesh(c_columns);
			commandList.EndRendering();
		}
		// The layout PRESENT is COMMON, which a later ExecuteCommandLists call can copy from without a barrier.
		commandList.TextureBarrier(*target.Texture, RHI::TextureState::RenderTarget, RHI::TextureState::Present);
		device.SubmitFrame();

		std::vector<uint8_t> expected;
		for (uint32_t row = 0; row < c_rows; row++)
		{
			for (uint32_t column = 0; column < c_columns; column++)
			{
				const std::array<uint8_t, c_bytesPerPixel> color = ColorBytes(c_source[c_columns - 1 - column] + (row == 0 ? 0 : c_secondAdd));
				expected.insert(expected.end(), color.begin(), color.end());
			}
		}
		Check(PixelsAre(ReadTexture(native, *target.Resource.Get()), expected),
			"a mesh shader reads what a compute shader wrote, and the next write waits for the reads");
	}

	// Matches GroupGridConstants in GroupGridMeshShader.hlsl.
	struct GroupGridConstants
	{
		uint32_t columns;
		uint32_t rows;
		uint32_t rowsPerLayer;
	};

	// Matches WriteArgumentsConstants in WriteArgumentsComputeShader.hlsl.
	struct WriteArgumentsConstants
	{
		uint32_t source;
		uint32_t destination;
		uint32_t count;
		uint32_t reversed;
	};

	// Draws whose group counts a compute shader writes, each into a square of its own, then once more with the group counts that it
	// writes over them: every group draws once, in the cell of its place along the three dimensions, and a count of 0 draws nothing.
	void TestDispatchMeshIndirect(RHI::Device& device)
	{
		constexpr uint32_t c_cells = 4;			// Along each side of a square.
		constexpr uint32_t c_rowsPerLayer = 2;
		constexpr uint32_t c_colorStep = 50;	// Matches c_colorStep in GroupGridMeshShader.hlsl.
		constexpr std::array<RHI::DispatchMeshArguments, 7> c_draws = { { { 3, 2, 2 }, { 0, 3, 1 }, { 4, 1, 1 }, { 2, 0, 1 }, { 1, 4, 1 }, { 2, 2, 0 },
			{ 4, 3, 1 } } };
		constexpr uint32_t c_count = static_cast<uint32_t>(c_draws.size());
		constexpr uint32_t c_passes = 2;
		constexpr uint32_t c_width = c_count * c_cells;
		constexpr uint32_t c_height = c_passes * c_cells;
		const std::unique_ptr<RHI::WritableBuffer> source = device.CreateWritableBuffer(sizeof(RHI::DispatchMeshArguments), c_count,
			std::as_bytes(std::span(c_draws)), "Test source arguments");
		const std::unique_ptr<RHI::WritableBuffer> arguments = device.CreateWritableBuffer(sizeof(RHI::DispatchMeshArguments), c_count, {},
			"Test arguments");
		const std::unique_ptr<RHI::WritableBuffer> otherStride = device.CreateWritableBuffer(sizeof(uint32_t), c_count, {}, "Test writable buffer");
		const std::unique_ptr<RHI::ComputePipeline> computePipeline = device.CreateComputePipeline(
			std::as_bytes(std::span(g_WriteArgumentsComputeShader)), "Test write arguments pipeline");
		const std::unique_ptr<RHI::GraphicsPipeline> drawPipeline = device.CreateGraphicsPipeline({
			.MeshShader = std::as_bytes(std::span(g_GroupGridMeshShader)),
			.PixelShader = std::as_bytes(std::span(g_VertexColorPixelShader)),
			.RenderTargetFormat = c_testTargetFormat,
			.DepthFormat = RHI::Format::D32Float,
			.Blend = RHI::BlendMode::None,
			.Depth = RHI::DepthMode::Off,
			.Cull = RHI::CullMode::None }, "Test group grid pipeline");

		RHI::D3D12Device& native = static_cast<RHI::D3D12Device&>(device);
		const RHI::Color clearColor = { 0.0f, 0.0f, 0.0f, 0.0f };
		const TestRenderTarget target = CreateRenderTarget(native, c_width, c_height, clearColor);
		const std::unique_ptr<RHI::DepthBuffer> depthBuffer = device.CreateDepthBuffer(c_width, c_height, RHI::Format::D32Float, 1, "Test depth buffer");

		RHI::CommandList& commandList = device.BeginFrame();
		CheckThrows<std::invalid_argument>([&] { commandList.DispatchMeshIndirect(*otherStride, 0); },
			"an indirect draw from a buffer of other elements throws");
		CheckThrows<std::invalid_argument>([&] { commandList.DispatchMeshIndirect(*arguments, c_count); },
			"an indirect draw from an element past the end throws");
		commandList.TextureBarrier(*target.Texture, RHI::TextureState::Undefined, RHI::TextureState::RenderTarget);
		commandList.TextureBarrier(*depthBuffer, RHI::TextureState::Undefined, RHI::TextureState::DepthWrite);
		std::vector<uint8_t> expected(size_t{ c_width } * c_height * c_bytesPerPixel);
		for (uint32_t pass = 0; pass < c_passes; pass++)
		{
			const bool reversed = pass == 0;
			if (pass > 0)
			{
				commandList.BufferBarrier(*arguments, RHI::BufferState::IndirectArgument, RHI::BufferState::ComputeReadWrite);
				commandList.TextureBarrier(*depthBuffer, RHI::TextureState::DepthWrite, RHI::TextureState::DepthRead);
			}
			const WriteArgumentsConstants writeConstants = { source->GetBindlessIndex(), arguments->GetWritableIndex(), c_count, reversed ? 1u : 0u };
			commandList.SetPipeline(*computePipeline);
			commandList.SetComputeConstants(std::as_bytes(std::span(&writeConstants, 1)));
			commandList.Dispatch(c_count, 1, 1);
			commandList.BufferBarrier(*arguments, RHI::BufferState::ComputeReadWrite, RHI::BufferState::IndirectArgument);
			if (pass == 0)
			{
				commandList.BeginRendering(*target.Texture, clearColor, *depthBuffer);
			}
			else
			{
				commandList.BeginRendering(*target.Texture, *depthBuffer);
			}
			commandList.SetScissorRect({ 0, 0, c_width, c_height });
			commandList.SetPipeline(*drawPipeline);
			const GroupGridConstants drawConstants = { c_cells, c_cells, c_rowsPerLayer };
			commandList.SetDrawConstants(std::as_bytes(std::span(&drawConstants, 1)));
			for (uint32_t index = 0; index < c_count; index++)
			{
				commandList.SetViewport({ static_cast<float>(index * c_cells), static_cast<float>(pass * c_cells), c_cells, c_cells });
				commandList.DispatchMeshIndirect(*arguments, index);

				const RHI::DispatchMeshArguments& draw = c_draws[reversed ? c_count - 1 - index : index];
				for (uint32_t z = 0; z < draw.GroupCountZ; z++)
				{
					for (uint32_t y = 0; y < draw.GroupCountY; y++)
					{
						for (uint32_t x = 0; x < draw.GroupCountX; x++)
						{
							const size_t row = size_t{ pass } * c_cells + y + size_t{ z } * c_rowsPerLayer;
							const size_t pixel = row * c_width + size_t{ index } * c_cells + x;
							const std::array<uint8_t, c_bytesPerPixel> color = { static_cast<uint8_t>((x + 1) * c_colorStep),
								static_cast<uint8_t>((y + 1) * c_colorStep), static_cast<uint8_t>((z + 1) * c_colorStep), 255 };
							std::ranges::copy(color, expected.begin() + pixel * c_bytesPerPixel);
						}
					}
				}
			}
			commandList.EndRendering();
		}
		commandList.TextureBarrier(*target.Texture, RHI::TextureState::RenderTarget, RHI::TextureState::Present);
		device.SubmitFrame();
		Check(PixelsAre(ReadTexture(native, *target.Resource.Get()), expected),
			"each indirect draw launches the groups that the compute shader wrote for it, also after it writes them again");
	}

	// Matches KeptCellsConstants in KeptCells.hlsli.
	struct KeptCellsConstants
	{
		std::array<uint32_t, 4> keep;
		uint32_t rows;
		uint32_t counter;
	};

	constexpr uint32_t c_cellsPerRow = 32;	// Matches KeptCells.hlsli.

	// The bytes of the readback buffer as one value, if it has a copy.
	std::optional<uint32_t> ReadValue(const RHI::ReadbackBuffer& readback)
	{
		const std::optional<std::vector<std::byte>> bytes = readback.Read();
		if (!bytes.has_value())
		{
			return std::nullopt;
		}
		uint32_t value = 0;
		Check(bytes->size() == sizeof(value), "Read returns as many bytes as the readback buffer has");
		std::memcpy(&value, bytes->data(), std::min(bytes->size(), sizeof(value)));
		return value;
	}

	// Task shader groups that launch mesh shader groups for the cells that their payload lists, none for a row without cells, and
	// count them in a buffer that two renderings add to, which a copy then reads back.
	void TestTaskShader(RHI::Device& device)
	{
		constexpr uint32_t c_rows = 4;
		constexpr std::array<uint32_t, c_rows> c_keep = { 0b1011, 0, 0xFFFFFFFF, 0x80000001 };
		constexpr uint32_t c_colorStep = 4;	// Matches c_colorStep in KeptCellsMeshShader.hlsl.
		constexpr uint32_t c_passes = 2;
		const std::unique_ptr<RHI::WritableBuffer> counter = device.CreateWritableBuffer(sizeof(uint32_t), 1, {}, "Test cell counter");
		const std::unique_ptr<RHI::ReadbackBuffer> readback = device.CreateReadbackBuffer(sizeof(uint32_t), "Test cell count");
		const std::unique_ptr<RHI::GraphicsPipeline> pipeline = device.CreateGraphicsPipeline({
			.TaskShader = std::as_bytes(std::span(g_KeptCellsTaskShader)),
			.MeshShader = std::as_bytes(std::span(g_KeptCellsMeshShader)),
			.PixelShader = std::as_bytes(std::span(g_VertexColorPixelShader)),
			.RenderTargetFormat = c_testTargetFormat,
			.DepthFormat = RHI::Format::D32Float,
			.Blend = RHI::BlendMode::None,
			.Depth = RHI::DepthMode::Off,
			.Cull = RHI::CullMode::None }, "Test kept cells pipeline");

		RHI::D3D12Device& native = static_cast<RHI::D3D12Device&>(device);
		const RHI::Color clearColor = { 0.0f, 0.0f, 0.0f, 0.0f };
		const TestRenderTarget target = CreateRenderTarget(native, c_cellsPerRow, c_rows, clearColor);
		const std::unique_ptr<RHI::DepthBuffer> depthBuffer = device.CreateDepthBuffer(c_cellsPerRow, c_rows, RHI::Format::D32Float, 1,
			"Test depth buffer");

		RHI::CommandList& commandList = device.BeginFrame();
		commandList.TextureBarrier(*target.Texture, RHI::TextureState::Undefined, RHI::TextureState::RenderTarget);
		commandList.TextureBarrier(*depthBuffer, RHI::TextureState::Undefined, RHI::TextureState::DepthWrite);
		for (uint32_t pass = 0; pass < c_passes; pass++)
		{
			if (pass == 0)
			{
				commandList.BeginRendering(*target.Texture, clearColor, *depthBuffer);
			}
			else
			{
				commandList.BufferBarrier(*counter, RHI::BufferState::DrawReadWrite, RHI::BufferState::DrawReadWrite);
				commandList.TextureBarrier(*depthBuffer, RHI::TextureState::DepthWrite, RHI::TextureState::DepthRead);
				commandList.BeginRendering(*target.Texture, *depthBuffer);
			}
			commandList.SetViewport({ 0.0f, 0.0f, c_cellsPerRow, c_rows });
			commandList.SetScissorRect({ 0, 0, c_cellsPerRow, c_rows });
			commandList.SetPipeline(*pipeline);
			const KeptCellsConstants constants = { c_keep, c_rows, counter->GetWritableIndex() };
			commandList.SetDrawConstants(std::as_bytes(std::span(&constants, 1)));
			commandList.DispatchMesh(c_rows);
			const KeptCellsConstants none = { {}, c_rows, counter->GetWritableIndex() };
			commandList.SetDrawConstants(std::as_bytes(std::span(&none, 1)));
			commandList.DispatchMesh(c_rows);
			commandList.EndRendering();
		}
		commandList.BufferBarrier(*counter, RHI::BufferState::DrawReadWrite, RHI::BufferState::CopySource);
		commandList.CopyToReadback(*counter, *readback);
		commandList.TextureBarrier(*target.Texture, RHI::TextureState::RenderTarget, RHI::TextureState::Present);
		device.SubmitFrame();
		device.WaitForGpu();

		std::vector<uint8_t> expected(size_t{ c_cellsPerRow } * c_rows * c_bytesPerPixel);
		uint32_t cells = 0;
		for (uint32_t row = 0; row < c_rows; row++)
		{
			for (uint32_t cell = 0; cell < c_cellsPerRow; cell++)
			{
				if ((c_keep[row] >> cell) & 1)
				{
					const std::array<uint8_t, c_bytesPerPixel> color = { static_cast<uint8_t>((cell + 1) * c_colorStep),
						static_cast<uint8_t>((row + 1) * c_colorStep), 0, 255 };
					std::ranges::copy(color, expected.begin() + (size_t{ row } * c_cellsPerRow + cell) * c_bytesPerPixel);
					cells++;
				}
			}
		}
		Check(PixelsAre(ReadTexture(native, *target.Resource.Get()), expected),
			"task shader groups launch a mesh shader group for each cell in their payload, and none for a row without cells");
		Check(ReadValue(*readback) == cells * c_passes,
			"task shaders add to a buffer across draws and renderings, and a copy reads it back after the GPU finished the frame");
	}

	// A readback buffer returns the copy of the latest frame that the GPU finished, without waiting for the frames after it: none
	// before a frame copied, the one before the frame being recorded, and the last copy after frames that do not copy.
	void TestReadbackBuffer(RHI::Device& device)
	{
		RHI::D3D12Device& native = static_cast<RHI::D3D12Device&>(device);
		CheckThrows<std::invalid_argument>([&] { device.CreateReadbackBuffer(0, "Test"); }, "a readback buffer of no bytes throws");
		CheckThrows<std::invalid_argument>([&] { device.CreateReadbackBuffer(RHI::c_maxPerFrameBufferSize + 1, "Test"); },
			"a readback buffer above the limit throws");

		constexpr uint32_t c_valueCount = 2;
		const std::unique_ptr<RHI::WritableBuffer> zero = device.CreateWritableBuffer(sizeof(uint32_t), 1, {}, "Test zero");
		const std::unique_ptr<RHI::WritableBuffer> value = device.CreateWritableBuffer(sizeof(uint32_t), c_valueCount, {}, "Test value");
		std::unique_ptr<RHI::ReadbackBuffer> readback = device.CreateReadbackBuffer(sizeof(uint32_t), "Test readback");
		const std::unique_ptr<RHI::ReadbackBuffer> tooLarge = device.CreateReadbackBuffer((c_valueCount + 1) * sizeof(uint32_t), "Test readback");
		const std::unique_ptr<RHI::ComputePipeline> pipeline = CreateReverseAddPipeline(device);
		Check(!readback->Read().has_value(), "a readback buffer reads nothing before a frame copied into it");

		// Begins a frame that sets the value and copies it, and returns the number of the frame.
		const auto recordCopy = [&](uint32_t written)
		{
			RHI::CommandList& commandList = device.BeginFrame();
			commandList.SetPipeline(*pipeline);
			ReverseAdd(commandList, zero->GetBindlessIndex(), false, value->GetWritableIndex(), 1, written);
			commandList.BufferBarrier(*value, RHI::BufferState::ComputeReadWrite, RHI::BufferState::CopySource);
			commandList.CopyToReadback(*value, *readback);
			return native.GetFrameNumber();
		};

		RHI::CommandList& commandList = device.BeginFrame();
		CheckThrows<std::invalid_argument>([&] { commandList.CopyToReadback(*value, *tooLarge); }, "a copy of more bytes than the buffer has throws");
		device.SubmitFrame();

		uint32_t written = 1;
		std::vector<uint64_t> frames = { 0, recordCopy(written) };	// The frame of each value.
		Check(!readback->Read().has_value(), "Read does not wait for the frame being recorded");
		device.SubmitFrame();
		device.WaitForGpu();
		Check(ReadValue(*readback) == written, "Read returns the copy once the GPU finished the frame");

		constexpr uint32_t c_frames = 4 * RHI::c_frameCount;
		bool earlierWhileRecorded = true;
		bool finishedAfterSubmit = true;
		for (uint32_t frame = 0; frame < c_frames; frame++)
		{
			written++;
			frames.push_back(recordCopy(written));
			const std::optional<uint32_t> recorded = ReadValue(*readback);
			earlierWhileRecorded = earlierWhileRecorded && recorded.has_value() && *recorded < written;
			device.SubmitFrame();

			const uint64_t before = native.GetFinishedFrameNumber();
			const std::optional<uint32_t> submitted = ReadValue(*readback);
			const uint64_t after = native.GetFinishedFrameNumber();
			finishedAfterSubmit = finishedAfterSubmit && submitted.has_value() && *submitted <= written && frames[*submitted] >= before &&
				frames[*submitted] <= after;
		}
		Check(earlierWhileRecorded, "while a frame is recorded, Read returns the copy of an earlier frame");
		Check(finishedAfterSubmit, "after SubmitFrame, Read returns the copy of the latest frame that the GPU finished");

		// The queue waits for a fence before the frames after a finished one, so that none of them finishes while the frame that takes
		// the place of its copy is recorded.
		{
			written++;
			recordCopy(written);
			device.SubmitFrame();
			device.WaitForGpu();
			const uint32_t finishedValue = written;
			RHI::ComPtr<ID3D12Fence> gate;
			RHI::ThrowIfFailed(native.GetNative().CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&gate)));
			RHI::ThrowIfFailed(native.GetQueue().Wait(gate.Get(), 1));
			struct Gate
			{
				ID3D12Fence& fence;
				bool open = false;
				void Open()
				{
					RHI::ThrowIfFailed(fence.Signal(1));
					open = true;
				}
				// Only while an exception unwinds, which nothing may throw from; without it the GPU would wait forever.
				~Gate() { if (!open) { (void)fence.Signal(1); } }
			} stalled{ *gate.Get() };
			for (uint32_t frame = 1; frame < RHI::c_frameCount; frame++)
			{
				written++;
				recordCopy(written);
				device.SubmitFrame();
			}
			written++;
			recordCopy(written);
			Check(ReadValue(*readback) == finishedValue,
				"while the frames after a finished one wait on the GPU, the frame that takes the place of its copy still reads it");
			stalled.Open();
			device.SubmitFrame();
			device.WaitForGpu();
			Check(ReadValue(*readback) == written, "once the GPU finished the frames, Read returns the copy of the latest");
		}

		device.BeginFrame();
		device.SubmitFrame();
		device.WaitForGpu();
		Check(ReadValue(*readback) == written, "a frame without a copy leaves the copy of the frame before");
		written++;
		recordCopy(written);
		device.SubmitFrame();
		device.WaitForGpu();
		Check(ReadValue(*readback) == written, "the copy of a later frame replaces the one in its place");

		RHI::CommandList& copyList = device.BeginFrame();
		copyList.CopyToReadback(*value, *readback);
		CheckThrows<std::invalid_argument>([&] { copyList.CopyToReadback(*value, *readback); },
			"a second copy into a readback buffer in a frame throws");
		device.SubmitFrame();
		device.WaitForGpu();
		Check(ReadValue(*readback) == written, "the first copy of the frame stays after a second one threw");

		recordCopy(written + 1);
		readback.reset();
		device.SubmitFrame();
		device.WaitForGpu();
	}

	// Last, because the device stays lost: Read returns nothing, though the fences of a removed device report every frame finished.
	void TestReadbackAfterRemoval(RHI::Device& device)
	{
		constexpr uint32_t c_written = 5;
		const std::unique_ptr<RHI::WritableBuffer> zero = device.CreateWritableBuffer(sizeof(uint32_t), 1, {}, "Test zero");
		const std::unique_ptr<RHI::WritableBuffer> value = device.CreateWritableBuffer(sizeof(uint32_t), 1, {}, "Test value");
		const std::unique_ptr<RHI::ReadbackBuffer> readback = device.CreateReadbackBuffer(sizeof(uint32_t), "Test readback");
		const std::unique_ptr<RHI::ComputePipeline> pipeline = CreateReverseAddPipeline(device);
		const auto copyFrame = [&]
		{
			RHI::CommandList& commandList = device.BeginFrame();
			commandList.SetPipeline(*pipeline);
			ReverseAdd(commandList, zero->GetBindlessIndex(), false, value->GetWritableIndex(), 1, c_written);
			commandList.BufferBarrier(*value, RHI::BufferState::ComputeReadWrite, RHI::BufferState::CopySource);
			commandList.CopyToReadback(*value, *readback);
			device.SubmitFrame();
		};
		copyFrame();
		device.WaitForGpu();
		Check(ReadValue(*readback) == c_written, "the copy is read before the device is removed");

		static_cast<RHI::D3D12Device&>(device).GetNative().RemoveDevice();
		Check(device.IsLost(), "removing the device loses it");
		Check(!readback->Read().has_value(), "a lost device reads nothing back");
		copyFrame();
		Check(!readback->Read().has_value(), "a lost device reads nothing back after a frame that copied");
	}

	// Matches DepthReadDrawConstants in DepthReadPixelShader.hlsl.
	struct DepthReadDrawConstants
	{
		float transform[4][4];	// Transposed, because shaders read matrices column by column.
		float uvRect[4];
		uint32_t depthBuffer;
	};

	// Draws depths into a depth buffer, then draws one quad that tests against them without writing while its pixel shader reads
	// them, over what the first draws left in the render target.
	void TestDepthRead(RHI::Device& device)
	{
		constexpr uint32_t c_width = 4;
		constexpr uint32_t c_height = 1;
		constexpr std::array<float, c_width> c_sceneDepths = { 0.25f, 0.75f, 0.375f, 0.875f };
		constexpr float c_drawDepth = 0.5f;
		constexpr std::array<uint8_t, c_bytesPerPixel> c_opaque = { 0, 0, 255, 255 };	// The blue of the first draws.
		constexpr uint8_t c_drawDepthByte = 128;
		constexpr std::array<uint8_t, c_width> c_sceneDepthBytes = { 64, 191, 96, 223 };

		RHI::D3D12Device& native = static_cast<RHI::D3D12Device&>(device);
		const RHI::Color clearColor = { 0.0f, 0.0f, 0.0f, 0.0f };
		const TestRenderTarget target = CreateRenderTarget(native, c_width, c_height, clearColor);
		const std::unique_ptr<RHI::DepthBuffer> depthBuffer = device.CreateDepthBuffer(c_width, c_height, RHI::Format::D32Float, 1, "Test depth buffer");
		const std::array<std::byte, c_bytesPerPixel> white = { std::byte{ 255 }, std::byte{ 255 }, std::byte{ 255 }, std::byte{ 255 } };
		const std::unique_ptr<RHI::SampledTexture> texture = device.CreateTextureArray(1, 1, 1, 1, RHI::Format::R8G8B8A8Unorm, white, "Test white texture");
		const std::unique_ptr<RHI::GraphicsPipeline> opaquePipeline = device.CreateGraphicsPipeline({ {}, std::as_bytes(std::span(g_SpriteMeshShader)),
			std::as_bytes(std::span(g_SpritePixelShader)), c_testTargetFormat, RHI::Format::D32Float, RHI::BlendMode::None, RHI::DepthMode::TestAndWrite,
			RHI::CullMode::None }, "Test opaque pipeline");
		const std::unique_ptr<RHI::GraphicsPipeline> readPipeline = device.CreateGraphicsPipeline({ {}, std::as_bytes(std::span(g_SpriteMeshShader)),
			std::as_bytes(std::span(g_DepthReadPixelShader)), c_testTargetFormat, RHI::Format::D32Float, RHI::BlendMode::None, RHI::DepthMode::TestOnly,
			RHI::CullMode::None }, "Test depth read pipeline");

		RHI::CommandList& commandList = device.BeginFrame();
		CheckThrows<std::invalid_argument>([&] { commandList.TextureBarrier(*target.Texture, RHI::TextureState::Undefined, RHI::TextureState::DepthRead); },
			"a texture that becomes a depth read target throws");
		CheckThrows<std::invalid_argument>([&] { commandList.TextureBarrier(*target.Texture, RHI::TextureState::Undefined, RHI::TextureState::DepthWrite); },
			"a texture that becomes a depth write target throws");
		CheckThrows<std::invalid_argument>([&] { commandList.TextureBarrier(*depthBuffer, RHI::TextureState::Undefined, RHI::TextureState::RenderTarget); },
			"a depth buffer that becomes a render target throws");
		commandList.TextureBarrier(*target.Texture, RHI::TextureState::Undefined, RHI::TextureState::RenderTarget);
		commandList.TextureBarrier(*depthBuffer, RHI::TextureState::Undefined, RHI::TextureState::DepthWrite);
		commandList.BeginRendering(*target.Texture, clearColor, *depthBuffer);
		commandList.SetViewport({ 0.0f, 0.0f, static_cast<float>(c_width), static_cast<float>(c_height) });
		commandList.SetPipeline(*opaquePipeline);
		for (uint32_t pixel = 0; pixel < c_width; pixel++)
		{
			// The quad covers the viewport at the depth of the pixel, and the scissor rectangle keeps the pixel.
			const SpriteDrawConstants constants =
			{
				.transform = { { 2.0f, 0.0f, 0.0f, -1.0f }, { 0.0f, -2.0f, 0.0f, 1.0f }, { 0.0f, 0.0f, 0.0f, c_sceneDepths[pixel] }, { 0.0f, 0.0f, 0.0f, 1.0f } },
				.uvRect = { 0.0f, 0.0f, 1.0f, 1.0f },
				.color = { 0.0f, 0.0f, 1.0f, 1.0f },
				.texture = texture->GetBindlessIndex(),
				.textureSampler = RHI::c_pointClampSampler,
			};
			commandList.SetScissorRect({ pixel, 0, 1, c_height });
			commandList.SetDrawConstants(std::as_bytes(std::span(&constants, 1)));
			commandList.DispatchMesh(1);
		}
		commandList.EndRendering();

		commandList.TextureBarrier(*depthBuffer, RHI::TextureState::DepthWrite, RHI::TextureState::DepthRead);
		commandList.BeginRendering(*target.Texture, *depthBuffer);
		commandList.SetScissorRect({ 0, 0, c_width, c_height });
		commandList.SetPipeline(*readPipeline);
		const DepthReadDrawConstants constants =
		{
			.transform = { { 2.0f, 0.0f, 0.0f, -1.0f }, { 0.0f, -2.0f, 0.0f, 1.0f }, { 0.0f, 0.0f, 0.0f, c_drawDepth }, { 0.0f, 0.0f, 0.0f, 1.0f } },
			.uvRect = { 0.0f, 0.0f, 1.0f, 1.0f },
			.depthBuffer = depthBuffer->GetBindlessIndex(),
		};
		commandList.SetDrawConstants(std::as_bytes(std::span(&constants, 1)));
		commandList.DispatchMesh(1);
		commandList.EndRendering();
		// The debug layer checks that the depth buffer is in the layout of DepthRead when it leaves it.
		commandList.TextureBarrier(*depthBuffer, RHI::TextureState::DepthRead, RHI::TextureState::DepthWrite);
		// The layout PRESENT is COMMON, which a later ExecuteCommandLists call can copy from without a barrier.
		commandList.TextureBarrier(*target.Texture, RHI::TextureState::RenderTarget, RHI::TextureState::Present);
		device.SubmitFrame();

		std::vector<uint8_t> expected;
		for (uint32_t pixel = 0; pixel < c_width; pixel++)
		{
			const std::array<uint8_t, c_bytesPerPixel> color = c_drawDepth < c_sceneDepths[pixel] ?
				std::array<uint8_t, c_bytesPerPixel>{ c_sceneDepthBytes[pixel], c_drawDepthByte, 0, 255 } : c_opaque;
			expected.insert(expected.end(), color.begin(), color.end());
		}
		Check(PixelsAre(ReadTexture(native, *target.Resource.Get()), expected),
			"draws test a read only depth buffer while their pixel shader reads it, and keep what the render target held");
	}

	// The pipeline that averages the samples of a multisampled texture into a target of the format, and its draw.
	std::unique_ptr<RHI::GraphicsPipeline> CreateResolvePipeline(RHI::Device& device, RHI::Format format)
	{
		return device.CreateGraphicsPipeline({ {}, std::as_bytes(std::span(g_BackgroundMeshShader)), std::as_bytes(std::span(g_ResolvePixelShader)),
			format, std::nullopt, RHI::BlendMode::None, RHI::DepthMode::Off, RHI::CullMode::None }, "Test resolve pipeline");
	}

	void DrawResolve(RHI::CommandList& commandList, const RHI::GraphicsPipeline& pipeline, const RHI::Texture& samples)
	{
		const uint32_t texture = samples.GetBindlessIndex();	// Matches ResolveDrawConstants in ResolvePixelShader.hlsl.
		commandList.SetPipeline(pipeline);
		commandList.SetDrawConstants(std::as_bytes(std::span(&texture, 1)));
		commandList.DispatchMesh(1);
	}

	void TestMultisampleArguments(RHI::Device& device)
	{
		constexpr uint32_t c_size = 4;
		const RHI::Color clearColor = { 0.0f, 0.0f, 0.0f, 0.0f };
		for (const uint32_t count : { 0u, 2u, 8u })
		{
			CheckThrows<std::invalid_argument>([&] { device.CreateDepthBuffer(c_size, c_size, RHI::Format::D32Float, count, "Test"); },
				"a depth buffer with another sample count than 1 and c_multisampleCount throws");
		}
		for (const RHI::Format format : { RHI::Format::D32Float, RHI::Format::R16G16Float, RHI::Format::BC7Srgb })
		{
			CheckThrows<std::invalid_argument>([&] { device.CreateRenderTexture(c_size, c_size, format, RHI::c_multisampleCount, clearColor, "Test"); },
				"a multisampled texture of another format than 8 bit colors throws");
		}
		const auto create = [&]
		{
			return device.CreateRenderTexture(c_size, c_size, c_testTargetFormat, RHI::c_multisampleCount, clearColor, "Test multisampled texture");
		};
		device.WaitForGpu();
		std::unique_ptr<RHI::Texture> samples = create();
		const uint32_t index = samples->GetBindlessIndex();
		samples.reset();
		device.WaitForGpu();
		samples = create();
		Check(samples->GetBindlessIndex() == index, "a destroyed multisampled texture gives its index back after the GPU is done");

		const TestRenderTarget target = CreateRenderTarget(static_cast<RHI::D3D12Device&>(device), c_size, c_size, clearColor);
		CheckThrows<std::invalid_argument>([&] { target.Texture->GetBindlessIndex(); }, "an image of a swap chain has no index");
		CheckThrows<std::invalid_argument>([&] { device.ReadTexture(*samples); }, "ReadTexture of a multisampled texture throws");

		RHI::GraphicsPipelineDesc desc = { {}, std::as_bytes(std::span(g_SpriteMeshShader)), std::as_bytes(std::span(g_SpritePixelShader)),
			c_testTargetFormat, RHI::Format::D32Float, RHI::BlendMode::None, RHI::DepthMode::TestAndWrite, RHI::CullMode::None };
		desc.SampleCount = 2;
		CheckThrows<std::invalid_argument>([&] { device.CreateGraphicsPipeline(desc, "Test"); },
			"a pipeline with another sample count than 1 and c_multisampleCount throws");
		desc.SampleCount = 1;
		desc.DepthFormat = std::nullopt;
		for (const RHI::DepthMode depth : { RHI::DepthMode::TestAndWrite, RHI::DepthMode::TestOnly })
		{
			desc.Depth = depth;
			CheckThrows<std::invalid_argument>([&] { device.CreateGraphicsPipeline(desc, "Test"); }, "a pipeline that tests depth without a depth format throws");
		}

		RHI::CommandList& commandList = device.BeginFrame();
		CheckThrows<std::invalid_argument>([&] { commandList.TextureBarrier(*samples, RHI::TextureState::RenderTarget, RHI::TextureState::Present); },
			"a multisampled texture that is presented throws");
		CheckThrows<std::invalid_argument>([&] { commandList.TextureBarrier(*target.Texture, RHI::TextureState::RenderTarget,
			RHI::TextureState::PixelShaderRead); }, "an image of a swap chain that shaders read throws");
		device.SubmitFrame();
	}

	// Draws and clears to values beyond 0 to 1 and an alpha of their own in a render texture, and reads them back with a shader.
	void TestRenderTexture(RHI::Device& device, uint32_t sampleCount)
	{
		constexpr uint32_t c_width = 2;
		constexpr uint32_t c_height = 1;
		constexpr RHI::Format c_format = RHI::Format::R16G16B16A16Float;
		const RHI::Color clearColor = { 4.0f, 2.0f, 32768.0f, 0.5f };
		// Drawn into the first pixel with blending over the clear color: the color and 1 - 0.25 of the clear color.
		constexpr std::array<float, 4> c_color = { 4096.0f, 6.0f, 0.0f, 0.25f };	// Alpha not premultiplied.
		constexpr std::array<float, 4> c_blended = { 1027.0f, 3.0f, 24576.0f, 0.625f };

		const auto create = [&](uint32_t width, uint32_t height, RHI::Format format, uint32_t samples)
		{
			return device.CreateRenderTexture(width, height, format, samples, clearColor, "Test render texture");
		};
		for (const uint32_t count : { 0u, 2u, 8u })
		{
			CheckThrows<std::invalid_argument>([&] { create(c_width, c_height, c_format, count); },
				"a render texture with another sample count than 1 and c_multisampleCount throws");
		}
		for (const RHI::Format format : { RHI::Format::D32Float, RHI::Format::R8Unorm, RHI::Format::R16G16Float, RHI::Format::BC7Srgb })
		{
			CheckThrows<std::invalid_argument>([&] { create(c_width, c_height, format, sampleCount); }, "a render texture of another format throws");
		}
		CheckThrows<std::invalid_argument>([&] { create(0, c_height, c_format, sampleCount); }, "a render texture without width throws");
		CheckThrows<std::invalid_argument>([&] { create(c_width, 0, c_format, sampleCount); }, "a render texture without height throws");

		device.WaitForGpu();
		std::unique_ptr<RHI::Texture> texture = create(c_width, c_height, c_format, sampleCount);
		const uint32_t index = texture->GetBindlessIndex();
		texture.reset();
		device.WaitForGpu();
		texture = create(c_width, c_height, c_format, sampleCount);
		Check(texture->GetBindlessIndex() == index, "a destroyed render texture gives its index back after the GPU is done");
		CheckThrows<std::invalid_argument>([&] { device.ReadTexture(*texture); }, "ReadTexture of a render texture throws");

		RHI::D3D12Device& native = static_cast<RHI::D3D12Device&>(device);
		const TestRenderTarget target = CreateRenderTarget(native, c_width, c_height, clearColor, c_format);
		const std::unique_ptr<RHI::DepthBuffer> depthBuffer = device.CreateDepthBuffer(c_width, c_height, RHI::Format::D32Float, sampleCount,
			"Test depth buffer");
		const std::array<std::byte, c_bytesPerPixel> white = { std::byte{ 255 }, std::byte{ 255 }, std::byte{ 255 }, std::byte{ 255 } };
		const std::unique_ptr<RHI::SampledTexture> whiteTexture = device.CreateTextureArray(1, 1, 1, 1, RHI::Format::R8G8B8A8Unorm, white,
			"Test white texture");
		RHI::GraphicsPipelineDesc desc = { {}, std::as_bytes(std::span(g_SpriteMeshShader)), std::as_bytes(std::span(g_SpritePixelShader)),
			c_format, RHI::Format::D32Float, RHI::BlendMode::PremultipliedAlpha, RHI::DepthMode::TestAndWrite, RHI::CullMode::None };
		desc.SampleCount = sampleCount;
		const std::unique_ptr<RHI::GraphicsPipeline> drawPipeline = device.CreateGraphicsPipeline(desc, "Test draw pipeline");
		const std::unique_ptr<RHI::GraphicsPipeline> averagePipeline = CreateResolvePipeline(device, c_format);
		const std::unique_ptr<RHI::GraphicsPipeline> samplePipeline = device.CreateGraphicsPipeline({ {},
			std::as_bytes(std::span(g_SpriteMeshShader)), std::as_bytes(std::span(g_SampleTexturePixelShader)), c_format, std::nullopt,
			RHI::BlendMode::None, RHI::DepthMode::Off, RHI::CullMode::None }, "Test sample pipeline");

		RHI::CommandList& commandList = device.BeginFrame();
		for (const RHI::TextureState state : { RHI::TextureState::Present, RHI::TextureState::DepthWrite, RHI::TextureState::DepthRead })
		{
			CheckThrows<std::invalid_argument>([&] { commandList.TextureBarrier(*texture, RHI::TextureState::RenderTarget, state); },
				"a render texture in a state of another texture throws");
		}
		commandList.TextureBarrier(*texture, RHI::TextureState::Undefined, RHI::TextureState::RenderTarget);
		commandList.TextureBarrier(*depthBuffer, RHI::TextureState::Undefined, RHI::TextureState::DepthWrite);
		commandList.BeginRendering(*texture, clearColor, *depthBuffer);
		commandList.SetViewport({ 0.0f, 0.0f, static_cast<float>(c_width), static_cast<float>(c_height) });
		commandList.SetScissorRect({ 0, 0, 1, c_height });
		commandList.SetPipeline(*drawPipeline);
		const SpriteDrawConstants constants =
		{
			.transform = { { 2.0f, 0.0f, 0.0f, -1.0f }, { 0.0f, -2.0f, 0.0f, 1.0f }, { 0.0f, 0.0f, 0.0f, 0.5f }, { 0.0f, 0.0f, 0.0f, 1.0f } },
			.uvRect = { 0.0f, 0.0f, 1.0f, 1.0f },
			.color = { c_color[0], c_color[1], c_color[2], c_color[3] },
			.texture = whiteTexture->GetBindlessIndex(),
			.textureSampler = RHI::c_pointClampSampler,
		};
		commandList.SetDrawConstants(std::as_bytes(std::span(&constants, 1)));
		commandList.DispatchMesh(1);
		commandList.EndRendering();
		commandList.TextureBarrier(*texture, RHI::TextureState::RenderTarget, RHI::TextureState::PixelShaderRead);
		commandList.TextureBarrier(*target.Texture, RHI::TextureState::Undefined, RHI::TextureState::RenderTarget);
		commandList.BeginRendering(*target.Texture);
		commandList.SetScissorRect({ 0, 0, c_width, c_height });
		if (sampleCount > 1)
		{
			DrawResolve(commandList, *averagePipeline, *texture);
		}
		else
		{
			commandList.SetPipeline(*samplePipeline);
			for (uint32_t pixel = 0; pixel < c_width; pixel++)
			{
				SampleDrawConstants sample =
				{
					.uvRect = { 0.0f, 0.0f, 1.0f, 1.0f },
					.coordinates = { (pixel + 0.5f) / c_width, 0.5f },
					.texture = texture->GetBindlessIndex(),
					.textureSampler = RHI::c_pointClampSampler,
				};
				std::memcpy(sample.transform, constants.transform, sizeof(sample.transform));
				commandList.SetScissorRect({ pixel, 0, 1, c_height });
				commandList.SetDrawConstants(std::as_bytes(std::span(&sample, 1)));
				commandList.DispatchMesh(1);
			}
		}
		commandList.EndRendering();
		commandList.TextureBarrier(*target.Texture, RHI::TextureState::RenderTarget, RHI::TextureState::Present);
		device.SubmitFrame();

		const std::vector<std::byte> bytes = ReadTexture(native, *target.Resource.Get());
		std::array<uint16_t, c_width * 4> halves = {};
		std::memcpy(halves.data(), bytes.data(), sizeof(halves));
		const std::array<float, c_width * 4> expected = { c_blended[0], c_blended[1], c_blended[2], c_blended[3], clearColor.Red, clearColor.Green,
			clearColor.Blue, clearColor.Alpha };
		for (size_t i = 0; i < expected.size(); i++)
		{
			Check(halves[i] == Environments::ToHalf(expected[i]), std::format("with {} samples channel {} of pixel {} of a render texture is {}, not {}",
				sampleCount, i % 4, i / 4, expected[i], Environments::FromHalf(halves[i])).c_str());
		}
	}

	// A compute shader reads what draws left in a render texture, in a frame that then draws more into it and reads it again.
	void TestComputeReadsRenderTexture(RHI::Device& device, uint32_t sampleCount)
	{
		// Matches ReadTextureConstants in ReadTextureComputeShader.hlsl.
		struct ReadTextureConstants
		{
			uint32_t texture;
			uint32_t sampleCount;
			uint32_t destination;
			uint32_t count;
		};
		using Color = std::array<float, 4>;
		constexpr uint32_t c_width = 2;
		constexpr RHI::Format c_format = RHI::Format::R16G16B16A16Float;
		const RHI::Color clearColor = { 4.0f, 2.0f, 32768.0f, 0.5f };
		constexpr Color c_cleared = { 4.0f, 2.0f, 32768.0f, 0.5f };
		constexpr Color c_drawn = { 4096.0f, 6.0f, 0.0f, 0.25f };
		// Where the samples of a pixel lie along x: the center, or the standard sample pattern of Direct3D 12 and Vulkan.
		constexpr float c_center[] = { 0.5f };
		constexpr float c_pattern[] = { 0.375f, 0.875f, 0.125f, 0.625f };
		const std::span<const float> positions = sampleCount > 1 ? std::span<const float>(c_pattern) : std::span<const float>(c_center);
		const uint32_t count = c_width * sampleCount;

		const std::unique_ptr<RHI::Texture> texture = device.CreateRenderTexture(c_width, 1, c_format, sampleCount, clearColor, "Test render texture");
		const std::unique_ptr<RHI::DepthBuffer> depthBuffer = device.CreateDepthBuffer(c_width, 1, RHI::Format::D32Float, sampleCount, "Test depth buffer");
		const std::array<std::unique_ptr<RHI::WritableBuffer>, 2> results = {
			device.CreateWritableBuffer(sizeof(Color), count, {}, "Test first result"), device.CreateWritableBuffer(sizeof(Color), count, {}, "Test second result") };
		const std::unique_ptr<RHI::ComputePipeline> readPipeline =
			device.CreateComputePipeline(std::as_bytes(std::span(g_ReadTextureComputeShader)), "Test read texture pipeline");
		const std::array<std::byte, c_bytesPerPixel> white = { std::byte{ 255 }, std::byte{ 255 }, std::byte{ 255 }, std::byte{ 255 } };
		const std::unique_ptr<RHI::SampledTexture> whiteTexture = device.CreateTextureArray(1, 1, 1, 1, RHI::Format::R8G8B8A8Unorm, white,
			"Test white texture");
		RHI::GraphicsPipelineDesc desc = { {}, std::as_bytes(std::span(g_SpriteMeshShader)), std::as_bytes(std::span(g_SpritePixelShader)),
			c_format, std::nullopt, RHI::BlendMode::None, RHI::DepthMode::Off, RHI::CullMode::None };
		desc.SampleCount = sampleCount;
		const std::unique_ptr<RHI::GraphicsPipeline> drawPipeline = device.CreateGraphicsPipeline(desc, "Test draw pipeline");

		// Fills the samples left of an edge in pixels.
		RHI::CommandList& commandList = device.BeginFrame();
		const auto fill = [&](float edge)
		{
			const SpriteDrawConstants constants =
			{
				.transform = { { 2.0f * edge / c_width, 0.0f, 0.0f, -1.0f }, { 0.0f, -2.0f, 0.0f, 1.0f }, { 0.0f, 0.0f, 0.0f, 0.5f },
					{ 0.0f, 0.0f, 0.0f, 1.0f } },
				.uvRect = { 0.0f, 0.0f, 1.0f, 1.0f },
				.color = { c_drawn[0] / c_drawn[3], c_drawn[1] / c_drawn[3], c_drawn[2] / c_drawn[3], c_drawn[3] },	// Alpha not premultiplied.
				.texture = whiteTexture->GetBindlessIndex(),
				.textureSampler = RHI::c_pointClampSampler,
			};
			commandList.SetViewport({ 0.0f, 0.0f, static_cast<float>(c_width), 1.0f });
			commandList.SetScissorRect({ 0, 0, c_width, 1 });
			commandList.SetPipeline(*drawPipeline);
			commandList.SetDrawConstants(std::as_bytes(std::span(&constants, 1)));
			commandList.DispatchMesh(1);
		};
		const auto read = [&](const RHI::WritableBuffer& result)
		{
			const ReadTextureConstants constants = { texture->GetBindlessIndex(), sampleCount, result.GetWritableIndex(), count };
			commandList.SetPipeline(*readPipeline);
			commandList.SetComputeConstants(std::as_bytes(std::span(&constants, 1)));
			commandList.Dispatch(1, 1, 1);
		};
		constexpr std::array<float, 2> c_edges = { 0.7f, 1.7f };
		commandList.TextureBarrier(*texture, RHI::TextureState::Undefined, RHI::TextureState::RenderTarget);
		commandList.TextureBarrier(*depthBuffer, RHI::TextureState::Undefined, RHI::TextureState::DepthWrite);
		commandList.BeginRendering(*texture, clearColor, *depthBuffer);
		commandList.EndRendering();
		commandList.BeginRendering(*texture);
		fill(c_edges[0]);
		commandList.EndRendering();
		commandList.TextureBarrier(*texture, RHI::TextureState::RenderTarget, RHI::TextureState::ShaderRead);
		read(*results[0]);
		commandList.TextureBarrier(*texture, RHI::TextureState::ShaderRead, RHI::TextureState::RenderTarget);
		commandList.BeginRendering(*texture);
		fill(c_edges[1]);
		commandList.EndRendering();
		commandList.TextureBarrier(*texture, RHI::TextureState::RenderTarget, RHI::TextureState::ShaderRead);
		read(*results[1]);
		device.SubmitFrame();

		for (size_t result = 0; result < results.size(); result++)
		{
			const std::vector<std::byte> bytes = device.ReadBuffer(*results[result]);
			std::vector<Color> colors(count);
			std::memcpy(colors.data(), bytes.data(), bytes.size());
			for (uint32_t i = 0; i < count; i++)
			{
				const bool drawn = i / sampleCount + positions[i % sampleCount] < c_edges[result];
				Check(colors[i] == (drawn ? c_drawn : c_cleared), std::format("with {} samples a compute shader reads the {} color in sample {} of "
					"pixel {} in read {}", sampleCount, drawn ? "drawn" : "cleared", i % sampleCount, i / sampleCount, result).c_str());
			}
		}
	}

	// Only a render texture has TextureState::ShaderRead.
	void TestShaderReadArguments(RHI::Device& device)
	{
		const TestRenderTarget target = CreateRenderTarget(static_cast<RHI::D3D12Device&>(device), 1, 1, {});
		const std::unique_ptr<RHI::DepthBuffer> depthBuffer = device.CreateDepthBuffer(1, 1, RHI::Format::D32Float, 1, "Test depth buffer");
		const std::unique_ptr<RHI::DepthTexture> depthTexture = device.CreateDepthTexture(1, 1, 1, RHI::Format::D32Float, "Test depth texture");
		RHI::CommandList& commandList = device.BeginFrame();
		CheckThrows<std::invalid_argument>([&] { commandList.TextureBarrier(*target.Texture, RHI::TextureState::RenderTarget, RHI::TextureState::ShaderRead); },
			"an image of a swap chain that compute shaders read throws");
		CheckThrows<std::invalid_argument>([&] { commandList.TextureBarrier(*target.Texture, RHI::TextureState::ShaderRead, RHI::TextureState::RenderTarget); },
			"an image of a swap chain that compute shaders have read throws");
		CheckThrows<std::invalid_argument>([&] { commandList.TextureBarrier(*depthBuffer, RHI::TextureState::DepthWrite, RHI::TextureState::ShaderRead); },
			"a depth buffer that compute shaders read throws");
		CheckThrows<std::invalid_argument>([&] { commandList.TextureBarrier(*depthTexture, RHI::TextureState::DepthWrite, RHI::TextureState::ShaderRead); },
			"a depth texture that compute shaders read throws");
		device.SubmitFrame();
	}

	// Draws a white shape with slanted sides on black, averages its samples if there are several, and then draws a gray quad into a
	// corner of the result, without a depth buffer. The sides have the linear averages of black and white samples, encoded to sRGB.
	void TestMultisampledEdges(RHI::Device& device, uint32_t sampleCount)
	{
		constexpr uint32_t c_size = 32;
		constexpr uint32_t c_cornerSize = 4;
		constexpr RHI::Format c_format = RHI::Format::R8G8B8A8Srgb;
		constexpr uint8_t c_half = 188;	// 1/2 encoded to sRGB.
		constexpr std::array<uint8_t, 3> c_partial = { 137, c_half, 225 };	// 1/4, 1/2 and 3/4.
		constexpr int c_tolerance = 1;

		RHI::D3D12Device& native = static_cast<RHI::D3D12Device&>(device);
		const bool multisampled = sampleCount > 1;
		const RHI::Color black = { 0.0f, 0.0f, 0.0f, 1.0f };
		const TestRenderTarget target = CreateRenderTarget(native, c_size, c_size, black, c_format);
		const std::unique_ptr<RHI::Texture> samples = multisampled ?
			device.CreateRenderTexture(c_size, c_size, c_format, sampleCount, black, "Test multisampled texture") : nullptr;
		RHI::Texture& scene = multisampled ? *samples : *target.Texture;
		const std::unique_ptr<RHI::DepthBuffer> depthBuffer = device.CreateDepthBuffer(c_size, c_size, RHI::Format::D32Float, sampleCount,
			"Test depth buffer");
		const std::array<std::byte, c_bytesPerPixel> white = { std::byte{ 255 }, std::byte{ 255 }, std::byte{ 255 }, std::byte{ 255 } };
		const std::unique_ptr<RHI::SampledTexture> texture = device.CreateTextureArray(1, 1, 1, 1, RHI::Format::R8G8B8A8Unorm, white, "Test white texture");
		RHI::GraphicsPipelineDesc desc = { {}, std::as_bytes(std::span(g_SpriteMeshShader)), std::as_bytes(std::span(g_SpritePixelShader)),
			c_format, RHI::Format::D32Float, RHI::BlendMode::None, RHI::DepthMode::TestAndWrite, RHI::CullMode::None };
		desc.SampleCount = sampleCount;
		const std::unique_ptr<RHI::GraphicsPipeline> shapePipeline = device.CreateGraphicsPipeline(desc, "Test shape pipeline");
		const std::unique_ptr<RHI::GraphicsPipeline> resolvePipeline = CreateResolvePipeline(device, c_format);
		desc.DepthFormat = std::nullopt;
		desc.Depth = RHI::DepthMode::Off;
		desc.SampleCount = 1;
		const std::unique_ptr<RHI::GraphicsPipeline> cornerPipeline = device.CreateGraphicsPipeline(desc, "Test pipeline without depth");

		SpriteDrawConstants constants =
		{
			// Leaves out the corner at the top left.
			.transform = { { 0.9f, 0.5f, 0.0f, -0.7f }, { -0.3f, -1.2f, 0.0f, 0.75f }, { 0.0f, 0.0f, 0.0f, 0.5f }, { 0.0f, 0.0f, 0.0f, 1.0f } },
			.uvRect = { 0.0f, 0.0f, 1.0f, 1.0f },
			.color = { 1.0f, 1.0f, 1.0f, 1.0f },
			.texture = texture->GetBindlessIndex(),
			.textureSampler = RHI::c_pointClampSampler,
		};
		RHI::CommandList& commandList = device.BeginFrame();
		commandList.TextureBarrier(scene, RHI::TextureState::Undefined, RHI::TextureState::RenderTarget);
		commandList.TextureBarrier(*depthBuffer, RHI::TextureState::Undefined, RHI::TextureState::DepthWrite);
		commandList.BeginRendering(scene, black, *depthBuffer);
		commandList.SetViewport({ 0.0f, 0.0f, static_cast<float>(c_size), static_cast<float>(c_size) });
		commandList.SetScissorRect({ 0, 0, c_size, c_size });
		commandList.SetPipeline(*shapePipeline);
		commandList.SetDrawConstants(std::as_bytes(std::span(&constants, 1)));
		commandList.DispatchMesh(1);
		commandList.EndRendering();
		if (multisampled)
		{
			commandList.TextureBarrier(*samples, RHI::TextureState::RenderTarget, RHI::TextureState::PixelShaderRead);
			commandList.TextureBarrier(*target.Texture, RHI::TextureState::Undefined, RHI::TextureState::RenderTarget);
			commandList.BeginRendering(*target.Texture);
			DrawResolve(commandList, *resolvePipeline, *samples);
			commandList.EndRendering();
		}
		commandList.BeginRendering(*target.Texture);
		commandList.SetScissorRect({ 0, 0, c_cornerSize, c_cornerSize });
		commandList.SetPipeline(*cornerPipeline);
		constants.transform[0][0] = 2.0f;
		constants.transform[0][1] = 0.0f;
		constants.transform[0][3] = -1.0f;
		constants.transform[1][0] = 0.0f;
		constants.transform[1][1] = -2.0f;
		constants.transform[1][3] = 1.0f;
		std::fill_n(constants.color, 3, 0.5f);
		commandList.SetDrawConstants(std::as_bytes(std::span(&constants, 1)));
		commandList.DispatchMesh(1);
		commandList.EndRendering();
		commandList.TextureBarrier(*target.Texture, RHI::TextureState::RenderTarget, RHI::TextureState::Present);
		device.SubmitFrame();

		const std::vector<std::byte> pixels = ReadTexture(native, *target.Resource.Get());
		const auto isGray = [&](size_t pixel, int value)
		{
			return std::all_of(pixels.begin() + pixel * c_bytesPerPixel, pixels.begin() + pixel * c_bytesPerPixel + 3,
				[&](std::byte channel) { return std::abs(static_cast<int>(channel) - value) <= c_tolerance; });
		};
		size_t blacks = 0;
		size_t whites = 0;
		std::array<size_t, c_partial.size()> partials = {};
		size_t others = 0;
		bool corner = true;
		for (size_t pixel = 0; pixel < size_t{ c_size } * c_size; pixel++)
		{
			if (pixel % c_size < c_cornerSize && pixel / c_size < c_cornerSize)
			{
				corner = corner && isGray(pixel, c_half);
				continue;
			}
			const auto partial = std::ranges::find_if(c_partial, [&](uint8_t value) { return isGray(pixel, value); });
			if (partial != c_partial.end())
			{
				partials[partial - c_partial.begin()]++;
			}
			else
			{
				(isGray(pixel, 0) ? blacks : isGray(pixel, c_opaque) ? whites : others)++;
			}
		}
		Check(corner, "a draw without a depth buffer covers its corner");
		Check(blacks > 0 && whites > 0 && others == 0 && std::ranges::all_of(partials, [&](size_t count) { return (count > 0) == multisampled; }),
			std::format("with {} samples the shape has {} black, {} white and {}, {} and {} pixels of 1/4, 1/2 and 3/4 in linear color, and {} others",
				sampleCount, blacks, whites, partials[0], partials[1], partials[2], others).c_str());
	}

	// Draws depths into a depth buffer with several samples, then one quad that tests against them without writing while its pixel
	// shader reads the samples. The first two pixels have one depth each, the others two, half of the samples each.
	void TestMultisampledDepthRead(RHI::Device& device)
	{
		constexpr uint32_t c_width = 4;
		constexpr uint32_t c_height = 1;
		constexpr float c_drawDepth = 0.5f;
		// The depths of the samples on the left and on the right half of each pixel.
		constexpr std::array<std::array<float, 2>, c_width> c_sceneDepths = { { { 0.25f, 0.25f }, { 0.75f, 0.75f }, { 0.25f, 0.75f }, { 0.75f, 0.875f } } };
		// The blue of the depths where they hide the quad, and the smallest and the largest depth of the pixel where the quad shows.
		constexpr std::array<uint8_t, c_width * c_bytesPerPixel> c_expected = { 0, 0, 255, 255, 191, 191, 0, 255, 32, 96, 128, 255, 191, 223, 0, 255 };

		RHI::D3D12Device& native = static_cast<RHI::D3D12Device&>(device);
		const RHI::Color clearColor = { 0.0f, 0.0f, 0.0f, 0.0f };
		const TestRenderTarget target = CreateRenderTarget(native, c_width, c_height, clearColor);
		const std::unique_ptr<RHI::Texture> samples = device.CreateRenderTexture(c_width, c_height, c_testTargetFormat, RHI::c_multisampleCount,
			clearColor, "Test multisampled texture");
		const std::unique_ptr<RHI::DepthBuffer> depthBuffer = device.CreateDepthBuffer(c_width, c_height, RHI::Format::D32Float,
			RHI::c_multisampleCount, "Test multisampled depth buffer");
		const std::array<std::byte, c_bytesPerPixel> white = { std::byte{ 255 }, std::byte{ 255 }, std::byte{ 255 }, std::byte{ 255 } };
		const std::unique_ptr<RHI::SampledTexture> texture = device.CreateTextureArray(1, 1, 1, 1, RHI::Format::R8G8B8A8Unorm, white, "Test white texture");
		RHI::GraphicsPipelineDesc desc = { {}, std::as_bytes(std::span(g_SpriteMeshShader)), std::as_bytes(std::span(g_SpritePixelShader)),
			c_testTargetFormat, RHI::Format::D32Float, RHI::BlendMode::None, RHI::DepthMode::TestAndWrite, RHI::CullMode::None };
		desc.SampleCount = RHI::c_multisampleCount;
		const std::unique_ptr<RHI::GraphicsPipeline> opaquePipeline = device.CreateGraphicsPipeline(desc, "Test opaque pipeline");
		desc.PixelShader = std::as_bytes(std::span(g_MultisampledDepthReadPixelShader));
		desc.Depth = RHI::DepthMode::TestOnly;
		const std::unique_ptr<RHI::GraphicsPipeline> readPipeline = device.CreateGraphicsPipeline(desc, "Test depth read pipeline");
		const std::unique_ptr<RHI::GraphicsPipeline> resolvePipeline = CreateResolvePipeline(device, c_testTargetFormat);

		RHI::CommandList& commandList = device.BeginFrame();
		commandList.TextureBarrier(*samples, RHI::TextureState::Undefined, RHI::TextureState::RenderTarget);
		commandList.TextureBarrier(*depthBuffer, RHI::TextureState::Undefined, RHI::TextureState::DepthWrite);
		commandList.BeginRendering(*samples, clearColor, *depthBuffer);
		commandList.SetViewport({ 0.0f, 0.0f, static_cast<float>(c_width), static_cast<float>(c_height) });
		commandList.SetScissorRect({ 0, 0, c_width, c_height });
		commandList.SetPipeline(*opaquePipeline);
		constexpr uint32_t c_halves = 2 * c_width;
		for (uint32_t half = 0; half < c_halves; half++)
		{
			constexpr float c_halfWidth = 2.0f / c_halves;
			const SpriteDrawConstants constants =
			{
				.transform = { { c_halfWidth, 0.0f, 0.0f, half * c_halfWidth - 1.0f }, { 0.0f, -2.0f, 0.0f, 1.0f },
					{ 0.0f, 0.0f, 0.0f, c_sceneDepths[half / 2][half % 2] }, { 0.0f, 0.0f, 0.0f, 1.0f } },
				.uvRect = { 0.0f, 0.0f, 1.0f, 1.0f },
				.color = { 0.0f, 0.0f, 1.0f, 1.0f },
				.texture = texture->GetBindlessIndex(),
				.textureSampler = RHI::c_pointClampSampler,
			};
			commandList.SetDrawConstants(std::as_bytes(std::span(&constants, 1)));
			commandList.DispatchMesh(1);
		}
		commandList.EndRendering();

		commandList.TextureBarrier(*depthBuffer, RHI::TextureState::DepthWrite, RHI::TextureState::DepthRead);
		commandList.BeginRendering(*samples, *depthBuffer);
		commandList.SetPipeline(*readPipeline);
		const DepthReadDrawConstants constants =
		{
			.transform = { { 2.0f, 0.0f, 0.0f, -1.0f }, { 0.0f, -2.0f, 0.0f, 1.0f }, { 0.0f, 0.0f, 0.0f, c_drawDepth }, { 0.0f, 0.0f, 0.0f, 1.0f } },
			.uvRect = { 0.0f, 0.0f, 1.0f, 1.0f },
			.depthBuffer = depthBuffer->GetBindlessIndex(),
		};
		commandList.SetDrawConstants(std::as_bytes(std::span(&constants, 1)));
		commandList.DispatchMesh(1);
		commandList.EndRendering();

		commandList.TextureBarrier(*samples, RHI::TextureState::RenderTarget, RHI::TextureState::PixelShaderRead);
		commandList.TextureBarrier(*target.Texture, RHI::TextureState::Undefined, RHI::TextureState::RenderTarget);
		commandList.BeginRendering(*target.Texture);
		DrawResolve(commandList, *resolvePipeline, *samples);
		commandList.EndRendering();
		commandList.TextureBarrier(*target.Texture, RHI::TextureState::RenderTarget, RHI::TextureState::Present);
		device.SubmitFrame();
		Check(PixelsAre(ReadTexture(native, *target.Resource.Get()), c_expected),
			"draws test the samples of a read only depth buffer while their pixel shader reads all of them");
	}

	// Barriers, dispatches and BeginRendering throw between BeginRendering and EndRendering and work outside, and the frame still
	// finishes. A frame that ends between them leaves nothing to the next frame.
	void TestRenderingScope(RHI::Device& device)
	{
		constexpr uint32_t c_size = 4;
		RHI::D3D12Device& native = static_cast<RHI::D3D12Device&>(device);
		const RHI::Color clearColor = { 0.0f, 0.0f, 0.0f, 0.0f };
		const TestRenderTarget target = CreateRenderTarget(native, c_size, c_size, clearColor);
		const std::unique_ptr<RHI::DepthBuffer> depthBuffer = device.CreateDepthBuffer(c_size, c_size, RHI::Format::D32Float, 1, "Test depth buffer");
		const std::unique_ptr<RHI::DepthTexture> depthTexture = device.CreateDepthTexture(c_size, c_size, 1, RHI::Format::D32Float,
			"Test depth texture");
		const std::unique_ptr<RHI::WritableBuffer> buffer = device.CreateWritableBuffer(sizeof(uint32_t), 1, {}, "Test writable buffer");
		const std::unique_ptr<RHI::ComputePipeline> pipeline = CreateReverseAddPipeline(device);

		RHI::CommandList& commandList = device.BeginFrame();
		CheckThrows<std::invalid_argument>([&] { commandList.EndRendering(); }, "an EndRendering without a BeginRendering throws");
		commandList.TextureBarrier(*target.Texture, RHI::TextureState::Undefined, RHI::TextureState::RenderTarget);
		commandList.TextureBarrier(*depthBuffer, RHI::TextureState::Undefined, RHI::TextureState::DepthWrite);
		commandList.TextureBarrier(*depthTexture, RHI::TextureState::Undefined, RHI::TextureState::DepthWrite);
		commandList.BeginRendering(*target.Texture, clearColor, *depthBuffer);
		CheckThrows<std::invalid_argument>([&] { commandList.TextureBarrier(*target.Texture, RHI::TextureState::RenderTarget, RHI::TextureState::Present); },
			"a texture barrier between BeginRendering and EndRendering throws");
		CheckThrows<std::invalid_argument>([&] { commandList.TextureBarrier(*depthBuffer, RHI::TextureState::DepthWrite, RHI::TextureState::DepthRead); },
			"a depth buffer barrier between BeginRendering and EndRendering throws");
		CheckThrows<std::invalid_argument>([&] { commandList.TextureBarrier(*depthTexture, RHI::TextureState::DepthWrite,
			RHI::TextureState::PixelShaderRead); }, "a depth texture barrier between BeginRendering and EndRendering throws");
		CheckThrows<std::invalid_argument>([&] { commandList.BufferBarrier(*buffer, RHI::BufferState::ComputeReadWrite, RHI::BufferState::ShaderRead); },
			"a buffer barrier between BeginRendering and EndRendering throws");
		CheckThrows<std::invalid_argument>([&] { commandList.Dispatch(1, 1, 1); }, "a dispatch between BeginRendering and EndRendering throws");
		CheckThrows<std::invalid_argument>([&] { commandList.BeginRendering(*target.Texture, clearColor, *depthBuffer); },
			"a clearing BeginRendering between BeginRendering and EndRendering throws");
		CheckThrows<std::invalid_argument>([&] { commandList.BeginRendering(*target.Texture, *depthBuffer); },
			"a read only BeginRendering between BeginRendering and EndRendering throws");
		CheckThrows<std::invalid_argument>([&] { commandList.BeginRendering(*target.Texture); },
			"a BeginRendering without depth between BeginRendering and EndRendering throws");
		CheckThrows<std::invalid_argument>([&] { commandList.BeginRendering(*depthTexture, 0); },
			"a depth texture BeginRendering between BeginRendering and EndRendering throws");
		commandList.EndRendering();
		CheckThrows<std::invalid_argument>([&] { commandList.EndRendering(); }, "a second EndRendering throws");

		commandList.SetPipeline(*pipeline);
		ReverseAdd(commandList, buffer->GetWritableIndex(), true, buffer->GetWritableIndex(), 1, 1);
		commandList.BufferBarrier(*buffer, RHI::BufferState::ComputeReadWrite, RHI::BufferState::ShaderRead);
		commandList.BeginRendering(*depthTexture, 0);
		commandList.EndRendering();
		commandList.TextureBarrier(*depthTexture, RHI::TextureState::DepthWrite, RHI::TextureState::PixelShaderRead);
		commandList.TextureBarrier(*depthBuffer, RHI::TextureState::DepthWrite, RHI::TextureState::DepthRead);
		commandList.BeginRendering(*target.Texture, *depthBuffer);
		commandList.EndRendering();
		commandList.TextureBarrier(*depthBuffer, RHI::TextureState::DepthRead, RHI::TextureState::DepthWrite);
		commandList.BeginRendering(*target.Texture, clearColor, *depthBuffer);
		CheckThrows<std::invalid_argument>([&] { device.SubmitFrame(); }, "SubmitFrame between BeginRendering and EndRendering throws");
		// The debug layer reports a list that the failed SubmitFrame closed and this one closes again.
		commandList.EndRendering();
		device.SubmitFrame();
		Check(!device.IsLost(), "a frame submits after the SubmitFrame that threw between BeginRendering and EndRendering");

		RHI::CommandList& nextList = device.BeginFrame();
		nextList.BeginRendering(*target.Texture, clearColor, *depthBuffer);
		nextList.EndRendering();
		nextList.TextureBarrier(*target.Texture, RHI::TextureState::RenderTarget, RHI::TextureState::Present);
		device.SubmitFrame();
		// The test render target is released at once, not after the GPU.
		device.WaitForGpu();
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

	// A particle and an entry of a sort list as the particle shaders keep them (Particle.hlsli).
	struct GpuParticle
	{
		float position[3];
		float age;
		float velocity[3];
		float lifetime;
	};

	struct GpuSortEntry
	{
		float depth;
		uint32_t particle;
	};

	template <typename T>
	std::vector<T> ReadElements(RHI::D3D12Device& device, RHI::WritableBuffer& buffer)
	{
		const std::vector<uint32_t> words = ReadBuffer(device, NativeResource(buffer));
		std::vector<T> elements(words.size() * sizeof(uint32_t) / sizeof(T));
		std::memcpy(elements.data(), words.data(), elements.size() * sizeof(T));
		return elements;
	}

	// Without a depth bias, the shadow depths of the tests are those of the quads.
	CustomEngine::ParticlePipelines CreateParticlePipelines(RHI::Device& device)
	{
		constexpr RHI::DepthBias c_noBias = {};
		return CustomEngine::ParticlePipelines(device, { std::as_bytes(std::span(g_ParticleSpawnComputeShader)),
			std::as_bytes(std::span(g_ParticleSimulateComputeShader)), std::as_bytes(std::span(g_ParticleSortKeysComputeShader)),
			std::as_bytes(std::span(g_ParticleSortStepComputeShader)), std::as_bytes(std::span(g_ParticleMeshShader)),
			std::as_bytes(std::span(g_ParticlePixelShader)), std::as_bytes(std::span(g_ParticleShadowPixelShader)) }, c_testTargetFormat,
			RHI::Format::D32Float, 1, RHI::Format::D32Float, c_noBias);
	}

	// Particles that spawn at the emitter and do not move or fall, which the tests change.
	std::shared_ptr<Particles::ParticleEffect> TestEffect(uint32_t maxParticles, Particles::Blend blend)
	{
		auto effect = std::make_shared<Particles::ParticleEffect>();
		effect->maxParticles = maxParticles;
		effect->shape = Particles::EmitterShape::Box;
		effect->boxSize = { 0.0f, 0.0f, 0.0f };
		effect->duration = 1.0f;
		effect->lifetime = { 1.0f, 1.0f };
		effect->speed = { 0.0f, 0.0f };
		effect->gravity = 0.0f;
		effect->blend = blend;
		effect->sheetColumns = 1;
		effect->sheetRows = 1;
		effect->animation = Particles::SheetAnimation::Off;
		return effect;
	}

	constexpr uint32_t c_particleSeed = 12345;
	const Math::Matrix4x4 c_noTransform = Math::Translation({ 0.0f, 0.0f, 0.0f });
	constexpr Math::Vector3 c_cameraPosition = { 0.0f, 0.0f, 0.0f };
	constexpr Math::Vector3 c_cameraForward = { 0.0f, 0.0f, -1.0f };

	// Moves the particles of the instance in a frame of its own.
	void UpdateParticles(RHI::Device& device, CustomEngine::ParticleInstance& instance, const CustomEngine::ParticlePipelines& pipelines,
		const RHI::Buffer& lifetimeSamples, const Particles::SpawnStep& spawn, float deltaSeconds, const Math::Matrix4x4& emitter,
		uint32_t seed = c_particleSeed)
	{
		RHI::CommandList& commandList = device.BeginFrame();
		instance.Update(commandList, pipelines, { spawn, deltaSeconds, seed, emitter, c_cameraPosition, c_cameraForward }, lifetimeSamples);
		device.SubmitFrame();
	}

	std::unique_ptr<RHI::Buffer> TestLifetimeSamples(RHI::Device& device, const Particles::ParticleEffect& effect)
	{
		return CustomEngine::CreateLifetimeBuffer(device, effect, "Test lifetime samples");
	}

	bool Near(float actual, float expected)
	{
		constexpr float c_tolerance = 1e-4f;
		return std::abs(actual - expected) <= c_tolerance;
	}

	// Spawns and moves particles over frames, the last of which overwrites the oldest slots of the full ring, and compares them with
	// the same steps on the CPU: the emitter turns and moves where they spawn, gravity bends their way, and dead ones keep still.
	void TestParticleSimulation(RHI::Device& device, const CustomEngine::ParticlePipelines& pipelines)
	{
		constexpr uint32_t c_capacity = 8;
		const std::shared_ptr<Particles::ParticleEffect> effect = TestEffect(c_capacity, Particles::Blend::Additive);
		effect->speed = { 2.0f, 2.0f };
		effect->gravity = 0.5f;
		CustomEngine::ParticleInstance instance(device, effect, "Test particles", {});
		const std::unique_ptr<RHI::Buffer> samples = TestLifetimeSamples(device, *effect);

		// Turns +y to -x, at (1, 2, 3).
		const Math::Matrix4x4 emitter = { {
			{ 0.0f, 1.0f, 0.0f, 0.0f },
			{ -1.0f, 0.0f, 0.0f, 0.0f },
			{ 0.0f, 0.0f, 1.0f, 0.0f },
			{ 1.0f, 2.0f, 3.0f, 1.0f } } };
		const GpuParticle spawned = { { 1.0f, 2.0f, 3.0f }, 0.0f, { -2.0f, 0.0f, 0.0f }, 1.0f };
		struct Step
		{
			Particles::SpawnStep spawn;
			float seconds;
		};
		constexpr Step c_steps[] = { { { 0, 3, 0 }, 0.25f }, { { 3, 2, 3 }, 0.5f }, { { 5, 0, 5 }, 0.25f }, { { 5, 5, 5 }, 0.25f } };
		const float gravity = effect->gravity * Particles::c_standardGravity;
		std::array<GpuParticle, c_capacity> expected = {};
		for (const Step& step : c_steps)
		{
			UpdateParticles(device, instance, pipelines, *samples, step.spawn, step.seconds, emitter);
			for (uint32_t i = 0; i < step.spawn.count; i++)
			{
				expected[(step.spawn.first + i) % c_capacity] = spawned;
			}
			for (GpuParticle& particle : expected)
			{
				if (particle.age < particle.lifetime)
				{
					particle.velocity[1] += gravity * step.seconds;
					for (int axis = 0; axis < 3; axis++)
					{
						particle.position[axis] += particle.velocity[axis] * step.seconds;
					}
					particle.age += step.seconds;
				}
			}
		}

		const std::vector<GpuParticle> particles = ReadElements<GpuParticle>(static_cast<RHI::D3D12Device&>(device), instance.GetParticles());
		bool same = particles.size() == c_capacity;
		for (uint32_t slot = 0; same && slot < c_capacity; slot++)
		{
			const GpuParticle& actual = particles[slot];
			const GpuParticle& wanted = expected[slot];
			same = Near(actual.age, wanted.age) && Near(actual.lifetime, wanted.lifetime);
			for (int axis = 0; axis < 3; axis++)
			{
				same = same && Near(actual.position[axis], wanted.position[axis]) && Near(actual.velocity[axis], wanted.velocity[axis]);
			}
		}
		Check(same, "the particles on the GPU match the CPU after frames of spawning, moving and gravity");
		Check(particles.size() == c_capacity && particles[0].age == 0.25f && particles[1].age == 0.25f && particles[2].age == 1.0f,
			"a spawn past the last slot overwrites the oldest particles, and a dead particle keeps its age");
	}

	bool Near(const float (&actual)[3], const Math::Vector3& expected)
	{
		return Near(actual[0], expected.x) && Near(actual[1], expected.y) && Near(actual[2], expected.z);
	}

	// Where particle i of the `count` of a step spawns when the emitter moved to the position in the step.
	Math::Vector3 AlongPath(const Math::Vector3& position, const Math::Vector3& move, uint32_t i, uint32_t count)
	{
		return position + move * (static_cast<float>(i + 1) / static_cast<float>(count) - 1.0f);
	}

	// The particles of a step spawn evenly along the way of the emitter, the last one where it is, and otherwise as without the way,
	// under a world matrix that scales, turns and moves them.
	void TestParticleSpawnPath(RHI::Device& device, const CustomEngine::ParticlePipelines& pipelines)
	{
		RHI::D3D12Device& native = static_cast<RHI::D3D12Device&>(device);
		constexpr Math::Vector3 c_position = { 1.0f, 2.0f, 3.0f };
		constexpr Math::Vector3 c_move = { 4.0f, 0.5f, -2.0f };
		const auto spawn = [&](const std::shared_ptr<Particles::ParticleEffect>& effect, const Particles::SpawnStep& step, const Math::Matrix4x4& emitter,
			const Math::Vector3& move)
		{
			CustomEngine::ParticleInstance instance(device, effect, "Test particles along a path", {});
			const std::unique_ptr<RHI::Buffer> samples = TestLifetimeSamples(device, *effect);
			RHI::CommandList& commandList = device.BeginFrame();
			instance.Update(commandList, pipelines, { .spawn = step, .deltaSeconds = 0.0f, .seed = c_particleSeed, .emitter = emitter,
				.cameraPosition = c_cameraPosition, .cameraForward = c_cameraForward, .emitterMove = move }, *samples);
			device.SubmitFrame();
			return ReadElements<GpuParticle>(native, instance.GetParticles());
		};

		constexpr uint32_t c_capacity = 8;
		const std::shared_ptr<Particles::ParticleEffect> point = TestEffect(c_capacity, Particles::Blend::Additive);
		point->shape = Particles::EmitterShape::Point;
		point->radius = 0.0f;
		constexpr Particles::SpawnStep c_wrapping = { 6, 4, 0 };	// Into the last two slots and the first two.
		const std::vector<GpuParticle> several = spawn(point, c_wrapping, Math::Translation(c_position), c_move);
		bool even = several.size() == c_capacity;
		for (uint32_t i = 0; even && i < c_wrapping.count; i++)
		{
			even = Near(several[(c_wrapping.first + i) % c_capacity].position, AlongPath(c_position, c_move, i, c_wrapping.count));
		}
		Check(even, "the particles of a step spawn evenly along the way of the emitter");
		Check(several.size() == c_capacity && Near(several[1].position, c_position), "the last particle of a step spawns where the emitter is");
		const std::vector<GpuParticle> one = spawn(point, { 0, 1, 0 }, Math::Translation(c_position), c_move);
		Check(one.size() == c_capacity && Near(one[0].position, c_position), "the only particle of a step spawns where the emitter is");

		constexpr uint32_t c_count = 200;	// More than a group of threads.
		constexpr float c_speed = 2.0f;
		const std::shared_ptr<Particles::ParticleEffect> box = TestEffect(c_count, Particles::Blend::Additive);
		box->boxSize = { 1.0f, 2.0f, 3.0f };
		box->lifetime = { 1.0f, 3.0f };
		box->speed = { c_speed, c_speed };
		const Math::Matrix4x4 emitter = Math::Scaling({ 2.0f, 0.5f, 1.5f }) * Math::RotationX(0.7f) * Math::RotationZ(0.4f) * Math::Translation(c_position);
		const std::vector<GpuParticle> local = spawn(box, { 0, c_count, 0 }, c_noTransform, {});
		const std::vector<GpuParticle> still = spawn(box, { 0, c_count, 0 }, emitter, {});
		const std::vector<GpuParticle> moved = spawn(box, { 0, c_count, 0 }, emitter, c_move);
		const Math::Vector3 velocity = Math::Normalize(Math::TransformDirection({ 0.0f, 1.0f, 0.0f }, emitter)) * c_speed;	// A box sends them up.
		bool transformed = local.size() == c_count && still.size() == c_count && moved.size() == c_count;
		bool along = transformed;
		bool same = transformed;
		for (uint32_t i = 0; transformed && along && same && i < c_count; i++)
		{
			const float* const p = local[i].position;
			const Math::Vector3 world = Math::TransformPoint({ p[0], p[1], p[2] }, emitter);
			transformed = Near(still[i].position, world) && Near(still[i].velocity, velocity);
			along = Near(moved[i].position, AlongPath(world, c_move, i, c_count));
			same = std::ranges::equal(moved[i].velocity, still[i].velocity) && moved[i].age == still[i].age && moved[i].lifetime == still[i].lifetime;
		}
		Check(transformed, "the world matrix of the emitter scales, turns and moves the particles that spawn");
		Check(along, "particles spread over the shape of the emitter spawn along its way");
		Check(same, "the way of the emitter leaves the velocities, ages and lifetimes of the particles");
	}

	float Length(const float vector[3])
	{
		return std::sqrt(vector[0] * vector[0] + vector[1] * vector[1] + vector[2] * vector[2]);
	}

	// Spawns many particles of each shape with random lifetimes and speeds, which stay in their ranges and spread over them, and
	// the same slots, sequence numbers and seed give the same particles.
	void TestParticleRandomRanges(RHI::Device& device, const CustomEngine::ParticlePipelines& pipelines)
	{
		constexpr uint32_t c_count = 1000;	// More than a group of threads.
		constexpr float c_lifetimeMin = 1.0f;
		constexpr float c_lifetimeMax = 3.0f;
		constexpr float c_speedMin = 0.5f;
		constexpr float c_speedMax = 2.0f;
		constexpr float c_radius = 2.0f;
		constexpr float c_coneDegrees = 30.0f;
		constexpr float c_spread = 0.1f;	// 1000 even values leave no tenth of a range empty.
		constexpr float c_tolerance = 1e-5f;
		RHI::D3D12Device& native = static_cast<RHI::D3D12Device&>(device);

		const Particles::EmitterShape shapes[] = { Particles::EmitterShape::Point, Particles::EmitterShape::Sphere, Particles::EmitterShape::Cone,
			Particles::EmitterShape::Box };
		const Math::Vector3 boxSize = { 1.0f, 2.0f, 3.0f };
		const float coneCos = std::cos(c_coneDegrees * std::numbers::pi_v<float> / 180.0f);
		for (const Particles::EmitterShape shape : shapes)
		{
			const std::shared_ptr<Particles::ParticleEffect> effect = TestEffect(c_count, Particles::Blend::Additive);
			effect->shape = shape;
			effect->radius = shape == Particles::EmitterShape::Point ? 0.0f : c_radius;
			effect->coneAngle = c_coneDegrees * std::numbers::pi_v<float> / 180.0f;
			effect->boxSize = boxSize;
			effect->lifetime = { c_lifetimeMin, c_lifetimeMax };
			effect->speed = { c_speedMin, c_speedMax };
			CustomEngine::ParticleInstance instance(device, effect, "Test random particles", {});
			const std::unique_ptr<RHI::Buffer> samples = TestLifetimeSamples(device, *effect);
			UpdateParticles(device, instance, pipelines, *samples, { 0, c_count, 0 }, 0.0f, c_noTransform);
			const std::vector<GpuParticle> particles = ReadElements<GpuParticle>(native, instance.GetParticles());

			bool ranges = particles.size() == c_count;
			bool where = ranges;
			float leastLifetime = c_lifetimeMax;
			float mostLifetime = c_lifetimeMin;
			float leastSpeed = c_speedMax;
			float mostSpeed = c_speedMin;
			for (const GpuParticle& particle : particles)
			{
				const float speed = Length(particle.velocity);
				ranges = ranges && particle.lifetime >= c_lifetimeMin && particle.lifetime <= c_lifetimeMax && speed >= c_speedMin - c_tolerance &&
					speed <= c_speedMax + c_tolerance;
				leastLifetime = std::min(leastLifetime, particle.lifetime);
				mostLifetime = std::max(mostLifetime, particle.lifetime);
				leastSpeed = std::min(leastSpeed, speed);
				mostSpeed = std::max(mostSpeed, speed);
				const float* const p = particle.position;
				switch (shape)
				{
				case Particles::EmitterShape::Point:
					where = where && Length(p) == 0.0f;
					break;
				case Particles::EmitterShape::Sphere:
					where = where && Length(p) <= c_radius + c_tolerance;
					break;
				case Particles::EmitterShape::Cone:
					where = where && p[1] == 0.0f && std::sqrt(p[0] * p[0] + p[2] * p[2]) <= c_radius + c_tolerance &&
						particle.velocity[1] / speed >= coneCos - c_tolerance;
					break;
				case Particles::EmitterShape::Box:
					where = where && std::abs(p[0]) <= boxSize.x / 2 && std::abs(p[1]) <= boxSize.y / 2 && std::abs(p[2]) <= boxSize.z / 2 &&
						particle.velocity[0] == 0.0f && particle.velocity[2] == 0.0f && particle.velocity[1] > 0.0f;
					break;
				}
			}
			Check(ranges, "random lifetimes and speeds stay in their ranges");
			Check(leastLifetime < c_lifetimeMin + c_spread * (c_lifetimeMax - c_lifetimeMin) &&
				mostLifetime > c_lifetimeMax - c_spread * (c_lifetimeMax - c_lifetimeMin) && leastSpeed < c_speedMin + c_spread * (c_speedMax - c_speedMin) &&
				mostSpeed > c_speedMax - c_spread * (c_speedMax - c_speedMin), "random lifetimes and speeds spread over their ranges");
			Check(where, "particles spawn in the shape of the emitter, a cone and a box sending them within the cone and up");

			if (shape == Particles::EmitterShape::Sphere)
			{
				CustomEngine::ParticleInstance same(device, effect, "Test same random particles", {});
				CustomEngine::ParticleInstance other(device, effect, "Test other random particles", {});
				UpdateParticles(device, same, pipelines, *samples, { 0, c_count, 0 }, 0.0f, c_noTransform);
				UpdateParticles(device, other, pipelines, *samples, { 0, c_count, 0 }, 0.0f, c_noTransform, c_particleSeed + 1);
				const std::vector<uint32_t> first = ReadBuffer(native, NativeResource(instance.GetParticles()));
				Check(ReadBuffer(native, NativeResource(same.GetParticles())) == first, "the same seed gives the same particles");
				Check(ReadBuffer(native, NativeResource(other.GetParticles())) != first, "another seed gives other particles");
			}
		}
	}

	// Sorts a few particles at known depths, and many random ones that move in the frame, far to near with the dead ones and the
	// entries past the ring last.
	void TestParticleSort(RHI::Device& device, const CustomEngine::ParticlePipelines& pipelines)
	{
		RHI::D3D12Device& native = static_cast<RHI::D3D12Device&>(device);
		constexpr float c_lifetime = 10.0f;
		constexpr float c_deadDepth = -std::numeric_limits<float>::max();
		{
			constexpr uint32_t c_capacity = 6;	// Sorted in a list of 8.
			constexpr std::array<float, 5> c_depths = { 3.0f, 1.0f, 5.0f, 2.0f, 4.0f };
			constexpr std::array<uint32_t, 5> c_farToNear = { 2, 4, 0, 3, 1 };
			const std::shared_ptr<Particles::ParticleEffect> effect = TestEffect(c_capacity, Particles::Blend::Translucent);
			effect->lifetime = { c_lifetime, c_lifetime };
			CustomEngine::ParticleInstance instance(device, effect, "Test sorted particles", {});
			const std::unique_ptr<RHI::Buffer> samples = TestLifetimeSamples(device, *effect);
			Check(instance.GetSortList() != nullptr, "a translucent effect has a sort list");
			for (uint32_t i = 0; i < c_depths.size(); i++)
			{
				UpdateParticles(device, instance, pipelines, *samples, { i, 1, i }, 0.0f, Math::Translation({ 0.5f * i, 0.0f, -c_depths[i] }));
			}
			const std::vector<GpuSortEntry> entries = ReadElements<GpuSortEntry>(native, *instance.GetSortList());
			bool sorted = entries.size() == 8;
			for (size_t i = 0; sorted && i < c_farToNear.size(); i++)
			{
				sorted = entries[i].particle == c_farToNear[i] && entries[i].depth == c_depths[c_farToNear[i]];
			}
			std::set<uint32_t> last;
			for (size_t i = c_farToNear.size(); sorted && i < entries.size(); i++)
			{
				sorted = entries[i].depth == c_deadDepth;
				last.insert(entries[i].particle);
			}
			Check(sorted && last == std::set<uint32_t>{ 5, 6, 7 }, "particles sort far to near, then the dead slot and the entries past the ring");
		}
		{
			// Enough moving particles that sort keys taken while the simulation still writes would show.
			constexpr uint32_t c_capacity = 60000;	// Sorted in a list of 65536.
			constexpr uint32_t c_living = 50000;
			constexpr uint32_t c_sortSize = 65536;
			const std::shared_ptr<Particles::ParticleEffect> effect = TestEffect(c_capacity, Particles::Blend::Translucent);
			effect->shape = Particles::EmitterShape::Sphere;
			effect->radius = 10.0f;
			effect->speed = { 1.0f, 2.0f };
			effect->lifetime = { c_lifetime, c_lifetime };
			CustomEngine::ParticleInstance instance(device, effect, "Test many sorted particles", {});
			const std::unique_ptr<RHI::Buffer> samples = TestLifetimeSamples(device, *effect);
			UpdateParticles(device, instance, pipelines, *samples, { 0, c_living, 0 }, 1.0f, c_noTransform);
			const std::vector<GpuSortEntry> entries = ReadElements<GpuSortEntry>(native, *instance.GetSortList());
			const std::vector<GpuParticle> particles = ReadElements<GpuParticle>(native, instance.GetParticles());
			bool sorted = entries.size() == c_sortSize;
			std::vector<bool> seen(entries.size(), false);
			for (size_t i = 0; sorted && i < entries.size(); i++)
			{
				const GpuSortEntry& entry = entries[i];
				sorted = entry.particle < entries.size() && !seen[entry.particle] && (i == 0 || entries[i - 1].depth >= entry.depth);
				if (sorted)
				{
					seen[entry.particle] = true;
					// The camera looks along -z from the origin.
					sorted = i < c_living ? entry.particle < c_living && entry.depth == -particles[entry.particle].position[2] : entry.depth == c_deadDepth;
				}
			}
			Check(sorted, "many particles sort far to near by the depths to which they moved, each once, with the dead ones last");
		}
	}

	// Draws a translucent particle, sorted, in the first pixel and an additive one in the last, each a third into its life: the frame
	// of the sheet over the life and at a number of frames per second, times the color of the sample at that fraction of the life.
	// The dead particles of the rings draw nothing. The texture has the frames side by side in one slice or a slice for each frame,
	// whose one texel is at the same place of the data either way.
	void TestParticleDraw(RHI::Device& device, const CustomEngine::ParticlePipelines& pipelines, bool frameInSlice)
	{
		constexpr uint32_t c_width = 4;
		constexpr uint32_t c_height = 1;
		constexpr uint32_t c_columns = 4;
		constexpr uint32_t c_rows = 2;
		constexpr std::array<uint32_t, c_columns * c_rows> c_frameColors = { 0xFF0000FF, 0xFF00FF00, 0xFFFF0000, 0xFF00FFFF, 0xFFFF00FF,
			0xFFFFFF00, 0xFFFFFFFF, 0xFF000000 };	// Red in the lowest byte.
		constexpr float c_lifetime = 3.0f;
		constexpr float c_age = 1.0f;			// A third of the life: sample 21 of 64, frame 2 of 8 over the life.
		constexpr float c_framesPerSecond = 13.0f;	// Frame 13 % 8 = 5 at the age, in the second row.
		constexpr uint32_t c_lifeFrame = 2;
		constexpr uint32_t c_timeFrame = 5;
		constexpr float c_dimAlpha = 0.25f;		// Of the even samples; the odd ones have 1.
		constexpr float c_size = 0.5f;			// A quarter of the width of the clip space, which covers one pixel.

		const std::unique_ptr<RHI::SampledTexture> texture = device.CreateTextureArray(frameInSlice ? 1 : c_columns, frameInSlice ? 1 : c_rows,
			frameInSlice ? c_columns * c_rows : 1, 1, RHI::Format::R8G8B8A8Unorm, std::as_bytes(std::span(c_frameColors)), "Test particle sheet");
		const std::shared_ptr<Particles::ParticleEffect> overLife = TestEffect(4, Particles::Blend::Translucent);
		const std::shared_ptr<Particles::ParticleEffect> perSecond = TestEffect(4, Particles::Blend::Additive);
		for (Particles::ParticleEffect* effect : { overLife.get(), perSecond.get() })
		{
			effect->lifetime = { c_lifetime, c_lifetime };
			effect->sheetColumns = c_columns;
			effect->sheetRows = c_rows;
			for (uint32_t i = 0; i < Particles::c_lifetimeSamples; i++)
			{
				effect->lifetimeSamples[i] = { { 1.0f, 1.0f, 1.0f, i % 2 == 1 ? 1.0f : c_dimAlpha }, c_size };
			}
		}
		overLife->animation = Particles::SheetAnimation::OverLifetime;
		perSecond->animation = Particles::SheetAnimation::FramesPerSecond;
		perSecond->framesPerSecond = c_framesPerSecond;
		CustomEngine::ParticleInstance first(device, overLife, "Test particles over the life", {});
		CustomEngine::ParticleInstance last(device, perSecond, "Test particles per second", {});
		const std::unique_ptr<RHI::Buffer> overLifeSamples = CustomEngine::CreateLifetimeBuffer(device, *overLife, "Test lifetime samples");
		const std::unique_ptr<RHI::Buffer> perSecondSamples = CustomEngine::CreateLifetimeBuffer(device, *perSecond, "Test lifetime samples");

		RHI::D3D12Device& native = static_cast<RHI::D3D12Device&>(device);
		const RHI::Color clearColor = { 0.0f, 0.0f, 0.0f, 0.0f };
		const TestRenderTarget target = CreateRenderTarget(native, c_width, c_height, clearColor);
		const std::unique_ptr<RHI::DepthBuffer> depthBuffer = device.CreateDepthBuffer(c_width, c_height, RHI::Format::D32Float, 1, "Test depth buffer");
		// The clip space is the world: x from -1 to 1 across the pixels, depth 0.5.
		const CustomEngine::ParticleView view = { c_noTransform, { 1.0f, 0.0f, 0.0f }, { 0.0f, 1.0f, 0.0f }, nullptr, 0.0f, 0.0f };

		RHI::CommandList& commandList = device.BeginFrame();
		first.Update(commandList, pipelines, { { 0, 1, 0 }, c_age, c_particleSeed, Math::Translation({ -0.75f, 0.0f, 0.5f }), c_cameraPosition,
			c_cameraForward }, *overLifeSamples);
		last.Update(commandList, pipelines, { { 2, 1, 0 }, c_age, c_particleSeed, Math::Translation({ 0.75f, 0.0f, 0.5f }), c_cameraPosition,
			c_cameraForward }, *perSecondSamples);
		commandList.TextureBarrier(*target.Texture, RHI::TextureState::Undefined, RHI::TextureState::RenderTarget);
		commandList.TextureBarrier(*depthBuffer, RHI::TextureState::Undefined, RHI::TextureState::DepthWrite);
		commandList.BeginRendering(*target.Texture, clearColor, *depthBuffer);
		commandList.SetViewport({ 0.0f, 0.0f, static_cast<float>(c_width), static_cast<float>(c_height) });
		commandList.SetScissorRect({ 0, 0, c_width, c_height });
		first.Draw(commandList, pipelines, view, *overLifeSamples, *texture);
		last.Draw(commandList, pipelines, view, *perSecondSamples, *texture);
		commandList.EndRendering();
		commandList.TextureBarrier(*target.Texture, RHI::TextureState::RenderTarget, RHI::TextureState::Present);
		device.SubmitFrame();

		const std::array<uint8_t, c_bytesPerPixel> lifeColor = ColorBytes(c_frameColors[c_lifeFrame]);
		const std::array<uint8_t, c_bytesPerPixel> timeColor = ColorBytes(c_frameColors[c_timeFrame]);
		const std::vector<uint8_t> expected = {
			lifeColor[0], lifeColor[1], lifeColor[2], lifeColor[3],
			0, 0, 0, 0,
			0, 0, 0, 0,
			timeColor[0], timeColor[1], timeColor[2], 0 };	// An additive particle leaves the alpha of what is behind.
		Check(PixelsAre(ReadTexture(native, *target.Resource.Get()), expected),
			"particles draw the frame of the sheet over the life and per second times the color of their fraction of the life");
	}

	// A box of the colliders that particles bounce off, its axes those of the world turned by the angle about z.
	Physics::Shape TestBox(const Math::Vector3& center, const std::array<float, 3>& halfExtents, float angleZ)
	{
		return { Physics::ShapeType::Box, center, { Math::Vector3{ std::cos(angleZ), std::sin(angleZ), 0.0f },
			Math::Vector3{ -std::sin(angleZ), std::cos(angleZ), 0.0f }, Math::Vector3{ 0.0f, 0.0f, 1.0f } }, halfExtents, 0.0f };
	}

	Physics::Shape TestSphere(const Math::Vector3& center, float radius)
	{
		return { Physics::ShapeType::Sphere, center, { Math::Vector3{ 1.0f, 0.0f, 0.0f }, Math::Vector3{ 0.0f, 1.0f, 0.0f },
			Math::Vector3{ 0.0f, 0.0f, 1.0f } }, {}, radius };
	}

	// The distance from the point to the surface of the shape, negative inside it.
	float SurfaceDistance(const Physics::Shape& shape, const float (&point)[3])
	{
		const float offset[3] = { point[0] - shape.center.x, point[1] - shape.center.y, point[2] - shape.center.z };
		if (shape.type == Physics::ShapeType::Sphere)
		{
			return std::sqrt(offset[0] * offset[0] + offset[1] * offset[1] + offset[2] * offset[2]) - shape.radius;
		}
		float outsideSquared = 0.0f;
		float deepest = -std::numeric_limits<float>::max();
		for (size_t axis = 0; axis < shape.axes.size(); axis++)
		{
			const Math::Vector3& direction = shape.axes[axis];
			const float outside = std::abs(offset[0] * direction.x + offset[1] * direction.y + offset[2] * direction.z) - shape.halfExtents[axis];
			outsideSquared += std::max(outside, 0.0f) * std::max(outside, 0.0f);
			deepest = std::max(deepest, outside);
		}
		return deepest > 0.0f ? std::sqrt(outsideSquared) : deepest;
	}

	constexpr float c_fallSeconds = 1.0f / 60.0f;
	constexpr uint32_t c_fallFrames = 90;
	constexpr float c_fallRadius = 0.05f;	// Half the size of the falling particle.
	// Of positions and speeds after a bounce; the GPU leaves a particle at rest with a speed of about 1e-8 m/s.
	constexpr float c_fallTolerance = 1e-4f;

	// One particle that spawns at rest at the start, falls under standard gravity and bounces off the colliders over frames of
	// c_fallSeconds; returns the particle after each frame.
	std::vector<GpuParticle> Fall(RHI::Device& device, const CustomEngine::ParticlePipelines& pipelines, const Math::Vector3& start,
		std::span<const CustomEngine::FrameCollider> colliders, float restitution, float friction)
	{
		constexpr float c_lifetime = 100.0f;
		const std::shared_ptr<Particles::ParticleEffect> effect = TestEffect(1, Particles::Blend::Additive);
		effect->lifetime = { c_lifetime, c_lifetime };
		effect->gravity = 1.0f;
		effect->collision = true;
		effect->restitution = restitution;
		effect->friction = friction;
		for (Particles::LifetimeSample& sample : effect->lifetimeSamples)
		{
			sample = { { 1.0f, 1.0f, 1.0f, 1.0f }, 2.0f * c_fallRadius };
		}
		CustomEngine::ParticleInstance instance(device, effect, "Test falling particle", {});
		const std::unique_ptr<RHI::Buffer> samples = TestLifetimeSamples(device, *effect);

		RHI::D3D12Device& native = static_cast<RHI::D3D12Device&>(device);
		std::vector<GpuParticle> path;
		for (uint32_t frame = 0; frame < c_fallFrames; frame++)
		{
			const Particles::SpawnStep spawn = frame == 0 ? Particles::SpawnStep{ 0, 1, 0 } : Particles::SpawnStep{};
			RHI::CommandList& commandList = device.BeginFrame();
			instance.Update(commandList, pipelines, { spawn, c_fallSeconds, c_particleSeed, Math::Translation(start), c_cameraPosition,
				c_cameraForward, colliders }, *samples);
			device.SubmitFrame();
			path.push_back(ReadElements<GpuParticle>(native, instance.GetParticles()).at(0));
		}
		return path;
	}

	// The same with boxes and spheres.
	std::vector<GpuParticle> Fall(RHI::Device& device, const CustomEngine::ParticlePipelines& pipelines, const Math::Vector3& start,
		std::span<const Physics::Shape> shapes, float restitution, float friction)
	{
		std::vector<CustomEngine::FrameCollider> colliders;
		for (const Physics::Shape& shape : shapes)
		{
			colliders.push_back({ shape, nullptr });
		}
		return Fall(device, pipelines, start, colliders, restitution, friction);
	}

	bool StaysOutside(const std::vector<GpuParticle>& path, const Physics::Shape& shape)
	{
		return std::ranges::all_of(path, [&](const GpuParticle& particle) { return SurfaceDistance(shape, particle.position) >= c_fallRadius - c_fallTolerance; });
	}

	bool AtRest(const GpuParticle& particle)
	{
		return std::ranges::all_of(particle.velocity, [](float speed) { return std::abs(speed) < c_fallTolerance; });
	}

	// The first frame after which the particle moves up, or none.
	std::optional<size_t> FirstBounce(const std::vector<GpuParticle>& path)
	{
		const auto found = std::ranges::find_if(path, [](const GpuParticle& particle) { return particle.velocity[1] > c_fallTolerance; });
		return found == path.end() ? std::nullopt : std::optional<size_t>(static_cast<size_t>(found - path.begin()));
	}

	// A particle falls onto a box, a turned box and a sphere and bounces off each without going into it: straight up from the flat
	// top with the restitution of its speed into it, down the slope of the turned box and away from the top of the sphere beside
	// which it lands. A restitution of 0 lands it to rest, friction stops it on a slope down which it slides off the box without, a
	// particle inside a box leaves by the nearest face, the last of the most colliders counts, and more throw.
	void TestParticleCollision(RHI::Device& device, const CustomEngine::ParticlePipelines& pipelines)
	{
		constexpr float c_restitution = 0.5f;
		constexpr float c_friction = 0.5f;
		constexpr float c_slope = std::numbers::pi_v<float> / 6.0f;
		constexpr float c_tolerance = c_fallTolerance;
		constexpr size_t c_endFrames = 30;			// At the end of each fall, long after the particle lands.
		constexpr float c_slideDistance = 0.1f;		// Along x, which a particle that goes down the slope or off the sphere passes.
		const Physics::Shape flat = TestBox({ 0.0f, 0.0f, 0.0f }, { 1.0f, 0.5f, 1.0f }, 0.0f);
		const Physics::Shape slope = TestBox({ 0.0f, 0.0f, 0.0f }, { 1.0f, 0.5f, 1.0f }, c_slope);
		const Physics::Shape ball = TestSphere({ 0.0f, 0.0f, 0.0f }, 0.5f);
		const float top = flat.halfExtents[1] + c_fallRadius;	// The height of the particle on the flat box.
		const Math::Vector3 above = { 0.0f, 1.0f, 0.0f };

		{
			const std::vector<GpuParticle> path = Fall(device, pipelines, above, std::span(&flat, 1), c_restitution, c_friction);
			const std::optional<size_t> bounce = FirstBounce(path);
			Check(StaysOutside(path, flat), "a particle that falls onto a box stays out of it");
			Check(bounce.has_value() && *bounce > 0 && std::abs(path[*bounce].position[1] - top) < c_tolerance &&
				Near(path[*bounce].velocity[1], -c_restitution * (path[*bounce - 1].velocity[1] + Particles::c_standardGravity * c_fallSeconds)),
				"it lands on the top of the box and bounces up with the restitution of its speed into it");
			Check(std::ranges::all_of(path, [](const GpuParticle& particle) { return particle.position[0] == 0.0f && particle.position[2] == 0.0f; }),
				"it bounces straight up from a flat top");
		}
		{
			const std::vector<GpuParticle> path = Fall(device, pipelines, above, std::span(&slope, 1), c_restitution, c_friction);
			const std::optional<size_t> bounce = FirstBounce(path);
			Check(StaysOutside(path, slope), "a particle that falls onto a turned box stays out of it");
			Check(bounce.has_value() && path[*bounce].velocity[0] < -c_tolerance && path.back().position[0] < -c_slideDistance,
				"it bounces off the turned top toward the low side, down the slope");
		}
		{
			const std::vector<GpuParticle> path = Fall(device, pipelines, { 0.1f, 1.2f, 0.0f }, std::span(&ball, 1), c_restitution, c_friction);
			const std::optional<size_t> bounce = FirstBounce(path);
			Check(StaysOutside(path, ball), "a particle that falls onto a sphere stays out of it");
			Check(bounce.has_value() && path[*bounce].velocity[0] > c_tolerance && path.back().position[0] > 2.0f * c_slideDistance,
				"it bounces off the sphere away from its top, to the side where it lands");
		}
		{
			const std::vector<GpuParticle> path = Fall(device, pipelines, above, std::span(&flat, 1), 0.0f, 0.0f);
			const bool resting = std::all_of(path.end() - c_endFrames, path.end(), [&](const GpuParticle& particle)
			{
				return AtRest(particle) && std::abs(particle.position[1] - top) < c_tolerance;
			});
			Check(!FirstBounce(path).has_value() && resting, "with a restitution of 0 a particle lands on the box and rests on it");
		}
		{
			const std::vector<GpuParticle> slippery = Fall(device, pipelines, above, std::span(&slope, 1), 0.0f, 0.0f);
			const std::vector<GpuParticle> rough = Fall(device, pipelines, above, std::span(&slope, 1), 0.0f, 1.0f);
			constexpr float c_fallenOff = 1.0f;	// Below the box, past its low edge.
			Check(StaysOutside(slippery, slope) && StaysOutside(rough, slope), "particles that land on a slope stay out of the box");
			Check(SurfaceDistance(slope, slippery.back().position) > c_fallenOff, "without friction a particle slides down the slope and off the box");
			Check(AtRest(rough.back()) && std::abs(SurfaceDistance(slope, rough.back().position) - c_fallRadius) < c_tolerance,
				"with a friction of 1 a particle stops on a slope of 30 degrees");
		}
		{
			const std::vector<GpuParticle> fromTop = Fall(device, pipelines, { 0.0f, 0.3f, 0.0f }, std::span(&flat, 1), c_restitution, c_friction);
			const std::vector<GpuParticle> fromBottom = Fall(device, pipelines, { 0.0f, -0.3f, 0.0f }, std::span(&flat, 1), c_restitution, c_friction);
			Check(std::abs(fromTop[0].position[1] - top) < c_tolerance && std::abs(fromBottom[0].position[1] + top) < c_tolerance,
				"a particle inside a box leaves it in the first frame by the nearest face, the top or the bottom");
		}
		{
			std::vector<Physics::Shape> most(Particles::c_maxColliders - 1, TestSphere({ 100.0f, 0.0f, 0.0f }, 0.5f));
			most.push_back(flat);
			const std::vector<GpuParticle> path = Fall(device, pipelines, above, most, c_restitution, c_friction);
			Check(StaysOutside(path, flat) && FirstBounce(path).has_value(), "the last of the most colliders that an instance takes counts");

			const std::vector<CustomEngine::FrameCollider> tooMany(Particles::c_maxColliders + 1, { flat, nullptr });
			const std::shared_ptr<Particles::ParticleEffect> effect = TestEffect(1, Particles::Blend::Additive);
			effect->collision = true;
			CustomEngine::ParticleInstance instance(device, effect, "Test particles with too many colliders", {});
			const std::unique_ptr<RHI::Buffer> samples = TestLifetimeSamples(device, *effect);
			RHI::CommandList& commandList = device.BeginFrame();
			CheckThrows<std::invalid_argument>([&]
			{
				instance.Update(commandList, pipelines, { {}, c_fallSeconds, c_particleSeed, c_noTransform, c_cameraPosition, c_cameraForward, tooMany },
					*samples);
			}, "more colliders than an instance takes throw");
			device.SubmitFrame();
		}
	}

	// A grid of 8 x 8 squares over x and z from -1 to 1 at y = 0, two triangles each, facing up.
	Physics::TriangleMesh GridMesh()
	{
		constexpr uint32_t c_squares = 8;
		constexpr float c_side = 2.0f / static_cast<float>(c_squares);
		std::vector<Math::Vector3> positions;
		for (uint32_t row = 0; row <= c_squares; row++)
		{
			for (uint32_t column = 0; column <= c_squares; column++)
			{
				positions.push_back({ -1.0f + c_side * static_cast<float>(column), 0.0f, -1.0f + c_side * static_cast<float>(row) });
			}
		}
		std::vector<std::array<uint32_t, 3>> triangles;
		for (uint32_t row = 0; row < c_squares; row++)
		{
			for (uint32_t column = 0; column < c_squares; column++)
			{
				const uint32_t corner = row * (c_squares + 1) + column;
				const uint32_t next = corner + c_squares + 1;
				triangles.push_back({ corner, next, corner + 1 });
				triangles.push_back({ corner + 1, next, next + 1 });
			}
		}
		return Physics::BuildTriangleMesh(positions, triangles);
	}

	// The mesh at the center, turned by the angle about z and scaled along its own axes.
	Physics::Shape MeshShape(const Physics::TriangleMesh& mesh, const Math::Vector3& center, float angleZ, const Math::Vector3& scale)
	{
		Physics::Shape shape = TestBox(center, {}, angleZ);
		shape.type = Physics::ShapeType::TriangleMesh;
		shape.triangleMesh = &mesh;
		shape.meshAxes = { Math::Vector3{ scale.x, 0.0f, 0.0f }, Math::Vector3{ 0.0f, scale.y, 0.0f }, Math::Vector3{ 0.0f, 0.0f, scale.z } };
		return shape;
	}

	// A particle falls onto a mesh, also from high enough to move more than its size in a frame, and bounces off it as off the top
	// of a box, turned, scaled and mirrored; it passes through the back of the triangles, and a box beside the mesh still counts.
	void TestParticleMeshCollision(RHI::Device& device, const CustomEngine::ParticlePipelines& pipelines)
	{
		constexpr float c_restitution = 0.5f;
		constexpr float c_friction = 0.5f;
		constexpr float c_slope = std::numbers::pi_v<float> / 6.0f;
		constexpr float c_tolerance = c_fallTolerance;
		constexpr float c_high = 3.0f;	// Lands at about 7.6 m/s, 0.13 m in a frame, more than the size of the particle.
		const Physics::TriangleMesh mesh = GridMesh();
		const CustomEngine::ParticleMesh gpuMesh(device, CustomEngine::PackMesh(mesh, "Test grid"), "Test grid");
		const auto colliders = [&](const Math::Vector3& center, float angleZ, const Math::Vector3& scale)
		{
			return std::vector<CustomEngine::FrameCollider>{ { MeshShape(mesh, center, angleZ, scale), &gpuMesh } };
		};
		const Math::Vector3 above = { 0.0f, 1.0f, 0.0f };
		const Math::Vector3 unit = { 1.0f, 1.0f, 1.0f };

		const Physics::Shape placed = MeshShape(mesh, { 1.0f, 2.0f, 3.0f }, c_slope, { -2.0f, 1.0f, 0.5f });
		const CustomEngine::GpuCollider gpu = CustomEngine::ToGpu({ placed, &gpuMesh });
		const Physics::MeshMap map = Physics::GetMeshMap(placed);
		const auto same = [](const Math::Vector3& a, const Math::Vector3& b) { return a.x == b.x && a.y == b.y && a.z == b.z; };
		Check(gpu.shape == static_cast<uint32_t>(Physics::ShapeType::TriangleMesh) && same(gpu.center, map.origin) &&
			same(gpu.axisX, map.columns[0]) && same(gpu.axisY, map.columns[1]) && same(gpu.axisZ, map.columns[2]) &&
			gpu.meshNodes == gpuMesh.GetNodes() && gpu.meshTriangles == gpuMesh.GetTriangles(),
			"a mesh collider goes to the GPU with the map of physics and the buffers of its mesh");
		CheckThrows<std::invalid_argument>([&] { CustomEngine::ToGpu({ placed, nullptr }); }, "a mesh collider without its mesh throws");

		const auto staysAbove = [&](const std::vector<GpuParticle>& path, float height)
		{
			return std::ranges::all_of(path, [&](const GpuParticle& particle) { return particle.position[1] >= height + c_fallRadius - c_tolerance; });
		};

		{
			const std::vector<GpuParticle> path = Fall(device, pipelines, above, colliders({}, 0.0f, unit), c_restitution, c_friction);
			const std::optional<size_t> bounce = FirstBounce(path);
			Check(staysAbove(path, 0.0f), "a particle that falls onto a mesh stays above it");
			Check(bounce.has_value() && *bounce > 0 && std::abs(path[*bounce].position[1] - c_fallRadius) < c_tolerance &&
				Near(path[*bounce].velocity[1], -c_restitution * (path[*bounce - 1].velocity[1] + Particles::c_standardGravity * c_fallSeconds)),
				"it lands on the mesh and bounces up with the restitution of its speed into it, as off a box");
		}
		{
			const std::vector<GpuParticle> path = Fall(device, pipelines, { 0.1f, c_high, 0.2f }, colliders({}, 0.0f, unit), 0.0f, 0.0f);
			Check(staysAbove(path, 0.0f) && std::abs(path.back().position[1] - c_fallRadius) < c_tolerance && AtRest(path.back()),
				"a particle that moves more than its size in a frame lands on the mesh and rests on it without a restitution");
		}
		{
			// Mirrored along x and stretched, the grid still faces up; mirrored along y it faces down.
			const std::vector<GpuParticle> mirrored = Fall(device, pipelines, { 0.3f, c_high, 0.0f }, colliders({ 0.0f, -0.2f, 0.0f }, 0.0f,
				{ -2.0f, 1.0f, 0.5f }), c_restitution, c_friction);
			Check(staysAbove(mirrored, -0.2f) && FirstBounce(mirrored).has_value(), "a mesh mirrored along x and scaled still faces up");
			const std::vector<GpuParticle> back = Fall(device, pipelines, above, colliders({}, 0.0f, { 1.0f, -1.0f, 1.0f }), c_restitution,
				c_friction);
			const std::vector<GpuParticle> free = Fall(device, pipelines, above, std::span<const CustomEngine::FrameCollider>(), c_restitution,
				c_friction);
			// Through the plane its center is in front within its radius, and moves out as from the front, as in physics.
			Check(!FirstBounce(back).has_value() && std::ranges::equal(back, free, [&](const GpuParticle& a, const GpuParticle& b)
				{ return std::abs(a.position[1] - b.position[1]) <= c_fallRadius + c_tolerance; }) && back.back().position[1] < -1.0f,
				"a particle passes through the back of the triangles, moved by at most its radius from where it would fall without them");
		}
		{
			const std::vector<GpuParticle> path = Fall(device, pipelines, above, colliders({}, c_slope, unit), c_restitution, c_friction);
			const std::optional<size_t> bounce = FirstBounce(path);
			// Above the turned grid, or past its edge along its x axis.
			const auto aboveSlope = [&](const GpuParticle& particle)
			{
				const float alongX = particle.position[0] * std::cos(c_slope) + particle.position[1] * std::sin(c_slope);
				const float height = -particle.position[0] * std::sin(c_slope) + particle.position[1] * std::cos(c_slope);
				return height >= c_fallRadius - c_tolerance || std::abs(alongX) > 1.0f;
			};
			Check(std::ranges::all_of(path, aboveSlope) && bounce.has_value() && path[*bounce].velocity[0] < -c_tolerance,
				"it bounces off a turned mesh toward the low side, down the slope");
		}
		{
			std::vector<CustomEngine::FrameCollider> both = colliders({}, 0.0f, unit);
			const Physics::Shape box = TestBox({ 3.0f, 0.0f, 0.0f }, { 0.5f, 0.5f, 0.5f }, 0.0f);
			both.push_back({ box, nullptr });
			const std::vector<GpuParticle> path = Fall(device, pipelines, { 3.0f, 1.0f, 0.0f }, both, c_restitution, c_friction);
			Check(StaysOutside(path, box) && FirstBounce(path).has_value(), "a box after a mesh in the colliders still counts");
		}
	}

	// The depth that Math::PerspectiveFovRH gives a point at the distance in front of the camera.
	float PerspectiveDepth(float distance, float nearZ, float farZ)
	{
		return farZ * (distance - nearZ) / (distance * (farZ - nearZ));
	}

	// Draws black surfaces at three distances into a depth buffer, then an additive white particle in front of a perspective camera
	// across the three pixels: it fades where the surface is a quarter of the fade distance behind it, keeps its color where the
	// surface is farther than the fade distance, and the depth test hides it where the surface is in front of it.
	void TestParticleDepthFade(RHI::Device& device, const CustomEngine::ParticlePipelines& pipelines)
	{
		constexpr uint32_t c_width = 3;
		constexpr uint32_t c_height = 1;
		constexpr float c_nearZ = 0.1f;
		constexpr float c_farZ = 100.0f;
		constexpr float c_fieldOfView = std::numbers::pi_v<float> / 2.0f;
		constexpr float c_particleDistance = 2.0f;
		constexpr float c_fadeDistance = 0.1f;
		constexpr float c_size = 20.0f;	// Wider than the view at the distance of the particle.
		constexpr float c_lifetime = 10.0f;
		constexpr std::array<float, c_width> c_surfaceDistances = { c_particleDistance + 0.25f * c_fadeDistance,
			c_particleDistance + 2.0f * c_fadeDistance, c_particleDistance - c_fadeDistance };
		constexpr std::array<uint8_t, c_width> c_expectedColors = { 64, 255, 0 };	// A quarter, all and none of the white.
		constexpr uint8_t c_opaque = 255;

		RHI::D3D12Device& native = static_cast<RHI::D3D12Device&>(device);
		const std::array<std::byte, c_bytesPerPixel> white = { std::byte{ 255 }, std::byte{ 255 }, std::byte{ 255 }, std::byte{ 255 } };
		const std::unique_ptr<RHI::SampledTexture> texture = device.CreateTextureArray(1, 1, 1, 1, RHI::Format::R8G8B8A8Unorm, white, "Test white texture");
		const std::unique_ptr<RHI::GraphicsPipeline> surfacePipeline = device.CreateGraphicsPipeline({ {}, std::as_bytes(std::span(g_SpriteMeshShader)),
			std::as_bytes(std::span(g_SpritePixelShader)), c_testTargetFormat, RHI::Format::D32Float, RHI::BlendMode::None, RHI::DepthMode::TestAndWrite,
			RHI::CullMode::None }, "Test surface pipeline");
		const std::shared_ptr<Particles::ParticleEffect> effect = TestEffect(1, Particles::Blend::Additive);
		effect->lifetime = { c_lifetime, c_lifetime };
		effect->depthFade = true;
		effect->depthFadeDistance = c_fadeDistance;
		for (Particles::LifetimeSample& sample : effect->lifetimeSamples)
		{
			sample = { { 1.0f, 1.0f, 1.0f, 1.0f }, c_size };
		}
		CustomEngine::ParticleInstance instance(device, effect, "Test fading particle", {});
		const std::unique_ptr<RHI::Buffer> samples = TestLifetimeSamples(device, *effect);

		const RHI::Color clearColor = { 0.0f, 0.0f, 0.0f, 0.0f };
		const TestRenderTarget target = CreateRenderTarget(native, c_width, c_height, clearColor);
		const std::unique_ptr<RHI::DepthBuffer> depthBuffer = device.CreateDepthBuffer(c_width, c_height, RHI::Format::D32Float, 1, "Test depth buffer");
		// The camera is at the origin and looks along -z, so the projection is the view projection.
		const CustomEngine::ParticleView view = { Math::PerspectiveFovRH(c_fieldOfView, static_cast<float>(c_width) / c_height, c_nearZ, c_farZ),
			{ 1.0f, 0.0f, 0.0f }, { 0.0f, 1.0f, 0.0f }, depthBuffer.get(), c_nearZ, c_farZ };
		const RHI::Viewport viewport = { 0.0f, 0.0f, static_cast<float>(c_width), static_cast<float>(c_height) };

		RHI::CommandList& commandList = device.BeginFrame();
		instance.Update(commandList, pipelines, { { 0, 1, 0 }, 0.0f, c_particleSeed, Math::Translation({ 0.0f, 0.0f, -c_particleDistance }),
			c_cameraPosition, c_cameraForward }, *samples);
		commandList.TextureBarrier(*target.Texture, RHI::TextureState::Undefined, RHI::TextureState::RenderTarget);
		commandList.TextureBarrier(*depthBuffer, RHI::TextureState::Undefined, RHI::TextureState::DepthWrite);
		commandList.BeginRendering(*target.Texture, clearColor, *depthBuffer);
		commandList.SetViewport(viewport);
		commandList.SetPipeline(*surfacePipeline);
		for (uint32_t pixel = 0; pixel < c_width; pixel++)
		{
			// The quad covers the viewport at the depth of the surface, and the scissor rectangle keeps the pixel.
			const SpriteDrawConstants constants =
			{
				.transform = { { 2.0f, 0.0f, 0.0f, -1.0f }, { 0.0f, -2.0f, 0.0f, 1.0f },
					{ 0.0f, 0.0f, 0.0f, PerspectiveDepth(c_surfaceDistances[pixel], c_nearZ, c_farZ) }, { 0.0f, 0.0f, 0.0f, 1.0f } },
				.uvRect = { 0.0f, 0.0f, 1.0f, 1.0f },
				.color = { 0.0f, 0.0f, 0.0f, 1.0f },
				.texture = texture->GetBindlessIndex(),
				.textureSampler = RHI::c_pointClampSampler,
			};
			commandList.SetScissorRect({ pixel, 0, 1, c_height });
			commandList.SetDrawConstants(std::as_bytes(std::span(&constants, 1)));
			commandList.DispatchMesh(1);
		}
		commandList.EndRendering();
		commandList.TextureBarrier(*depthBuffer, RHI::TextureState::DepthWrite, RHI::TextureState::DepthRead);
		commandList.BeginRendering(*target.Texture, *depthBuffer);
		commandList.SetViewport(viewport);
		commandList.SetScissorRect({ 0, 0, c_width, c_height });
		instance.Draw(commandList, pipelines, view, *samples, *texture);
		commandList.EndRendering();
		commandList.TextureBarrier(*depthBuffer, RHI::TextureState::DepthRead, RHI::TextureState::DepthWrite);
		commandList.TextureBarrier(*target.Texture, RHI::TextureState::RenderTarget, RHI::TextureState::Present);
		device.SubmitFrame();

		std::vector<uint8_t> expected;
		for (const uint8_t color : c_expectedColors)
		{
			expected.insert(expected.end(), { color, color, color, c_opaque });
		}
		Check(PixelsAre(ReadTexture(native, *target.Resource.Get()), expected),
			"a particle with depth fade fades by its distance to the surface behind it over the fade distance");
	}

	// Draws the shadow depth of a particle whose texture and color are opaque into the first texel of a depth texture, and of one
	// whose alpha is below the cutoff into the third, which keeps the depth that the pass cleared it to; the comparison sampler then
	// compares the texels with depths around them. With `secondSlice` the particles are at the second frame of a sheet with a slice for
	// each, whose first is transparent.
	void TestParticleShadow(RHI::Device& device, const CustomEngine::ParticlePipelines& pipelines, bool secondSlice)
	{
		constexpr uint32_t c_texels = 4;
		constexpr uint32_t c_height = 1;
		constexpr RHI::Format c_depthFormat = RHI::Format::D32Float;
		constexpr float c_particleDepth = 0.5f;
		constexpr float c_size = 0.5f;			// A quarter of the width of the clip space, which covers one texel.
		constexpr float c_faintAlpha = 0.25f;
		constexpr float c_lifetime = 10.0f;
		constexpr uint8_t c_none = 0;
		constexpr uint8_t c_all = 255;
		const DepthSample depthSamples[] =
		{
			{ 0.125f, 0.0f, 0.45f, c_all },		// The opaque particle is at least as far as 0.45 in the first texel,
			{ 0.125f, 0.0f, 0.55f, c_none },	// and nearer than 0.55.
			{ 0.625f, 0.0f, 0.55f, c_all },		// The faint particle in the third texel left the depth of the clear.
			{ 0.375f, 0.0f, 0.99f, c_all },		// No particle covers the second texel.
		};
		const uint32_t width = static_cast<uint32_t>(std::size(depthSamples));
		RHI::D3D12Device& native = static_cast<RHI::D3D12Device&>(device);

		const std::array<std::byte, 2 * c_bytesPerPixel> clearAndWhite = { std::byte{ 0 }, std::byte{ 0 }, std::byte{ 0 }, std::byte{ 0 },
			std::byte{ 255 }, std::byte{ 255 }, std::byte{ 255 }, std::byte{ 255 } };
		const std::unique_ptr<RHI::SampledTexture> texture = device.CreateTextureArray(1, 1, secondSlice ? 2 : 1, 1, RHI::Format::R8G8B8A8Unorm,
			std::span(clearAndWhite).subspan(secondSlice ? 0 : c_bytesPerPixel), "Test white texture");
		const float age = secondSlice ? 0.75f * c_lifetime : 0.0f;
		const std::shared_ptr<Particles::ParticleEffect> opaqueEffect = TestEffect(1, Particles::Blend::Translucent);
		const std::shared_ptr<Particles::ParticleEffect> faintEffect = TestEffect(1, Particles::Blend::Additive);
		for (Particles::ParticleEffect* effect : { opaqueEffect.get(), faintEffect.get() })
		{
			effect->lifetime = { c_lifetime, c_lifetime };
			effect->sheetColumns = secondSlice ? 2 : 1;
			effect->animation = secondSlice ? Particles::SheetAnimation::OverLifetime : Particles::SheetAnimation::Off;
			effect->castShadows = true;
			for (Particles::LifetimeSample& sample : effect->lifetimeSamples)
			{
				sample = { { 1.0f, 1.0f, 1.0f, effect == faintEffect.get() ? c_faintAlpha : 1.0f }, c_size };
			}
		}
		CustomEngine::ParticleInstance opaque(device, opaqueEffect, "Test particle shadow", {});
		CustomEngine::ParticleInstance faint(device, faintEffect, "Test faint particle shadow", {});
		const std::unique_ptr<RHI::Buffer> opaqueSamples = TestLifetimeSamples(device, *opaqueEffect);
		const std::unique_ptr<RHI::Buffer> faintSamples = TestLifetimeSamples(device, *faintEffect);
		const std::unique_ptr<RHI::DepthTexture> shadowMap = device.CreateDepthTexture(c_texels, c_height, 1, c_depthFormat, "Test particle shadow map");
		// The clip space of the map is the world.
		const CustomEngine::ParticleView view = { c_noTransform, { 1.0f, 0.0f, 0.0f }, { 0.0f, 1.0f, 0.0f }, nullptr, 0.0f, 0.0f };

		const RHI::Color clearColor = { 0.0f, 0.0f, 0.0f, 0.0f };
		const TestRenderTarget target = CreateRenderTarget(native, width, c_height, clearColor);
		const std::unique_ptr<RHI::DepthBuffer> depthBuffer = device.CreateDepthBuffer(width, c_height, c_depthFormat, 1, "Test depth buffer");
		const std::unique_ptr<RHI::GraphicsPipeline> samplePipeline = device.CreateGraphicsPipeline({ {}, std::as_bytes(std::span(g_SpriteMeshShader)),
			std::as_bytes(std::span(g_SampleDepthPixelShader)), c_testTargetFormat, c_depthFormat, RHI::BlendMode::None, RHI::DepthMode::Off,
			RHI::CullMode::None }, "Test depth sample pipeline");

		RHI::CommandList& commandList = device.BeginFrame();
		opaque.Update(commandList, pipelines, { { 0, 1, 0 }, age, c_particleSeed, Math::Translation({ -0.75f, 0.0f, c_particleDepth }),
			c_cameraPosition, c_cameraForward }, *opaqueSamples);
		faint.Update(commandList, pipelines, { { 0, 1, 0 }, age, c_particleSeed, Math::Translation({ 0.25f, 0.0f, c_particleDepth }),
			c_cameraPosition, c_cameraForward }, *faintSamples);
		commandList.TextureBarrier(*shadowMap, RHI::TextureState::Undefined, RHI::TextureState::DepthWrite);
		commandList.BeginRendering(*shadowMap, 0);
		commandList.SetViewport({ 0.0f, 0.0f, static_cast<float>(c_texels), static_cast<float>(c_height) });
		commandList.SetScissorRect({ 0, 0, c_texels, c_height });
		opaque.DrawShadow(commandList, pipelines, view, *opaqueSamples, *texture);
		faint.DrawShadow(commandList, pipelines, view, *faintSamples, *texture);
		commandList.EndRendering();
		commandList.TextureBarrier(*shadowMap, RHI::TextureState::DepthWrite, RHI::TextureState::PixelShaderRead);

		commandList.TextureBarrier(*target.Texture, RHI::TextureState::Undefined, RHI::TextureState::RenderTarget);
		commandList.TextureBarrier(*depthBuffer, RHI::TextureState::Undefined, RHI::TextureState::DepthWrite);
		commandList.BeginRendering(*target.Texture, clearColor, *depthBuffer);
		commandList.SetViewport({ 0.0f, 0.0f, static_cast<float>(width), static_cast<float>(c_height) });
		commandList.SetPipeline(*samplePipeline);
		for (uint32_t pixel = 0; pixel < width; pixel++)
		{
			const DepthSample& sample = depthSamples[pixel];
			const DepthSampleDrawConstants constants =
			{
				.transform = { { 2.0f, 0.0f, 0.0f, -1.0f }, { 0.0f, -2.0f, 0.0f, 1.0f }, { 0.0f, 0.0f, 1.0f, 0.0f }, { 0.0f, 0.0f, 0.0f, 1.0f } },
				.uvRect = { 0.0f, 0.0f, 1.0f, 1.0f },
				.coordinates = { sample.u, 0.5f, sample.slice, sample.depth },
				.texture = shadowMap->GetBindlessIndex(),
				.textureSampler = RHI::c_depthCompareSampler,
			};
			commandList.SetScissorRect({ pixel, 0, 1, c_height });
			commandList.SetDrawConstants(std::as_bytes(std::span(&constants, 1)));
			commandList.DispatchMesh(1);
		}
		commandList.EndRendering();
		commandList.TextureBarrier(*target.Texture, RHI::TextureState::RenderTarget, RHI::TextureState::Present);
		device.SubmitFrame();

		std::vector<uint8_t> expected;
		for (const DepthSample& sample : depthSamples)
		{
			expected.insert(expected.end(), { sample.expected, c_none, c_none, c_all });
		}
		Check(PixelsAre(ReadTexture(native, *target.Resource.Get()), expected),
			"particles draw their depth into a shadow map, without the pixels whose alpha is below the cutoff");
	}

	// ------------------------------------------------------------------------------------------------------------- World renderer

	constexpr uint32_t c_worldImageSize = 128;
	constexpr float c_frameSeconds = 1.0f / 60.0f;
	// Matches c_backgroundColor in WorldRenderer.cpp, which the renderer clears the render target to.
	constexpr RHI::Color c_worldBackgroundColor = { 0.127437681f, 0.300543785f, 0.846873224f, 1.0f };

	struct RenderedWorld
	{
		std::vector<std::byte> pixels;
		CustomEngine::DrawStats stats;
	};

	// A world with the spatial module, which the renderer requires, and a camera that looks along -z from where a test puts it.
	struct RendererWorld
	{
		Scene::World world;
		Scene::Level& level;
		Scene::GameObject& camera;

		explicit RendererWorld(const Math::Vector3& cameraPosition) : level(world.AddLevel()), camera(*level.CreateGameObject("Camera"))
		{
			// The scenes load no files.
			world.AddModule(Spatial::CreateSpatialModule(world, {}));
			camera.transform.position = cameraPosition;
			camera.AddComponent<Scene::CameraComponent>();
		}

		void AddCube(const Math::Vector3& position, const Math::Vector3& scale)
		{
			Scene::GameObject& cube = *level.CreateGameObject("Cube");
			cube.transform.position = position;
			cube.transform.scale = scale;
			cube.AddComponent<Scene::MeshRenderer>();
		}
	};

	// Updates the world, which refreshes its spatial module, then draws it as the app does and reads the image back.
	RenderedWorld RenderWorld(RHI::Device& device, CustomEngine::WorldRenderer& renderer, Scene::World& world)
	{
		world.Update(c_frameSeconds);
		RHI::D3D12Device& native = static_cast<RHI::D3D12Device&>(device);
		const TestRenderTarget target = CreateRenderTarget(native, c_worldImageSize, c_worldImageSize, c_worldBackgroundColor);
		RHI::CommandList& commandList = device.BeginFrame();
		renderer.Render(commandList, *target.Texture, world);
		device.SubmitFrame();
		return { ReadTexture(native, *target.Resource.Get()), renderer.GetDrawStats() };
	}

	// Clears the render target in a frame of its own, from Present or Undefined, and leaves it in Present.
	void ClearRenderTarget(RHI::Device& device, RHI::Texture& target, RHI::TextureState before, const RHI::Color& color,
		RHI::DepthBuffer& depthBuffer)
	{
		RHI::CommandList& commandList = device.BeginFrame();
		commandList.TextureBarrier(target, before, RHI::TextureState::RenderTarget);
		commandList.TextureBarrier(depthBuffer, RHI::TextureState::Undefined, RHI::TextureState::DepthWrite);
		commandList.BeginRendering(target, color, depthBuffer);
		commandList.EndRendering();
		commandList.TextureBarrier(target, RHI::TextureState::RenderTarget, RHI::TextureState::Present);
		device.SubmitFrame();
	}

	// RGBA8 of a color from 0 to 1 in each texel of a UNORM target.
	std::vector<std::byte> FilledPixels(const RHI::Color& color, uint32_t width, uint32_t height)
	{
		constexpr float c_maxByte = 255.0f;
		const std::array<std::byte, c_bytesPerPixel> texel = { static_cast<std::byte>(std::lround(color.Red * c_maxByte)),
			static_cast<std::byte>(std::lround(color.Green * c_maxByte)), static_cast<std::byte>(std::lround(color.Blue * c_maxByte)),
			static_cast<std::byte>(std::lround(color.Alpha * c_maxByte)) };
		std::vector<std::byte> pixels;
		for (uint32_t i = 0; i < width * height; i++)
		{
			pixels.insert(pixels.end(), texel.begin(), texel.end());
		}
		return pixels;
	}

	void TestReadBack(RHI::Device& device)
	{
		RHI::D3D12Device& native = static_cast<RHI::D3D12Device&>(device);
		constexpr std::array<uint32_t, 5> c_words = { 7, 0, 0xFFFFFFFF, 42, 0x01020304 };
		const std::unique_ptr<RHI::WritableBuffer> buffer = device.CreateWritableBuffer(sizeof(uint32_t), static_cast<uint32_t>(c_words.size()),
			std::as_bytes(std::span(c_words)), "Test read back buffer");
		const std::vector<std::byte> read = device.ReadBuffer(*buffer);
		Check(read.size() == sizeof(c_words) && std::memcmp(read.data(), c_words.data(), sizeof(c_words)) == 0,
			"ReadBuffer returns the bytes of the buffer");

		// 65 texels of 4 bytes are 260 bytes, which the copy pads to a row pitch of 512.
		constexpr uint32_t c_width = 65;
		constexpr uint32_t c_height = 3;
		const RHI::Color first = { 1.0f, 0.0f, 0.2f, 0.4f };
		const TestRenderTarget target = CreateRenderTarget(native, c_width, c_height, first);
		const std::unique_ptr<RHI::DepthBuffer> depthBuffer = device.CreateDepthBuffer(c_width, c_height, RHI::Format::D32Float, 1,
			"Test read back depth buffer");
		ClearRenderTarget(device, *target.Texture, RHI::TextureState::Undefined, first, *depthBuffer);
		const RHI::TexturePixels firstPixels = device.ReadTexture(*target.Texture);
		Check(firstPixels.width == c_width && firstPixels.height == c_height && firstPixels.rows == FilledPixels(first, c_width, c_height),
			"ReadTexture returns the rows of a texture whose row pitch is not a multiple of 256 without their padding");
		Check(firstPixels.rows == ReadTexture(native, *target.Resource.Get()), "ReadTexture reads what a copy outside of the RHI reads");

		// The texture is back in Present for the barrier of the next frame, which the validation layer checks. The same color, as
		// another one than the clear value of the texture makes a warning.
		ClearRenderTarget(device, *target.Texture, RHI::TextureState::Present, first, *depthBuffer);
		Check(device.ReadTexture(*target.Texture).rows == firstPixels.rows, "ReadTexture leaves the texture in Present for the frames after it");

		RHI::CommandList& commandList = device.BeginFrame();
		CheckThrows<std::invalid_argument>([&] { device.ReadBuffer(*buffer); }, "ReadBuffer throws while a frame is recorded");
		CheckThrows<std::invalid_argument>([&] { device.ReadTexture(*target.Texture); }, "ReadTexture throws while a frame is recorded");
		commandList.BeginEvent("Empty frame");
		commandList.EndEvent();
		device.SubmitFrame();
	}

	// The number of pixels whose red, green or blue differ, and of those how many are darker in the first image: lower in the sum.
	std::pair<size_t, size_t> CountDifferentPixels(std::span<const std::byte> first, std::span<const std::byte> second)
	{
		constexpr size_t c_colorChannels = 3;
		size_t different = 0;
		size_t darker = 0;
		for (size_t pixel = 0; pixel + c_bytesPerPixel <= first.size(); pixel += c_bytesPerPixel)
		{
			int firstSum = 0;
			int secondSum = 0;
			for (size_t channel = 0; channel < c_colorChannels; channel++)
			{
				firstSum += static_cast<int>(first[pixel + channel]);
				secondSum += static_cast<int>(second[pixel + channel]);
			}
			const bool differs = !std::equal(first.begin() + pixel, first.begin() + pixel + c_colorChannels, second.begin() + pixel);
			different += differs ? 1 : 0;
			darker += differs && firstSum < secondSum ? 1 : 0;
		}
		return { different, darker };
	}

	// Cubes around the view of a camera at the origin: those outside it change nothing in the image and the camera pass does not
	// draw them, while one whose center lies outside but a part inside is drawn.
	void TestRendererCulling(RHI::Device& device, CustomEngine::WorldRenderer& renderer)
	{
		constexpr Math::Vector3 c_origin = { 0.0f, 0.0f, 0.0f };
		constexpr Math::Vector3 c_unit = { 1.0f, 1.0f, 1.0f };
		constexpr Math::Vector3 c_center = { 0.0f, 0.0f, -5.0f };
		// The view reaches 3.5 to each side at distance 5 (a vertical field of view of 70 degrees, a square image), so this cube from
		// x = 3.3 to 4.3 shows its left side at the right edge.
		constexpr Math::Vector3 c_edge = { 3.8f, 0.0f, -5.0f };
		const auto build = [&](RendererWorld& scene, bool outside, bool edge)
		{
			if (outside)
			{
				scene.AddCube({ 0.0f, 0.0f, 5.0f }, c_unit);		// Behind the camera.
			}
			scene.AddCube(c_center, c_unit);
			if (outside)
			{
				scene.AddCube({ -50.0f, 0.0f, -5.0f }, c_unit);	// Far to the left.
				scene.AddCube({ 0.0f, 30.0f, -5.0f }, c_unit);		// High above.
				scene.level.CreateGameObject("Empty")->transform.position = { 1.0f, 0.0f, -3.0f };
			}
			if (edge)
			{
				scene.AddCube(c_edge, c_unit);
			}
			if (outside)
			{
				scene.AddCube({ 0.0f, 0.0f, -150.0f }, c_unit);	// Beyond the far plane at 100.
			}
		};
		RendererWorld all(c_origin);
		build(all, true, true);
		RendererWorld inView(c_origin);
		build(inView, false, true);
		RendererWorld withoutEdge(c_origin);
		build(withoutEdge, false, false);
		const RenderedWorld allImage = RenderWorld(device, renderer, all.world);
		const RenderedWorld inViewImage = RenderWorld(device, renderer, inView.world);
		const RenderedWorld withoutEdgeImage = RenderWorld(device, renderer, withoutEdge.world);

		Check(allImage.pixels == inViewImage.pixels, "cubes outside the view change nothing in the image");
		const size_t edgePixels = CountDifferentPixels(inViewImage.pixels, withoutEdgeImage.pixels).first;
		Check(edgePixels > 0, std::format("a cube whose center lies outside the view but a part inside is drawn: {} pixels", edgePixels).c_str());
		Check(allImage.stats.gameObjects == 6 && allImage.stats.drawnGameObjects == 2, std::format("of the 6 cubes the camera pass draws "
			"the 2 in view: {} of {}", allImage.stats.drawnGameObjects, allImage.stats.gameObjects).c_str());
		Check(inViewImage.stats.gameObjects == 2 && inViewImage.stats.drawnGameObjects == 2, "the camera pass draws both cubes in view");
		Check(withoutEdgeImage.stats.gameObjects == 1 && withoutEdgeImage.stats.drawnGameObjects == 1, "the camera pass draws the cube in view");
	}

	// A cube above the view of the camera casts its shadow onto ground in view, for a directional light and for a point light: the
	// image with the cube is darker where the shadow falls than without it, and the camera pass does not draw the cube.
	void TestRendererShadowCulling(RHI::Device& device, CustomEngine::WorldRenderer& renderer)
	{
		// The top of the view at distance 5.5 is 2 + 5.5 tan 35 degrees = 5.85, below both cubes.
		constexpr Math::Vector3 c_cameraPosition = { 0.0f, 2.0f, 0.0f };
		constexpr Math::Vector3 c_groundPosition = { 0.0f, -1.0f, -6.0f };
		constexpr Math::Vector3 c_groundScale = { 20.0f, 0.2f, 20.0f };
		constexpr Math::Vector3 c_directionalCaster = { 0.0f, 8.0f, -6.0f };
		constexpr Math::Vector3 c_pointCaster = { 0.0f, 9.0f, -6.0f };
		constexpr Math::Vector3 c_pointLight = { 0.0f, 14.0f, -6.0f };
		constexpr float c_pointRange = 40.0f;
		constexpr float c_pointIntensity = 300.0f;
		// Turns -z, along which a directional light shines, down and a little away from the camera.
		constexpr float c_downAngle = -80.0f * std::numbers::pi_v<float> / 180.0f;
		// The shadow of the unit cube near distance 7 covers some dozens of pixels.
		constexpr size_t c_minShadowPixels = 20;

		for (const bool point : { false, true })
		{
			const char* const light = point ? "a point light" : "a directional light";
			const auto build = [&](RendererWorld& scene, bool caster)
			{
				scene.AddCube(c_groundPosition, c_groundScale);
				if (caster)
				{
					scene.AddCube(point ? c_pointCaster : c_directionalCaster, { 1.0f, 1.0f, 1.0f });
				}
				Scene::GameObject& lightObject = *scene.level.CreateGameObject("Light");
				if (point)
				{
					lightObject.transform.position = c_pointLight;
					Scene::PointLightComponent& component = *lightObject.AddComponent<Scene::PointLightComponent>();
					component.range = c_pointRange;
					component.intensity = c_pointIntensity;
					component.castShadows = true;
				}
				else
				{
					lightObject.transform.rotation = Math::QuaternionFromAxisAngle({ 1.0f, 0.0f, 0.0f }, c_downAngle);
					lightObject.AddComponent<Scene::DirectionalLightComponent>()->castShadows = true;
				}
			};
			RendererWorld withCaster(c_cameraPosition);
			build(withCaster, true);
			RendererWorld withoutCaster(c_cameraPosition);
			build(withoutCaster, false);
			const RenderedWorld shadowed = RenderWorld(device, renderer, withCaster.world);
			const RenderedWorld unshadowed = RenderWorld(device, renderer, withoutCaster.world);

			const auto [different, darker] = CountDifferentPixels(shadowed.pixels, unshadowed.pixels);
			Check(different >= c_minShadowPixels && darker == different, std::format("with {} a cube outside the view casts its shadow "
				"into it: {} pixels differ, {} darker", light, different, darker).c_str());
			Check(shadowed.stats.gameObjects == 2 && shadowed.stats.drawnGameObjects == 1, std::format("with {} the camera pass draws "
				"the ground and not the cube: {} of {}", light, shadowed.stats.drawnGameObjects, shadowed.stats.gameObjects).c_str());
		}
	}
}

namespace
{
	// A texture that the game makes while it runs, drawn by a screen sprite, removed right after the frame that drew it.
	void TestAddedTexture(RHI::Device& device, CustomEngine::WorldRenderer& renderer)
	{
		constexpr const char* c_name = "texture:test";
		constexpr uint32_t c_x = 10;
		constexpr uint32_t c_y = 20;
		const Sprites::Image image = { 2, 1, { std::byte{ 255 }, std::byte{ 255 }, std::byte{ 255 }, std::byte{ 255 }, std::byte{ 0 },
			std::byte{ 0 }, std::byte{ 0 }, std::byte{ 255 } } };
		const auto isGray = [](const RenderedWorld& rendered, uint32_t x, uint32_t value)
			{
				const std::byte* const pixel = &rendered.pixels[4 * size_t{ c_y * c_worldImageSize + x }];
				return pixel[0] == std::byte(value) && pixel[1] == std::byte(value) && pixel[2] == std::byte(value);
			};

		RendererWorld scene({ 0.0f, 0.0f, 0.0f });
		Scene::GameObject& gameObject = *scene.level.CreateGameObject("Picture");
		Sprites::ScreenSprite& sprite = *gameObject.AddComponent<Sprites::ScreenSprite>();
		sprite.sheet = c_name;
		sprite.frame = CustomEngine::c_textureFrame;
		sprite.position = { c_x, c_y };
		for (int round = 0; round < 3; round++)
		{
			renderer.AddTexture(c_name, image);
			CheckThrows<std::invalid_argument>([&] { renderer.AddTexture(c_name, image); }, "a second texture of a name is rejected");
			const RenderedWorld drawn = RenderWorld(device, renderer, scene.world);
			Check(isGray(drawn, c_x, 255) && isGray(drawn, c_x + 1, 0), "a screen sprite draws the pixels of an added texture");
			Check(!isGray(drawn, c_x - 1, 255) && !isGray(drawn, c_x + 2, 0), "and nothing beside them");
			renderer.RemoveTexture(c_name);
		}
		CheckThrows<std::invalid_argument>([&] { renderer.RemoveTexture(c_name); }, "a texture is removed once");
	}

	// Writes files below an asset root of its own, which goes when the test ends, also by an exception.
	struct TemporaryAssets
	{
		TemporaryAssets() : root(std::filesystem::temp_directory_path() / std::format("RHID3D12Tests-{}-assets", GetCurrentProcessId()))
		{
			std::filesystem::create_directories(root);
		}

		~TemporaryAssets()
		{
			std::error_code ignored;
			std::filesystem::remove_all(root, ignored);
		}

		void Write(std::string_view name, std::span<const std::byte> data) const
		{
			std::ofstream file(root / name, std::ios::binary);
			file.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
			if (!file)
			{
				throw std::runtime_error("Cannot write a test file.");
			}
		}

		void WriteText(std::string_view name, std::string_view text) const
		{
			Write(name, std::as_bytes(std::span(text)));
		}

		const std::filesystem::path root;
	};

	// A quad that fills the view of a camera at the origin, 1 m before it, with texture coordinates from 0 at the left and the top to
	// uvSize at the right and the bottom, and the material of the submesh.
	Meshes::MeshData ViewQuad(Meshes::Submesh submesh, float uvSize)
	{
		const float half = std::tan(35.0f * std::numbers::pi_v<float> / 180.0f);	// The camera sees 70 degrees.
		const Math::Vector3 normal = { 0.0f, 0.0f, 1.0f };
		const Math::Vector4 tangent = { 1.0f, 0.0f, 0.0f, 1.0f };
		submesh.meshletCount = 1;
		Meshes::MeshData mesh;
		mesh.vertices = { { { -half, -half, -1.0f }, { 0.0f, uvSize }, normal, tangent }, { { half, -half, -1.0f }, { uvSize, uvSize }, normal, tangent },
			{ { half, half, -1.0f }, { uvSize, 0.0f }, normal, tangent }, { { -half, half, -1.0f }, { 0.0f, 0.0f }, normal, tangent } };
		mesh.meshletVertices = { 0, 1, 2, 3 };
		mesh.triangles = { Meshes::PackTriangle(0, 2, 1), Meshes::PackTriangle(0, 3, 2) };
		mesh.meshlets = { { 0, 4, 0, 2 } };
		mesh.meshletBounds = { Meshes::EncloseMeshlet(mesh, mesh.meshlets[0]) };
		mesh.submeshes = { std::move(submesh) };
		return mesh;
	}

	// Meshes draw the texture files that their material names: past the edges as the wraps of each texture say, with the normals of a
	// normal texture, whose z the shader computes, toward the light that they point to.
	void TestMeshTextures(RHI::Device& device)
	{
		using RHI::TextureWrap;
		const TemporaryAssets assets;
		const auto writeTexture = [&](std::string_view name, const Sprites::Image& image, Textures::TextureUse use)
		{
			assets.Write(name, Textures::SaveTexture(Textures::BuildTexture(std::span(&image, 1), use)));
		};
		const auto solid = [](std::array<uint8_t, 3> color)
		{
			Sprites::Image image = { 4, 4, {} };
			for (int i = 0; i < 16; i++)
			{
				image.pixels.insert(image.pixels.end(), { std::byte{ color[0] }, std::byte{ color[1] }, std::byte{ color[2] }, std::byte{ 255 } });
			}
			return image;
		};
		// The left half black and the right half white.
		Sprites::Image halves = solid({ 255, 255, 255 });
		for (size_t i = 0; i < 16; i++)
		{
			if (i % 4 < 2)
			{
				std::fill_n(halves.pixels.begin() + i * c_bytesPerPixel, 3, std::byte{ 0 });
			}
		}
		writeTexture("Halves.texture", halves, Textures::TextureUse::Color);
		// Normals 45 degrees to the right, the left, up and down: 0.7071 is the byte 218 and -0.7071 the byte 37.
		writeTexture("Right.texture", solid({ 218, 128, 218 }), Textures::TextureUse::Normal);
		writeTexture("Left.texture", solid({ 37, 128, 218 }), Textures::TextureUse::Normal);
		writeTexture("Up.texture", solid({ 128, 218, 218 }), Textures::TextureUse::Normal);
		writeTexture("Down.texture", solid({ 128, 37, 218 }), Textures::TextureUse::Normal);

		CustomEngine::WorldRenderer renderer(device, c_testTargetFormat, 1, assets.root, {});
		renderer.SetOutputSize(c_worldImageSize, c_worldImageSize, c_worldImageSize, c_worldImageSize);
		const auto draw = [&](const Meshes::MeshData& mesh, std::string_view name, const std::optional<Math::Quaternion>& light)
		{
			assets.Write(name, Meshes::SaveMesh(mesh));
			Scene::World world;
			Scene::Level& level = world.AddLevel();
			world.AddModule(Spatial::CreateSpatialModule(world, assets.root));
			level.CreateGameObject("Camera")->AddComponent<Scene::CameraComponent>();
			level.CreateGameObject("Quad")->AddComponent<Scene::MeshRenderer>()->mesh = name;
			if (light)
			{
				Scene::GameObject& lightObject = *level.CreateGameObject("Light");
				lightObject.transform.rotation = *light;
				lightObject.AddComponent<Scene::DirectionalLightComponent>();
			}
			return RenderWorld(device, renderer, world).pixels;
		};
		// The red of the pixel at the part of the image.
		const auto red = [](const std::vector<std::byte>& pixels, float x, float y)
		{
			const size_t column = static_cast<size_t>(x * c_worldImageSize);
			const size_t row = static_cast<size_t>(y * c_worldImageSize);
			return static_cast<int>(pixels[(row * c_worldImageSize + column) * c_bytesPerPixel]);
		};

		// The image covers 4 copies of the texture, so 8 halves side by side: 1 for white, in the order of TextureWrap.
		constexpr std::array<std::array<int, 8>, RHI::c_textureWrapCount> c_halves = { {
			{ 0, 1, 0, 1, 0, 1, 0, 1 }, { 0, 1, 1, 1, 1, 1, 1, 1 }, { 0, 1, 1, 0, 0, 1, 1, 0 } } };
		constexpr int c_dark = 40;
		constexpr int c_bright = 150;
		for (uint32_t wrap = 0; wrap < RHI::c_textureWrapCount; wrap++)
		{
			const Meshes::Submesh emissive = { .baseColor = { 0.0f, 0.0f, 0.0f, 1.0f }, .roughness = 1.0f, .emissive = { 1.0f, 1.0f, 1.0f },
				.emissiveTexture = "Halves.texture", .emissiveWraps = { TextureWrap{ wrap }, TextureWrap::Repeat } };
			const std::vector<std::byte> pixels = draw(ViewQuad(emissive, 4.0f), std::format("Wrap{}.mesh", wrap), {});
			bool right = true;
			for (size_t i = 0; i < c_halves[wrap].size(); i++)
			{
				const int value = red(pixels, (i + 0.5f) / c_halves[wrap].size(), 0.5f);
				right = right && (c_halves[wrap][i] == 1 ? value >= c_bright : value <= c_dark);
			}
			Check(right, std::format("a mesh draws its texture with the wrap {}", wrap).c_str());
		}

		const auto lit = [&](const std::string& normalTexture, const Math::Vector3& axis, float angle)
		{
			const Meshes::Submesh material = { .baseColor = { 0.5f, 0.5f, 0.5f, 1.0f }, .roughness = 1.0f, .normalTexture = normalTexture, .normalScale = 1.0f };
			return red(draw(ViewQuad(material, 1.0f), std::format("Lit{}.mesh", normalTexture), Math::QuaternionFromAxisAngle(axis, angle)), 0.5f, 0.5f);
		};
		constexpr float c_eighthTurn = std::numbers::pi_v<float> / 4.0f;
		const auto checkNormals = [&](const char* toward, const char* away, const Math::Vector3& axis, float angle)
		{
			const int flat = lit("", axis, angle);
			const int bright = lit(toward, axis, angle);
			const int dark = lit(away, axis, angle);
			Check(bright > flat && flat > dark && dark <= 5, std::format("a surface whose normal texture points to the light is brighter ({}) than a flat "
				"one ({}), and one that points away is dark ({})", bright, flat, dark).c_str());
		};
		checkNormals("Right.texture", "Left.texture", { 0.0f, 1.0f, 0.0f }, c_eighthTurn);		// The light comes from the right.
		checkNormals("Up.texture", "Down.texture", { 1.0f, 0.0f, 0.0f }, -c_eighthTurn);	// The light comes from above.

		// Textures of the wrong kind, loaded outside of a frame.
		const auto rejects = [&](const Meshes::Submesh& material, std::string_view name, std::string_view fragment, const char* expectation)
		{
			assets.Write(name, Meshes::SaveMesh(ViewQuad(material, 1.0f)));
			Scene::World world;
			Scene::GameObject& quad = *world.AddLevel().CreateGameObject("Quad");
			quad.AddComponent<Scene::MeshRenderer>()->mesh = name;
			CustomEngine::MeshPass pass(device, c_testTargetFormat, RHI::Format::D32Float, 1, RHI::Format::D32Float, {}, assets.root);
			std::string message;
			try
			{
				Scene::GameObject* const gameObjects[] = { &quad };
				pass.Prepare(gameObjects);
			}
			catch (const std::runtime_error& error)
			{
				message = error.what();
			}
			Check(message.find(fragment) != std::string::npos, std::format("{}: \"{}\"", expectation, message).c_str());
		};
		rejects({ .texture = "Right.texture" }, "Colors.mesh", "Right.texture of a mesh is not one image of colors", "a base color of linear data is rejected");
		rejects({ .normalTexture = "Halves.texture" }, "Normals.mesh", "Halves.texture of a mesh is not one image of linear data",
			"a normal texture of colors is rejected");
		const std::array<Sprites::Image, 2> two = { halves, halves };
		assets.Write("Two.texture", Textures::SaveTexture(Textures::BuildTexture(two, Textures::TextureUse::Color)));
		rejects({ .texture = "Two.texture" }, "Slices.mesh", "Two.texture of a mesh is not one image of colors", "a texture of two slices is rejected");
		rejects({ .texture = "Missing.texture" }, "Missing.mesh", "Missing.texture: cannot read it", "a missing texture is rejected");
	}

	constexpr std::array<uint8_t, 3> c_red = { 255, 0, 0 };
	constexpr std::array<uint8_t, 3> c_green = { 0, 255, 0 };
	constexpr std::array<uint8_t, 3> c_blue = { 0, 0, 255 };
	constexpr std::array<uint8_t, 3> c_magenta = { 255, 0, 255 };

	// The color of the pixel within what block compression changes of the pure colors.
	bool IsColor(std::span<const std::byte> pixel, const std::array<uint8_t, 3>& color)
	{
		constexpr int c_tolerance = 4;
		for (size_t channel = 0; channel < color.size(); channel++)
		{
			if (std::abs(static_cast<int>(pixel[channel]) - color[channel]) > c_tolerance)
			{
				return false;
			}
		}
		return true;
	}

	// Writes Sheet.png, with the frames red (8 x 16), green (6 x 5), split (green on its left half and blue on its right, 6 x 5) and
	// blue (10 x 16), each touching others, and magenta where no frame is, and Sheet.texture, which the converter makes from it with
	// Sheet.json. Png.json has the same frames and draws the PNG file.
	void WriteSheet(const TemporaryAssets& assets)
	{
		constexpr uint32_t c_width = 24;
		constexpr uint32_t c_height = 16;
		constexpr std::string_view c_sheet = R"({{ "format": "CustomEngine.SpriteSheet", "version": 1, "image": "{}", "filter": "linear", "frames": [
  {{ "name": "red", "x": 0, "y": 0, "width": 8, "height": 16, "pivot": [0, 0] }},
  {{ "name": "green", "x": 8, "y": 0, "width": 6, "height": 5, "pivot": [0, 0] }},
  {{ "name": "split", "x": 8, "y": 5, "width": 6, "height": 5, "pivot": [0, 0] }},
  {{ "name": "blue", "x": 14, "y": 0, "width": 10, "height": 16, "pivot": [0, 0] }}] }})";
		Sprites::Image image = { c_width, c_height, {} };
		for (uint32_t y = 0; y < c_height; y++)
		{
			for (uint32_t x = 0; x < c_width; x++)
			{
				const std::array<uint8_t, 3>& color = x < 8 ? c_red : x >= 14 ? c_blue : y < 5 ? c_green : y >= 10 ? c_magenta : x < 11 ? c_green : c_blue;
				image.pixels.insert(image.pixels.end(), { std::byte{ color[0] }, std::byte{ color[1] }, std::byte{ color[2] }, std::byte{ 255 } });
			}
		}
		assets.Write("Sheet.png", Sprites::EncodeOpaquePng(image));
		assets.WriteText("Sheet.json", std::format(c_sheet, "Sheet.texture"));
		assets.WriteText("Png.json", std::format(c_sheet, "Sheet.png"));
		assets.Write("Sheet.texture", Textures::SaveTexture(TextureConverter::ConvertImage(assets.root, "Sheet.png", "", assets.root / "Sheet.json")));
	}

	// Every mip of a frame has only the colors of the frame, also past it in its slice and between two mips.
	void TestSheetSlices(RHI::Device& device)
	{
		const TemporaryAssets assets;
		WriteSheet(assets);
		const CustomEngine::ImageTexture sheet = CustomEngine::LoadImageTexture(device, assets.root, "Sheet.texture");
		Check(sheet.frameInSlice && sheet.sliceCount == 4 && sheet.width == 12 && sheet.height == 16,
			"a sheet of frames up to 10 x 16 pixels has slices of 12 x 16 texels");
		constexpr std::array<uint32_t, 3> c_slices = { 0, 1, 3 };
		constexpr std::array<std::array<uint8_t, 3>, 3> c_colors = { c_red, c_green, c_blue };
		constexpr int c_steps = 8;		// Along a side of the slice, from edge to edge.
		constexpr int c_mipSteps = 8;	// From mip 0 to mip 4, half a mip each.
		size_t wrong = 0;
		for (size_t i = 0; i < c_slices.size(); i++)
		{
			std::vector<ArraySample> samples;
			for (int mip = 0; mip <= c_mipSteps; mip++)
			{
				for (int y = 0; y <= c_steps; y++)
				{
					for (int x = 0; x <= c_steps; x++)
					{
						samples.push_back({ static_cast<float>(x) / c_steps, static_cast<float>(y) / c_steps, c_slices[i], 0.5f * mip,
							RHI::c_linearClampSampler, {} });
					}
				}
			}
			for (const PixelBytes& pixel : SampleArray(device, *sheet.texture, samples))
			{
				wrong += IsColor(std::as_bytes(std::span(pixel)), c_colors[i]) ? 0 : 1;
			}
		}
		Check(wrong == 0, std::format("{} samples of a frame have the color of another one", wrong).c_str());
	}

	// A screen sprite, a button and an opaque and a translucent world sprite draw the same frame of the same size, from a texture file
	// and from a PNG file. From far away, where the frame covers a few pixels, the mips of the texture file show no other frame.
	void TestSheetSprites(RHI::Device& device)
	{
		const TemporaryAssets assets;
		WriteSheet(assets);
		CustomEngine::WorldRenderer renderer(device, c_testTargetFormat, 1, assets.root, {});
		renderer.SetOutputSize(c_worldImageSize, c_worldImageSize, c_worldImageSize, c_worldImageSize);
		const auto draw = [&](auto build)
		{
			Scene::World world;
			world.AddModule(CustomEngine::CreateNullInputModule());
			world.AddModule(UI::CreateUIModule(world));
			world.AddModule(Spatial::CreateSpatialModule(world, assets.root));
			Scene::Level& level = world.AddLevel();
			level.CreateGameObject("Camera")->AddComponent<Scene::CameraComponent>();
			build(level);
			return RenderWorld(device, renderer, world).pixels;
		};
		const auto addWorldSprite = [](Scene::Level& level, const char* sheet, const char* frame, const Math::Vector3& position, float pixelsPerUnit)
		{
			Scene::GameObject& gameObject = *level.CreateGameObject("World sprite");
			gameObject.transform.position = position;
			Sprites::SpriteRenderer& sprite = *gameObject.AddComponent<Sprites::SpriteRenderer>();
			sprite.sheet = sheet;
			sprite.frame = frame;
			sprite.pixelsPerUnit = pixelsPerUnit;
			return &sprite;
		};

		// 48 x 40 pixels each on the screen, 8 for each of the frame, and about 55 x 46 in the world: at a distance of 1 the image is
		// 1.4 high, so a pixel of the frame covers 0.1 and 9.1 pixels of the image.
		constexpr float c_scale = 8.0f;
		struct Place
		{
			const char* name;
			float x;
			float y;
			float scale;
		};
		constexpr std::array<Place, 4> c_places = { { { "a screen sprite", 4.0f, 4.0f, c_scale }, { "a button", 70.0f, 4.0f, c_scale },
			{ "an opaque world sprite", 8.0f, 70.0f, 9.14f }, { "a translucent world sprite", 68.0f, 70.0f, 9.14f } } };
		for (const char* const sheet : { "Sheet.json", "Png.json" })
		{
			const std::vector<std::byte> pixels = draw([&](Scene::Level& level)
			{
				Sprites::ScreenSprite& screen = *level.CreateGameObject("Screen sprite")->AddComponent<Sprites::ScreenSprite>();
				screen.sheet = sheet;
				screen.frame = "split";
				screen.position = { c_places[0].x, c_places[0].y };
				screen.scale = c_scale;
				Scene::GameObject& buttonObject = *level.CreateGameObject("Button");
				UI::ScreenRect& rect = *buttonObject.AddComponent<UI::ScreenRect>();
				rect.position = { c_places[1].x, c_places[1].y };
				rect.size = { 6.0f * c_scale, 5.0f * c_scale };
				UI::Button& button = *buttonObject.AddComponent<UI::Button>();
				button.sheet = sheet;
				button.frame = "split";
				button.normalColor = { 1.0f, 1.0f, 1.0f, 1.0f };
				addWorldSprite(level, sheet, "split", { -0.6127f, -0.0656f, -1.0f }, 10.0f);
				addWorldSprite(level, sheet, "split", { 0.0438f, -0.0656f, -1.0f }, 10.0f)->translucent = true;
			});
			for (const Place& place : c_places)
			{
				// Pixels of the image at pixels of the frame, where no other color is within the reach of the filter.
				const auto isColor = [&](float x, float y, const std::array<uint8_t, 3>& color)
				{
					const size_t column = static_cast<size_t>(place.x + x * place.scale);
					const size_t row = static_cast<size_t>(place.y + y * place.scale);
					return IsColor(std::span(pixels).subspan((row * c_worldImageSize + column) * c_bytesPerPixel), color);
				};
				Check(isColor(0.7f, 0.7f, c_green) && isColor(2.3f, 2.5f, c_green) && isColor(2.3f, 4.3f, c_green) && isColor(3.7f, 2.5f, c_blue) &&
					isColor(5.3f, 0.7f, c_blue) && isColor(5.3f, 4.3f, c_blue), std::format("{} draws the frame of {}", place.name, sheet).c_str());
				Check(!isColor(6.3f, 2.5f, c_blue) && !isColor(2.5f, 5.3f, c_green), std::format("{} of {} ends with the frame", place.name, sheet).c_str());
			}
		}

		constexpr float c_farDistance = 12.0f;	// Where a pixel of the image covers 0.13, about 1.3 pixels of the frame.
		constexpr std::array<uint8_t, 3> c_background = { 32, 77, 216 };	// c_worldBackgroundColor.
		for (const float distance : { c_farDistance, 3.0f * c_farDistance })
		{
			const std::vector<std::byte> pixels = draw([&](Scene::Level& level) { addWorldSprite(level, "Sheet.json", "green", { -0.3f, 0.25f, -distance }, 10.0f); });
			size_t green = 0;
			size_t other = 0;
			for (size_t pixel = 0; pixel < pixels.size(); pixel += c_bytesPerPixel)
			{
				const std::span<const std::byte> color = std::span(pixels).subspan(pixel);
				green += IsColor(color, c_green) ? 1 : 0;
				other += IsColor(color, c_green) || IsColor(color, c_background) ? 0 : 1;
			}
			Check(green > 0 && other == 0, std::format("a frame at {} m is only its color: {} pixels of it, {} of others", distance, green, other).c_str());
		}
	}

	// What an image drawn with several samples in each pixel has at the pixels of the same image drawn with one.
	struct SampledImage
	{
		size_t inside = 0;		// Pixels whose neighbors have nearly their color, so that no side of anything is near.
		size_t changed = 0;		// Those of them that differ.
		size_t between = 0;		// The other pixels with a color of neither side.
		size_t outside = 0;		// And those beyond the colors around them, as of a bright or a dark band.
	};

	SampledImage CompareSampledImage(std::span<const std::byte> once, std::span<const std::byte> sampled, uint32_t size)
	{
		constexpr int c_nearly = 12;	// The colors of a cube change from pixel to pixel.
		SampledImage result;
		for (uint32_t y = 1; y + 1 < size; y++)
		{
			for (uint32_t x = 1; x + 1 < size; x++)
			{
				const size_t pixel = (size_t{ y } * size + x) * c_bytesPerPixel;
				bool inside = true;
				bool between = false;
				bool outside = false;
				for (size_t channel = pixel; channel < pixel + 3; channel++)
				{
					int low = 255;
					int high = 0;
					for (const size_t row : { channel - size_t{ size } * c_bytesPerPixel, channel, channel + size_t{ size } * c_bytesPerPixel })
					{
						for (const size_t neighbor : { row - c_bytesPerPixel, row, row + c_bytesPerPixel })
						{
							low = std::min(low, static_cast<int>(once[neighbor]));
							high = std::max(high, static_cast<int>(once[neighbor]));
						}
					}
					const int value = static_cast<int>(sampled[channel]);
					inside = inside && high - low <= c_nearly;
					between = between || (value > low + c_nearly && value < high - c_nearly);
					outside = outside || value < low - c_nearly || value > high + c_nearly;
				}
				if (inside)
				{
					result.inside++;
					result.changed += std::equal(once.begin() + pixel, once.begin() + pixel + c_bytesPerPixel, sampled.begin() + pixel) ? 0 : 1;
				}
				else
				{
					result.between += between && !outside ? 1 : 0;
					result.outside += outside ? 1 : 0;
				}
			}
		}
		return result;
	}

	// Worlds drawn with 1 sample and with several: several smooth the sides of cubes and of cut out sprites, also around holes, and
	// leave what is away from them and what lies over the world, in pixels of the window, as it is.
	void TestMultisampledWorld(RHI::Device& device)
	{
		constexpr float c_turn = 0.3f;	// About the axis of the view, so that sides are slanted in the image.
		constexpr Math::Vector3 c_viewAxis = { 0.0f, 0.0f, 1.0f };
		constexpr size_t c_minSidePixels = 80;	// The shapes here have about 200 pixels at their sides.
		const TemporaryAssets assets;
		CustomEngine::WorldRenderer onceRenderer(device, c_testTargetFormat, 1, assets.root, {});
		CustomEngine::WorldRenderer sampledRenderer(device, c_testTargetFormat, RHI::c_multisampleCount, assets.root, {});
		// Each again with a new size, which replaces the textures of the first.
		for (CustomEngine::WorldRenderer* const renderer : { &onceRenderer, &sampledRenderer })
		{
			renderer->SetOutputSize(c_worldImageSize / 2, c_worldImageSize / 2, c_worldImageSize / 2, c_worldImageSize / 2);
			renderer->SetOutputSize(c_worldImageSize, c_worldImageSize, c_worldImageSize, c_worldImageSize);
		}
		struct Images
		{
			std::vector<std::byte> once;
			std::vector<std::byte> sampled;
		};
		const auto draw = [&](auto build)
		{
			Scene::World world;
			world.AddModule(CustomEngine::CreateNullInputModule());
			world.AddModule(UI::CreateUIModule(world));
			world.AddModule(Spatial::CreateSpatialModule(world, assets.root));
			Scene::Level& level = world.AddLevel();
			level.CreateGameObject("Camera")->AddComponent<Scene::CameraComponent>();
			build(level);
			Images images;
			images.once = RenderWorld(device, onceRenderer, world).pixels;
			images.sampled = RenderWorld(device, sampledRenderer, world).pixels;
			return images;
		};
		const auto addCube = [&](Scene::Level& level, const Math::Vector3& position)
		{
			Scene::GameObject& cube = *level.CreateGameObject("Cube");
			cube.transform.position = position;
			cube.transform.rotation = Math::QuaternionFromAxisAngle(c_viewAxis, c_turn);
			cube.AddComponent<Scene::MeshRenderer>();
		};
		const auto addSprite = [&](Scene::Level& level, const char* sheet, const char* frame, float pixelsPerUnit)
		{
			Scene::GameObject& gameObject = *level.CreateGameObject("World sprite");
			gameObject.transform.position = { 0.0f, 0.0f, -1.0f };
			gameObject.transform.rotation = Math::QuaternionFromAxisAngle(c_viewAxis, c_turn);
			Sprites::SpriteRenderer& sprite = *gameObject.AddComponent<Sprites::SpriteRenderer>();
			sprite.sheet = sheet;
			sprite.frame = frame;
			sprite.pixelsPerUnit = pixelsPerUnit;
			return &sprite;
		};

		{
			const Images images = draw([&](Scene::Level& level)
			{
				addCube(level, { 0.3f, 0.2f, -2.0f });
				level.CreateGameObject("Light")->AddComponent<Scene::DirectionalLightComponent>();
			});
			const SampledImage cube = CompareSampledImage(images.once, images.sampled, c_worldImageSize);
			Check(cube.between >= c_minSidePixels && cube.outside == 0 && cube.inside > 0 && cube.changed == 0, std::format("several samples smooth "
				"the sides of a cube: {} pixels between the colors beside them, {} beyond; {} of {} others changed", cube.between, cube.outside,
				cube.changed, cube.inside).c_str());
		}

		// What lies over the world, with a cube below it in the image.
		{
			// Every character takes the one glyph, whose outline goes through it at an angle.
			Fonts::FontData font = { .emPixels = 16, .ascent = 14.0f, .descent = -2.0f, .lineHeight = 18.0f, .edgeValue = 0.5f, .valuePerTexel = 0.0625f,
				.atlasWidth = 16, .atlasHeight = 16, .glyphs = { { Fonts::c_notdefCodepoint, 12.0f, 0, -14, 0, 0, 16, 16 } } };
			for (int i = 0; i < 16 * 16; i++)
			{
				font.atlas.push_back(static_cast<uint8_t>(std::clamp(128 + 8 * (2 * (i % 16) - i / 16 - 8), 0, 255)));
			}
			assets.Write("Test.font", Fonts::SaveFont(font));
			WriteSheet(assets);
			struct Place
			{
				const char* name;
				uint32_t x;
			};
			constexpr std::array<Place, 3> c_places = { { { "a screen sprite", 4 }, { "a button", 46 }, { "a text", 86 } } };
			constexpr uint32_t c_placeSize = 36;
			constexpr uint32_t c_top = 4;
			const Images images = draw([&](Scene::Level& level)
			{
				addCube(level, { 0.0f, -1.2f, -2.0f });
				Sprites::ScreenSprite& screen = *level.CreateGameObject("Screen sprite")->AddComponent<Sprites::ScreenSprite>();
				screen.sheet = "Png.json";
				screen.frame = "split";
				screen.position = { c_places[0].x + 0.3f, c_top + 0.3f };
				screen.scale = 5.3f;
				const auto addRect = [&](const Place& place)
				{
					Scene::GameObject& gameObject = *level.CreateGameObject(place.name);
					UI::ScreenRect& rect = *gameObject.AddComponent<UI::ScreenRect>();
					rect.position = { static_cast<float>(place.x), c_top };
					rect.size = { c_placeSize, c_placeSize };
					return &gameObject;
				};
				UI::Button& button = *addRect(c_places[1])->AddComponent<UI::Button>();
				button.sheet = "Png.json";
				button.frame = "split";
				button.normalColor = { 1.0f, 1.0f, 1.0f, 0.5f };
				UI::Text& text = *addRect(c_places[2])->AddComponent<UI::Text>();
				text.font = "Test.font";
				text.text = "ab\nc";
			});
			const SampledImage cube = CompareSampledImage(images.once, images.sampled, c_worldImageSize);
			Check(cube.between >= c_minSidePixels, "several samples smooth the cube below what lies over the world");
			for (const Place& place : c_places)
			{
				size_t drawn = 0;
				size_t changed = 0;
				for (uint32_t y = c_top; y < c_top + c_placeSize; y++)
				{
					for (uint32_t x = place.x; x < place.x + c_placeSize; x++)
					{
						const size_t pixel = (size_t{ y } * c_worldImageSize + x) * c_bytesPerPixel;
						drawn += std::equal(images.once.begin() + pixel, images.once.begin() + pixel + 3, images.once.begin()) ? 0 : 1;
						changed += std::equal(images.once.begin() + pixel, images.once.begin() + pixel + c_bytesPerPixel, images.sampled.begin() + pixel) ? 0 : 1;
					}
				}
				Check(drawn >= c_minSidePixels && changed == 0, std::format("several samples leave the {} pixels of {} as they are: {} changed", drawn,
					place.name, changed).c_str());
			}
		}

		// A pixel art frame of 8 x 8 cells, red and green in turn, with a hole of 2 x 2 cells in the middle.
		{
			constexpr uint32_t c_cells = 8;
			Sprites::Image image = { c_cells, c_cells, {} };
			for (uint32_t y = 0; y < c_cells; y++)
			{
				for (uint32_t x = 0; x < c_cells; x++)
				{
					const bool hole = (x == 3 || x == 4) && (y == 3 || y == 4);
					const std::array<uint8_t, 3>& color = (x + y) % 2 == 0 ? c_red : c_green;
					image.pixels.insert(image.pixels.end(), { std::byte{ color[0] }, std::byte{ color[1] }, std::byte{ color[2] }, std::byte(hole ? 0 : 255) });
				}
			}
			assets.Write("Cells.texture", Textures::SaveTexture(Textures::BuildTexture(std::span(&image, 1), Textures::TextureUse::Color)));
			assets.WriteText("Cells.json", R"({ "format": "CustomEngine.SpriteSheet", "version": 1, "image": "Cells.texture", "filter": "point",
  "frames": [{ "name": "cells", "x": 0, "y": 0, "width": 8, "height": 8, "pivot": [0.5, 0.5] }] })");
			const Images images = draw([&](Scene::Level& level) { addSprite(level, "Cells.json", "cells", c_cells); });
			const SampledImage cells = CompareSampledImage(images.once, images.sampled, c_worldImageSize);
			Check(cells.between >= c_minSidePixels && cells.outside == 0 && cells.inside > 0 && cells.changed == 0, std::format("several samples leave "
				"the cells of pixel art as they are: {} pixels between two colors, {} beyond; {} of {} others changed", cells.between, cells.outside,
				cells.changed, cells.inside).c_str());

			// Around the hole, 2 cells of 11 pixels wide. Only the background has blue.
			constexpr uint32_t c_holeReach = 18;
			size_t holeSides = 0;
			for (uint32_t y = c_worldImageSize / 2 - c_holeReach; y < c_worldImageSize / 2 + c_holeReach; y++)
			{
				for (uint32_t x = c_worldImageSize / 2 - c_holeReach; x < c_worldImageSize / 2 + c_holeReach; x++)
				{
					const int blue = static_cast<int>(images.sampled[(size_t{ y } * c_worldImageSize + x) * c_bytesPerPixel + 2]);
					holeSides += blue > 20 && blue < 200 ? 1 : 0;
				}
			}
			Check(holeSides >= c_minSidePixels / 2, std::format("several samples smooth the sides of a hole in a sprite: {} pixels", holeSides).c_str());
		}

		// The frame touches a red one in its image. Red at its sides would come from there.
		assets.WriteText("Point.json", R"({ "format": "CustomEngine.SpriteSheet", "version": 1, "image": "Sheet.png", "filter": "point",
  "frames": [{ "name": "green", "x": 8, "y": 0, "width": 6, "height": 5, "pivot": [0.5, 0.5] }] })");
		for (const bool translucent : { false, true })
		{
			const Images images = draw([&](Scene::Level& level) { addSprite(level, "Point.json", "green", 8.0f)->translucent = translucent; });
			const SampledImage frame = CompareSampledImage(images.once, images.sampled, c_worldImageSize);
			Check(frame.between >= c_minSidePixels && frame.outside == 0 && frame.changed == 0, std::format("several samples smooth the sides of {} "
				"sprite without the colors of the frame beside it: {} pixels between the colors beside them, {} beyond; {} others changed",
				translucent ? "a translucent" : "an opaque", frame.between, frame.outside, frame.changed).c_str());
		}
	}

	// Khronos PBR Neutral, as the README.md of PBR_Neutral in KhronosGroup/ToneMapping gives it.
	std::array<double, 3> PbrNeutral(std::array<double, 3> color)
	{
		constexpr double c_startCompression = 0.8 - 0.04;
		const double least = std::min({ color[0], color[1], color[2] });
		const double offset = least < 0.08 ? least - 6.25 * least * least : 0.04;
		for (double& channel : color)
		{
			channel -= offset;
		}
		const double peak = std::max({ color[0], color[1], color[2] });
		if (peak < c_startCompression)
		{
			return color;
		}
		constexpr double c_range = 1.0 - c_startCompression;
		const double newPeak = 1.0 - c_range * c_range / (peak + c_range - c_startCompression);
		const double white = 1.0 - 1.0 / (0.15 * (peak - newPeak) + 1.0);
		for (double& channel : color)
		{
			channel = std::lerp(channel * newPeak / peak, newPeak, white);
		}
		return color;
	}

	// The properties of a Scene::PostProcessComponent.
	struct Grading
	{
		const char* name = "";
		float exposure = 1.3f;	// The defaults are those of the component.
		float contrast = 1.0f;
		float saturation = 1.0f;
		float temperature = 0.0f;
		Math::Vector3 colorFilter = { 1.0f, 1.0f, 1.0f };
		float vignette = 0.0f;

		void AddTo(Scene::GameObject& gameObject) const
		{
			Scene::PostProcessComponent& component = *gameObject.AddComponent<Scene::PostProcessComponent>();
			component.exposure = exposure;
			component.contrast = contrast;
			component.saturation = saturation;
			component.temperature = temperature;
			component.colorFilter = colorFilter;
			component.vignette = vignette;
		}

		// What a linear color, light or a color that shows as it is, becomes at a pixel of the image: one step of the component after
		// the other.
		std::array<double, 3> Apply(std::array<double, 3> color, bool light, uint32_t x, uint32_t y) const
		{
			constexpr std::array<double, 3> c_luminance = { 0.2126, 0.7152, 0.0722 };	// Rec. 709.
			constexpr double c_middleGray = 0.18;
			const auto luminance = [&](const std::array<double, 3>& c) { return c[0] * c_luminance[0] + c[1] * c_luminance[1] + c[2] * c_luminance[2]; };
			if (light)
			{
				for (double& channel : color)
				{
					channel = std::min(channel * exposure, static_cast<double>(Environments::c_maxHalf));
				}
				color = PbrNeutral(color);
			}
			const std::array<double, 3> gains = { std::exp2(0.5 * temperature), 1.0, std::exp2(-0.5 * temperature) };
			for (size_t i = 0; i < color.size(); i++)
			{
				color[i] *= gains[i] / luminance(gains);
			}
			const double gray = luminance(color);
			const std::array<double, 3> filter = { colorFilter.x, colorFilter.y, colorFilter.z };
			const double u = 2.0 * (x + 0.5) / c_worldImageSize - 1.0;
			const double v = 2.0 * (y + 0.5) / c_worldImageSize - 1.0;
			const double corner = (u * u + v * v) / 2.0;
			for (size_t i = 0; i < color.size(); i++)
			{
				color[i] = std::lerp(gray, color[i], static_cast<double>(saturation)) * filter[i];
				color[i] = c_middleGray * std::pow(std::max(color[i], 0.0) / c_middleGray, static_cast<double>(contrast));
				color[i] = std::clamp(color[i], 0.0, 1.0) * (1.0 - std::min(vignette, 1.0f) * corner);
			}
			return color;
		}
	};

	// The scene light, its tone mapping and the post-processing of the camera, in a world with a glowing surface on the left half of
	// the image, an opaque sprite in the top right quarter and the background below it, and a screen sprite and a button over the
	// surface.
	void TestPostProcess(RHI::Device& device, uint32_t sampleCount)
	{
		constexpr std::array<double, 3> c_emissive = { 0.8, 0.3, 0.1 };
		constexpr std::array<double, 3> c_spriteColor = { 0.5, 0.5, 0.5 };
		constexpr std::array<double, 3> c_background = { c_worldBackgroundColor.Red, c_worldBackgroundColor.Green, c_worldBackgroundColor.Blue };
		constexpr int c_tolerance = 1;
		constexpr uint32_t c_overlaySize = 24;
		constexpr uint32_t c_overlayLeft = 4;
		constexpr std::array<uint32_t, 2> c_overlayTops = { 4, 100 };	// Of the screen sprite and the button.
		const float viewHalf = std::tan(35.0f * std::numbers::pi_v<float> / 180.0f);	// Of the view 1 m before the camera.

		const TemporaryAssets assets;
		const auto writeSurface = [&](std::string_view name, const Math::Vector3& emissive)
		{
			assets.Write(name, Meshes::SaveMesh(ViewQuad({ .baseColor = { 0.0f, 0.0f, 0.0f, 1.0f }, .roughness = 1.0f, .emissive = emissive }, 1.0f)));
		};
		writeSurface("Surface.mesh", { static_cast<float>(c_emissive[0]), static_cast<float>(c_emissive[1]), static_cast<float>(c_emissive[2]) });
		writeSurface("White.mesh", { 1.0f, 1.0f, 1.0f });
		writeSurface("Dim.mesh", { 0.0125f, 0.0125f, 0.0125f });
		assets.Write("White.png", Sprites::EncodeOpaquePng({ 8, 8, std::vector<std::byte>(8 * 8 * c_bytesPerPixel, std::byte{ 255 }) }));
		assets.WriteText("White.json", R"({ "format": "CustomEngine.SpriteSheet", "version": 1, "image": "White.png", "filter": "point",
  "frames": [{ "name": "center", "x": 0, "y": 0, "width": 8, "height": 8, "pivot": [0.5, 0.5] },
    { "name": "corner", "x": 0, "y": 0, "width": 8, "height": 8, "pivot": [0, 0] }] })");
		CustomEngine::WorldRenderer renderer(device, c_testTargetFormat, sampleCount, assets.root, {});
		renderer.SetOutputSize(c_worldImageSize, c_worldImageSize, c_worldImageSize, c_worldImageSize);

		const auto draw = [&](auto build)
		{
			Scene::World world;
			world.AddModule(CustomEngine::CreateNullInputModule());
			world.AddModule(UI::CreateUIModule(world));
			world.AddModule(Spatial::CreateSpatialModule(world, assets.root));
			Scene::Level& level = world.AddLevel();
			Scene::GameObject& camera = *level.CreateGameObject("Camera");
			camera.AddComponent<Scene::CameraComponent>();
			build(level, camera);
			return RenderWorld(device, renderer, world).pixels;
		};
		const auto addMesh = [](Scene::Level& level, const char* mesh, const Math::Vector3& position, const Math::Vector3& scale)
		{
			Scene::GameObject& gameObject = *level.CreateGameObject(mesh);
			gameObject.transform.position = position;
			gameObject.transform.scale = scale;
			gameObject.AddComponent<Scene::MeshRenderer>()->mesh = mesh;
			return &gameObject;
		};
		// A quad of 0.6 m that faces the camera.
		const auto addSprite = [](Scene::Level& level, const Math::Vector3& position, const Math::Vector4& color)
		{
			Scene::GameObject& gameObject = *level.CreateGameObject("World sprite");
			gameObject.transform.position = position;
			Sprites::SpriteRenderer& sprite = *gameObject.AddComponent<Sprites::SpriteRenderer>();
			sprite.sheet = "White.json";
			sprite.frame = "center";
			sprite.pixelsPerUnit = 8.0f / 0.6f;
			sprite.color = color;
			return &sprite;
		};
		const auto build = [&](Scene::Level& level)
		{
			addMesh(level, "Surface.mesh", { -0.5f * viewHalf, 0.0f, 0.0f }, { 0.5f, 1.0f, 1.0f });
			addSprite(level, { 0.5f * viewHalf, 0.5f * viewHalf, -1.0f }, { static_cast<float>(c_spriteColor[0]), static_cast<float>(c_spriteColor[1]),
				static_cast<float>(c_spriteColor[2]), 1.0f });
			Sprites::ScreenSprite& screen = *level.CreateGameObject("Screen sprite")->AddComponent<Sprites::ScreenSprite>();
			screen.sheet = "White.json";
			screen.frame = "corner";
			screen.position = { c_overlayLeft, static_cast<float>(c_overlayTops[0]) };
			screen.scale = c_overlaySize / 8.0f;
			screen.color = { 0.2f, 0.9f, 0.4f, 1.0f };
			Scene::GameObject& buttonObject = *level.CreateGameObject("Button");
			UI::ScreenRect& rect = *buttonObject.AddComponent<UI::ScreenRect>();
			rect.position = { c_overlayLeft, static_cast<float>(c_overlayTops[1]) };
			rect.size = { c_overlaySize, c_overlaySize };
			buttonObject.AddComponent<UI::Button>()->normalColor = { 0.3f, 0.6f, 0.1f, 1.0f };
		};
		const auto pixelAt = [](std::span<const std::byte> pixels, uint32_t x, uint32_t y)
		{
			const std::span<const std::byte> pixel = pixels.subspan((size_t{ y } * c_worldImageSize + x) * c_bytesPerPixel);
			return std::array<int, 3>{ static_cast<int>(pixel[0]), static_cast<int>(pixel[1]), static_cast<int>(pixel[2]) };
		};

		struct Place
		{
			const char* name;
			uint32_t x;
			uint32_t y;
			const std::array<double, 3>& color;
			bool light;
		};
		const Place places[] = { { "the surface", 32, 64, c_emissive, true }, { "the surface at a side", 0, 64, c_emissive, true },
			{ "the world sprite", 96, 32, c_spriteColor, false }, { "the background in the center", 65, 66, c_background, false },
			{ "the background in a corner", 127, 127, c_background, false } };
		const Grading gradings[] = {
			{ .name = "the defaults" },
			{ .name = "exposure 0.5", .exposure = 0.5f },
			{ .name = "exposure 0", .exposure = 0.0f },
			{ .name = "light above the largest half", .exposure = 1e6f },
			{ .name = "saturation 0", .saturation = 0.0f },
			{ .name = "saturation 1.8", .saturation = 1.8f },
			{ .name = "temperature 1", .temperature = 1.0f },
			{ .name = "temperature -1", .temperature = -1.0f },
			{ .name = "a temperature beyond a float", .temperature = 400.0f },
			{ .name = "contrast 1.3", .contrast = 1.3f },
			{ .name = "contrast 0.6", .contrast = 0.6f },
			{ .name = "contrast 0", .contrast = 0.0f },
			{ .name = "contrast 0 of black", .exposure = 0.0f, .contrast = 0.0f },
			{ .name = "a color filter", .colorFilter = { 0.5f, 1.0f, 0.2f } },
			{ .name = "a black color filter", .colorFilter = { 0.0f, 0.0f, 0.0f } },
			{ .name = "vignette 0.5", .vignette = 0.5f },
			{ .name = "vignette 3", .vignette = 3.0f },
			{ .name = "all settings", .exposure = 0.9f, .contrast = 1.2f, .saturation = 0.6f, .temperature = -0.7f, .colorFilter = { 3.0f, 2.5f, 2.0f },
				.vignette = 0.6f },
		};
		const std::vector<std::byte> plain = draw([&](Scene::Level& level, Scene::GameObject&) { build(level); });
		for (const Grading& grading : gradings)
		{
			const std::vector<std::byte> pixels = draw([&](Scene::Level& level, Scene::GameObject& camera)
			{
				build(level);
				grading.AddTo(camera);
			});
			for (const Place& place : places)
			{
				const std::array<int, 3> actual = pixelAt(pixels, place.x, place.y);
				const std::array<double, 3> color = grading.Apply(place.color, place.light, place.x, place.y);
				bool same = true;
				for (size_t i = 0; i < color.size(); i++)
				{
					same = same && std::abs(actual[i] - static_cast<int>(std::lround(color[i] * 255.0))) <= c_tolerance;
				}
				Check(same, std::format("with {} samples and {}, {} is ({:.1f}, {:.1f}, {:.1f}), not ({}, {}, {})", sampleCount, grading.name, place.name,
					color[0] * 255.0, color[1] * 255.0, color[2] * 255.0, actual[0], actual[1], actual[2]).c_str());
			}
			size_t changed = 0;
			for (const uint32_t top : c_overlayTops)
			{
				for (uint32_t y = top; y < top + c_overlaySize; y++)
				{
					for (uint32_t x = c_overlayLeft; x < c_overlayLeft + c_overlaySize; x++)
					{
						changed += pixelAt(pixels, x, y) == pixelAt(plain, x, y) ? 0 : 1;
					}
				}
			}
			Check(changed == 0, std::format("{} leaves the screen sprite and the button as they are: {} pixels changed", grading.name, changed).c_str());
		}
		Check(draw([&](Scene::Level& level, Scene::GameObject& camera)
		{
			build(level);
			camera.AddComponent<Scene::PostProcessComponent>();
		}) == plain, "a camera without post-processing draws the picture of a new component");
		const std::array<double, 3> surface = Grading{}.Apply(c_emissive, true, 32, 64);
		const std::array<int, 3> plainSurface = pixelAt(plain, 32, 64);
		Check(std::abs(plainSurface[0] - surface[0] * 255.0) <= c_tolerance && std::abs(plainSurface[1] - surface[1] * 255.0) <= c_tolerance &&
			std::abs(plainSurface[2] - surface[2] * 255.0) <= c_tolerance, "a camera without post-processing draws with the default exposure");
		const int surfaceRed = plainSurface[0];
		Check(pixelAt(plain, c_overlayLeft + 1, c_overlayTops[0] + 1)[0] < surfaceRed - 50 &&
			pixelAt(plain, c_overlayLeft + 1, c_overlayTops[1] + 1)[0] < surfaceRed - 50, "the screen sprite and the button draw over the surface");

		// What has to hold whatever the formulas above say.
		for (const float temperature : { 1.0f, -1.0f })
		{
			const std::array<int, 3> gray = pixelAt(draw([&](Scene::Level& level, Scene::GameObject& camera)
			{
				build(level);
				Grading{ .temperature = temperature }.AddTo(camera);
			}), 96, 32);
			const double luminance = 0.2126 * gray[0] + 0.7152 * gray[1] + 0.0722 * gray[2];
			Check((gray[0] > gray[2]) == (temperature > 0.0f) && std::abs(luminance - 127.5) <= c_tolerance, std::format("temperature {} turns gray "
				"into ({}, {}, {}) with the luminance {:.1f}", temperature, gray[0], gray[1], gray[2], luminance).c_str());
		}

		Check(draw([&](Scene::Level& level, Scene::GameObject&)
		{
			const Grading other = { .exposure = 3.0f, .saturation = 0.0f, .vignette = 1.0f };
			Scene::GameObject& off = *level.CreateGameObject("Camera that is off");
			off.active = false;
			off.AddComponent<Scene::CameraComponent>();
			other.AddTo(off);
			build(level);
			other.AddTo(*level.CreateGameObject("No camera"));
		}) == plain, "only the settings of the camera that draws count");

		// Light that overflows a float on the way to the scene texture.
		const std::array<int, 3> overflow = pixelAt(draw([&](Scene::Level& level, Scene::GameObject& camera)
		{
			build(level);
			level.CreateGameObject("Light")->AddComponent<Scene::DirectionalLightComponent>()->intensity = std::numeric_limits<float>::max();
			Grading{ .exposure = 1e10f }.AddTo(camera);
		}), 32, 64);
		Check(std::ranges::all_of(overflow, [](int channel) { return channel >= 250; }), std::format("light beyond a float is white: ({}, {}, {})",
			overflow[0], overflow[1], overflow[2]).c_str());

		// A translucent gray sprite over a brighter surface darkens it, however bright that is, and the other way around.
		struct Cover
		{
			float exposure;	// The light of the surface.
			float gray;
			float alpha;
		};
		for (const Cover& cover : { Cover{ 1.0f, 0.3f, 0.5f }, Cover{ 2.0f, 0.3f, 0.5f }, Cover{ 2.0f, 0.1f, 0.2f }, Cover{ 2.0f, 0.1f, 0.9f },
			Cover{ 16.0f, 0.5f, 0.6f }, Cover{ 0.1f, 0.9f, 0.3f }, Cover{ 0.3f, 0.95f, 0.8f } })
		{
			const std::vector<std::byte> pixels = draw([&](Scene::Level& level, Scene::GameObject& camera)
			{
				addMesh(level, "White.mesh", { 0.0f, 0.0f, 0.0f }, { 1.0f, 1.0f, 1.0f });
				addSprite(level, { 0.0f, 0.0f, -0.9f }, { cover.gray, cover.gray, cover.gray, cover.alpha })->translucent = true;
				Grading{ .exposure = cover.exposure }.AddTo(camera);
			});
			const int surface = pixelAt(pixels, 4, 4)[0];
			const int sprite = static_cast<int>(std::lround(cover.gray * 255.0f));
			const std::array<int, 3> covered = pixelAt(pixels, 64, 64);
			Check(std::ranges::all_of(covered, [&](int channel) { return channel > std::min(surface, sprite) && channel < std::max(surface, sprite); }),
				std::format("a sprite of {} with alpha {} over a surface of {} is between them: {}", sprite, cover.alpha, surface, covered[0]).c_str());
		}

		// A side between a surface of brightness 16 and one of 0.2: its pixels are averages of the two tone mapped colors, where those of
		// the light itself would be nearly as bright as the bright surface.
		{
			const Grading bright = { .exposure = 16.0f };
			const std::vector<std::byte> pixels = draw([&](Scene::Level& level, Scene::GameObject& camera)
			{
				addMesh(level, "Dim.mesh", { 0.0f, 0.0f, 0.0f }, { 1.0f, 1.0f, 1.0f });
				// 1 m before its origin, so 0.9 m before the camera.
				addMesh(level, "White.mesh", { 0.0f, 0.0f, 0.1f }, { 0.5f, 0.5f, 1.0f })->transform.rotation =
					Math::QuaternionFromAxisAngle({ 0.0f, 0.0f, 1.0f }, 0.3f);
				bright.AddTo(camera);
			});
			const double low = bright.Apply({ 0.0125, 0.0125, 0.0125 }, true, 64, 64)[0] * 255.0;
			const double high = bright.Apply({ 1.0, 1.0, 1.0 }, true, 64, 64)[0] * 255.0;
			std::array<size_t, RHI::c_multisampleCount + 1> averages = {};
			size_t others = 0;
			for (size_t pixel = 0; pixel < pixels.size(); pixel += c_bytesPerPixel)
			{
				const double samples = (static_cast<double>(pixels[pixel]) - low) / (high - low) * RHI::c_multisampleCount;
				const double whole = std::round(samples);
				const bool average = whole >= 0.0 && whole <= RHI::c_multisampleCount &&
					std::abs(samples - whole) * (high - low) / RHI::c_multisampleCount <= c_tolerance;
				(average ? averages[static_cast<size_t>(whole)] : others)++;
			}
			const bool multisampled = sampleCount > 1;
			Check(others == 0 && averages.front() > 0 && averages.back() > 0 && (averages[1] > 0) == multisampled && (averages[2] > 0) == multisampled &&
				(averages[3] > 0) == multisampled, std::format("with {} samples the sides of a very bright surface have {}, {}, {}, {} and {} pixels with 0 "
				"to 4 bright samples, and {} of other colors", sampleCount, averages[0], averages[1], averages[2], averages[3], averages[4], others).c_str());
		}
	}

	using Color3 = std::array<double, 3>;

	// Linear colors in rows from the top, which reads past an edge take from it.
	struct ColorImage
	{
		int width = 0;
		int height = 0;
		std::vector<Color3> colors;

		// Each color from the column and the row of its pixel.
		template <typename TColor>
		static ColorImage Create(int width, int height, TColor color)
		{
			ColorImage image = { width, height, {} };
			for (int y = 0; y < height; y++)
			{
				for (int x = 0; x < width; x++)
				{
					image.colors.push_back(color(x, y));
				}
			}
			return image;
		}

		const Color3& At(int x, int y) const
		{
			return colors[static_cast<size_t>(std::clamp(y, 0, height - 1)) * width + std::clamp(x, 0, width - 1)];
		}

		// Between the centers of the four pixels around a position in pixels.
		Color3 Sample(double x, double y) const
		{
			const double left = std::floor(x - 0.5);
			const double top = std::floor(y - 0.5);
			Color3 color = {};
			for (int corner = 0; corner < 4; corner++)
			{
				const int right = corner % 2;
				const int below = corner / 2;
				const double part = std::abs(1 - right - (x - 0.5 - left)) * std::abs(1 - below - (y - 0.5 - top));
				const Color3& pixel = At(static_cast<int>(left) + right, static_cast<int>(top) + below);
				for (size_t i = 0; i < color.size(); i++)
				{
					color[i] += part * pixel[i];
				}
			}
			return color;
		}
	};

	double LargestChannel(const Color3& color)
	{
		return std::max({ color[0], color[1], color[2] });
	}

	// The bloom of a scene of these colors for each of its pixels, as Bloom.hlsli describes it, without the intensity.
	ColorImage ExpectedBloom(const ColorImage& scene, double threshold)
	{
		const auto half = [](int size) { return (size + 1) / 2; };
		const auto add = [](Color3& sum, const Color3& color, double factor)
		{
			for (size_t i = 0; i < sum.size(); i++)
			{
				sum[i] += factor * color[i];
			}
		};
		std::vector<ColorImage> levels;
		int width = half(scene.width);
		int height = half(scene.height);
		while (levels.size() < 6 && std::min(width, height) >= 2)
		{
			const ColorImage& source = levels.empty() ? scene : levels.back();
			levels.push_back(ColorImage::Create(width, height, [&](int x, int y)
			{
				Color3 color = {};
				if (levels.empty())
				{
					double weights = 0.0;
					for (int i = 0; i < 4; i++)
					{
						const Color3& pixel = source.At(2 * x + i % 2, 2 * y + i / 2);
						add(color, pixel, 1.0 / (1.0 + LargestChannel(pixel)));
						weights += 1.0 / (1.0 + LargestChannel(pixel));
					}
					const double brightness = LargestChannel(color) / weights;
					const double glow = brightness > 0.0 ? std::max(brightness - threshold, 0.0) / brightness : 0.0;
					Color3 glowing = {};
					add(glowing, color, glow / weights);
					return glowing;
				}
				for (int i = 0; i < 9; i++)
				{
					const int column = i % 3 - 1;
					const int row = i / 3 - 1;
					const double weight = column == 0 && row == 0 ? 0.125 : column == 0 || row == 0 ? 0.0625 : 0.03125;
					add(color, source.Sample(2 * x + 1 + 2 * column, 2 * y + 1 + 2 * row), weight);
				}
				for (int i = 0; i < 4; i++)
				{
					add(color, source.Sample(2 * x + 2 * (i % 2), 2 * y + 2 * (i / 2)), 0.125);
				}
				return color;
			}));
			width = half(width);
			height = half(height);
		}
		for (size_t i = levels.size(); i-- > 1;)
		{
			const ColorImage& lower = levels[i];
			ColorImage& upper = levels[i - 1];
			upper = ColorImage::Create(upper.width, upper.height, [&](int x, int y)
			{
				Color3 color = upper.At(x, y);
				for (int corner = 0; corner < 9; corner++)
				{
					const int column = corner % 3 - 1;
					const int row = corner / 3 - 1;
					add(color, lower.Sample((x + 0.5) / 2 + column, (y + 0.5) / 2 + row), (2 - std::abs(column)) * (2 - std::abs(row)) / 16.0);
				}
				return color;
			});
		}
		return ColorImage::Create(scene.width, scene.height, [&](int x, int y)
		{
			Color3 color = {};
			if (!levels.empty())
			{
				add(color, levels[0].Sample((x + 0.5) / 2, (y + 0.5) / 2), 1.0 / levels.size());
			}
			return color;
		});
	}

	// What a camera sees that a test fills rectangle by rectangle, in pixels of a picture of this size from its top left corner, with
	// surfaces that glow with a color of their own and with sprites. Around them is the background.
	struct PictureWorld
	{
		struct Rect
		{
			float left;
			float top;
			float right;
			float bottom;
		};

		PictureWorld(const TemporaryAssets& testAssets, uint32_t pictureWidth, uint32_t pictureHeight) :
			assets(testAssets),
			width(pictureWidth),
			height(pictureHeight)
		{
			world.AddModule(CustomEngine::CreateNullInputModule());
			world.AddModule(UI::CreateUIModule(world));
			world.AddModule(Spatial::CreateSpatialModule(world, assets.root));
			level = &world.AddLevel();
			camera = level->CreateGameObject("Camera");
			camera->AddComponent<Scene::CameraComponent>();
			settings = camera->AddComponent<Scene::PostProcessComponent>();
			assets.Write("White.png", Sprites::EncodeOpaquePng({ 8, 8, std::vector<std::byte>(8 * 8 * c_bytesPerPixel, std::byte{ 255 }) }));
			assets.WriteText("White.json", R"({ "format": "CustomEngine.SpriteSheet", "version": 1, "image": "White.png", "filter": "point",
  "frames": [{ "name": "center", "x": 0, "y": 0, "width": 8, "height": 8, "pivot": [0.5, 0.5] },
    { "name": "corner", "x": 0, "y": 0, "width": 8, "height": 8, "pivot": [0, 0] }] })");
		}

		// The whole picture.
		Rect All() const
		{
			return { 0.0f, 0.0f, static_cast<float>(width), static_cast<float>(height) };
		}

		// A surface of this emissive color, each channel from 0 to 1, at a distance of 1 m or nearer over others.
		Scene::GameObject& AddLight(const Rect& rect, const Math::Vector3& emissive, float distance = 1.0f)
		{
			Scene::GameObject& gameObject = Add(rect, distance, 2.0f * std::tan(35.0f * std::numbers::pi_v<float> / 180.0f));
			gameObject.transform.position.z = 1.0f - distance;	// The quad is 1 m before its origin.
			const std::string mesh = std::format("{},{},{}.mesh", emissive.x, emissive.y, emissive.z);
			assets.Write(mesh, Meshes::SaveMesh(ViewQuad({ .baseColor = { 0.0f, 0.0f, 0.0f, 1.0f }, .roughness = 1.0f, .emissive = emissive }, 1.0f)));
			gameObject.AddComponent<Scene::MeshRenderer>()->mesh = mesh;
			return gameObject;
		}

		Scene::GameObject& AddSprite(const Rect& rect, const Math::Vector4& color, float distance = 0.5f)
		{
			Scene::GameObject& gameObject = Add(rect, distance, 1.0f);
			Sprites::SpriteRenderer& sprite = *gameObject.AddComponent<Sprites::SpriteRenderer>();
			sprite.sheet = "White.json";
			sprite.frame = "center";
			sprite.pixelsPerUnit = 8.0f;
			sprite.color = color;
			sprite.translucent = color.w < 1.0f;
			return gameObject;
		}

		const TemporaryAssets& assets;
		const uint32_t width;
		const uint32_t height;
		Scene::World world;
		Scene::Level* level;
		Scene::GameObject* camera;
		Scene::PostProcessComponent* settings;

	private:
		// A game object that scales a square with sides of `size` m to the rectangle.
		Scene::GameObject& Add(const Rect& rect, float distance, float size)
		{
			// The camera sees 70 degrees from the bottom to the top, or twice as much in a picture that is taller than wide.
			const float viewHeight = 2.0f * distance * std::tan((width < height ? 70.0f : 35.0f) * std::numbers::pi_v<float> / 180.0f);
			const float pixel = viewHeight / height;
			Scene::GameObject& gameObject = *level->CreateGameObject("Rectangle");
			gameObject.transform.position = { ((rect.left + rect.right) / 2.0f - width / 2.0f) * pixel,
				(height / 2.0f - (rect.top + rect.bottom) / 2.0f) * pixel, -distance };
			gameObject.transform.scale = { (rect.right - rect.left) * pixel / size, (rect.bottom - rect.top) * pixel / size, 1.0f };
			return gameObject;
		}
	};

	constexpr RHI::Format c_pictureFormat = RHI::Format::R16G16B16A16Float;	// For the render target of DrawPicture.

	// Draws a frame of the world with a renderer for c_pictureFormat and the output size of the picture. The renderer gets the light
	// limits, if there are any, while the frame records, as RhiGraphics sets them.
	ColorImage DrawPicture(RHI::Device& device, CustomEngine::WorldRenderer& renderer, PictureWorld& picture,
		const std::optional<Scene::LightLimits>& limits = std::nullopt)
	{
		picture.world.Update(c_frameSeconds);
		RHI::D3D12Device& native = static_cast<RHI::D3D12Device&>(device);
		const TestRenderTarget target = CreateRenderTarget(native, picture.width, picture.height, {}, c_pictureFormat);
		RHI::CommandList& commandList = device.BeginFrame();
		if (limits)
		{
			renderer.SetLightLimits(*limits);
		}
		renderer.Render(commandList, *target.Texture, picture.world);
		device.SubmitFrame();
		const std::vector<std::byte> bytes = ReadTexture(native, *target.Resource.Get());
		std::vector<uint16_t> halves(bytes.size() / sizeof(uint16_t));
		std::memcpy(halves.data(), bytes.data(), bytes.size());
		return ColorImage::Create(static_cast<int>(picture.width), static_cast<int>(picture.height), [&](int x, int y)
		{
			const size_t pixel = (static_cast<size_t>(y) * picture.width + x) * 4;
			return Color3{ Environments::FromHalf(halves[pixel]), Environments::FromHalf(halves[pixel + 1]), Environments::FromHalf(halves[pixel + 2]) };
		});
	}

	// How a color of the scene shows without grading: light, or a color that shows as it is.
	Color3 Shown(Color3 color, bool light = true)
	{
		if (light)
		{
			color = PbrNeutral(color);
		}
		for (double& channel : color)
		{
			channel = std::clamp(channel, 0.0, 1.0);
		}
		return color;
	}

	double LargestDifference(const ColorImage& a, const ColorImage& b)
	{
		double largest = 0.0;
		for (size_t pixel = 0; pixel < a.colors.size(); pixel++)
		{
			for (size_t i = 0; i < 3; i++)
			{
				largest = std::max(largest, std::abs(a.colors[pixel][i] - b.colors[pixel][i]));
			}
		}
		return largest;
	}

	void TestBloom(RHI::Device& device, uint32_t sampleCount)
	{
		constexpr double c_tolerance = 0.003;	// Of linear colors from 0 to 1, for the 16-bit floats of the scene and of the levels.
		const TemporaryAssets assets;
		CustomEngine::WorldRenderer renderer(device, c_pictureFormat, sampleCount, assets.root, {});
		const auto setSize = [&](uint32_t width, uint32_t height) { renderer.SetOutputSize(width, height, width, height); };

		// Two bright places with sharp and with blurred surroundings over a dim surface, next to a sprite and the background, in pictures
		// of sizes with and without remainders, on one renderer.
		struct Size
		{
			uint32_t width;
			uint32_t height;
		};
		for (const Size size : { Size{ 128, 128 }, Size{ 101, 67 }, Size{ 40, 5 }, Size{ 5, 3 }, Size{ 4, 4 }, Size{ 128, 72 } })
		{
			constexpr float c_exposure = 12.0f;
			constexpr Math::Vector3 c_dim = { 0.02f, 0.01f, 0.03f };
			constexpr Math::Vector3 c_bright = { 1.0f, 0.5f, 0.2f };
			constexpr Math::Vector3 c_middle = { 0.1f, 0.2f, 0.3f };
			constexpr Math::Vector4 c_sprite = { 0.2f, 0.4f, 0.1f, 1.0f };
			const auto part = [](uint32_t whole, float share) { return std::floor(static_cast<float>(whole) * share); };
			setSize(size.width, size.height);
			PictureWorld picture(assets, size.width, size.height);
			const PictureWorld::Rect all = { 0.0f, 0.0f, static_cast<float>(size.width), part(size.height, 0.9f) };
			const PictureWorld::Rect bright = { part(size.width, 0.2f), part(size.height, 0.3f), part(size.width, 0.2f) + 3.0f, part(size.height, 0.3f) + 1.0f };
			const PictureWorld::Rect middle = { part(size.width, 0.5f), 0.0f, part(size.width, 0.8f), part(size.height, 0.5f) };
			const PictureWorld::Rect sprite = { part(size.width, 0.7f), part(size.height, 0.4f), static_cast<float>(size.width), part(size.height, 0.8f) };
			picture.AddLight(all, c_dim);
			picture.AddLight(middle, c_middle, 0.9f);
			picture.AddLight(bright, c_bright, 0.8f);
			picture.AddSprite(sprite, c_sprite);
			const auto isIn = [](const PictureWorld::Rect& rect, int x, int y)
			{
				return x >= rect.left && x < rect.right && y >= rect.top && y < rect.bottom;
			};
			const auto isLight = [&](int x, int y) { return !isIn(sprite, x, y) && (isIn(bright, x, y) || isIn(middle, x, y) || isIn(all, x, y)); };
			const ColorImage scene = ColorImage::Create(static_cast<int>(size.width), static_cast<int>(size.height), [&](int x, int y)
			{
				if (!isLight(x, y))
				{
					return isIn(sprite, x, y) ? Color3{ c_sprite.x, c_sprite.y, c_sprite.z } :
						Color3{ c_worldBackgroundColor.Red, c_worldBackgroundColor.Green, c_worldBackgroundColor.Blue };
				}
				const Math::Vector3& color = isIn(bright, x, y) ? c_bright : isIn(middle, x, y) ? c_middle : c_dim;
				return Color3{ color.x * c_exposure, color.y * c_exposure, color.z * c_exposure };
			});
			picture.settings->exposure = c_exposure;
			const ColorImage without = DrawPicture(device, renderer, picture);
			for (const float threshold : { 1.0f, 0.0f, 2.5f })
			{
				constexpr float c_intensity = 0.4f;
				const ColorImage bloom = ExpectedBloom(scene, threshold);
				const ColorImage expected = ColorImage::Create(scene.width, scene.height, [&](int x, int y)
				{
					Color3 color = scene.At(x, y);
					for (size_t i = 0; i < color.size(); i++)
					{
						color[i] += c_intensity * bloom.At(x, y)[i];
					}
					return Shown(color, isLight(x, y));
				});
				picture.settings->bloomIntensity = c_intensity;
				picture.settings->bloomThreshold = threshold;
				const ColorImage drawn = DrawPicture(device, renderer, picture);
				const double difference = LargestDifference(drawn, expected);
				Check(difference <= c_tolerance && (threshold > 1.0f || LargestDifference(drawn, without) > 10.0 * c_tolerance), std::format("with {} samples a picture of {} x {} "
					"pixels and the threshold {} has the bloom of its formula: up to {:.5f} off", sampleCount, size.width, size.height, threshold,
					difference).c_str());
			}
			picture.settings->bloomIntensity = 0.0f;
			Check(DrawPicture(device, renderer, picture).colors == without.colors, "the bloom intensity 0 leaves the picture exactly as it is");
		}

		// What has to hold whatever the formulas above say: a bright square in the center glows alike to all sides, less and less away from
		// it, across the whole picture.
		{
			constexpr int c_size = 128;
			constexpr int c_squareStart = 60;
			constexpr int c_squareEnd = 68;
			constexpr double c_symmetryTolerance = 0.0005;
			// With several samples the sides run through the middle of pixels, where two of four samples see the square, on opposite sides
			// not the same ones: only all of them together glow alike.
			const float inset = sampleCount > 1 ? 0.5f : 0.0f;
			setSize(c_size, c_size);
			PictureWorld picture(assets, c_size, c_size);
			picture.AddLight(picture.All(), { 0.01f, 0.01f, 0.01f });
			picture.AddLight({ c_squareStart + inset, c_squareStart + inset, c_squareEnd - inset, c_squareEnd - inset }, { 1.0f, 1.0f, 1.0f }, 0.9f);
			picture.settings->exposure = 10.0f;
			const ColorImage without = DrawPicture(device, renderer, picture);
			picture.settings->bloomIntensity = 1.0f;
			const ColorImage with = DrawPicture(device, renderer, picture);
			const auto glow = [&](int x, int y) { return with.At(x, y)[0] - without.At(x, y)[0]; };
			double asymmetry = 0.0;
			bool fades = true;
			for (int y = 0; y < c_size; y++)
			{
				for (int x = 0; x < c_size; x++)
				{
					asymmetry = std::max({ asymmetry, std::abs(glow(x, y) - glow(c_size - 1 - x, y)), std::abs(glow(x, y) - glow(x, c_size - 1 - y)),
						std::abs(glow(x, y) - glow(y, x)) });
				}
				fades = fades && (y <= c_squareEnd || glow(c_size / 2, y) <= glow(c_size / 2, y - 1) + c_symmetryTolerance);
			}
			Check(asymmetry <= c_symmetryTolerance, std::format("with {} samples a square in the center glows alike to all sides: {:.5f} apart", sampleCount,
				asymmetry).c_str());
			Check(fades && glow(c_size / 2, c_squareEnd) > 10.0 * glow(c_size / 2, c_size - 1) && glow(c_size / 2, c_size - 1) > 0.0, std::format("the glow "
				"fades from {:.4f} beside the square to {:.4f} at the side of the picture", glow(c_size / 2, c_squareEnd), glow(c_size / 2, c_size - 1)).c_str());

			picture.settings->exposure = 0.99f;	// Everything below the threshold.
			const ColorImage dark = DrawPicture(device, renderer, picture);
			picture.settings->bloomIntensity = 0.0f;
			Check(dark.colors == DrawPicture(device, renderer, picture).colors, "a picture below the threshold does not glow");
		}

		// Light that is the same everywhere glows by what it has above the threshold.
		{
			constexpr float c_exposure = 2.0f;
			constexpr float c_threshold = 0.5f;
			constexpr float c_intensity = 0.25f;
			setSize(96, 64);
			PictureWorld picture(assets, 96, 64);
			picture.AddLight(picture.All(), { 0.4f, 0.2f, 0.1f });
			picture.settings->exposure = c_exposure;
			picture.settings->bloomIntensity = c_intensity;
			picture.settings->bloomThreshold = c_threshold;
			const ColorImage drawn = DrawPicture(device, renderer, picture);
			constexpr double c_scale = c_exposure * (1.0 + c_intensity * (0.4 * c_exposure - c_threshold) / (0.4 * c_exposure));
			const Color3 expected = Shown({ 0.4 * c_scale, 0.2 * c_scale, 0.1 * c_scale });
			Check(LargestDifference(drawn, ColorImage::Create(96, 64, [&](int, int) { return expected; })) <= c_tolerance,
				std::format("an even light is brighter by its part above the threshold times the intensity: {:.4f}, not {:.4f}", expected[0],
					drawn.At(48, 32)[0]).c_str());
		}

		// Pictures too small for a level, and those after them.
		for (const Size size : { Size{ 1, 1 }, Size{ 2, 1 }, Size{ 1, 2 }, Size{ 3, 200 }, Size{ 200, 2 } })
		{
			setSize(size.width, size.height);
			PictureWorld picture(assets, size.width, size.height);
			picture.AddLight(picture.All(), { 1.0f, 0.5f, 0.2f });
			picture.settings->exposure = 0.7f;
			const ColorImage without = DrawPicture(device, renderer, picture);
			picture.settings->bloomIntensity = 1.0f;
			picture.settings->bloomThreshold = 0.0f;
			const bool tooSmall = std::min(size.width, size.height) < 3;
			const double difference = LargestDifference(DrawPicture(device, renderer, picture), without);
			Check(tooSmall ? difference == 0.0 : difference > c_tolerance, std::format("a picture of {} x {} pixels {}", size.width, size.height,
				tooSmall ? "does not glow" : "glows").c_str());
		}

		// The brightest light of the scene texture over the left half of the picture, also from light that overflows a float before it.
		for (const bool overflow : { false, true })
		{
			const float intensity = overflow ? std::numeric_limits<float>::max() : 1.0f;
			setSize(64, 64);
			PictureWorld picture(assets, 64, 64);
			picture.AddLight(picture.All(), { 0.0f, 0.0f, 0.0f });
			picture.AddLight({ 0.0f, 0.0f, 32.0f, 64.0f }, { 1.0f, 1.0f, 1.0f }, 0.9f);
			if (overflow)
			{
				picture.level->CreateGameObject("Light")->AddComponent<Scene::DirectionalLightComponent>()->intensity = std::numeric_limits<float>::max();
			}
			picture.settings->exposure = std::numeric_limits<float>::max();
			picture.settings->bloomIntensity = intensity;
			const ColorImage drawn = DrawPicture(device, renderer, picture);
			Check(std::ranges::all_of(drawn.colors, [](const Color3& color) { return color[0] >= 0.95 && color[1] >= 0.95 && color[2] >= 0.95; }),
				std::format("with {} samples the glow of the intensity {} of light beyond a float is white", sampleCount, intensity).c_str());
		}

		// An infinite color, which only sprites and particles can put into the scene texture, glows as the brightest light does, rather than
		// spread what is not a number. The sprite is opaque, as blending may clamp it first (Direct3D 11.3 specification, 17.5).
		{
			constexpr float c_infinity = std::numeric_limits<float>::infinity();
			setSize(64, 64);
			PictureWorld picture(assets, 64, 64);
			picture.AddLight(picture.All(), { 0.1f, 0.1f, 0.1f });
			picture.AddSprite({ 28.0f, 28.0f, 36.0f, 36.0f }, { c_infinity, c_infinity, c_infinity, 1.0f });
			picture.settings->bloomIntensity = 1.0f;
			const ColorImage drawn = DrawPicture(device, renderer, picture);
			Check(std::ranges::all_of(drawn.colors, [](const Color3& color) { return color[0] >= 0.95 && color[1] >= 0.95 && color[2] >= 0.95; }),
				std::format("with {} samples the glow of an infinite color is white", sampleCount).c_str());
		}

		// What draws over the world neither glows nor takes the glow.
		{
			constexpr int c_overlaySize = 16;
			constexpr std::array<int, 2> c_overlayTops = { 8, 40 };	// Of a screen sprite and a button, each 8 pixels from the left.
			setSize(64, 64);
			PictureWorld picture(assets, 64, 64);
			picture.AddLight(picture.All(), { 0.3f, 0.3f, 0.3f });
			Sprites::ScreenSprite& screen = *picture.level->CreateGameObject("Screen sprite")->AddComponent<Sprites::ScreenSprite>();
			screen.sheet = "White.json";
			screen.frame = "corner";
			screen.position = { 8.0f, static_cast<float>(c_overlayTops[0]) };
			screen.scale = c_overlaySize / 8.0f;
			screen.color = { 1.0f, 1.0f, 1.0f, 1.0f };
			Scene::GameObject& buttonObject = *picture.level->CreateGameObject("Button");
			UI::ScreenRect& rect = *buttonObject.AddComponent<UI::ScreenRect>();
			rect.position = { 8.0f, static_cast<float>(c_overlayTops[1]) };
			rect.size = { c_overlaySize, c_overlaySize };
			buttonObject.AddComponent<UI::Button>()->normalColor = { 0.3f, 0.6f, 0.1f, 1.0f };
			picture.settings->exposure = 1.0f;
			const ColorImage without = DrawPicture(device, renderer, picture);
			picture.settings->bloomIntensity = 1.0f;
			picture.settings->bloomThreshold = 0.0f;
			const ColorImage with = DrawPicture(device, renderer, picture);
			const Color3 surface = with.At(60, 60);
			size_t wrong = 0;
			for (int y = 0; y < 64; y++)
			{
				for (int x = 0; x < 64; x++)
				{
					const bool overlay = x >= 8 && x < 8 + c_overlaySize && std::ranges::any_of(c_overlayTops, [&](int top) { return y >= top && y < top + c_overlaySize; });
					wrong += overlay ? with.At(x, y) != without.At(x, y) : with.At(x, y) != surface || surface == without.At(x, y);
				}
			}
			Check(wrong == 0, std::format("the screen sprite and the button neither glow nor take the glow: {} pixels are wrong", wrong).c_str());
		}
	}

	// A surface through the points (x, z) from the left to the right, as a camera at the origin that looks along -z sees them, up to
	// `half` above and below it, with its fronts toward the camera.
	Meshes::MeshData Fold(Meshes::Submesh submesh, std::span<const Math::Vector2> points, float half)
	{
		Meshes::MeshData mesh;
		for (size_t i = 0; i + 1 < points.size(); i++)
		{
			const Math::Vector2 a = points[i];
			const Math::Vector2 b = points[i + 1];
			const float length = std::hypot(b.x - a.x, b.y - a.y);
			const Math::Vector3 right = { (b.x - a.x) / length, 0.0f, (b.y - a.y) / length };
			const Math::Vector3 normal = { -right.z, 0.0f, right.x };
			const Math::Vector4 tangent = { right.x, 0.0f, right.z, 1.0f };
			const uint32_t first = static_cast<uint32_t>(mesh.vertices.size());
			mesh.vertices.insert(mesh.vertices.end(), { { { a.x, -half, a.y }, { 0.0f, 1.0f }, normal, tangent }, { { b.x, -half, b.y }, { 1.0f, 1.0f }, normal, tangent },
				{ { b.x, half, b.y }, { 1.0f, 0.0f }, normal, tangent }, { { a.x, half, a.y }, { 0.0f, 0.0f }, normal, tangent } });
			mesh.meshletVertices.insert(mesh.meshletVertices.end(), { first, first + 1, first + 2, first + 3 });
			mesh.triangles.insert(mesh.triangles.end(), { Meshes::PackTriangle(first, first + 2, first + 1), Meshes::PackTriangle(first, first + 3, first + 2) });
		}
		const uint32_t count = static_cast<uint32_t>(mesh.vertices.size());
		mesh.meshlets = { { 0, count, 0, count / 2 } };
		mesh.meshletBounds = { Meshes::EncloseMeshlet(mesh, mesh.meshlets[0]) };
		submesh.meshletCount = 1;
		mesh.submeshes = { std::move(submesh) };
		return mesh;
	}

	// A matte gray surface, whose color depends on the light alone.
	const Meshes::Submesh c_grayMaterial = { .baseColor = { 0.5f, 0.5f, 0.5f, 1.0f }, .roughness = 1.0f };

	// The gray light that the tone mapping (PbrNeutral) shows as this color, below the light that it compresses.
	double LightOf(const Color3& shown)
	{
		return shown[0] >= 0.04 ? shown[0] + 0.04 : std::sqrt(shown[0] / 6.25);
	}

	// Gives a picture light of 1 from all around.
	Scene::EnvironmentComponent& AddWhiteEnvironment(PictureWorld& picture)
	{
		const std::vector<uint16_t> white(size_t{ RHI::c_cubeFaces } * Environments::c_halvesPerTexel, Environments::ToHalf(1.0f));
		picture.assets.Write("White.environment", Environments::SaveEnvironment({ .specularSize = 1, .specularMipCount = 1, .irradianceSize = 1,
			.specular = white, .irradiance = white }));
		Scene::EnvironmentComponent& environment = *picture.level->CreateGameObject("Environment")->AddComponent<Scene::EnvironmentComponent>();
		environment.environment = "White.environment";
		return environment;
	}

	Scene::GameObject& AddFold(PictureWorld& picture, std::span<const Math::Vector2> points, float half = 5.0f, const Meshes::Submesh& material = c_grayMaterial)
	{
		static int s_count = 0;	// The renderer and the spatial module load each path once.
		Scene::GameObject& gameObject = *picture.level->CreateGameObject("Fold");
		const std::string mesh = std::format("Fold{}.mesh", s_count++);
		picture.assets.Write(mesh, Meshes::SaveMesh(Fold(material, points, half)));
		gameObject.AddComponent<Scene::MeshRenderer>()->mesh = mesh;
		return gameObject;
	}

	// The picture that shows the folds of TestAmbientOcclusion, and the radius of the ambient occlusion in meters.
	constexpr uint32_t c_foldWidth = 512;
	constexpr uint32_t c_foldHeight = 256;
	constexpr float c_foldRadius = 0.5f;

	// Folds of gray surfaces in light from all around show what the ambient occlusion darkens: where surfaces face each other, up to its
	// radius, and only the light of the environment.
	void TestAmbientOcclusion(RHI::Device& device, uint32_t sampleCount)
	{
		constexpr int c_center = c_foldWidth / 2;	// The column right of the edge of the folds.
		constexpr double c_tolerance = 0.01;	// Of what is left of the light, for its 8 bits and the pattern that the blur leaves.
		const TemporaryAssets assets;
		CustomEngine::WorldRenderer renderer(device, c_pictureFormat, sampleCount, assets.root, {});
		const auto setSize = [&](uint32_t width, uint32_t height) { renderer.SetOutputSize(width, height, width, height); };
		setSize(c_foldWidth, c_foldHeight);
		const auto setOcclusion = [](PictureWorld& picture, float intensity, float radius = c_foldRadius)
		{
			picture.settings->exposure = 1.0f;
			picture.settings->ambientOcclusionIntensity = intensity;
			picture.settings->ambientOcclusionRadius = radius;
		};
		// What ambient occlusion leaves of the light in each pixel, 1 where it changes nothing.
		const auto occlusion = [&](PictureWorld& picture, float intensity = 1.0f, float radius = c_foldRadius)
		{
			setOcclusion(picture, 0.0f);
			const ColorImage without = DrawPicture(device, renderer, picture);
			setOcclusion(picture, intensity, radius);
			const ColorImage with = DrawPicture(device, renderer, picture);
			return ColorImage::Create(with.width, with.height, [&](int x, int y)
			{
				const double left = LightOf(with.At(x, y)) / LightOf(without.At(x, y));
				return Color3{ left, left, left };
			});
		};
		// The most that ambient occlusion takes from the light in any pixel or adds to it.
		const auto largestChange = [&](PictureWorld& picture, float intensity = 1.0f, float radius = c_foldRadius)
		{
			double largest = 0.0;
			for (const Color3& left : occlusion(picture, intensity, radius).colors)
			{
				const double change = std::abs(1.0 - left[0]);
				largest = std::isnan(change) ? std::numeric_limits<double>::infinity() : std::max(largest, change);
			}
			return largest;
		};
		// Two walls that meet at a right angle in the middle of the picture, the edge at the distance behind them or before them.
		const auto concave = [](float distance)
		{
			const float side = 0.95f * distance;
			return std::array{ Math::Vector2{ -side, side - distance }, Math::Vector2{ 0.0f, -distance }, Math::Vector2{ side, side - distance } };
		};
		const auto convex = [](float distance)
		{
			return std::array{ Math::Vector2{ -10.0f, -10.0f - distance }, Math::Vector2{ 0.0f, -distance }, Math::Vector2{ 10.0f, -10.0f - distance } };
		};
		// The average of each column over the middle rows, whose samples all lie in the picture.
		struct Column
		{
			double average;
			double spread;	// From the least to the most.
		};
		constexpr int c_rows = c_foldHeight / 2;
		const auto columnsOf = [](const ColorImage& image)
		{
			std::vector<Column> columns;
			for (int x = 0; x < image.width; x++)
			{
				double sum = 0.0;
				double least = image.At(x, image.height / 2)[0];
				double most = least;
				for (int y = (image.height - c_rows) / 2; y < (image.height + c_rows) / 2; y++)
				{
					const double left = image.At(x, y)[0];
					sum += left;
					least = std::min(least, left);
					most = std::max(most, left);
				}
				columns.push_back({ sum / c_rows, most - least });
			}
			return columns;
		};
		const auto foldColumns = [&](std::span<const Math::Vector2> points, float intensity = 1.0f, float radius = c_foldRadius, uint32_t width = c_foldWidth,
			uint32_t height = c_foldHeight)
		{
			PictureWorld picture(assets, width, height);
			AddWhiteEnvironment(picture);
			AddFold(picture, points);
			return columnsOf(occlusion(picture, intensity, radius));
		};
		const auto largestDifference = [](std::span<const Column> a, std::span<const Column> b)
		{
			double largest = 0.0;
			for (int i = -100; i < 100; i++)	// From the edge of the fold, as the pictures may have other widths.
			{
				largest = std::max(largest, std::abs(a[static_cast<int>(a.size() / 2) + i].average - b[static_cast<int>(b.size() / 2) + i].average));
			}
			return largest;
		};
		// Meters along a wall of a concave fold 1 m away from its edge to the middle of a column right of it.
		const auto metersToEdge = [](int column)
		{
			const double slope = (column + 0.5 - c_center) * 2.0 * std::tan(35.0 * std::numbers::pi / 180.0) / c_foldHeight;
			return std::numbers::sqrt2 * slope / (1.0 + slope);
		};

		const std::vector<Column> folded = foldColumns(concave(1.0f));
		{
			const double edge = folded[c_center].average;
			Check(edge >= 0.42 && edge <= 0.58, std::format("with {} samples about half of the light reaches the edge between two walls: {:.3f}", sampleCount,
				edge).c_str());
			bool fades = true;
			bool ends = true;
			double asymmetry = 0.0;
			double spread = 0.0;
			for (int x = c_center; x < static_cast<int>(c_foldWidth); x++)
			{
				const Column& column = folded[x];
				fades = fades && (x == c_center || column.average >= folded[x - 1].average - 0.002) && (metersToEdge(x) > 0.5 * c_foldRadius || column.average < 0.99);
				ends = ends && (metersToEdge(x) < 1.1 * c_foldRadius || (column.average == 1.0 && column.spread == 0.0));
				asymmetry = std::max(asymmetry, std::abs(column.average - folded[c_foldWidth - 1 - x].average));
				spread = std::max(spread, column.spread);
			}
			Check(fades, "the walls get lighter away from their edge, and are still darker at half the radius from it");
			Check(ends, "the walls get all the light farther than the radius from their edge");
			Check(asymmetry <= c_tolerance, std::format("both walls are as dark: {:.4f} apart", asymmetry).c_str());
			Check(spread <= 0.06, std::format("the pattern of the samples hardly shows along the edge: {:.4f}", spread).c_str());
		}

		// The settings.
		{
			const std::vector<Column> half = foldColumns(concave(1.0f), 0.5f);
			double difference = 0.0;
			for (size_t x = 0; x < folded.size(); x++)
			{
				difference = std::max(difference, std::abs(1.0 - half[x].average - 0.5 * (1.0 - folded[x].average)));
			}
			Check(difference <= c_tolerance, std::format("half the intensity darkens half as much: {:.4f} off", difference).c_str());
			const std::vector<Column> narrow = foldColumns(concave(1.0f), 1.0f, 0.4f * c_foldRadius);
			bool narrower = narrow[c_center].average < 0.8;
			for (int x = c_center; x < static_cast<int>(c_foldWidth); x++)
			{
				narrower = narrower && (metersToEdge(x) < 1.1 * 0.4 * c_foldRadius || narrow[x].average == 1.0);
			}
			Check(narrower, "a smaller radius darkens only what is nearer to the edge");
			const std::vector<Column> most = foldColumns(concave(1.0f), std::numeric_limits<float>::max());
			Check(most[c_center].average <= 0.01 && most.front().average == 1.0, std::format("with {} samples the largest intensity leaves no light at the "
				"edge, {:.3f}, and all of it where nothing is near", sampleCount, most[c_center].average).c_str());

			PictureWorld picture(assets, c_foldWidth, c_foldHeight);
			AddWhiteEnvironment(picture);
			AddFold(picture, concave(1.0f));
			Check(largestChange(picture) > 0.4 && largestChange(picture, 0.0f) == 0.0 && largestChange(picture, 1.0f, 0.0f) == 0.0,
				"the intensity 0 and the radius 0 leave the picture exactly as it is");
		}

		// Surfaces that nothing near hides from the light keep all of it, exactly.
		{
			struct Case
			{
				const char* name;
				std::vector<std::vector<Math::Vector2>> folds;
				float intensity = 1.0f;
				float radius = c_foldRadius;
				float farZ = 100.0f;
				float roll = 0.0f;	// Radians around the view.
				double tolerance = 0.0;
			};
			const std::array bent = convex(1.0f);
			for (const Case& flat : {
				Case{ "a wall", { { { -10.0f, -1.0f }, { 10.0f, -1.0f } } } },
				Case{ "a wall at the largest intensity", { { { -10.0f, -1.0f }, { 10.0f, -1.0f } } }, std::numeric_limits<float>::max() },
				Case{ "a wall far away at the largest settings", { { { -100.0f, -20.0f }, { 100.0f, -20.0f } } }, std::numeric_limits<float>::max(),
					std::numeric_limits<float>::max() },
				Case{ "a wall close to the camera", { { { -1.0f, -0.02f }, { 1.0f, -0.02f } } } },
				Case{ "a wall right before the far plane", { { { -10.0f, -1.99f }, { 10.0f, -1.99f } } }, 1.0f, c_foldRadius, 2.0f },
				Case{ "a wall seen along itself", { { { -0.5f, -0.2f }, { -0.5f, -99.0f } } }, 1.0f, c_foldRadius, 100.0f, 0.3f },
				Case{ "a slanted wall", { { { -2.0f, -1.0f }, { 48.0f, -99.0f } } }, 1.0f, c_foldRadius, 100.0f, 1.2f },
				Case{ "an edge toward the camera", { { bent.begin(), bent.end() } } },
				// The neighbors of a pixel there can lie on both walls, which turns its normal a little, and more where one of them is seen
				// almost along itself. The blur hides most of that.
				Case{ "a slanted edge toward the camera", { { bent.begin(), bent.end() } }, 1.0f, c_foldRadius, 100.0f, 0.2f, 0.02 },
				Case{ "a slanted edge of a wall seen almost along itself", { { { 0.45f, -3.0f }, { 0.2f, -1.0f }, { 10.0f, -1.0f } } }, 1.0f, c_foldRadius, 100.0f, 0.2f,
					0.065 },
				Case{ "a wall behind the back of another", { { { 0.0f, -0.9f }, { -10.0f, -0.9f } }, { { -10.0f, -1.0f }, { 10.0f, -1.0f } } } },
				Case{ "a wall far before another", { { { -10.0f, -1.0f }, { 0.0f, -1.0f } }, { { -10.0f, -3.0f }, { 10.0f, -3.0f } } } } })
			{
				PictureWorld picture(assets, c_foldWidth, c_foldHeight);
				picture.camera->GetComponent<Scene::CameraComponent>()->farZ = flat.farZ;
				AddWhiteEnvironment(picture);
				for (const std::vector<Math::Vector2>& points : flat.folds)
				{
					AddFold(picture, points).transform.rotation = Math::QuaternionFromAxisAngle({ 0.0f, 0.0f, 1.0f }, flat.roll);
				}
				const double change = largestChange(picture, flat.intensity, flat.radius);
				Check(change <= flat.tolerance, std::format("with {} samples {} gets all the light: {:.4f} changes", sampleCount, flat.name, change).c_str());
			}
		}

		// A wall just before another one takes light from that one beside it, not the other way around.
		{
			PictureWorld picture(assets, c_foldWidth, c_foldHeight);
			AddWhiteEnvironment(picture);
			AddFold(picture, std::array{ Math::Vector2{ -10.0f, -1.0f }, Math::Vector2{ 0.0f, -1.0f } });
			AddFold(picture, std::array{ Math::Vector2{ -10.0f, -1.2f }, Math::Vector2{ 10.0f, -1.2f } });
			const std::vector<Column> columns = columnsOf(occlusion(picture));
			Check(columns[c_center - 2].average == 1.0 && columns[c_center + 2].average < 0.95 && columns.back().average == 1.0, std::format("of two walls the "
				"one behind is darker beside the one before it: {:.3f} and {:.3f}", columns[c_center + 2].average, columns[c_center - 2].average).c_str());
		}

		// Near the camera the radius is a part of the height of the picture, so a fold looks the same from everywhere there. A picture that
		// is taller than wide has twice the angle of view: one as fine as the other has the same folds.
		{
			const double close = largestDifference(foldColumns(concave(0.1f), 1.0f, 5.0f), foldColumns(concave(1.0f), 1.0f, 5.0f));
			Check(close <= c_tolerance, std::format("a fold close to the camera is as dark as a larger one farther away: {:.4f} apart", close).c_str());
			constexpr uint32_t c_narrowWidth = 400;
			setSize(c_narrowWidth, c_foldHeight);
			const std::vector<Column> narrow = foldColumns(concave(1.0f), 1.0f, 5.0f, c_narrowWidth);
			setSize(c_foldWidth, c_foldHeight);
			const double widths = largestDifference(narrow, foldColumns(concave(1.0f), 1.0f, 5.0f));
			Check(widths <= c_tolerance, std::format("a fold is as dark in a picture of another width: {:.4f} apart", widths).c_str());
			PictureWorld picture(assets, c_foldWidth, c_foldHeight);
			Scene::CameraComponent& camera = *picture.camera->GetComponent<Scene::CameraComponent>();
			camera.nearZ = 0.04f;
			camera.farZ = 5.0f;
			AddWhiteEnvironment(picture);
			AddFold(picture, concave(1.0f));
			const double planes = largestDifference(columnsOf(occlusion(picture)), folded);
			Check(planes <= c_tolerance, std::format("a fold is as dark between another near and far plane: {:.4f} apart", planes).c_str());
			constexpr float c_small = 0.3f;	// Shorter than the part of the height.
			const std::vector<Column> wide = foldColumns(concave(1.0f), 1.0f, c_small);
			constexpr uint32_t c_tallWidth = 250;
			constexpr uint32_t c_tallHeight = 1004;	// tan(70 degrees) / tan(35 degrees) times c_foldHeight.
			setSize(c_tallWidth, c_tallHeight);
			const double tall = largestDifference(foldColumns(concave(1.0f), 1.0f, c_small, c_tallWidth, c_tallHeight), wide);
			Check(tall <= 2.0 * c_tolerance, std::format("a fold is as dark in a picture that is taller than wide: {:.4f} apart", tall).c_str());
		}

		// Pictures of other sizes, down to one pixel, on the same renderer, then the first one again.
		{
			struct Size
			{
				uint32_t width;
				uint32_t height;
			};
			for (const Size size : { Size{ 1, 1 }, Size{ 2, 1 }, Size{ 1, 2 }, Size{ 3, 200 }, Size{ 200, 3 }, Size{ 61, 43 } })
			{
				setSize(size.width, size.height);
				PictureWorld picture(assets, size.width, size.height);
				AddWhiteEnvironment(picture);
				AddFold(picture, std::array{ Math::Vector2{ -10.0f, -1.0f }, Math::Vector2{ 10.0f, -1.0f } });
				const double change = largestChange(picture);
				Check(change == 0.0, std::format("a wall gets all the light in a picture of {} x {} pixels: {:.4f} changes", size.width, size.height, change).c_str());
			}
			setSize(c_foldWidth, c_foldHeight);
			Check(largestDifference(foldColumns(concave(1.0f)), folded) == 0.0, "a picture is the same after pictures of other sizes");
		}

		// Only the light of the environment gets darker: not that of lights, nor emissive colors.
		{
			Meshes::Submesh material = c_grayMaterial;
			material.emissive = { 0.1f, 0.1f, 0.1f };
			PictureWorld picture(assets, c_foldWidth, c_foldHeight);
			AddFold(picture, concave(1.0f), 5.0f, material);
			picture.level->CreateGameObject("Light")->AddComponent<Scene::DirectionalLightComponent>()->intensity = 0.5f;
			Check(largestChange(picture) == 0.0, "ambient occlusion leaves the light of lights and emissive colors as they are");
			const ColorImage others = DrawPicture(device, renderer, picture);
			PictureWorld ambient(assets, c_foldWidth, c_foldHeight);
			AddFold(ambient, concave(1.0f));
			AddWhiteEnvironment(ambient).intensity = 0.5f;
			AddWhiteEnvironment(picture).intensity = 0.5f;
			for (const float intensity : { 0.0f, 1.0f })
			{
				setOcclusion(picture, intensity);
				setOcclusion(ambient, intensity);
				const ColorImage both = DrawPicture(device, renderer, picture);
				const ColorImage environment = DrawPicture(device, renderer, ambient);
				double difference = 0.0;
				for (size_t i = 0; i < both.colors.size(); i++)
				{
					difference = std::max(difference, std::abs(LightOf(both.colors[i]) - LightOf(others.colors[i]) - LightOf(environment.colors[i])));
				}
				Check(difference <= 0.002, std::format("with {} samples and the intensity {} the light of the environment adds to that of lights and emissive "
					"colors: {:.4f} off", sampleCount, intensity, difference).c_str());
			}
		}

		// Nor the background, sprites and what draws over the world.
		{
			constexpr int c_overlaySize = 16;
			constexpr std::array<int, 3> c_overlayTops = { 60, 100, 160 };	// Of a world sprite, a screen sprite and a button over the edge.
			constexpr int c_overlayLeft = c_center - c_overlaySize / 2;
			PictureWorld picture(assets, c_foldWidth, c_foldHeight);
			AddWhiteEnvironment(picture);
			AddFold(picture, std::array{ Math::Vector2{ -0.3f, -0.7f }, Math::Vector2{ 0.0f, -1.0f }, Math::Vector2{ 0.3f, -0.7f } });
			picture.AddSprite({ c_overlayLeft, static_cast<float>(c_overlayTops[0]), c_overlayLeft + c_overlaySize, static_cast<float>(c_overlayTops[0] + c_overlaySize) },
				{ 0.5f, 0.4f, 0.3f, 1.0f });
			Sprites::ScreenSprite& screen = *picture.level->CreateGameObject("Screen sprite")->AddComponent<Sprites::ScreenSprite>();
			screen.sheet = "White.json";
			screen.frame = "corner";
			screen.position = { c_overlayLeft, static_cast<float>(c_overlayTops[1]) };
			screen.scale = c_overlaySize / 8.0f;
			screen.color = { 1.0f, 1.0f, 1.0f, 1.0f };
			Scene::GameObject& buttonObject = *picture.level->CreateGameObject("Button");
			UI::ScreenRect& rect = *buttonObject.AddComponent<UI::ScreenRect>();
			rect.position = { c_overlayLeft, static_cast<float>(c_overlayTops[2]) };
			rect.size = { c_overlaySize, c_overlaySize };
			buttonObject.AddComponent<UI::Button>()->normalColor = { 0.3f, 0.6f, 0.1f, 1.0f };
			const ColorImage left = occlusion(picture);
			size_t wrong = 0;
			for (int y = 8; y < static_cast<int>(c_foldHeight) - 8; y++)
			{
				for (int x = 0; x < static_cast<int>(c_foldWidth); x++)
				{
					const bool overlay = x >= c_overlayLeft && x < c_overlayLeft + c_overlaySize &&
						std::ranges::any_of(c_overlayTops, [&](int top) { return y >= top && y < top + c_overlaySize; });
					const bool background = std::abs(x - c_center) > 90;	// The fold ends 0.3 / 0.7 from the center, 78 pixels.
					const bool edge = std::abs(x - c_center) < c_overlaySize / 2;
					wrong += (overlay || background) ? left.At(x, y)[0] != 1.0 : edge && left.At(x, y)[0] > 0.95;
				}
			}
			Check(wrong == 0, std::format("with {} samples sprites, the UI and the background over a dark edge keep their colors: {} pixels are wrong",
				sampleCount, wrong).c_str());
		}

		// The occlusion texture of a material darkens what is left.
		{
			const Sprites::Image gray = { 4, 4, std::vector<std::byte>(4 * 4 * c_bytesPerPixel, std::byte{ 128 }) };
			assets.Write("Occlusion.texture", Textures::SaveTexture(Textures::BuildTexture(std::span(&gray, 1), Textures::TextureUse::Data)));
			Meshes::Submesh material = c_grayMaterial;
			material.occlusionTexture = "Occlusion.texture";
			material.occlusionStrength = 1.0f;
			PictureWorld plain(assets, c_foldWidth, c_foldHeight);
			PictureWorld textured(assets, c_foldWidth, c_foldHeight);
			AddWhiteEnvironment(plain);
			AddWhiteEnvironment(textured);
			AddFold(plain, concave(1.0f));
			AddFold(textured, concave(1.0f), 5.0f, material);
			setOcclusion(plain, 1.0f);
			setOcclusion(textured, 1.0f);
			const ColorImage plainDrawn = DrawPicture(device, renderer, plain);
			const ColorImage texturedDrawn = DrawPicture(device, renderer, textured);
			double difference = 0.0;
			for (size_t i = 0; i < plainDrawn.colors.size(); i++)
			{
				difference = std::max(difference, std::abs(LightOf(texturedDrawn.colors[i]) - 128.0 / 255.0 * LightOf(plainDrawn.colors[i])));
			}
			Check(difference <= 0.003, std::format("with {} samples the occlusion texture of a material and the ambient occlusion multiply: {:.4f} off",
				sampleCount, difference).c_str());
		}

		// The cube, a mesh of its shape and a skinned mesh that its pose moves into its place darken the wall behind them alike.
		{
			constexpr float c_side = 0.5f;
			constexpr float c_cubeZ = -1.8f;
			constexpr float c_wallZ = -2.0f;
			constexpr float c_moved = 0.6f;
			const std::array box = { Math::Vector2{ -c_side / 2.0f, -c_side / 2.0f }, Math::Vector2{ -c_side / 2.0f, c_side / 2.0f },
				Math::Vector2{ c_side / 2.0f, c_side / 2.0f }, Math::Vector2{ c_side / 2.0f, -c_side / 2.0f } };
			const auto addWall = [&](PictureWorld& picture)
			{
				AddWhiteEnvironment(picture);
				AddFold(picture, std::array{ Math::Vector2{ -10.0f, c_wallZ }, Math::Vector2{ 10.0f, c_wallZ } });
			};
			PictureWorld withCube(assets, c_foldWidth, c_foldHeight);
			addWall(withCube);
			Scene::GameObject& cube = *withCube.level->CreateGameObject("Cube");
			cube.transform.position = { c_moved, 0.0f, c_cubeZ };
			cube.transform.scale = { c_side, c_side, c_side };
			cube.AddComponent<Scene::MeshRenderer>();
			PictureWorld withMesh(assets, c_foldWidth, c_foldHeight);
			addWall(withMesh);
			AddFold(withMesh, box, c_side / 2.0f).transform.position = { c_moved, 0.0f, c_cubeZ };
			PictureWorld withSkin(assets, c_foldWidth, c_foldHeight);
			addWall(withSkin);
			Meshes::MeshData skinned = Fold(c_grayMaterial, box, c_side / 2.0f);
			const Meshes::JointPose bind = { .rotation = { 0.0f, 0.0f, 0.0f, 1.0f }, .scale = { 1.0f, 1.0f, 1.0f } };
			skinned.skeleton.joints = { { "Joint", Meshes::c_noParent, bind, Math::Translation({ 0.0f, 0.0f, 0.0f }) } };
			skinned.skin.assign(skinned.vertices.size(), { Meshes::PackJoints(0, 0, 0, 0), { 1.0f, 0.0f, 0.0f, 0.0f } });
			assets.Write("Skinned.mesh", Meshes::SaveMesh(skinned));
			Scene::GameObject& skinnedObject = *withSkin.level->CreateGameObject("Skinned");
			skinnedObject.transform.position = { 0.0f, 0.0f, c_cubeZ };
			Scene::SkinnedMeshRenderer& skinnedRenderer = *skinnedObject.AddComponent<Scene::SkinnedMeshRenderer>();
			skinnedRenderer.mesh = "Skinned.mesh";
			skinnedRenderer.poseMesh = "Skinned.mesh";
			skinnedRenderer.poses = { bind };
			skinnedRenderer.poses[0].translation = { c_moved, 0.0f, 0.0f };

			const ColorImage cubeLeft = occlusion(withCube);
			const ColorImage meshLeft = occlusion(withMesh);
			const ColorImage skinLeft = occlusion(withSkin);
			const double pixelsPerMeter = c_foldHeight / (2.0 * std::tan(35.0 * std::numbers::pi / 180.0)) / -(c_cubeZ + c_side / 2.0f);	// On the front.
			const auto isFront = [&](int x, int y, double margin)
			{
				return std::abs((x + 0.5 - c_center) / pixelsPerMeter - c_moved) < c_side / 2.0 + margin && std::abs((y + 0.5 - c_foldHeight / 2.0) / pixelsPerMeter) <
					c_side / 2.0 + margin;
			};
			double meshDifference = 0.0;
			double skinDifference = 0.0;
			double darkest = 1.0;
			for (int y = 0; y < static_cast<int>(c_foldHeight); y++)
			{
				for (int x = 0; x < static_cast<int>(c_foldWidth); x++)
				{
					if (!isFront(x, y, 0.03))	// The cube shows its own colors.
					{
						meshDifference = std::max(meshDifference, std::abs(meshLeft.At(x, y)[0] - cubeLeft.At(x, y)[0]));
						darkest = std::min(darkest, cubeLeft.At(x, y)[0]);
					}
					skinDifference = std::max(skinDifference, std::abs(skinLeft.At(x, y)[0] - meshLeft.At(x, y)[0]));
				}
			}
			Check(darkest < 0.9 && cubeLeft.At(8, 8)[0] == 1.0, std::format("with {} samples a cube darkens the wall around it: {:.3f}", sampleCount, darkest).c_str());
			Check(meshDifference <= c_tolerance, std::format("a mesh darkens as the cube of its shape does: {:.4f} apart", meshDifference).c_str());
			Check(skinDifference <= c_tolerance, std::format("a skinned mesh darkens where its pose puts it: {:.4f} apart", skinDifference).c_str());
		}
	}

	// How much of a circle with this radius lies on the near side of a straight edge at a distance from its center, which is negative on
	// the far side.
	double PartOfCircle(double distance, double radius)
	{
		const double part = std::clamp(distance / radius, -1.0, 1.0);
		return 0.5 + (part * std::sqrt(1.0 - part * part) + std::asin(part)) / std::numbers::pi;
	}

	// The depth of field of TestDepthOfField: the blur, which is the largest circle too, and the focus distance in meters.
	constexpr float c_blur = 0.02f;
	constexpr float c_focus = 1.0f;

	// Surfaces and sprites before, at and behind the focus show what depth of field blurs, by how much, and what it leaves as it is.
	void TestDepthOfField(RHI::Device& device, uint32_t sampleCount)
	{
		constexpr uint32_t c_size = 512;
		constexpr double c_radius = c_blur * c_size;	// Of the largest circle in pixels: 10.24.
		constexpr double c_tolerance = 0.002;	// Of linear colors from 0 to 1.
		constexpr double c_whiteTolerance = 0.011;	// What shows as it is comes to at most 0.99 where it is blurred, 254 of 255 in sRGB.
		const TemporaryAssets assets;
		CustomEngine::WorldRenderer renderer(device, c_pictureFormat, sampleCount, assets.root, {});
		const auto setSize = [&](uint32_t width, uint32_t height) { renderer.SetOutputSize(width, height, width, height); };
		const auto setFocus = [](PictureWorld& picture, float blur, float focus = c_focus)
		{
			picture.settings->depthOfFieldBlur = blur;
			picture.settings->focusDistance = focus;
		};
		struct Pictures
		{
			ColorImage sharp;
			ColorImage blurred;
		};
		const auto draw = [&](PictureWorld& picture, float blur = c_blur, float focus = c_focus)
		{
			setFocus(picture, 0.0f, focus);
			Pictures pictures;
			pictures.sharp = DrawPicture(device, renderer, picture);
			setFocus(picture, blur, focus);
			pictures.blurred = DrawPicture(device, renderer, picture);
			return pictures;
		};
		setSize(c_size, c_size);

		// A bright square in a dark wall, all at one distance, spreads over its edges by the circle of that distance, the same on each side.
		struct Circle
		{
			uint32_t width;
			uint32_t height;
			float blur;
			float focus;
			float distance;
			double radius;	// In pixels.
			float nearZ = 0.01f;
			float farZ = 100.0f;
		};
		for (const Circle& circle : {
			Circle{ c_size, c_size, c_blur, 1.0f, 50.0f, c_radius * 0.98 },
			Circle{ c_size, c_size, c_blur, 1.0f, 50.0f, c_radius * 0.98, 0.5f, 60.0f },
			Circle{ c_size, c_size, c_blur, 1.0f, 2.0f, c_radius * 0.5 },
			Circle{ c_size, c_size, c_blur, 3.0f, 4.5f, c_radius / 3.0 },
			Circle{ c_size, c_size, c_blur, 1.0f, 0.6f, c_radius * 2.0 / 3.0 },
			Circle{ c_size, c_size, c_blur, 1.0f, 0.1f, c_radius },
			Circle{ c_size, c_size, c_blur, 0.0f, 0.3f, c_radius },
			Circle{ c_size, c_size, 0.2f, 1.0f, 50.0f, c_radius },
			Circle{ c_size, c_size, 0.2f, 1.0f, 1.04f, 0.2 * c_size / 26.0 },
			Circle{ c_size, 300, c_blur, 1.0f, 50.0f, 0.02 * 300 * 0.98 },
			Circle{ c_size, 300, 0.2f, 1.0f, 1.08f, 0.2 * 300 * 0.08 / 1.08 } })
		{
			setSize(circle.width, circle.height);
			PictureWorld picture(assets, circle.width, circle.height);
			Scene::CameraComponent& camera = *picture.camera->GetComponent<Scene::CameraComponent>();
			camera.nearZ = circle.nearZ;
			camera.farZ = circle.farZ;
			constexpr float c_half = 64.0f;	// Of a side of the square.
			const float centerX = circle.width / 2.0f;
			const float centerY = circle.height / 2.0f;
			picture.AddLight(picture.All(), { 0.0f, 0.0f, 0.0f }, circle.distance);
			picture.AddLight({ centerX - c_half, centerY - c_half, centerX + c_half, centerY + c_half }, { 0.5f, 0.5f, 0.5f }, circle.distance * 0.9999f);
			picture.settings->exposure = 1.0f;
			const Pictures pictures = draw(picture, circle.blur, circle.focus);
			const double bright = pictures.sharp.At(circle.width / 2, circle.height / 2)[0];
			// The half size of the blurred picture and the sampler that enlarges it spread a point by a variance of 2 square pixels more. An
			// even circle has a quarter of the square of its radius.
			const double expected = std::sqrt(circle.radius * circle.radius + 4.0 * 2.0);
			double apart = 0.0;
			std::array<double, 4> radii = {};
			for (int side = 0; side < 4; side++)
			{
				double variance = 0.0;
				double before = 0.0;
				for (int i = -40; i < 40; i++)	// Pixels from the edge into the square.
				{
					const int along = static_cast<int>(c_half) - i;	// From the center of the picture.
					const int offset = side % 2 == 0 ? -along : along - 1;
					const Color3& color = side < 2 ? pictures.blurred.At(circle.width / 2 + offset, circle.height / 2) :
						pictures.blurred.At(circle.width / 2, circle.height / 2 + offset);
					const double part = color[0] / bright;
					apart = std::max(apart, std::abs(part - PartOfCircle(i + 0.5, expected)));
					variance += (part - before) * i * i;
					before = part;
				}
				radii[side] = 2.0 * std::sqrt(variance);
			}
			const auto [least, most] = std::ranges::minmax(radii);
			Check(least >= 0.93 * expected && most <= 1.07 * expected && most <= 1.05 * least && apart <= 0.06,
				std::format("with {} samples and the focus at {} m what is {} m away spreads over {:.2f} pixels: {:.2f} to {:.2f}, {:.3f} apart", sampleCount,
					circle.focus, circle.distance, expected, least, most, apart).c_str());
		}
		setSize(c_size, c_size);

		// What is less than a pixel out of focus and what is at the focus stays as it is, also next to what is blurred.
		{
			PictureWorld picture(assets, c_size, c_size);
			picture.AddLight(picture.All(), { 0.2f, 0.4f, 0.8f }, c_focus);
			picture.AddLight({ 100.0f, 100.0f, 200.0f, 301.0f }, { 1.0f, 0.3f, 0.1f }, 1.09f * c_focus);
			picture.AddLight({ 250.0f, 50.0f, 411.0f, 200.0f }, { 0.1f, 0.3f, 0.1f }, 0.92f * c_focus);
			picture.AddSprite({ 300.5f, 300.5f, 400.5f, 400.5f }, { 0.9f, 0.1f, 0.2f, 1.0f }, c_focus * 0.999f);
			const Pictures pictures = draw(picture);
			Check(pictures.sharp.colors == pictures.blurred.colors, std::format("with {} samples what is in focus stays exactly as it is", sampleCount).c_str());

			// Without any circle, not even by rounding: the background at a distance that comes out exactly.
			PictureWorld empty(assets, c_size, c_size);
			Scene::CameraComponent& camera = *empty.camera->GetComponent<Scene::CameraComponent>();
			camera.nearZ = 0.5f;
			camera.farZ = 64.0f;
			const Pictures background = draw(empty, c_blur, camera.farZ);
			Check(background.sharp.colors == background.blurred.colors, "a background at the focus stays exactly as it is");
		}

		// A line in one column of the pairs that a texel of the blurred picture has gives it its light, though less of it as it is brighter
		// than what is next to it.
		for (const float left : { 256.0f, 257.0f })
		{
			PictureWorld picture(assets, c_size, c_size);
			picture.AddLight(picture.All(), { 0.0f, 0.0f, 0.0f }, 2.0f);
			picture.AddLight({ left, 0.0f, left + 1.0f, 512.0f }, { 0.5f, 0.5f, 0.5f }, 1.999f);
			picture.settings->exposure = 1.0f;
			const Pictures pictures = draw(picture);
			double light = 0.0;
			for (int x = 0; x < static_cast<int>(c_size); x++)
			{
				light += pictures.blurred.At(x, c_size / 2)[0] / pictures.sharp.At(static_cast<int>(left), c_size / 2)[0];
			}
			Check(light >= 0.7 && light <= 1.1, std::format("with {} samples a line keeps its light: {:.3f} of it", sampleCount, light).c_str());
		}

		// Something in focus before a blurred background of one color: neither takes color from the other, and the edge between them
		// keeps its samples.
		for (const float light : { 0.3f, 1.0f })
		{
			constexpr float c_exposure = 20.0f;
			PictureWorld picture(assets, c_size, c_size);
			picture.AddLight(picture.All(), { light, 0.5f * light, 0.1f * light }, 50.0f);
			picture.AddLight({ 150.25f, 151.25f, 300.75f, 301.5f }, { 0.002f, 0.004f, 0.01f }, c_focus);
			picture.settings->exposure = c_exposure;
			const Pictures pictures = draw(picture);
			size_t wrong = 0;
			for (int y = 152; y < 301; y++)
			{
				for (int x = 151; x < 300; x++)
				{
					wrong += pictures.sharp.At(x, y) != pictures.blurred.At(x, y);
				}
			}
			Check(wrong == 0, std::format("with {} samples a background does not spread over what is in focus: {} pixels are wrong", sampleCount, wrong).c_str());
			const double difference = LargestDifference(pictures.sharp, pictures.blurred);
			Check(difference <= c_tolerance, std::format("what is in focus does not spread over a background, and its edge stays: {:.4f} apart", difference).c_str());
		}

		// Something a little out of focus before a bright background that is much more so: inside its outline the background reaches only
		// twice as far as its own circle, and what the half size of the blurred picture adds.
		for (const float circle : { 0.25f, -0.25f, -0.15f })	// As a part of the largest one of 10.24 pixels.
		{
			constexpr int c_reach = 10;
			PictureWorld picture(assets, c_size, c_size);
			picture.AddLight(picture.All(), { 1.0f, 1.0f, 1.0f }, 90.0f);
			picture.AddLight({ 128.0f, 128.0f, 384.0f, 384.0f }, { 0.01f, 0.01f, 0.01f }, c_focus / (1.0f - circle));
			picture.settings->exposure = 20.0f;
			const Pictures pictures = draw(picture);
			double largest = 0.0;
			for (int i = 128 + c_reach; i < 384 - c_reach; i++)
			{
				for (const int edge : { 128 + c_reach, 383 - c_reach })
				{
					largest = std::max({ largest, std::abs(pictures.blurred.At(edge, i)[0] - pictures.sharp.At(edge, i)[0]),
						std::abs(pictures.blurred.At(i, edge)[0] - pictures.sharp.At(i, edge)[0]) });
				}
			}
			Check(largest <= c_tolerance, std::format("with {} samples a background does not dissolve what is {} of the largest circle out of focus: {:.4f} apart",
				sampleCount, circle, largest).c_str());
		}

		// Something blurred before the focus spreads over what is in focus behind it, by as much of its circles as reaches there.
		for (const float left : { 128.0f, 129.0f })
		{
			PictureWorld picture(assets, c_size, c_size);
			picture.AddLight(picture.All(), { 0.1f, 0.1f, 0.1f }, c_focus);
			picture.AddLight({ left, 128.0f, left + 256.0f, 384.0f }, { 0.5f, 0.5f, 0.5f }, 0.5f * c_focus);
			picture.settings->exposure = 1.0f;
			const Pictures pictures = draw(picture);
			const double behind = pictures.sharp.At(0, c_size / 2)[0];
			const double before = pictures.sharp.At(c_size / 2, c_size / 2)[0];
			double apart = 0.0;
			for (int x = 0; x < static_cast<int>(c_size); x++)
			{
				const double part = (pictures.blurred.At(x, c_size / 2)[0] - behind) / (before - behind);
				apart = std::max(apart, std::abs(part - PartOfCircle(128.0 - std::abs(x + 0.5 - left - 128.0), std::sqrt(c_radius * c_radius + 4.0 * 2.0))));
			}
			Check(apart <= 0.06, std::format("with {} samples what is before the focus spreads over what is in focus: {:.4f} apart", sampleCount, apart).c_str());
			Check(pictures.sharp.At(100, 100) == pictures.blurred.At(100, 100), "what is in focus stays as it is farther away");
		}

		// The outline of something hardly blurred before the focus, where a blurred background begins, is where the surface ends, whether
		// that is between two texels of the blurred picture or in the middle of one.
		{
			std::array<std::vector<double>, 2> parts;	// Of the surface in the pixels around its left edge.
			for (const int moved : { 0, 1 })
			{
				PictureWorld picture(assets, c_size, c_size);
				picture.AddLight(picture.All(), { 0.5f, 0.5f, 0.5f }, 50.0f);
				picture.AddLight({ 128.0f + moved, 128.0f, 384.0f, 384.0f }, { 0.0f, 0.0f, 0.0f }, c_focus / 1.15f);	// A circle of 1.54 pixels.
				picture.settings->exposure = 1.0f;
				const ColorImage drawn = draw(picture).blurred;
				for (int i = -6; i < 6; i++)
				{
					parts[moved].push_back(1.0 - drawn.At(128 + moved + i, c_size / 2)[0] / drawn.At(0, c_size / 2)[0]);
				}
			}
			double apart = 0.0;
			for (size_t i = 0; i < parts[0].size(); i++)
			{
				apart = std::max(apart, std::abs(parts[0][i] - parts[1][i]));
			}
			Check(apart <= 0.25 && std::max(parts[0][2], parts[1][2]) <= 0.04 && std::min(parts[0].back(), parts[1].back()) >= 0.98,
				std::format("with {} samples an outline stays in its place: {:.3f} apart, {:.3f} before it, {:.3f} within it", sampleCount, apart,
					std::max(parts[0][2], parts[1][2]), std::min(parts[0].back(), parts[1].back())).c_str());
		}

		// Light and sprites of one color keep it however blurred they are, and so does the background without anything before it.
		{
			const auto checkEven = [&](PictureWorld& picture, const std::string& what, double tolerance)
			{
				const Pictures pictures = draw(picture);
				const double difference = LargestDifference(pictures.sharp, pictures.blurred);
				Check(difference <= tolerance, std::format("with {} samples {} keeps its color out of focus: {:.4f} apart", sampleCount, what,
					difference).c_str());
			};
			PictureWorld empty(assets, c_size, c_size);
			checkEven(empty, "the background", c_tolerance);
			for (const float distance : { 0.5f, 3.0f })
			{
				for (const Math::Vector3& color : { Math::Vector3{ 1.0f, 1.0f, 1.0f }, Math::Vector3{ 0.0f, 0.0f, 0.0f }, Math::Vector3{ 0.5f, 0.5f, 0.5f },
					Math::Vector3{ 1.0f, 0.0f, 0.0f }, Math::Vector3{ 0.9f, 0.8f, 0.2f } })
				{
					PictureWorld picture(assets, c_size, c_size);
					picture.AddSprite(picture.All(), { color.x, color.y, color.z, 1.0f }, distance);
					checkEven(picture, std::format("a sprite of {}, {}, {} at {} m", color.x, color.y, color.z, distance), c_whiteTolerance);
				}
				for (const float exposure : { 0.5f, 1.0f, 12.0f, 1000.0f })
				{
					PictureWorld picture(assets, c_size, c_size);
					picture.AddLight(picture.All(), { 1.0f, 0.5f, 0.2f }, distance);
					picture.settings->exposure = exposure;
					checkEven(picture, std::format("light of {}, {}, {} at {} m", exposure, 0.5f * exposure, 0.2f * exposure, distance), c_tolerance);
				}
			}
		}

		// The brightest light of the scene texture next to none, and infinite colors, spread without a hole.
		for (const bool infinite : { false, true })
		{
			PictureWorld picture(assets, c_size, c_size);
			picture.AddLight(picture.All(), { 0.0f, 0.0f, 0.0f }, 3.0f);
			const PictureWorld::Rect left = { 0.0f, 0.0f, 256.0f, 512.0f };
			if (infinite)
			{
				constexpr float c_infinity = std::numeric_limits<float>::infinity();
				picture.AddSprite(left, { c_infinity, c_infinity, c_infinity, 1.0f }, 2.9f);
			}
			else
			{
				picture.AddLight(left, { 1.0f, 1.0f, 1.0f }, 2.9f);
			}
			picture.settings->exposure = std::numeric_limits<float>::max();
			const Pictures pictures = draw(picture);
			bool falls = true;	// From white to black. Also false for what is not a number.
			for (int x = 1; x < static_cast<int>(c_size); x++)
			{
				falls = falls && pictures.blurred.At(x, 256)[0] <= pictures.blurred.At(x - 1, 256)[0] + 1e-3;
			}
			Check(falls && pictures.blurred.At(0, 256)[0] >= 1.0 - c_whiteTolerance && pictures.blurred.At(250, 256)[0] >= 0.9 && pictures.blurred.At(511, 256)[0] == 0.0,
				std::format("with {} samples {} spreads evenly over the dark", sampleCount, infinite ? "an infinite color" : "the brightest light").c_str());
			// The circle reaches 6.7 pixels. Light shows up to there, but what shows as it is counts as no more than white.
			const double atEnd = pictures.blurred.At(262, 256)[0];
			Check(infinite ? atEnd < 0.5 : atEnd > 0.9, std::format("{} shows {:.3f} at the end of its circle", infinite ? "a sprite" : "the brightest light", atEnd).c_str());
		}

		// Pictures of any size, and a large one after them as before.
		{
			const auto drawSize = [&](uint32_t width, uint32_t height)
			{
				setSize(width, height);
				PictureWorld picture(assets, width, height);
				picture.AddLight(picture.All(), { 0.5f, 0.3f, 0.2f }, 50.0f);
				const Pictures pictures = draw(picture);
				Check(LargestDifference(pictures.sharp, pictures.blurred) <= c_tolerance, std::format("a picture of {} x {} pixels keeps its color", width,
					height).c_str());
				picture.AddLight({ 0.0f, 0.0f, width / 2.0f, static_cast<float>(height) }, { 0.1f, 0.2f, 0.4f }, 40.0f);
				return draw(picture).blurred;
			};
			const ColorImage first = drawSize(301, 203);
			for (const auto& [width, height] : { std::pair{ 1u, 1u }, std::pair{ 2u, 1u }, std::pair{ 1u, 2u }, std::pair{ 5u, 3u }, std::pair{ 3u, 600u },
				std::pair{ 600u, 400u } })
			{
				drawSize(width, height);
			}
			Check(drawSize(301, 203).colors == first.colors, "a size after others draws what it did before them");
			setSize(c_size, c_size);
		}

		// The other effects draw what they do without depth of field where all is in focus, and the same light where one color is blurred.
		for (const float distance : { c_focus, 50.0f })
		{
			PictureWorld picture(assets, c_size, c_size);
			AddWhiteEnvironment(picture);
			picture.AddLight(picture.All(), { 0.5f, 0.3f, 0.2f }, distance);
			picture.settings->bloomIntensity = 0.5f;
			picture.settings->bloomThreshold = 0.1f;
			picture.settings->ambientOcclusionIntensity = 1.0f;
			picture.settings->vignette = 0.5f;
			const auto drawAdapted = [&](float blur)
			{
				setFocus(picture, blur);
				picture.settings->autoExposure = false;
				DrawPicture(device, renderer, picture);
				picture.settings->autoExposure = true;
				DrawPicture(device, renderer, picture);
				return DrawPicture(device, renderer, picture);
			};
			const ColorImage without = drawAdapted(0.0f);
			const double difference = LargestDifference(drawAdapted(c_blur), without);
			Check(without.At(256, 256)[0] > 0.1 && (distance == c_focus ? difference == 0.0 : difference <= c_tolerance),
				std::format("with {} samples and all other effects light {} m away stays as it is: {:.4f} apart", sampleCount, distance, difference).c_str());
		}

		// Bloom also lies over what is blurred: light far away glows as it does in focus, also so bright that it turns white.
		for (const float exposure : { 1.0f, 200.0f })
		{
			PictureWorld picture(assets, c_size, c_size);
			picture.AddLight(picture.All(), { 0.1f, 0.08f, 0.04f }, 50.0f);
			picture.settings->exposure = exposure;
			const double without = draw(picture).blurred.At(256, 256)[2];
			picture.settings->bloomIntensity = 1.0f;
			picture.settings->bloomThreshold = 0.0f;
			const Pictures pictures = draw(picture);
			const double difference = LargestDifference(pictures.sharp, pictures.blurred);
			Check(pictures.blurred.At(256, 256)[2] > without + 0.02 && difference <= c_tolerance,
				std::format("with {} samples the bloom adds its light to what is blurred: {:.4f} apart", sampleCount, difference).c_str());
		}

		// What draws over the world stays as it is.
		{
			PictureWorld picture(assets, c_size, c_size);
			picture.AddLight(picture.All(), { 0.0f, 0.0f, 0.0f }, 50.0f);
			picture.AddLight({ 0.0f, 0.0f, 50.0f, 512.0f }, { 0.5f, 0.5f, 0.5f }, 49.0f);
			Sprites::ScreenSprite& screen = *picture.level->CreateGameObject("Screen sprite")->AddComponent<Sprites::ScreenSprite>();
			screen.sheet = "White.json";
			screen.frame = "corner";
			screen.position = { 40.0f, 40.0f };
			screen.scale = 4.0f;
			Scene::GameObject& buttonObject = *picture.level->CreateGameObject("Button");
			UI::ScreenRect& rect = *buttonObject.AddComponent<UI::ScreenRect>();
			rect.position = { 40.0f, 200.0f };
			rect.size = { 32.0f, 32.0f };
			buttonObject.AddComponent<UI::Button>()->normalColor = { 0.3f, 0.6f, 0.1f, 1.0f };
			const Pictures pictures = draw(picture);
			size_t wrong = 0;
			for (const int top : { 40, 200 })
			{
				for (int i = 0; i < 32 * 32; i++)
				{
					wrong += pictures.sharp.At(40 + i % 32, top + i / 32) != pictures.blurred.At(40 + i % 32, top + i / 32);
				}
			}
			Check(wrong == 0 && pictures.sharp.At(45, 100) != pictures.blurred.At(45, 100),
				std::format("the screen sprite and the button are not blurred: {} pixels are wrong", wrong).c_str());
		}
	}

	// A part of a picture: the luminance of its light before the exposure, and how much of the picture it is.
	struct LightPart
	{
		double luminance;
		double weight;
	};

	// The stops of the factor that the auto exposure finds for the parts, darkest first, as AutoExposure.hlsli and
	// AdaptExposureComputeShader.hlsl describe it: from the average of the logarithms between the darker half and the brightest
	// twentieth, each logarithm as the center of its bin of 1/16 stop.
	double ExpectedStops(std::initializer_list<LightPart> parts, double least = 0.25, double most = 4.0)
	{
		double total = 0.0;
		for (const LightPart& part : parts)
		{
			total += part.weight;
		}
		double before = 0.0;
		double sum = 0.0;
		for (const LightPart& part : parts)
		{
			const double counted = std::max(std::min(before + part.weight, 0.95 * total) - std::max(before, 0.5 * total), 0.0);
			sum += counted * (std::floor(std::log2(part.luminance) * 16.0) + 0.5) / 16.0;
			before += part.weight;
		}
		return std::clamp(std::log2(0.18) - sum / (0.45 * total), std::log2(least), std::log2(most));
	}

	void TestAutoExposure(RHI::Device& device, uint32_t sampleCount)
	{
		constexpr uint32_t c_size = 64;
		constexpr float c_exposure = 1.3f;
		constexpr double c_tolerance = 0.002;	// Of the brightness of the light relative to it.
		const TemporaryAssets assets;
		CustomEngine::WorldRenderer renderer(device, c_pictureFormat, sampleCount, assets.root, {});
		renderer.SetOutputSize(c_size, c_size, c_size, c_size);
		// Gray light in linear colors, before the exposure. The luminance of a gray is each of its channels.
		const auto gray = [](float light) { return Math::Vector3{ light, light, light }; };
		// Sets the only light of a picture.
		const auto setLight = [&](PictureWorld& picture, Scene::GameObject*& surface, float light)
		{
			if (surface != nullptr)
			{
				surface->Destroy();
			}
			surface = &picture.AddLight(picture.All(), gray(light));
		};
		// Checks that a pixel of a picture shows this light times the exposure and 2^stops.
		const auto checkLight = [&](const ColorImage& drawn, int x, int y, double light, double stops, const std::string& what,
			const std::source_location& location = std::source_location::current())
		{
			const double scaled = light * std::exp2(stops);
			const double shown = drawn.At(x, y)[0];
			const double expected = Shown({ scaled, scaled, scaled })[0];
			Check(std::abs(shown - expected) <= c_tolerance * std::max(scaled, 0.05), std::format("with {} samples {}: {:.5f}, not {:.5f}", sampleCount, what,
				expected, shown).c_str(), location);
		};
		constexpr int c_center = c_size / 2;
		// Draws the first frame with auto exposure, after one without it.
		const auto start = [&](PictureWorld& picture)
		{
			picture.settings->autoExposure = false;
			DrawPicture(device, renderer, picture);
			picture.settings->autoExposure = true;
			return DrawPicture(device, renderer, picture);
		};

		// From the second frame on even light of any luminance shows about as bright as middle gray times the exposure, whatever the
		// speed is, and stays there. The first frame, also after one without auto exposure, shows it as it is.
		{
			PictureWorld picture(assets, c_size, c_size);
			Scene::GameObject* surface = nullptr;
			for (const float exposure : { c_exposure, 0.4f })
			{
				picture.settings->exposure = exposure;
				for (const float light : { 0.05f, 0.1f, 0.18f, 0.55f, 0.7f })
				{
					setLight(picture, surface, light);
					picture.settings->autoExposureSpeed = 0.0f;
					picture.settings->autoExposure = false;
					const ColorImage off = DrawPicture(device, renderer, picture);
					picture.settings->autoExposure = true;
					Check(DrawPicture(device, renderer, picture).colors == off.colors, "the first frame with auto exposure is as one without it");
					const double stops = ExpectedStops({ { light, 1.0 } });
					const ColorImage second = DrawPicture(device, renderer, picture);
					checkLight(second, c_center, c_center, light * exposure, stops, std::format("the second frame adapts to the light {}", light));
					const double brightness = light * std::exp2(stops) / 0.18;
					Check(brightness >= 0.97 && brightness <= 1.03, std::format("the light {} shows {:.3f} times middle gray", light, brightness).c_str());
					picture.settings->autoExposureSpeed = 1.5f;
					renderer.SetFrameTime(10.0f);
					for (int frame = 0; frame < 3; frame++)
					{
						Check(DrawPicture(device, renderer, picture).colors == second.colors, "the exposure of a still picture stays");
					}
				}
			}
		}

		// Colors count by their luminance, in which green weighs the most and blue the least.
		for (const Color3& light : { Color3{ 0.6, 0.0, 0.0 }, Color3{ 0.0, 0.6, 0.0 }, Color3{ 0.0, 0.0, 0.9 } })
		{
			PictureWorld picture(assets, c_size, c_size);
			picture.AddLight(picture.All(), { static_cast<float>(light[0]), static_cast<float>(light[1]), static_cast<float>(light[2]) });
			picture.settings->exposure = 1.0f;
			start(picture);
			const double factor = std::exp2(ExpectedStops({ { 0.2126 * light[0] + 0.7152 * light[1] + 0.0722 * light[2], 1.0 } }));
			const Color3 expected = Shown({ light[0] * factor, light[1] * factor, light[2] * factor });
			const double difference = LargestDifference(DrawPicture(device, renderer, picture), ColorImage::Create(c_size, c_size, [&](int, int) { return expected; }));
			Check(difference <= c_tolerance, std::format("with {} samples the light {}, {}, {} adapts by its luminance: {:.5f} off", sampleCount, light[0], light[1],
				light[2], difference).c_str());
		}

		// The least and the largest factor, also far from the defaults.
		{
			struct Limit
			{
				float light;
				float least;
				float most;
				double stops;
			};
			PictureWorld picture(assets, c_size, c_size);
			Scene::GameObject* surface = nullptr;
			picture.settings->exposure = c_exposure;
			for (const Limit& limit : { Limit{ 0.01f, 0.25f, 4.0f, 2.0 }, Limit{ 1.0f, 0.25f, 4.0f, -2.0 }, Limit{ 1.0f, 0.5f, 0.5f, -1.0 },
				Limit{ 0.002f, 0.25f, 1000.0f, ExpectedStops({ { 0.002, 1.0 } }, 0.25, 1000.0) },
				Limit{ 0.55f, std::numeric_limits<float>::min(), std::numeric_limits<float>::max(), ExpectedStops({ { 0.55, 1.0 } }) } })
			{
				setLight(picture, surface, limit.light);
				picture.settings->autoExposureMin = limit.least;
				picture.settings->autoExposureMax = limit.most;
				start(picture);
				DrawPicture(device, renderer, picture);
				checkLight(DrawPicture(device, renderer, picture), c_center, c_center, limit.light * c_exposure, limit.stops, std::format("the factor for the "
					"light {} from {} to {}", limit.light, limit.least, limit.most));
			}
		}

		// The factor moves by the time and the speed, alike in few long frames and in many short ones, and not without time.
		for (const int frames : { 1, 2, 8 })
		{
			constexpr float c_seconds = 0.5f;
			constexpr float c_speed = 1.5f;
			PictureWorld picture(assets, c_size, c_size);
			Scene::GameObject* surface = nullptr;
			picture.settings->exposure = c_exposure;
			picture.settings->autoExposureSpeed = c_speed;
			constexpr float c_dark = 0.06f;
			constexpr float c_bright = 0.6f;
			setLight(picture, surface, c_dark);
			start(picture);
			setLight(picture, surface, c_bright);
			renderer.SetFrameTime(0.0f);
			const double before = ExpectedStops({ { c_dark, 1.0 } });
			for (int frame = 0; frame < 2; frame++)
			{
				checkLight(DrawPicture(device, renderer, picture), c_center, c_center, c_bright * c_exposure, before, "a frame without time keeps the exposure");
			}
			renderer.SetFrameTime(c_seconds / static_cast<float>(frames));
			for (int frame = 0; frame < frames; frame++)
			{
				DrawPicture(device, renderer, picture);
			}
			const double target = ExpectedStops({ { c_bright, 1.0 } });
			checkLight(DrawPicture(device, renderer, picture), c_center, c_center, c_bright * c_exposure, target + (before - target) * std::exp(-c_seconds * c_speed),
				std::format("{} frames of together {} s", frames, c_seconds));
			picture.settings->autoExposureSpeed = std::numeric_limits<float>::max();
			DrawPicture(device, renderer, picture);
			checkLight(DrawPicture(device, renderer, picture), c_center, c_center, c_bright * c_exposure, target, "a very high speed");
			renderer.SetFrameTime(1.0f / 60.0f);
		}

		// The darker half and the brightest twentieth do not count, and nothing that shows as it is.
		{
			PictureWorld picture(assets, c_size, c_size);
			picture.settings->exposure = c_exposure;
			const auto draw = [&]
			{
				start(picture);
				return DrawPicture(device, renderer, picture);
			};
			// 10 of 16 rows of the pixels that count, then 5, then 1.
			picture.AddLight(picture.All(), gray(0.02f));
			picture.AddLight({ 0.0f, 40.0f, 64.0f, 60.0f }, gray(0.2f), 0.9f);
			picture.AddLight({ 0.0f, 60.0f, 64.0f, 64.0f }, gray(0.9f), 0.9f);
			const double stops = ExpectedStops({ { 0.02, 10.0 }, { 0.2, 5.0 }, { 0.9, 1.0 } });
			checkLight(draw(), c_center, 50, 0.2 * c_exposure, stops, "a picture of three luminances");

			// The left half under a sprite, the right half unchanged.
			Scene::GameObject& sprite = picture.AddSprite({ 0.0f, 0.0f, 32.0f, 64.0f }, { 1.0f, 1.0f, 1.0f, 1.0f });
			checkLight(draw(), 48, 50, 0.2 * c_exposure, stops, "an opaque white sprite does not count");
			sprite.GetComponent<Sprites::SpriteRenderer>()->color = { 0.0f, 0.0f, 0.0f, 1.0f };
			checkLight(draw(), 48, 50, 0.2 * c_exposure, stops, "an opaque black sprite does not count");
			sprite.Destroy();

			// Through a sprite of alpha 0.75 a quarter of a pixel is light and counts, with all of its color.
			PictureWorld covered(assets, c_size, c_size);
			covered.settings->exposure = 1.0f;
			covered.AddLight(covered.All(), gray(0.1f));
			covered.AddSprite({ 0.0f, 0.0f, 32.0f, 64.0f }, { 0.5f, 0.5f, 0.5f, 0.75f });
			start(covered);
			checkLight(DrawPicture(device, renderer, covered), 48, 32, 0.1, ExpectedStops({ { 0.1, 255.0 }, { 0.25 * 0.1 + 0.75 * 0.5, 64.0 } }),
				"a translucent sprite counts by the light through it");
		}

		// Frames with nothing to measure keep the factor: without a surface, with a black one, with the exposure 0 and with a picture that
		// starts black. A frame without a camera starts anew.
		{
			constexpr float c_light = 0.06f;
			PictureWorld picture(assets, c_size, c_size);
			Scene::GameObject* surface = nullptr;
			const auto setUp = [&]
			{
				renderer.SetFrameTime(1.0f / 60.0f);
				setLight(picture, surface, c_light);
				picture.settings->exposure = c_exposure;
				start(picture);
				const ColorImage adapted = DrawPicture(device, renderer, picture);
				renderer.SetFrameTime(10.0f);
				return adapted;
			};
			Scene::GameObject& sprite = picture.AddSprite({ 8.0f, 8.0f, 24.0f, 24.0f }, { 1.0f, 1.0f, 1.0f, 1.0f });
			const ColorImage adapted = setUp();
			checkLight(adapted, c_center, c_center, c_light * c_exposure, ExpectedStops({ { c_light, 1.0 } }), "the adapted picture");
			surface->active = false;
			for (int frame = 0; frame < 3; frame++)
			{
				DrawPicture(device, renderer, picture);
			}
			surface->active = true;
			Check(DrawPicture(device, renderer, picture).colors == adapted.colors, "a sprite and the background alone keep the factor");

			setUp();
			setLight(picture, surface, 0.0f);
			for (int frame = 0; frame < 3; frame++)
			{
				Check(DrawPicture(device, renderer, picture).At(c_center, c_center)[0] == 0.0, "a black surface stays black");
			}
			setLight(picture, surface, c_light);
			Check(DrawPicture(device, renderer, picture).colors == adapted.colors, "black alone keeps the factor");

			setUp();
			picture.settings->exposure = 0.0f;
			for (int frame = 0; frame < 3; frame++)
			{
				Check(DrawPicture(device, renderer, picture).At(c_center, c_center)[0] == 0.0, "the exposure 0 shows no light");
			}
			picture.settings->exposure = c_exposure;
			Check(DrawPicture(device, renderer, picture).colors == adapted.colors, "the exposure 0 keeps the factor");

			// The first frames with auto exposure have the exposure 0: the first one that measures is the one after them.
			picture.settings->exposure = 0.0f;
			start(picture);
			picture.settings->exposure = c_exposure;
			renderer.SetFrameTime(0.0f);
			checkLight(DrawPicture(device, renderer, picture), c_center, c_center, c_light * c_exposure, 0.0, "after the exposure 0 alone the factor is 1");
			Check(DrawPicture(device, renderer, picture).colors == adapted.colors, "and the next frame has what the picture needs at once");

			setUp();
			picture.camera->active = false;
			DrawPicture(device, renderer, picture);
			picture.camera->active = true;
			checkLight(DrawPicture(device, renderer, picture), c_center, c_center, c_light * c_exposure, 0.0, "after a frame without a camera the factor is 1");
			Check(DrawPicture(device, renderer, picture).colors == adapted.colors, "and the next frame has what the picture needs");

			// The light of the second scene is ten times that of the first; nothing is left of the first one.
			setUp();
			picture.settings->autoExposure = false;
			DrawPicture(device, renderer, picture);
			setLight(picture, surface, 10.0f * c_light);
			picture.settings->autoExposure = true;
			renderer.SetFrameTime(0.0f);
			checkLight(DrawPicture(device, renderer, picture), c_center, c_center, 10.0 * c_light * c_exposure, 0.0, "turned on again the factor is 1");
			checkLight(DrawPicture(device, renderer, picture), c_center, c_center, 10.0 * c_light * c_exposure, ExpectedStops({ { 10.0 * c_light, 1.0 } }),
				"turned on again the second frame has what the picture needs");
			sprite.Destroy();

			setLight(picture, surface, 0.0f);
			start(picture);
			setLight(picture, surface, c_light);
			checkLight(DrawPicture(device, renderer, picture), c_center, c_center, c_light * c_exposure, 0.0, "a picture that starts black keeps the factor 1");
			renderer.SetFrameTime(1.0f / 60.0f);
		}

		// The glow of a bright picture does not change what is measured.
		{
			PictureWorld picture(assets, c_size, c_size);
			picture.AddLight(picture.All(), gray(0.55f));
			picture.settings->exposure = c_exposure;
			picture.settings->bloomIntensity = 0.5f;
			picture.settings->bloomThreshold = 0.0f;
			start(picture);
			for (int frame = 0; frame < 3; frame++)
			{
				checkLight(DrawPicture(device, renderer, picture), c_center, c_center, 1.5 * 0.55 * c_exposure, ExpectedStops({ { 0.55, 1.0 } }),
					"the bloom adds to the light that the auto exposure measured");
			}
		}

		// Every size, also one below the distance of the pixels that count, and the same renderer after a change of it.
		for (const auto& [width, height] : { std::pair{ 1u, 1u }, std::pair{ 2u, 1u }, std::pair{ 3u, 200u }, std::pair{ 129u, 35u } })
		{
			constexpr float c_light = 0.55f;
			renderer.SetOutputSize(width, height, width, height);
			PictureWorld picture(assets, width, height);
			picture.AddLight(picture.All(), gray(c_light));
			picture.settings->exposure = c_exposure;
			start(picture);
			checkLight(DrawPicture(device, renderer, picture), 0, 0, c_light * c_exposure, ExpectedStops({ { c_light, 1.0 } }),
				std::format("a picture of {} x {} pixels", width, height));
		}
		// Bright light only in the last columns and rows, which the groups and the pixels that count have to reach.
		{
			constexpr uint32_t c_width = 70;
			constexpr uint32_t c_height = 38;
			renderer.SetOutputSize(c_width, c_height, c_width, c_height);
			PictureWorld picture(assets, c_width, c_height);
			picture.AddLight({ 68.0f, 36.0f, 70.0f, 38.0f }, gray(0.55f));
			picture.settings->exposure = c_exposure;
			start(picture);
			checkLight(DrawPicture(device, renderer, picture), 69, 37, 0.55 * c_exposure, ExpectedStops({ { 0.55, 1.0 } }), "light in the last pixels alone counts");

			// 10 of the 18 pixels that count in each row, then 8: the rest of the last group, outside the picture, adds nothing.
			picture.AddLight({ 0.0f, 0.0f, 40.0f, 38.0f }, gray(0.1f), 0.9f);
			picture.AddLight({ 40.0f, 0.0f, 70.0f, 38.0f }, gray(0.55f), 0.9f);
			start(picture);
			checkLight(DrawPicture(device, renderer, picture), 69, 37, 0.55 * c_exposure, ExpectedStops({ { 0.1, 10.0 }, { 0.55, 8.0 } }),
				"each pixel that counts counts once");
		}
	}

	// An opaque sprite casts the shadow of its own frame: none for the transparent first one.
	void TestSheetSpriteShadow(RHI::Device& device)
	{
		constexpr std::string_view c_sheet = R"({ "format": "CustomEngine.SpriteSheet", "version": 1, "image": "Shadow.texture", "filter": "linear",
  "frames": [{ "name": "clear", "x": 0, "y": 0, "width": 4, "height": 4, "pivot": [0.5, 0.5] },
    { "name": "white", "x": 4, "y": 0, "width": 4, "height": 4, "pivot": [0.5, 0.5] }] })";
		constexpr float c_downAngle = -80.0f * std::numbers::pi_v<float> / 180.0f;	// As in TestRendererShadowCulling, whose scene this is.
		constexpr size_t c_minShadowPixels = 20;
		const TemporaryAssets assets;
		const std::array<Sprites::Image, 2> images = { Sprites::Image{ 4, 4, std::vector<std::byte>(64) },
			Sprites::Image{ 4, 4, std::vector<std::byte>(64, std::byte{ 255 }) } };
		assets.Write("Shadow.texture", Textures::SaveTexture(Textures::BuildTexture(images, Textures::TextureUse::Color)));
		assets.WriteText("Shadow.json", c_sheet);
		CustomEngine::WorldRenderer renderer(device, c_testTargetFormat, 1, assets.root, {});
		renderer.SetOutputSize(c_worldImageSize, c_worldImageSize, c_worldImageSize, c_worldImageSize);
		const auto draw = [&](const char* frame)
		{
			Scene::World world;
			world.AddModule(Spatial::CreateSpatialModule(world, assets.root));
			Scene::Level& level = world.AddLevel();
			Scene::GameObject& camera = *level.CreateGameObject("Camera");
			camera.transform.position = { 0.0f, 2.0f, 0.0f };
			camera.AddComponent<Scene::CameraComponent>();
			Scene::GameObject& ground = *level.CreateGameObject("Ground");
			ground.transform.position = { 0.0f, -1.0f, -6.0f };
			ground.transform.scale = { 20.0f, 0.2f, 20.0f };
			ground.AddComponent<Scene::MeshRenderer>();
			Scene::GameObject& caster = *level.CreateGameObject("Caster");
			caster.transform.position = { 0.0f, 8.0f, -6.0f };
			Sprites::SpriteRenderer& sprite = *caster.AddComponent<Sprites::SpriteRenderer>();
			sprite.sheet = "Shadow.json";
			sprite.frame = frame;
			sprite.pixelsPerUnit = 2.0f;	// 2 x 2 m.
			sprite.billboard = true;
			Scene::GameObject& light = *level.CreateGameObject("Light");
			light.transform.rotation = Math::QuaternionFromAxisAngle({ 1.0f, 0.0f, 0.0f }, c_downAngle);
			light.AddComponent<Scene::DirectionalLightComponent>()->castShadows = true;
			return RenderWorld(device, renderer, world).pixels;
		};
		const auto [different, darker] = CountDifferentPixels(draw("white"), draw("clear"));
		Check(different >= c_minShadowPixels && darker == different, std::format("an opaque sprite casts the shadow of its frame: {} pixels differ, "
			"{} darker", different, darker).c_str());
	}

	// Throws a std::runtime_error that has all of the fragments.
	template <typename TFunction>
	void CheckThrowsWithAll(TFunction function, std::initializer_list<std::string_view> fragments, const char* expectation,
		const std::source_location& location = std::source_location::current())
	{
		std::string message;
		try
		{
			function();
		}
		catch (const std::runtime_error& error)
		{
			message = error.what();
		}
		Check(std::ranges::all_of(fragments, [&](std::string_view fragment) { return message.find(fragment) != std::string::npos; }),
			std::format("{}: \"{}\"", expectation, message).c_str(), location);
	}

	// The least distance of the box from the planes of the frustum, in doubles, as a part of the sum of the sizes of what it adds up:
	// 0 and above for a box that Spatial::OverlapFrustum keeps.
	double DistanceInside(const Spatial::Bounds& bounds, const Spatial::Frustum& frustum)
	{
		double least = std::numeric_limits<double>::infinity();
		for (const Math::Vector4& plane : frustum)
		{
			const double products[] = { double{ plane.x } * (plane.x >= 0.0f ? bounds.max.x : bounds.min.x),
				double{ plane.y } * (plane.y >= 0.0f ? bounds.max.y : bounds.min.y), double{ plane.z } * (plane.z >= 0.0f ? bounds.max.z : bounds.min.z) };
			const double size = std::abs(products[0]) + std::abs(products[1]) + std::abs(products[2]) + std::abs(double{ plane.w });
			least = std::min(least, (products[0] + products[1] + products[2] + plane.w) / size);
		}
		return least;
	}

	bool IsFinite(const Spatial::Bounds& bounds)
	{
		const float values[] = { bounds.min.x, bounds.min.y, bounds.min.z, bounds.max.x, bounds.max.y, bounds.max.z };
		return std::ranges::all_of(values, [](float value) { return std::isfinite(value); });
	}

	// The point where three planes meet, by Cramer's rule.
	Math::Vector3 Corner(const Math::Vector4& a, const Math::Vector4& b, const Math::Vector4& c)
	{
		const auto determinant = [](const std::array<double, 3>& x, const std::array<double, 3>& y, const std::array<double, 3>& z)
		{
			return x[0] * (y[1] * z[2] - y[2] * z[1]) - y[0] * (x[1] * z[2] - x[2] * z[1]) + z[0] * (x[1] * y[2] - x[2] * y[1]);
		};
		const std::array<double, 3> x = { a.x, b.x, c.x };
		const std::array<double, 3> y = { a.y, b.y, c.y };
		const std::array<double, 3> z = { a.z, b.z, c.z };
		const std::array<double, 3> w = { -double{ a.w }, -double{ b.w }, -double{ c.w } };
		const double scale = determinant(x, y, z);
		return { static_cast<float>(determinant(w, y, z) / scale), static_cast<float>(determinant(x, w, z) / scale),
			static_cast<float>(determinant(x, y, w) / scale) };
	}

	// InstanceCulling finds for each view every instance whose box Spatial::OverlapFrustum keeps, and others only where rounding could
	// matter, next to a plane. It gives each draw of a batch that many instances and lists each of them once, in the part of the batch
	// and in their order.
	void TestInstanceCulling(RHI::Device& device)
	{
		constexpr double c_allowed = 1.0 / (1 << 19);	// Twice c_roundingMargin of CullInstancesComputeShader.hlsl.
		struct Model
		{
			std::vector<uint32_t> groupCounts;
			std::vector<CustomEngine::Instance> instances;
		};
		CustomEngine::InstanceCulling culling(device);
		size_t kept = 0;
		size_t beside = 0;
		size_t dropped = 0;
		// Draws nothing, but culls the instances of the models for the views and checks what the buffers hold then. Returns the number
		// of batches.
		const auto cull = [&](std::span<const Model> models, std::span<const Math::Matrix4x4> views, const std::string& what)
		{
			std::vector<std::pair<CustomEngine::InstanceCulling::Batch, const Model*>> batches;
			std::vector<CustomEngine::Instance> all;
			RHI::CommandList& commandList = device.BeginFrame();
			culling.Clear();
			for (const Model& model : models)
			{
				for (const CustomEngine::InstanceCulling::Batch& batch : culling.Add(model.instances, model.groupCounts))
				{
					batches.push_back({ batch, &model });
				}
				all.insert(all.end(), model.instances.begin(), model.instances.end());
			}
			culling.Cull(commandList, views);
			device.SubmitFrame();
			if (batches.empty())
			{
				return batches.size();
			}

			const std::vector<std::byte> argumentBytes = device.ReadBuffer(culling.GetArguments());
			const std::vector<std::byte> visibleBytes = device.ReadBuffer(culling.GetVisible());
			const std::span arguments(reinterpret_cast<const RHI::DispatchMeshArguments*>(argumentBytes.data()),
				argumentBytes.size() / sizeof(RHI::DispatchMeshArguments));
			const std::span visible(reinterpret_cast<const uint32_t*>(visibleBytes.data()), visibleBytes.size() / sizeof(uint32_t));
			const uint32_t drawsPerView = batches.back().first.firstDraw + batches.back().first.drawCount;
			if (arguments.size() < views.size() * drawsPerView || visible.size() < views.size() * all.size())
			{
				Check(false, std::format("{}: the buffers hold all views", what).c_str());
				return batches.size();
			}
			size_t wrongDraws = 0;
			size_t wrongPlaces = 0;
			size_t wrongOrders = 0;
			size_t missing = 0;
			size_t extra = 0;
			std::vector<bool> covered(all.size());
			for (uint32_t view = 0; view < views.size(); view++)
			{
				const Spatial::Frustum frustum = Spatial::ToFrustum(views[view]);
				std::vector<bool> found(all.size());
				for (const auto& [batch, model] : batches)
				{
					const uint32_t count = arguments[size_t{ view } * drawsPerView + batch.firstDraw].GroupCountY;
					wrongDraws += batch.drawCount != model->groupCounts.size();
					for (uint32_t draw = 0; draw < batch.drawCount; draw++)
					{
						const RHI::DispatchMeshArguments& argument = arguments[size_t{ view } * drawsPerView + batch.firstDraw + draw];
						wrongDraws += argument.GroupCountX != model->groupCounts[draw] || argument.GroupCountY != count || argument.GroupCountZ != 1;
					}
					for (uint32_t place = 0; place < std::min(count, batch.instanceCount); place++)
					{
						const uint32_t instance = visible[view * all.size() + batch.firstInstance + place];
						const bool ofBatch = instance >= batch.firstInstance && instance - batch.firstInstance < batch.instanceCount;
						wrongPlaces += !ofBatch || found[instance];
						wrongOrders += place > 0 && instance <= visible[view * all.size() + batch.firstInstance + place - 1];
						if (ofBatch)
						{
							found[instance] = true;
						}
					}
					wrongPlaces += count > batch.instanceCount;
					std::fill_n(covered.begin() + batch.firstInstance, batch.instanceCount, true);
				}
				for (size_t i = 0; i < all.size(); i++)
				{
					const Spatial::Bounds bounds = { all[i].boundsMin, all[i].boundsMax };
					const bool finite = IsFinite(bounds);
					const bool needed = !finite || Spatial::OverlapFrustum(bounds, frustum);
					missing += needed && !found[i];
					extra += !needed && found[i] && DistanceInside(bounds, frustum) < -c_allowed;
					kept += needed;
					beside += !needed && found[i];
					dropped += !found[i];
				}
			}
			Check(wrongDraws == 0, std::format("{}: {} draws have other group counts than their mesh or another count of instances", what, wrongDraws).c_str());
			Check(wrongPlaces == 0, std::format("{}: {} places of visible instances have none of the batch, or one twice", what, wrongPlaces).c_str());
			Check(wrongOrders == 0, std::format("{}: {} visible instances do not come after those added before them", what, wrongOrders).c_str());
			Check(std::ranges::all_of(covered, [](bool in) { return in; }), std::format("{}: the batches have all instances", what).c_str());
			Check(missing == 0 && extra == 0, std::format("{}: of {} instances in {} views {} are missing and {} are too many", what, all.size(),
				views.size(), missing, extra).c_str());
			return batches.size();
		};

		// A camera, one far from the origin, a cascade and two faces of a point light.
		constexpr Math::Vector3 c_far = { 100000.5f, -20000.25f, 300000.0f };
		constexpr float c_quarterTurn = std::numbers::pi_v<float> / 2.0f;
		const Math::Matrix4x4 perspective = Math::PerspectiveFovRH(70.0f * std::numbers::pi_v<float> / 180.0f, 1.5f, 0.01f, 100.0f);
		const Math::Vector3 light = { 3.0f, 8.0f, -2.0f };
		const Math::Matrix4x4 face = Math::PerspectiveFovRH(c_quarterTurn, 1.0f, 0.05f, 30.0f);
		const std::array<Math::Matrix4x4, 5> views = {
			Math::LookAtRH({ 1.0f, 2.0f, 3.0f }, { 4.0f, 0.0f, -6.0f }, { 0.0f, 1.0f, 0.0f }) * perspective,
			Math::Translation(c_far * -1.0f) * Math::RotationY(0.7f) * Math::RotationX(-0.4f) * perspective,
			Math::LookAtRH({ 10.0f, 20.0f, 5.0f }, { 0.0f, 0.0f, 0.0f }, { 0.0f, 1.0f, 0.0f }) * Math::OrthographicOffCenterRH(-12.0f, 9.0f, -7.0f, 8.0f, 1.0f, 45.0f),
			Math::LookAtRH(light, light + Math::Vector3{ 0.0f, -1.0f, 0.0f }, { 0.0f, 0.0f, 1.0f }) * face,
			Math::LookAtRH(light, light + Math::Vector3{ 1.0f, 0.0f, 0.0f }, { 0.0f, 1.0f, 0.0f }) * face };

		std::minstd_rand random(1);
		const auto uniform = [&](float from, float to) { return std::uniform_real_distribution<float>(from, to)(random); };
		std::vector<Model> models = { { { 1 } }, { { 3, 400, 12 } }, { { 7, 2 } } };
		const auto add = [&](const Spatial::Bounds& bounds)
		{
			models[random() % models.size()].instances.push_back({ .boundsMin = bounds.min, .boundsMax = bounds.max });
		};
		const auto around = [&](const Math::Vector3& center, float half)
		{
			const Math::Vector3 halves = { uniform(0.0f, half), uniform(0.0f, half), uniform(0.0f, half) };
			return Spatial::Bounds{ center - halves, center + halves };
		};
		for (const Math::Matrix4x4& view : views)
		{
			const Spatial::Frustum frustum = Spatial::ToFrustum(view);
			const Math::Vector3 origin = &view == &views[1] ? c_far : Math::Vector3{ 0.0f, 0.0f, 0.0f };
			for (int i = 0; i < 2000; i++)
			{
				add(around(origin + Math::Vector3{ uniform(-60.0f, 60.0f), uniform(-60.0f, 60.0f), uniform(-60.0f, 60.0f) }, i % 10 == 0 ? 80.0f : 3.0f));
			}
			// Boxes around the corners of the frustum: the planes of a side, of the bottom or the top and of the near or the far end meet,
			// the first or the second of each by a bit of the number.
			std::array<Math::Vector3, 8> corners;
			for (int corner = 0; corner < 8; corner++)
			{
				corners[corner] = Corner(frustum[corner & 1], frustum[2 + (corner >> 1 & 1)], frustum[4 + (corner >> 2)]);
				for (int i = 0; i < 50; i++)
				{
					add(around(corners[corner] + Math::Vector3{ uniform(-0.5f, 0.5f), uniform(-0.5f, 0.5f), uniform(-0.5f, 0.5f) }, 0.5f));
				}
			}
			// Boxes whose corner furthest inside lies next to a side of the frustum: half of them as near as the rounding of the distance, the
			// others up to three times what is allowed outside.
			for (int side = 0; side < static_cast<int>(frustum.size()); side++)
			{
				const Math::Vector4& plane = frustum[side];
				const double length = double{ plane.x } * plane.x + double{ plane.y } * plane.y + double{ plane.z } * plane.z;
				for (int i = 0; i < 600; i++)
				{
					Math::Vector3 start = { 0.0f, 0.0f, 0.0f };
					float left = 1.0f;
					for (int corner = 0, rest = 4; corner < 8; corner++)
					{
						if ((corner >> (side / 2) & 1) == side % 2)
						{
							const float part = --rest == 0 ? left : uniform(0.0f, left);
							start = start + corners[corner] * part;
							left -= part;
						}
					}
					const double size = std::abs(double{ plane.x } * start.x) + std::abs(double{ plane.y } * start.y) + std::abs(double{ plane.z } * start.z) +
						std::abs(double{ plane.w });
					const double inside = i % 2 == 0 ? uniform(-1.0f, 1.0f) * 1e-7 : uniform(-3.0f, 1.0f) * c_allowed;
					const double move = (inside * size - (double{ plane.x } * start.x + double{ plane.y } * start.y + double{ plane.z } * start.z + plane.w)) / length;
					const Math::Vector3 nearest = { static_cast<float>(start.x + move * plane.x), static_cast<float>(start.y + move * plane.y),
						static_cast<float>(start.z + move * plane.z) };
					// The box goes on from there against the normal.
					const Math::Vector3 other = nearest - Math::Vector3{ std::copysign(uniform(0.0f, 2.0f), plane.x), std::copysign(uniform(0.0f, 2.0f), plane.y),
						std::copysign(uniform(0.0f, 2.0f), plane.z) };
					add(Spatial::Union({ nearest, nearest }, other));
				}
			}
		}
		constexpr float c_nan = std::numeric_limits<float>::quiet_NaN();
		constexpr float c_infinity = std::numeric_limits<float>::infinity();
		add({ { c_nan, c_nan, c_nan }, { c_nan, c_nan, c_nan } });
		add({ { 500.0f, 500.0f, 500.0f }, { 501.0f, c_nan, 501.0f } });
		add({ { 500.0f, 500.0f, c_infinity }, { 501.0f, 501.0f, c_infinity } });
		add({ { -c_infinity, 500.0f, 500.0f }, { -500.0f, 501.0f, 501.0f } });

		const std::vector<Model> few = { { { 2 }, { models[0].instances.begin(), models[0].instances.begin() + 3 } } };
		cull(few, std::span(views).first(1), "a few instances in one view");
		cull({}, views, "no instances");
		Check(cull(models, views, "many instances in five views") == models.size(), "each mesh takes one batch");
		Check(kept > 0 && beside > 0 && dropped > 0, std::format("the boxes try the planes: {} kept, {} next to a plane, {} dropped", kept, beside,
			dropped).c_str());
		cull(few, views, "a few instances after many");

		// The shaders take the instances of a batch in parts of 32: batches that end next to the end of a part or of a group of them, all
		// visible in the first view, and one with many parts in a row that have no visible instance between some that have one.
		const CustomEngine::Instance inside = { .boundsMin = { 3.5f, -0.5f, -6.5f }, .boundsMax = { 4.5f, 0.5f, -5.5f } };
		const CustomEngine::Instance outside = { .boundsMin = { 900.0f, 900.0f, 900.0f }, .boundsMax = { 901.0f, 901.0f, 901.0f } };
		std::vector<Model> parts;
		for (const size_t count : { 1, 31, 32, 33, 127, 128, 129, 1023, 1024, 1025, 5000 })
		{
			parts.push_back({ { 2, 1 }, std::vector<CustomEngine::Instance>(count, inside) });
		}
		for (size_t i = 0; i < parts.back().instances.size(); i++)
		{
			if (i % 1500 != 31)
			{
				parts.back().instances[i] = outside;
			}
		}
		cull(parts, views, "batches that end next to the end of a part");

		// More instances than a dispatch has groups along y, then more than fit with the groups of each.
		Model split = { { 1 } };
		for (uint32_t i = 0; i < RHI::c_maxMeshGroupCount + 2; i++)
		{
			const Spatial::Bounds bounds = around({ uniform(-60.0f, 60.0f), uniform(-60.0f, 60.0f), uniform(-60.0f, 60.0f) }, 1.0f);
			split.instances.push_back({ .boundsMin = bounds.min, .boundsMax = bounds.max });
		}
		Check(cull(std::span(&split, 1), std::span(views).first(2), "65,537 instances") == 2, "65,537 instances of one group take two batches");
		const std::vector<Model> large = { { { 5, RHI::c_maxMeshGroupCount }, { split.instances.begin(), split.instances.begin() + 65 } }, few[0] };
		Check(cull(large, views, "65 instances of 65,535 groups") == 3, "65 instances of 65,535 groups take two batches, as 2^22 groups hold 64");

		Check(CustomEngine::GrowCapacity(1, 4, 64, "Test") == 1 && CustomEngine::GrowCapacity(5, 4, 64, "Test") == 8 &&
			CustomEngine::GrowCapacity(16, 4, 64, "Test") == 16 && CustomEngine::GrowCapacity(17, 4, 100, "Test") == 25,
			"a buffer grows to the next power of two of elements, or to the limit");
		CheckThrowsWithAll([] { CustomEngine::GrowCapacity(17, 4, 64, "Test elements"); }, { "17 elements", "\"Test elements\"", "at most 16" },
			"a buffer beyond the limit throws");
		split.instances.resize(RHI::c_maxPerFrameBufferSize / sizeof(CustomEngine::Instance) + 1);
		RHI::CommandList& commandList = device.BeginFrame();
		culling.Clear();
		culling.Add(split.instances, split.groupCounts);
		CheckThrowsWithAll([&] { culling.Cull(commandList, views); }, { "349526 elements", "\"Instances\"" }, "more instances than a frame holds throw");
		device.SubmitFrame();
		cull(few, views, "a few instances after a frame that threw");
	}

	// A rectangle that faces +z.
	struct Tile
	{
		Math::Vector3 center;
		Math::Vector2 half;
	};

	struct TileSubmesh
	{
		Meshes::Submesh material;
		std::vector<Tile> tiles;
	};

	// A mesh of the tiles, one meshlet for each, without the submeshes that have none.
	Meshes::MeshData TileMesh(std::span<const TileSubmesh> submeshes)
	{
		const Math::Vector3 normal = { 0.0f, 0.0f, 1.0f };
		const Math::Vector4 tangent = { 1.0f, 0.0f, 0.0f, 1.0f };
		Meshes::MeshData mesh;
		for (const TileSubmesh& submesh : submeshes)
		{
			if (submesh.tiles.empty())
			{
				continue;
			}
			mesh.submeshes.push_back(submesh.material);
			mesh.submeshes.back().firstMeshlet = static_cast<uint32_t>(mesh.meshlets.size());
			mesh.submeshes.back().meshletCount = static_cast<uint32_t>(submesh.tiles.size());
			for (const auto& [center, half] : submesh.tiles)
			{
				const uint32_t first = static_cast<uint32_t>(mesh.vertices.size());
				mesh.meshlets.push_back({ first, 4, static_cast<uint32_t>(mesh.triangles.size()), 2 });
				mesh.vertices.insert(mesh.vertices.end(), { { { center.x - half.x, center.y - half.y, center.z }, { 0.0f, 1.0f }, normal, tangent },
					{ { center.x + half.x, center.y - half.y, center.z }, { 1.0f, 1.0f }, normal, tangent },
					{ { center.x + half.x, center.y + half.y, center.z }, { 1.0f, 0.0f }, normal, tangent },
					{ { center.x - half.x, center.y + half.y, center.z }, { 0.0f, 0.0f }, normal, tangent } });
				mesh.meshletVertices.insert(mesh.meshletVertices.end(), { first, first + 1, first + 2, first + 3 });
				mesh.triangles.insert(mesh.triangles.end(), { Meshes::PackTriangle(0, 2, 1), Meshes::PackTriangle(0, 3, 2) });
				mesh.meshletBounds.push_back(Meshes::EncloseMeshlet(mesh, mesh.meshlets.back()));
			}
		}
		return mesh;
	}

	Meshes::Submesh TileMaterial(const Math::Vector3& color)
	{
		return { .baseColor = { color.x, color.y, color.z, 1.0f }, .roughness = 1.0f, .emissive = color * 0.125f };
	}

	// Draws a frame of the picture for each call of `change`, with the number of the frame, without waiting for the frames before.
	std::vector<std::vector<std::byte>> DrawFrames(RHI::Device& device, CustomEngine::WorldRenderer& renderer, PictureWorld& picture, size_t count,
		const std::function<void(size_t frame)>& change)
	{
		RHI::D3D12Device& native = static_cast<RHI::D3D12Device&>(device);
		std::vector<TestRenderTarget> targets;
		for (size_t frame = 0; frame < count; frame++)
		{
			change(frame);
			picture.world.Update(c_frameSeconds);
			targets.push_back(CreateRenderTarget(native, picture.width, picture.height, {}, c_pictureFormat));
			RHI::CommandList& commandList = device.BeginFrame();
			renderer.Render(commandList, *targets.back().Texture, picture.world);
			device.SubmitFrame();
		}
		std::vector<std::vector<std::byte>> images;
		for (const TestRenderTarget& target : targets)
		{
			images.push_back(ReadTexture(native, *target.Resource.Get()));
		}
		return images;
	}

	// Many game objects with four meshes, two static ones and skinned ones with one and three joints in different poses, in the order of
	// the world one after the other, draw the same picture as one mesh that holds all their surfaces where they end up: with shadows
	// of the three kinds of lights, also of game objects above the view, and with ambient occlusion, while their number grows and shrinks
	// from frame to frame. Every position, scale and pose is a multiple of a power of two, so both come to the same floats.
	void TestInstancedMeshes(RHI::Device& device, uint32_t sampleCount)
	{
		constexpr uint32_t c_size = 256;
		constexpr uint32_t c_columns = 9;
		constexpr uint32_t c_rows = 7;
		constexpr uint32_t c_inView = c_columns * c_rows;
		constexpr uint32_t c_all = c_inView + 5;	// The last ones are above the view.
		constexpr std::array<uint32_t, 6> c_counts = { 3, c_all, 8, c_inView, 0, 41 };
		constexpr Meshes::JointPose c_bindPose = { { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f, 1.0f }, { 1.0f, 1.0f, 1.0f } };
		constexpr Math::Matrix4x4 c_identity = { { { 1.0f, 0.0f, 0.0f, 0.0f }, { 0.0f, 1.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 1.0f, 0.0f },
			{ 0.0f, 0.0f, 0.0f, 1.0f } } };

		// The tiles of the skinned meshes follow a joint each, the last ones of the skeleton.
		struct Model
		{
			const char* name;
			uint32_t jointCount;
			std::vector<TileSubmesh> submeshes;
		};
		const std::vector<Model> models = {
			{ "One.mesh", 0, { { TileMaterial({ 0.75f, 0.0f, 0.0f }), { { { 0.0f, 0.0f, 0.0f }, { 0.5f, 0.5f } } } } } },
			{ "Bone.mesh", 1, { { TileMaterial({ 0.5f, 0.5f, 0.0f }), { { { 0.0f, 0.0f, 0.0f }, { 0.5f, 0.25f } } } } } },
			{ "Two.mesh", 0, { { TileMaterial({ 0.0f, 0.75f, 0.0f }), { { { -0.25f, 0.0f, 0.0f }, { 0.25f, 0.5f } } } },
				{ TileMaterial({ 0.0f, 0.0f, 0.75f }), { { { 0.25f, 0.0f, 0.125f }, { 0.25f, 0.5f } } } } } },
			{ "Bones.mesh", 3, { { TileMaterial({ 0.5f, 0.0f, 0.5f }), { { { 0.0f, -0.25f, 0.0f }, { 0.5f, 0.25f } } } },
				{ TileMaterial({ 0.0f, 0.5f, 0.5f }), { { { 0.0f, 0.25f, 0.0f }, { 0.5f, 0.25f } } } } } } };

		const TemporaryAssets assets;
		for (const Model& model : models)
		{
			Meshes::MeshData mesh = TileMesh(model.submeshes);
			for (uint32_t joint = 0; joint < model.jointCount; joint++)
			{
				mesh.skeleton.joints.push_back({ std::format("Joint {}", joint), Meshes::c_noParent, c_bindPose, c_identity });
			}
			for (uint32_t vertex = 0; model.jointCount > 0 && vertex < mesh.vertices.size(); vertex++)
			{
				const uint32_t joint = model.jointCount - static_cast<uint32_t>(mesh.meshlets.size()) + vertex / 4;
				mesh.skin.push_back({ Meshes::PackJoints(joint, 0, 0, 0), { 1.0f, 0.0f, 0.0f, 0.0f } });
			}
			assets.Write(model.name, Meshes::SaveMesh(mesh));
		}

		const auto addSurroundings = [&](PictureWorld& picture)
		{
			const TileSubmesh wallTile = { TileMaterial({ 0.75f, 0.75f, 0.75f }), { { { 0.0f, 0.0f, 0.0f }, { 16.0f, 16.0f } } } };
			assets.Write("Wall.mesh", Meshes::SaveMesh(TileMesh(std::span(&wallTile, 1))));
			Scene::GameObject& wall = *picture.level->CreateGameObject("Wall");
			wall.transform.position = { 0.0f, 0.0f, -6.0f };
			wall.AddComponent<Scene::MeshRenderer>()->mesh = "Wall.mesh";
			AddWhiteEnvironment(picture).intensity = 0.25f;
			picture.settings->ambientOcclusionIntensity = 1.0f;

			Scene::GameObject& sun = *picture.level->CreateGameObject("Directional light");
			sun.transform.rotation = Math::QuaternionFromAxisAngle({ 1.0f, 0.0f, 0.0f }, -std::numbers::pi_v<float> / 4.0f);
			sun.AddComponent<Scene::DirectionalLightComponent>()->castShadows = true;
			Scene::GameObject& spot = *picture.level->CreateGameObject("Spot light");
			spot.transform.position = { -2.0f, 0.0f, 0.0f };
			Scene::SpotLightComponent& spotLight = *spot.AddComponent<Scene::SpotLightComponent>();
			spotLight.intensity = 10.0f;
			spotLight.castShadows = true;
			Scene::GameObject& point = *picture.level->CreateGameObject("Point light");
			point.transform.position = { 2.5f, 1.0f, -1.5f };
			Scene::PointLightComponent& pointLight = *point.AddComponent<Scene::PointLightComponent>();
			pointLight.intensity = 10.0f;
			pointLight.castShadows = true;
		};

		PictureWorld instanced(assets, c_size, c_size);
		addSurroundings(instanced);
		std::vector<Scene::GameObject*> objects;
		std::vector<std::vector<TileSubmesh>> placed;	// The tiles of each object where they end up, by the submeshes of its model.
		std::minstd_rand random(1);
		const auto quarters = [&](int most) { return 0.25f * static_cast<float>(static_cast<int>(random() % (2 * most + 1)) - most); };
		for (uint32_t i = 0; i < c_all; i++)
		{
			const Model& model = models[i % models.size()];
			Scene::GameObject& object = *instanced.level->CreateGameObject("Object");
			const uint32_t cell = i * 23 % c_inView;	// Each once, as 23 and the number of cells have no common divisor.
			object.transform.position = i < c_inView ? Math::Vector3{ static_cast<float>(cell % c_columns) - c_columns / 2,
				static_cast<float>(cell / c_columns) - c_rows / 2, -5.0f + 0.125f * static_cast<float>(i % 7) } :
				Math::Vector3{ static_cast<float>(i - c_inView) - 2.0f, 5.25f, -4.0f };
			const float scale = random() % 2 == 0 ? 1.0f : 0.5f;
			object.transform.scale = { scale, scale, scale };
			std::vector<Meshes::JointPose> poses(model.jointCount, c_bindPose);
			for (Meshes::JointPose& pose : poses)
			{
				pose.translation = { quarters(1), quarters(1), 0.0f };
			}
			if (model.jointCount > 0)
			{
				Scene::SkinnedMeshRenderer& renderer = *object.AddComponent<Scene::SkinnedMeshRenderer>();
				renderer.mesh = model.name;
				renderer.poseMesh = model.name;
				renderer.poses = poses;
			}
			else
			{
				object.AddComponent<Scene::MeshRenderer>()->mesh = model.name;
			}
			objects.push_back(&object);

			std::vector<TileSubmesh>& submeshes = placed.emplace_back(model.submeshes);
			for (size_t submesh = 0; submesh < submeshes.size(); submesh++)
			{
				Tile& tile = submeshes[submesh].tiles[0];
				const Math::Vector3 moved = model.jointCount > 0 ? poses[model.jointCount - submeshes.size() + submesh].translation : Math::Vector3{ 0.0f, 0.0f, 0.0f };
				tile = { (tile.center + moved) * scale + object.transform.position, tile.half * scale };
			}
		}

		PictureWorld merged(assets, c_size, c_size);
		addSurroundings(merged);
		Scene::GameObject& mergedObject = *merged.level->CreateGameObject("All");
		Scene::MeshRenderer& mergedRenderer = *mergedObject.AddComponent<Scene::MeshRenderer>();
		for (const uint32_t count : c_counts)
		{
			std::vector<TileSubmesh> all;
			for (uint32_t i = 0; i < count; i++)
			{
				all.insert(all.end(), placed[i].begin(), placed[i].end());
			}
			if (count > 0)
			{
				assets.Write(std::format("All{}.mesh", count), Meshes::SaveMesh(TileMesh(all)));
			}
		}

		CustomEngine::WorldRenderer renderer(device, c_pictureFormat, sampleCount, assets.root, {});
		renderer.SetOutputSize(c_size, c_size, c_size, c_size);
		const std::vector<std::vector<std::byte>> actual = DrawFrames(device, renderer, instanced, c_counts.size(), [&](size_t frame)
		{
			for (uint32_t i = 0; i < c_all; i++)
			{
				objects[i]->active = i < c_counts[frame];
			}
		});
		const std::vector<std::vector<std::byte>> expected = DrawFrames(device, renderer, merged, c_counts.size(), [&](size_t frame)
		{
			mergedObject.active = c_counts[frame] > 0;
			mergedRenderer.mesh = std::format("All{}.mesh", c_counts[frame]);
		});
		for (size_t frame = 0; frame < c_counts.size(); frame++)
		{
			Check(actual[frame] == expected[frame], std::format("{} objects with four meshes draw the picture of one mesh with all their tiles, with {} samples",
				c_counts[frame], sampleCount).c_str());
		}
		Check(actual[1] != actual[3], "the objects above the view cast shadows into it");
	}

	// Each of several cubes draws where it is when all draw together as when it draws alone.
	void TestInstancedCubes(RHI::Device& device)
	{
		constexpr uint32_t c_size = 256;
		const TemporaryAssets assets;
		PictureWorld picture(assets, c_size, c_size);
		AddWhiteEnvironment(picture);
		std::vector<Scene::GameObject*> cubes;
		for (int i = 0; i < 5; i++)
		{
			Scene::GameObject& cube = *picture.level->CreateGameObject("Cube");
			cube.transform.position = { -2.5f + 1.25f * static_cast<float>(i), i % 2 == 0 ? 1.0f : -1.25f, -5.0f - 0.25f * static_cast<float>(i) };
			cube.transform.rotation = Math::QuaternionFromAxisAngle(Math::Normalize(Math::Vector3{ 1.0f, 2.0f, 0.5f }), 0.5f * static_cast<float>(i + 1));
			cube.transform.scale = { 0.5f + 0.1f * static_cast<float>(i), 0.75f, 1.0f };
			cube.AddComponent<Scene::MeshRenderer>();
			cubes.push_back(&cube);
		}
		CustomEngine::WorldRenderer renderer(device, c_pictureFormat, 1, assets.root, {});
		renderer.SetOutputSize(c_size, c_size, c_size, c_size);
		// Frame i has cube i, the next one none and the last one all.
		const std::vector<std::vector<std::byte>> images = DrawFrames(device, renderer, picture, cubes.size() + 2, [&](size_t frame)
		{
			for (size_t i = 0; i < cubes.size(); i++)
			{
				cubes[i]->active = frame == i || frame > cubes.size();
			}
		});
		const std::vector<std::byte>& background = images[cubes.size()];
		std::vector<std::byte> expected = background;
		bool all = true;
		for (size_t i = 0; i < cubes.size(); i++)
		{
			all = all && images[i] != background;
			for (size_t at = 0; at < expected.size(); at++)
			{
				expected[at] = images[i][at] != background[at] ? images[i][at] : expected[at];
			}
		}
		Check(all && images.back() == expected, "cubes that draw together look as each of them alone");
	}

	// Cubes whose front faces lie in one plane, boxes set into a floor, draw in the order of the world: at the same depth the first one
	// stays, so the floor shows the boxes before it and hides those after it, in every frame the same.
	void TestInstancedCubeOrder(RHI::Device& device)
	{
		constexpr uint32_t c_size = 256;
		constexpr int c_side = 50;
		constexpr float c_spacing = 0.125f;
		constexpr size_t c_frames = 30;
		const TemporaryAssets assets;
		PictureWorld picture(assets, c_size, c_size);
		AddWhiteEnvironment(picture);
		const auto add = [&](float x, float y, float side)
		{
			Scene::GameObject& cube = *picture.level->CreateGameObject("Cube");
			cube.transform.position = { x, y, -5.0f };
			cube.transform.scale = { side, side, 1.0f };
			cube.AddComponent<Scene::MeshRenderer>();
			return &cube;
		};
		std::vector<Scene::GameObject*> before;
		std::vector<Scene::GameObject*> after;
		for (int i = 0; i < c_side * c_side; i++)
		{
			if (i == c_side * c_side / 2)
			{
				add(0.0f, 0.0f, 16.0f);
			}
			(i < c_side * c_side / 2 ? before : after).push_back(add((static_cast<float>(i % c_side) - 24.5f) * c_spacing,
				(static_cast<float>(i / c_side) - 24.5f) * c_spacing, c_spacing / 2.0f));
		}
		CustomEngine::WorldRenderer renderer(device, c_pictureFormat, 1, assets.root, {});
		renderer.SetOutputSize(c_size, c_size, c_size, c_size);
		// The first frame has only the floor, the second one the boxes before it too, and the others all.
		const std::vector<std::vector<std::byte>> images = DrawFrames(device, renderer, picture, c_frames + 2, [&](size_t frame)
		{
			std::ranges::for_each(before, [&](Scene::GameObject* cube) { cube->active = frame > 0; });
			std::ranges::for_each(after, [&](Scene::GameObject* cube) { cube->active = frame > 1; });
		});
		Check(images[1] != images[0], "the floor shows the boxes before it");
		const size_t wrong = c_frames - std::ranges::count(images.begin() + 2, images.end(), images[1]);
		Check(wrong == 0, std::format("{} of {} frames show boxes after the floor or not those before it", wrong, c_frames).c_str());
	}

	// Meshes with a submesh of more meshlets than one dispatch has groups, so many that their meshlets take more than one dispatch
	// also in the other dimension: all draw the picture of a small mesh with the same surfaces.
	void TestInstancedMeshlets(RHI::Device& device)
	{
		constexpr uint32_t c_size = 256;
		constexpr uint32_t c_columns = 13;
		constexpr uint32_t c_rows = 5;
		constexpr uint32_t c_objects = c_columns * c_rows;
		static_assert(c_objects > RHI::c_maxMeshGroupProduct / RHI::c_maxMeshGroupCount);
		constexpr float c_scale = 0.5f;
		const std::vector<TileSubmesh> tiles = { { TileMaterial({ 0.75f, 0.0f, 0.0f }), { { { -0.25f, 0.0f, 0.0f }, { 0.125f, 0.25f } },
			{ { 0.0f, 0.0f, 0.0f }, { 0.125f, 0.25f } } } }, { TileMaterial({ 0.0f, 0.75f, 0.0f }), { { { 0.25f, 0.0f, 0.0f }, { 0.125f, 0.25f } } } } };

		// Between the two tiles of the first submesh come meshlets without area, so that the second one is past the first dispatch.
		const Meshes::MeshData few = TileMesh(tiles);
		Meshes::MeshData large = few;
		const uint32_t added = RHI::c_maxMeshGroupCount - 1;
		const Meshes::Meshlet first = few.meshlets[0];
		large.meshletVertices.assign(few.meshletVertices.begin(), few.meshletVertices.begin() + first.vertexCount);
		large.triangles.assign(few.triangles.begin(), few.triangles.begin() + first.triangleCount);
		large.meshlets.assign(1, first);
		for (uint32_t i = 0; i < added; i++)
		{
			large.meshlets.push_back({ first.vertexCount + i, 1, first.triangleCount + i, 1 });
			large.meshletVertices.push_back(0);
			large.triangles.push_back(Meshes::PackTriangle(0, 0, 0));
		}
		for (size_t i = 1; i < few.meshlets.size(); i++)
		{
			Meshes::Meshlet meshlet = few.meshlets[i];
			meshlet.firstVertex += added;
			meshlet.firstTriangle += added;
			large.meshlets.push_back(meshlet);
		}
		large.meshletVertices.insert(large.meshletVertices.end(), few.meshletVertices.begin() + first.vertexCount, few.meshletVertices.end());
		large.triangles.insert(large.triangles.end(), few.triangles.begin() + first.triangleCount, few.triangles.end());
		large.submeshes[0].meshletCount += added;
		large.submeshes[1].firstMeshlet += added;
		large.meshletBounds.clear();
		for (const Meshes::Meshlet& meshlet : large.meshlets)
		{
			large.meshletBounds.push_back(Meshes::EncloseMeshlet(large, meshlet));
		}

		const TemporaryAssets assets;
		assets.Write("Small.mesh", Meshes::SaveMesh(few));
		assets.Write("Large.mesh", Meshes::SaveMesh(large));
		PictureWorld picture(assets, c_size, c_size);
		std::vector<Scene::MeshRenderer*> renderers;
		for (uint32_t i = 0; i < c_objects; i++)
		{
			Scene::GameObject& object = *picture.level->CreateGameObject("Object");
			object.transform.position = { c_scale * (static_cast<float>(i % c_columns) - c_columns / 2), static_cast<float>(i / c_columns) - c_rows / 2, -5.0f };
			object.transform.scale = { c_scale, c_scale, c_scale };
			renderers.push_back(object.AddComponent<Scene::MeshRenderer>());
		}
		CustomEngine::WorldRenderer renderer(device, c_pictureFormat, 1, assets.root, {});
		renderer.SetOutputSize(c_size, c_size, c_size, c_size);
		const std::vector<std::vector<std::byte>> images = DrawFrames(device, renderer, picture, 2, [&](size_t frame)
		{
			for (Scene::MeshRenderer* const each : renderers)
			{
				each->mesh = frame == 0 ? "Small.mesh" : "Large.mesh";
			}
		});
		Check(images[0] == images[1], "65 meshes of 65,537 meshlets draw the picture of 65 meshes of 3");
	}

	// Gives the tiles of a mesh from TileMesh the cone of their fronts, toward +z, as the mesh converter gives flat meshlets.
	void AddTileCones(Meshes::MeshData& mesh)
	{
		for (Meshes::MeshletBounds& bounds : mesh.meshletBounds)
		{
			bounds.coneAxis = { 0.0f, 0.0f, 1.0f };
			bounds.coneCutoff = 0.0f;
		}
	}

	// Draws the picture in two frames, the second after the GPU finished the first, so that the draw stats of the second count the
	// meshlets of the first, which draws the same.
	RenderedWorld DrawCounted(RHI::Device& device, CustomEngine::WorldRenderer& renderer, PictureWorld& picture)
	{
		const std::vector<std::vector<std::byte>> first = DrawFrames(device, renderer, picture, 1, [](size_t) {});
		std::vector<std::vector<std::byte>> second = DrawFrames(device, renderer, picture, 1, [](size_t) {});
		Check(first == second, "the frames before and after the count draw the same picture");
		return { std::move(second[0]), renderer.GetDrawStats() };
	}

	// The task shader of static meshes skips the meshlets wholly outside the view and those whose triangles all face away from the
	// camera, but not those partly in the view, nor any for a scale that is not uniform or that mirrors, and draws the same picture as
	// without meshlet culling, which draws every meshlet of the instances in the view.
	void TestMeshletCulling(RHI::Device& device, uint32_t sampleCount)
	{
		constexpr uint32_t c_size = 128;
		constexpr float c_distance = 4.0f;
		constexpr Math::Vector2 c_half = { 0.25f, 0.25f };
		const float edge = c_distance * std::tan(35.0f * std::numbers::pi_v<float> / 180.0f);	// Of the view at that distance.
		// Two tiles in the view, one with its center past the right edge and the rest of it in the view, and one past each edge.
		const TileSubmesh tiles = { TileMaterial({ 0.75f, 0.5f, 0.25f }), { { { 0.0f, 0.0f, 0.0f }, c_half }, { { 1.0f, 1.0f, 0.0f }, c_half },
			{ { edge + c_half.x / 2.0f, 0.0f, 0.0f }, c_half }, { { 6.0f, 0.0f, 0.0f }, c_half }, { { -6.0f, 0.0f, 0.0f }, c_half },
			{ { 0.0f, 6.0f, 0.0f }, c_half }, { { 0.0f, -6.0f, 0.0f }, c_half } } };
		constexpr uint32_t c_inView = 3;
		const uint32_t all = static_cast<uint32_t>(tiles.tiles.size());

		const TemporaryAssets assets;
		Meshes::MeshData mesh = TileMesh(std::span(&tiles, 1));
		AddTileCones(mesh);
		assets.Write("Tiles.mesh", Meshes::SaveMesh(mesh));
		PictureWorld picture(assets, c_size, c_size);
		Scene::GameObject& object = *picture.level->CreateGameObject("Tiles");
		object.transform.position = { 0.0f, 0.0f, -c_distance };
		object.AddComponent<Scene::MeshRenderer>()->mesh = "Tiles.mesh";
		CustomEngine::WorldRenderer renderer(device, c_pictureFormat, sampleCount, assets.root, {});
		renderer.SetOutputSize(c_size, c_size, c_size, c_size);

		object.active = false;
		const RenderedWorld empty = DrawCounted(device, renderer, picture);
		Check(empty.stats.drawnMeshlets == 0 && empty.stats.meshlets == 0, "without meshes there are no meshlets");
		object.active = true;

		// Turned around, the tiles face away from the camera. Mirrored along x as well, they lie where they were, with the corners of
		// each triangle in the order that faces the camera, although the cone turned with the matrix faces away.
		const Math::Quaternion turned = Math::QuaternionFromAxisAngle({ 0.0f, 1.0f, 0.0f }, std::numbers::pi_v<float>);
		struct Case
		{
			const char* name;
			Math::Quaternion rotation;
			Math::Vector3 scale;
			uint32_t drawn;
			bool shows;
		};
		const Case cases[] = {
			{ "facing the camera", { 0.0f, 0.0f, 0.0f, 1.0f }, { 1.0f, 1.0f, 1.0f }, c_inView, true },
			{ "facing away", turned, { 0.5f, 0.5f, 0.5f }, 0, false },
			{ "facing away, scaled more along y", turned, { 1.0f, 1.5f, 1.0f }, c_inView, false },
			{ "mirrored to face the camera", turned, { -1.0f, 1.0f, 1.0f }, c_inView, true } };
		for (const Case& each : cases)
		{
			object.transform.rotation = each.rotation;
			object.transform.scale = each.scale;
			renderer.SetMeshletCulling(true);
			const RenderedWorld culled = DrawCounted(device, renderer, picture);
			renderer.SetMeshletCulling(false);
			const RenderedWorld unculled = DrawCounted(device, renderer, picture);
			Check(culled.stats.drawnMeshlets == each.drawn && culled.stats.meshlets == all, std::format("tiles {}: {} of {} meshlets drawn with culling, {} expected, with {} samples",
				each.name, culled.stats.drawnMeshlets, culled.stats.meshlets, each.drawn, sampleCount).c_str());
			Check(unculled.stats.drawnMeshlets == all && unculled.stats.meshlets == all, std::format("tiles {}: {} of {} meshlets drawn without culling, with {} samples",
				each.name, unculled.stats.drawnMeshlets, unculled.stats.meshlets, sampleCount).c_str());
			Check(culled.pixels == unculled.pixels, std::format("tiles {} draw the same picture with and without meshlet culling, with {} samples",
				each.name, sampleCount).c_str());
			Check((culled.pixels != empty.pixels) == each.shows, std::format("tiles {} {}, with {} samples", each.name, each.shows ? "show" : "do not show",
				sampleCount).c_str());
		}
	}

	// A submesh of more meshlets than a task shader group tests draws all of them, the picture of the same tiles each in a game object of
	// its own. The tiles lie on multiples of powers of two, so both come to the same floats.
	void TestManyMeshlets(RHI::Device& device)
	{
		constexpr uint32_t c_size = 128;
		constexpr uint32_t c_columns = 10;
		constexpr uint32_t c_rows = 7;
		constexpr float c_spacing = 0.5f;
		constexpr Math::Vector2 c_half = { 0.125f, 0.125f };
		constexpr Math::Vector3 c_offset = { 0.0f, 0.0f, -5.0f };
		TileSubmesh grid = { TileMaterial({ 0.75f, 0.5f, 0.25f }), {} };
		for (uint32_t i = 0; i < c_columns * c_rows; i++)
		{
			grid.tiles.push_back({ { c_spacing * (static_cast<float>(i % c_columns) - c_columns / 2), c_spacing * (static_cast<float>(i / c_columns) - c_rows / 2), 0.0f },
				c_half });
		}
		const TileSubmesh one = { grid.material, { { { 0.0f, 0.0f, 0.0f }, c_half } } };
		const TemporaryAssets assets;
		assets.Write("Grid.mesh", Meshes::SaveMesh(TileMesh(std::span(&grid, 1))));
		assets.Write("Tile.mesh", Meshes::SaveMesh(TileMesh(std::span(&one, 1))));

		PictureWorld whole(assets, c_size, c_size);
		Scene::GameObject& gridObject = *whole.level->CreateGameObject("Grid");
		gridObject.transform.position = c_offset;
		gridObject.AddComponent<Scene::MeshRenderer>()->mesh = "Grid.mesh";
		PictureWorld apart(assets, c_size, c_size);
		for (const Tile& tile : grid.tiles)
		{
			Scene::GameObject& tileObject = *apart.level->CreateGameObject("Tile");
			tileObject.transform.position = tile.center + c_offset;
			tileObject.AddComponent<Scene::MeshRenderer>()->mesh = "Tile.mesh";
		}
		CustomEngine::WorldRenderer renderer(device, c_pictureFormat, 1, assets.root, {});
		renderer.SetOutputSize(c_size, c_size, c_size, c_size);
		const std::vector<std::vector<std::byte>> wholeImages = DrawFrames(device, renderer, whole, 1, [](size_t) {});
		const std::vector<std::vector<std::byte>> apartImages = DrawFrames(device, renderer, apart, 1, [](size_t) {});
		Check(wholeImages[0] == apartImages[0], std::format("a submesh of {} tiles draws them all", grid.tiles.size()).c_str());
	}

	// The meshlets that the camera does not see, past its view or facing away from it, still cast the shadows of the lights that they
	// face, a directional and a point light, which draw the same picture as without meshlet culling.
	void TestMeshletShadowCulling(RHI::Device& device, uint32_t sampleCount)
	{
		constexpr uint32_t c_size = 128;
		constexpr Math::Vector2 c_half = { 0.25f, 0.25f };
		const TemporaryAssets assets;
		const auto writeTiles = [&](const char* name, const TileSubmesh& tiles)
		{
			Meshes::MeshData mesh = TileMesh(std::span(&tiles, 1));
			AddTileCones(mesh);
			assets.Write(name, Meshes::SaveMesh(mesh));
		};
		writeTiles("Floor.mesh", { c_grayMaterial, { { { 0.0f, 0.0f, 0.0f }, { 16.0f, 16.0f } } } });
		// One tile in the view and one above it.
		writeTiles("Caster.mesh", { c_grayMaterial, { { { 0.0f, 0.0f, 0.0f }, c_half }, { { 0.0f, 3.0f, 0.0f }, c_half } } });
		writeTiles("Tile.mesh", { c_grayMaterial, { { { 0.0f, 0.0f, 0.0f }, c_half } } });

		PictureWorld picture(assets, c_size, c_size);
		AddWhiteEnvironment(picture).intensity = 0.25f;
		const auto add = [&](const char* name, const char* mesh, const Math::Vector3& position, const Math::Vector3& axis, float angle)
		{
			Scene::GameObject& gameObject = *picture.level->CreateGameObject(name);
			gameObject.transform.position = position;
			gameObject.transform.rotation = Math::QuaternionFromAxisAngle(axis, angle);
			gameObject.AddComponent<Scene::MeshRenderer>()->mesh = mesh;
			return &gameObject;
		};
		constexpr float c_quarterTurn = std::numbers::pi_v<float> / 2.0f;
		add("Floor", "Floor.mesh", { 0.0f, -1.0f, -8.0f }, { 1.0f, 0.0f, 0.0f }, -c_quarterTurn);
		// It faces +x, toward the sun and away from the camera.
		Scene::GameObject* const sunCaster = add("Sun caster", "Caster.mesh", { 1.0f, -0.5f, -3.0f }, { 0.0f, 1.0f, 0.0f }, c_quarterTurn);
		// It faces -x, toward the point light and away from the camera.
		Scene::GameObject* const pointCaster = add("Point caster", "Tile.mesh", { -1.0f, -0.5f, -3.0f }, { 0.0f, 1.0f, 0.0f }, -c_quarterTurn);

		Scene::GameObject& sun = *picture.level->CreateGameObject("Sun");
		// The sun shines along (-1, -2, 0), which the turn takes -z to.
		sun.transform.rotation = Math::QuaternionFromAxisAngle(Math::Normalize(Math::Vector3{ -2.0f, 1.0f, 0.0f }), c_quarterTurn);
		sun.AddComponent<Scene::DirectionalLightComponent>()->castShadows = true;
		Scene::GameObject& point = *picture.level->CreateGameObject("Point light");
		point.transform.position = { -2.5f, 0.0f, -3.0f };
		Scene::PointLightComponent& pointLight = *point.AddComponent<Scene::PointLightComponent>();
		pointLight.intensity = 10.0f;
		pointLight.castShadows = true;

		CustomEngine::WorldRenderer renderer(device, c_pictureFormat, sampleCount, assets.root, {});
		renderer.SetOutputSize(c_size, c_size, c_size, c_size);
		const auto draw = [&](bool sunCasts, bool pointCasts, bool cull)
		{
			sunCaster->active = sunCasts;
			pointCaster->active = pointCasts;
			renderer.SetMeshletCulling(cull);
			return DrawCounted(device, renderer, picture);
		};
		const RenderedWorld none = draw(false, false, true);
		const RenderedWorld culled = draw(true, true, true);
		const RenderedWorld unculled = draw(true, true, false);
		Check(culled.stats.drawnMeshlets == 1 && culled.stats.meshlets == 4, std::format("the camera draws the floor alone of {} meshlets: {} drawn, with {} samples",
			culled.stats.meshlets, culled.stats.drawnMeshlets, sampleCount).c_str());
		Check(culled.pixels == unculled.pixels, std::format("the shadows are the same with and without meshlet culling, with {} samples", sampleCount).c_str());
		Check(draw(true, false, true).pixels != none.pixels, std::format("the tiles facing the sun cast shadows, with {} samples", sampleCount).c_str());
		Check(draw(false, true, true).pixels != none.pixels, std::format("the tile facing the point light casts a shadow, with {} samples", sampleCount).c_str());
	}

	// The objects of a MeshInstances of a mesh and of one of cubes draw the picture of child game objects of the same transforms, with
	// shadows of the three kinds of lights, while the game object moves, turns and shrinks from frame to frame: also the objects partly
	// in view, and those above the view, whose shadows fall into it. Without castShadows the objects draw but those above the view
	// change nothing, and without objects the game object draws nothing.
	void TestMeshInstancesPicture(RHI::Device& device, uint32_t sampleCount)
	{
		constexpr uint32_t c_size = 128;
		constexpr size_t c_frames = 4;
		constexpr Math::Quaternion c_unturned = { 0.0f, 0.0f, 0.0f, 1.0f };
		constexpr Math::Vector3 c_unscaled = { 1.0f, 1.0f, 1.0f };
		struct Object
		{
			Math::Vector3 position;
			Math::Quaternion rotation;
			Math::Vector3 scale;
		};
		// In view, then partly in view at the sides and far outside, then above the view, 4 m before the camera.
		std::vector<Object> objects;
		for (int i = 0; i < 5; i++)
		{
			objects.push_back({ { static_cast<float>(i - 2), -1.0f, 0.125f * static_cast<float>(i % 3) },
				Math::QuaternionFromAxisAngle(Math::Normalize(Math::Vector3{ 1.0f, 2.0f, 0.5f }), 0.125f * static_cast<float>(i + 1)),
				{ 0.5f + 0.125f * static_cast<float>(i), 0.75f, 1.0f } });
		}
		constexpr size_t c_inView = 5;
		objects.push_back({ { -3.0f, -1.0f, 0.0f }, c_unturned, c_unscaled });
		objects.push_back({ { 3.0f, -1.0f, 0.0f }, c_unturned, c_unscaled });
		constexpr size_t c_partlyInView = c_inView + 2;
		objects.push_back({ { -12.0f, 0.0f, 0.0f }, c_unturned, c_unscaled });
		objects.push_back({ { 12.0f, 0.0f, 0.0f }, c_unturned, c_unscaled });
		constexpr size_t c_belowTop = c_partlyInView + 2;
		objects.push_back({ { -1.0f, 4.5f, 0.0f }, c_unturned, c_unscaled });
		objects.push_back({ { 1.0f, 4.5f, 0.0f }, c_unturned, c_unscaled });

		struct Kind
		{
			const char* mesh;	// The cube without.
			Math::Vector3 offset;
			float scale;
		};
		constexpr std::array<Kind, 2> c_kinds = { { { "Tile.mesh", { 0.0f, 0.0f, 0.0f }, 1.0f }, { "", { 0.0f, 1.25f, 0.0f }, 0.5f } } };
		const TemporaryAssets assets;
		const TileSubmesh tile = { TileMaterial({ 0.75f, 0.0f, 0.0f }), { { { 0.0f, 0.0f, 0.0f }, { 0.5f, 0.5f } } } };
		assets.Write("Tile.mesh", Meshes::SaveMesh(TileMesh(std::span(&tile, 1))));
		const TileSubmesh wallTile = { TileMaterial({ 0.75f, 0.75f, 0.75f }), { { { 0.0f, 0.0f, 0.0f }, { 16.0f, 16.0f } } } };
		assets.Write("Wall.mesh", Meshes::SaveMesh(TileMesh(std::span(&wallTile, 1))));

		// The game objects of the kinds.
		const auto build = [&](PictureWorld& picture, bool instanced)
		{
			Scene::GameObject& wall = *picture.level->CreateGameObject("Wall");
			wall.transform.position = { 0.0f, 0.0f, -6.0f };
			wall.AddComponent<Scene::MeshRenderer>()->mesh = "Wall.mesh";
			AddWhiteEnvironment(picture).intensity = 0.25f;
			Scene::GameObject& sun = *picture.level->CreateGameObject("Directional light");
			sun.transform.rotation = Math::QuaternionFromAxisAngle({ 1.0f, 0.0f, 0.0f }, -std::numbers::pi_v<float> / 4.0f);
			sun.AddComponent<Scene::DirectionalLightComponent>()->castShadows = true;
			Scene::GameObject& spot = *picture.level->CreateGameObject("Spot light");
			spot.transform.position = { -2.0f, 0.0f, 0.0f };
			Scene::SpotLightComponent& spotLight = *spot.AddComponent<Scene::SpotLightComponent>();
			spotLight.intensity = 10.0f;
			spotLight.castShadows = true;
			Scene::GameObject& point = *picture.level->CreateGameObject("Point light");
			point.transform.position = { 2.5f, 1.0f, -1.5f };
			Scene::PointLightComponent& pointLight = *point.AddComponent<Scene::PointLightComponent>();
			pointLight.intensity = 10.0f;
			pointLight.castShadows = true;

			std::vector<Scene::GameObject*> parents;
			for (const Kind& kind : c_kinds)
			{
				Scene::GameObject& parent = *picture.level->CreateGameObject("Objects");
				Scene::MeshInstances* const instances = instanced ? parent.AddComponent<Scene::MeshInstances>() : nullptr;
				if (instanced)
				{
					parent.AddComponent<Scene::MeshRenderer>()->mesh = kind.mesh;
				}
				for (const Object& object : objects)
				{
					const Math::Vector3 position = object.position + kind.offset;
					const Math::Vector3 scale = object.scale * kind.scale;
					if (instanced)
					{
						instances->positions.push_back(position);
						instances->rotations.push_back(object.rotation);
						instances->scales.push_back(scale);
						continue;
					}
					Scene::GameObject& child = *picture.level->CreateGameObject("Object");
					child.transform.position = position;
					child.transform.rotation = object.rotation;
					child.transform.scale = scale;
					child.transform.SetParent(&parent.transform);
					child.AddComponent<Scene::MeshRenderer>()->mesh = kind.mesh;
				}
				parents.push_back(&parent);
			}
			return parents;
		};
		const auto place = [](std::span<Scene::GameObject* const> parents, size_t frame)
		{
			const float step = static_cast<float>(frame);
			for (Scene::GameObject* const parent : parents)
			{
				parent->transform.position = { 0.25f * step, 0.125f * step, -4.0f };
				parent->transform.rotation = Math::QuaternionFromAxisAngle({ 0.0f, 0.0f, 1.0f }, 0.125f * step);
				const float scale = frame == 2 ? 0.75f : 1.0f;
				parent->transform.scale = { scale, scale, scale };
			}
		};

		CustomEngine::WorldRenderer renderer(device, c_pictureFormat, sampleCount, assets.root, {});
		renderer.SetOutputSize(c_size, c_size, c_size, c_size);
		PictureWorld instancedPicture(assets, c_size, c_size);
		const std::vector<Scene::GameObject*> instanced = build(instancedPicture, true);
		PictureWorld childrenPicture(assets, c_size, c_size);
		const std::vector<Scene::GameObject*> children = build(childrenPicture, false);
		const std::vector<std::vector<std::byte>> actual = DrawFrames(device, renderer, instancedPicture, c_frames,
			[&](size_t frame) { place(instanced, frame); });
		const std::vector<std::vector<std::byte>> expected = DrawFrames(device, renderer, childrenPicture, c_frames,
			[&](size_t frame) { place(children, frame); });
		for (size_t frame = 0; frame < c_frames; frame++)
		{
			Check(actual[frame] == expected[frame], std::format("the objects of a MeshInstances draw the picture of child game objects in frame {}, "
				"with {} samples", frame, sampleCount).c_str());
		}
		Check(actual[0] != actual[1] && actual[1] != actual[2] && actual[2] != actual[3], "the objects follow their game object");

		// The first objects of each kind only, fewer from case to case, with or without shadows, or none of them.
		struct Variant
		{
			size_t count;
			bool castShadows;
			bool active = true;
		};
		const std::array<Variant, 6> cases = { { { objects.size(), false }, { c_belowTop, false }, { c_belowTop, true },
			{ c_inView, true }, { 0, true }, { 0, true, false } } };
		place(instanced, 0);
		const std::vector<std::vector<std::byte>> variants = DrawFrames(device, renderer, instancedPicture, cases.size(), [&](size_t frame)
		{
			const Variant& variant = cases[frame];
			for (Scene::GameObject* const parent : instanced)
			{
				Scene::MeshInstances& instances = *parent->GetComponent<Scene::MeshInstances>();
				instances.positions.resize(variant.count);
				instances.rotations.resize(variant.count);
				instances.scales.resize(variant.count);
				instances.castShadows = variant.castShadows;
				parent->active = variant.active;
			}
		});
		Check(variants[2] != actual[0], "the objects above the view cast shadows into it");
		Check(variants[0] == variants[1], "the objects above the view without castShadows change nothing");
		Check(variants[1] != variants[2], "the objects in view without castShadows cast no shadows");
		Check(variants[0] != variants[5], "the objects without castShadows draw");
		Check(variants[3] != variants[2], "the objects partly in view draw");
		Check(variants[4] == variants[5], "a MeshInstances without objects draws nothing");
	}

	// Of two game objects with the same skinned mesh standing on a floor, those without castShadows cast no shadow of each of the three
	// kinds of lights but draw as before, also into the depth of the ambient occlusion: the picture of static meshes of the same
	// surfaces that cast no shadows.
	void TestSkinnedMeshCastShadows(RHI::Device& device, uint32_t sampleCount)
	{
		constexpr uint32_t c_size = 128;
		constexpr float c_eighthTurn = std::numbers::pi_v<float> / 4.0f;
		constexpr Math::Vector3 c_axisX = { 1.0f, 0.0f, 0.0f };
		const TemporaryAssets assets;
		const TileSubmesh floorTile = { c_grayMaterial, { { { 0.0f, 0.0f, 0.0f }, { 3.0f, 2.0f } } } };
		assets.Write("Floor.mesh", Meshes::SaveMesh(TileMesh(std::span(&floorTile, 1))));
		const TileSubmesh tile = { c_grayMaterial, { { { 0.0f, 0.0f, 0.0f }, { 0.25f, 0.25f } } } };
		Meshes::MeshData mesh = TileMesh(std::span(&tile, 1));
		assets.Write("Static.mesh", Meshes::SaveMesh(mesh));
		const Meshes::JointPose bind = { .rotation = { 0.0f, 0.0f, 0.0f, 1.0f }, .scale = { 1.0f, 1.0f, 1.0f } };
		mesh.skeleton.joints = { { "Joint", Meshes::c_noParent, bind, Math::Translation({ 0.0f, 0.0f, 0.0f }) } };
		mesh.skin.assign(mesh.vertices.size(), { Meshes::PackJoints(0, 0, 0, 0), { 1.0f, 0.0f, 0.0f, 0.0f } });
		assets.Write("Skinned.mesh", Meshes::SaveMesh(mesh));

		PictureWorld picture(assets, c_size, c_size);
		AddWhiteEnvironment(picture).intensity = 0.25f;
		picture.settings->ambientOcclusionIntensity = 1.0f;
		Scene::GameObject& floor = *picture.level->CreateGameObject("Floor");
		floor.transform.position = { 0.0f, -1.0f, -4.0f };
		floor.transform.rotation = Math::QuaternionFromAxisAngle(c_axisX, -2.0f * c_eighthTurn);
		floor.AddComponent<Scene::MeshRenderer>()->mesh = "Floor.mesh";

		std::array<Scene::SkinnedMeshRenderer*, 2> skinned = {};
		std::array<Scene::GameObject*, 2> shadowless = {};
		for (size_t i = 0; i < skinned.size(); i++)
		{
			const Math::Vector3 position = { i == 0 ? -0.75f : 0.75f, -0.5f, -3.0f };
			Scene::GameObject& skinnedObject = *picture.level->CreateGameObject("Skinned");
			skinnedObject.transform.position = position;
			skinned[i] = skinnedObject.AddComponent<Scene::SkinnedMeshRenderer>();
			skinned[i]->mesh = "Skinned.mesh";
			shadowless[i] = picture.level->CreateGameObject("Shadowless");
			shadowless[i]->transform.position = position;
			shadowless[i]->AddComponent<Scene::MeshRenderer>()->mesh = "Static.mesh";
			Scene::MeshInstances& instances = *shadowless[i]->AddComponent<Scene::MeshInstances>();
			instances.positions = { { 0.0f, 0.0f, 0.0f } };
			instances.rotations = { { 0.0f, 0.0f, 0.0f, 1.0f } };
			instances.scales = { { 1.0f, 1.0f, 1.0f } };
			instances.castShadows = false;
		}

		// Each shines down and away from the camera, so that the shadows fall behind the meshes, where the camera sees them below.
		const auto addLight = [&](const char* name)
		{
			Scene::GameObject& light = *picture.level->CreateGameObject(name);
			light.transform.position = { 0.0f, 1.0f, -1.0f };
			light.transform.rotation = Math::QuaternionFromAxisAngle(c_axisX, -c_eighthTurn);
			return &light;
		};
		Scene::GameObject* const sun = addLight("directional light");
		sun->AddComponent<Scene::DirectionalLightComponent>()->castShadows = true;
		Scene::GameObject* const spot = addLight("spot light");
		Scene::SpotLightComponent& spotLight = *spot->AddComponent<Scene::SpotLightComponent>();
		spotLight.intensity = 10.0f;
		spotLight.castShadows = true;
		Scene::GameObject* const point = addLight("point light");
		Scene::PointLightComponent& pointLight = *point->AddComponent<Scene::PointLightComponent>();
		pointLight.intensity = 10.0f;
		pointLight.castShadows = true;
		const std::array lights = { sun, spot, point };

		struct Case
		{
			std::array<bool, 2> castShadows;
			bool skinned = true;
			bool shadowless = false;
		};
		enum : size_t { Both, Neither, Reference, Empty, First, Second, BothAgain, CaseCount };
		const std::array<Case, CaseCount> cases = { { { { true, true } }, { { false, false } }, { { true, true }, false, true },
			{ { true, true }, false, false }, { { true, false } }, { { false, true } }, { { true, true } } } };

		CustomEngine::WorldRenderer renderer(device, c_pictureFormat, sampleCount, assets.root, {});
		renderer.SetOutputSize(c_size, c_size, c_size, c_size);
		for (Scene::GameObject* const light : lights)
		{
			for (Scene::GameObject* const each : lights)
			{
				each->active = each == light;
			}
			const std::vector<std::vector<std::byte>> images = DrawFrames(device, renderer, picture, cases.size(), [&](size_t frame)
			{
				for (size_t i = 0; i < skinned.size(); i++)
				{
					skinned[i]->castShadows = cases[frame].castShadows[i];
					skinned[i]->GetGameObject().active = cases[frame].skinned;
					shadowless[i]->active = cases[frame].shadowless;
				}
			});
			const auto check = [&](bool condition, const char* expectation)
			{
				Check(condition, std::format("{}: {}, with {} samples", light->name, expectation, sampleCount).c_str());
			};
			check(images[Both] != images[Neither], "skinned meshes without castShadows cast no shadows");
			check(images[Neither] != images[Empty], "skinned meshes without castShadows draw");
			check(images[Neither] == images[Reference], "skinned meshes without castShadows draw the picture of static meshes that cast no shadows");
			check(images[First] != images[Both] && images[Second] != images[Both], "a skinned mesh without castShadows casts no shadow beside one that does");
			check(images[First] != images[Neither] && images[Second] != images[Neither] && images[First] != images[Second],
				"a skinned mesh keeps its shadow beside one without castShadows");
			check(images[BothAgain] == images[Both], "with castShadows again the shadows are back");
		}
	}

	// A MeshInstances whose arrays differ in length and one with a SkinnedMeshRenderer, whose objects it does not copy, are rejected.
	void TestMeshInstancesErrors(RHI::Device& device)
	{
		const TemporaryAssets assets;
		const TileSubmesh tile = { TileMaterial({ 0.75f, 0.0f, 0.0f }), { { { 0.0f, 0.0f, 0.0f }, { 0.5f, 0.5f } } } };
		assets.Write("Tile.mesh", Meshes::SaveMesh(TileMesh(std::span(&tile, 1))));
		CustomEngine::MeshPass pass(device, c_testTargetFormat, RHI::Format::D32Float, 1, RHI::Format::D32Float, {}, assets.root);
		Scene::World world;
		Scene::Level& level = world.AddLevel();
		const auto rejects = [&](Scene::GameObject& gameObject, std::initializer_list<std::string_view> fragments, const char* expectation)
		{
			std::string message;
			try
			{
				Scene::GameObject* const gameObjects[] = { &gameObject };
				pass.Prepare(gameObjects);
			}
			catch (const std::logic_error& error)
			{
				message = error.what();
			}
			Check(std::ranges::all_of(fragments, [&](std::string_view fragment) { return message.find(fragment) != std::string::npos; }),
				std::format("{}: \"{}\"", expectation, message).c_str());
		};

		Scene::GameObject& uneven = *level.CreateGameObject("Uneven");
		uneven.AddComponent<Scene::MeshRenderer>()->mesh = "Tile.mesh";
		Scene::MeshInstances& unevenObjects = *uneven.AddComponent<Scene::MeshInstances>();
		unevenObjects.positions.resize(2);
		unevenObjects.rotations.resize(2);
		unevenObjects.scales.resize(1);
		rejects(uneven, { "\"Uneven\"", "2 positions, 2 rotations and 1 scales" }, "arrays of other lengths are rejected");

		Scene::GameObject& skinned = *level.CreateGameObject("Skinned");
		skinned.AddComponent<Scene::SkinnedMeshRenderer>();
		skinned.AddComponent<Scene::MeshInstances>();
		rejects(skinned, { "\"Skinned\"", "a MeshInstances and a SkinnedMeshRenderer" }, "a MeshInstances with a SkinnedMeshRenderer is rejected");
	}

	// The emissive color of a MeshRenderer, in worlds without lights: that of each game object, also where they draw together, adds to
	// that of the material, the emissive texture multiplies the sum, and cubes and the objects of a MeshInstances have it too. Colors
	// that are not finite and at least 0 are rejected.
	void TestEmissiveProperty(RHI::Device& device, uint32_t sampleCount)
	{
		constexpr int c_tolerance = 1;
		constexpr uint32_t c_middle = c_worldImageSize / 2;
		// Where the linear filter reads only texels of the same half of a texture of 4 x 4 texels, also past its edge.
		constexpr uint32_t c_left = c_worldImageSize / 4;
		constexpr uint32_t c_right = c_worldImageSize - c_left;
		const float viewHalf = std::tan(35.0f * std::numbers::pi_v<float> / 180.0f);	// Of the view 1 m before the camera.

		const TemporaryAssets assets;
		const Meshes::Submesh black = { .baseColor = { 0.0f, 0.0f, 0.0f, 1.0f }, .roughness = 1.0f };
		Meshes::Submesh glowing = black;
		glowing.emissive = { 0.1f, 0.0f, 0.2f };
		assets.Write("Glowing.mesh", Meshes::SaveMesh(ViewQuad(glowing, 1.0f)));
		// The left half of the texture black and the right half white.
		Sprites::Image halves = { 4, 4, std::vector<std::byte>(4 * 4 * c_bytesPerPixel, std::byte{ 255 }) };
		for (size_t i = 0; i < 16; i++)
		{
			if (i % 4 < 2)
			{
				std::fill_n(halves.pixels.begin() + i * c_bytesPerPixel, 3, std::byte{ 0 });
			}
		}
		assets.Write("Halves.texture", Textures::SaveTexture(Textures::BuildTexture(std::span(&halves, 1), Textures::TextureUse::Color)));
		Meshes::Submesh textured = black;
		textured.emissiveTexture = "Halves.texture";
		textured.emissive = { 0.1f, 0.1f, 0.1f };
		assets.Write("Textured.mesh", Meshes::SaveMesh(ViewQuad(textured, 1.0f)));

		CustomEngine::WorldRenderer renderer(device, c_testTargetFormat, sampleCount, assets.root, {});
		renderer.SetOutputSize(c_worldImageSize, c_worldImageSize, c_worldImageSize, c_worldImageSize);
		const auto makeWorld = [&](Scene::World& world) -> Scene::Level&
		{
			Scene::Level& level = world.AddLevel();
			world.AddModule(Spatial::CreateSpatialModule(world, assets.root));
			level.CreateGameObject("Camera")->AddComponent<Scene::CameraComponent>();
			return level;
		};
		const auto add = [](Scene::Level& level, const char* mesh, const Math::Vector3& position, const Math::Vector3& scale)
		{
			Scene::GameObject& gameObject = *level.CreateGameObject("Object");
			gameObject.transform.position = position;
			gameObject.transform.scale = scale;
			Scene::MeshRenderer* const component = gameObject.AddComponent<Scene::MeshRenderer>();
			component->mesh = mesh;
			return component;
		};
		// Draws what build adds to a world, and checks the linear colors in the middle of the height, left and right.
		const auto check = [&](const char* name, auto build, const std::array<double, 3>& left, const std::array<double, 3>& right)
		{
			Scene::World world;
			build(makeWorld(world));
			const std::vector<std::byte> pixels = RenderWorld(device, renderer, world).pixels;
			for (const auto& [x, linear] : { std::pair(c_left, left), std::pair(c_right, right) })
			{
				const std::array<double, 3> color = Grading{}.Apply(linear, true, x, c_middle);
				const std::byte* const pixel = &pixels[(size_t{ c_middle } * c_worldImageSize + x) * c_bytesPerPixel];
				bool same = true;
				for (size_t i = 0; i < color.size(); i++)
				{
					same = same && std::abs(static_cast<int>(pixel[i]) - static_cast<int>(std::lround(color[i] * 255.0))) <= c_tolerance;
				}
				Check(same, std::format("with {} samples {} at x {} are ({:.1f}, {:.1f}, {:.1f}), not ({}, {}, {})", sampleCount, name, x, color[0] * 255.0,
					color[1] * 255.0, color[2] * 255.0, static_cast<int>(pixel[0]), static_cast<int>(pixel[1]), static_cast<int>(pixel[2])).c_str());
			}
		};

		const Math::Vector3 half = { 0.5f, 1.0f, 1.0f };
		check("two game objects of a mesh", [&](Scene::Level& level)
		{
			add(level, "Glowing.mesh", { -0.5f * viewHalf, 0.0f, 0.0f }, half)->emissive = { 0.3f, 0.2f, 0.0f };
			add(level, "Glowing.mesh", { 0.5f * viewHalf, 0.0f, 0.0f }, half)->emissive = { 0.0f, 0.4f, 0.1f };
		}, { 0.4, 0.2, 0.2 }, { 0.1, 0.4, 0.3 });
		check("a game object with the default and one that glows", [&](Scene::Level& level)
		{
			add(level, "Glowing.mesh", { -0.5f * viewHalf, 0.0f, 0.0f }, half);
			add(level, "Glowing.mesh", { 0.5f * viewHalf, 0.0f, 0.0f }, half)->emissive = { 4.0f, 2.0f, 1.0f };
		}, { 0.1, 0.0, 0.2 }, { 4.1, 2.0, 1.2 });
		check("the halves of an emissive texture", [&](Scene::Level& level)
		{
			add(level, "Textured.mesh", {}, { 1.0f, 1.0f, 1.0f })->emissive = { 0.4f, 0.2f, 0.0f };
		}, { 0.0, 0.0, 0.0 }, { 0.5, 0.3, 0.1 });
		// Cubes whose front faces fill the halves of the view.
		const Math::Vector3 cubeScale = { viewHalf, 2.0f * viewHalf, 1.0f };
		check("two cubes", [&](Scene::Level& level)
		{
			add(level, "", { -0.5f * viewHalf, 0.0f, -1.5f }, cubeScale);
			add(level, "", { 0.5f * viewHalf, 0.0f, -1.5f }, cubeScale)->emissive = { 0.3f, 0.2f, 0.1f };
		}, { 0.0, 0.0, 0.0 }, { 0.3, 0.2, 0.1 });
		check("a color that rounds up to a power of two and one above the largest", [&](Scene::Level& level)
		{
			add(level, "", { -0.5f * viewHalf, 0.0f, -1.5f }, cubeScale)->emissive = { 0.49999f, 0.25f, 0.0f };
			add(level, "", { 0.5f * viewHalf, 0.0f, -1.5f }, cubeScale)->emissive = { 1e9f, 0.0f, 0.0f };
		}, { 0.5, 0.25, 0.0 }, { 1e9, 0.0, 0.0 });
		const auto addObjects = [&](Scene::Level& level, const char* mesh, float z, const Math::Vector3& scale)
		{
			Scene::MeshRenderer& objects = *add(level, mesh, {}, { 1.0f, 1.0f, 1.0f });
			objects.emissive = { 0.3f, 0.2f, 0.1f };
			Scene::MeshInstances& instances = *objects.GetGameObject().AddComponent<Scene::MeshInstances>();
			instances.positions = { { -0.5f * viewHalf, 0.0f, z }, { 0.5f * viewHalf, 0.0f, z } };
			instances.rotations.resize(2, { 0.0f, 0.0f, 0.0f, 1.0f });
			instances.scales.resize(2, scale);
		};
		check("the meshes of a MeshInstances", [&](Scene::Level& level) { addObjects(level, "Glowing.mesh", 0.0f, half); }, { 0.4, 0.2, 0.3 },
			{ 0.4, 0.2, 0.3 });
		check("the cubes of a MeshInstances", [&](Scene::Level& level) { addObjects(level, "", -1.5f, cubeScale); }, { 0.3, 0.2, 0.1 }, { 0.3, 0.2, 0.1 });

		constexpr float c_infinity = std::numeric_limits<float>::infinity();
		for (const char* const mesh : { "Glowing.mesh", "" })
		{
			for (const Math::Vector3& emissive : { Math::Vector3{ -0.1f, 0.0f, 0.0f }, Math::Vector3{ 0.0f, std::numeric_limits<float>::quiet_NaN(), 0.0f },
				Math::Vector3{ 0.0f, 0.0f, c_infinity } })
			{
				Scene::World world;
				add(makeWorld(world), mesh, { 0.0f, 0.0f, -2.0f }, { 1.0f, 1.0f, 1.0f })->emissive = emissive;
				CheckThrowsWithAll([&] { RenderWorld(device, renderer, world); }, { "\"Object\"", "the emissive color" },
					"an emissive color that is not finite and at least 0 is rejected");
				device.SubmitFrame();	// The frame that the exception left open.
			}
		}
	}

	constexpr size_t c_pictureBytesPerPixel = 4 * sizeof(uint16_t);	// RGBA of c_pictureFormat.
	constexpr float c_degree = std::numbers::pi_v<float> / 180.0f;

	// Writes Alpha.texture and Alpha.json, whose point-filtered frame "ramp" of 4 x 4 white texels has the alphas 1/8, 3/8, 5/8 and
	// 7/8 from the left.
	void WriteAlphaSheet(const TemporaryAssets& assets)
	{
		constexpr uint32_t c_side = 4;
		constexpr std::array<uint8_t, c_side> c_alphas = { 32, 96, 160, 224 };
		Sprites::Image image = { c_side, c_side, {} };
		for (uint32_t y = 0; y < c_side; y++)
		{
			for (const uint8_t alpha : c_alphas)
			{
				// Premultiplied, as Textures::TextureUse::Color takes images with transparent pixels.
				image.pixels.insert(image.pixels.end(), { std::byte{ alpha }, std::byte{ alpha }, std::byte{ alpha }, std::byte{ alpha } });
			}
		}
		assets.Write("Alpha.texture", Textures::SaveTexture(Textures::BuildTexture(std::span(&image, 1), Textures::TextureUse::Color)));
		assets.WriteText("Alpha.json", R"({ "format": "CustomEngine.SpriteSheet", "version": 1, "image": "Alpha.texture", "filter": "point",
  "frames": [{ "name": "ramp", "x": 0, "y": 0, "width": 4, "height": 4, "pivot": [0, 0] }] })");
	}

	// What one image of things that images of one each show, none over another, shows: at each pixel what the only image that
	// differs there from the image without any shows, or that image. Counts the pixels where more of them differ.
	std::vector<std::byte> Composite(std::span<const std::vector<std::byte>> singles, const std::vector<std::byte>& empty, size_t pixelSize,
		size_t& overlaps)
	{
		std::vector<std::byte> composite = empty;
		overlaps = 0;
		for (size_t pixel = 0; pixel < empty.size(); pixel += pixelSize)
		{
			size_t drawn = 0;
			for (const std::vector<std::byte>& single : singles)
			{
				if (!std::equal(single.begin() + pixel, single.begin() + pixel + pixelSize, empty.begin() + pixel))
				{
					std::copy_n(single.begin() + pixel, pixelSize, composite.begin() + pixel);
					drawn++;
				}
			}
			overlaps += drawn > 1 ? 1 : 0;
		}
		return composite;
	}

	// The linear color of a pixel of an image of c_pictureFormat.
	Color3 PictureColor(std::span<const std::byte> image, uint32_t width, uint32_t x, uint32_t y)
	{
		std::array<uint16_t, 3> halves = {};
		std::memcpy(halves.data(), image.data() + (size_t{ y } * width + x) * c_pictureBytesPerPixel, sizeof(halves));
		return { Environments::FromHalf(halves[0]), Environments::FromHalf(halves[1]), Environments::FromHalf(halves[2]) };
	}

	// Opaque and translucent world sprites of sheets with a slice for each frame and with all frames in one, of other frames, colors,
	// filters and alpha cutoffs, side by side in the order of the world: drawn in one frame they show what each shows alone.
	void TestWorldSpriteValues(RHI::Device& device, uint32_t sampleCount)
	{
		constexpr uint32_t c_width = 160;
		constexpr uint32_t c_height = 120;
		// At 2 m the picture is 2.8 m high and 3.7 m wide, with cells of 0.9 m for sprites up to 0.5 m.
		constexpr float c_distance = 2.0f;
		constexpr float c_left = -1.75f;
		constexpr float c_top = 1.3f;
		constexpr float c_cell = 0.9f;
		constexpr size_t c_columns = 4;
		constexpr Math::Vector4 c_white = { 1.0f, 1.0f, 1.0f, 1.0f };
		struct Kind
		{
			const char* sheet;
			const char* frame;
			float pixelsPerUnit;
			Math::Vector4 color;
			float alphaCutoff;
			bool translucent;
		};
		constexpr std::array<Kind, 11> c_kinds = { {
			{ "Sheet.json", "red", 32.0f, c_white, 0.5f, false },
			{ "Sheet.json", "blue", 32.0f, { 1.0f, 1.0f, 1.0f, 0.5f }, 0.5f, true },
			{ "Sheet.json", "split", 12.0f, { 1.0f, 0.5f, 0.5f, 1.0f }, 0.5f, false },
			{ "White.json", "corner", 16.0f, { 1.0f, 0.0f, 1.0f, 0.6f }, 0.5f, true },
			{ "Png.json", "blue", 32.0f, c_white, 0.5f, false },
			{ "Alpha.json", "ramp", 8.0f, c_white, 0.5f, true },
			{ "Png.json", "green", 12.0f, { 0.5f, 1.0f, 1.0f, 1.0f }, 0.5f, false },
			{ "Png.json", "split", 12.0f, { 1.0f, 1.0f, 1.0f, 0.8f }, 0.5f, true },
			{ "White.json", "corner", 16.0f, { 1.0f, 1.0f, 0.0f, 1.0f }, 0.5f, false },
			{ "Alpha.json", "ramp", 8.0f, c_white, 0.5f, false },
			{ "Alpha.json", "ramp", 8.0f, { 0.0f, 1.0f, 0.0f, 1.0f }, 0.25f, false } } };
		constexpr size_t c_higherCutoff = 9;
		constexpr size_t c_lowerCutoff = 10;

		const TemporaryAssets assets;
		WriteSheet(assets);
		WriteAlphaSheet(assets);
		PictureWorld picture(assets, c_width, c_height);
		std::vector<Scene::GameObject*> gameObjects;
		for (size_t i = 0; i < c_kinds.size(); i++)
		{
			const Kind& kind = c_kinds[i];
			Scene::GameObject& gameObject = *picture.level->CreateGameObject("Sprite");
			gameObject.transform.position = { c_left + c_cell * static_cast<float>(i % c_columns), c_top - c_cell * static_cast<float>(i / c_columns),
				-c_distance };
			Sprites::SpriteRenderer& sprite = *gameObject.AddComponent<Sprites::SpriteRenderer>();
			sprite.sheet = kind.sheet;
			sprite.frame = kind.frame;
			sprite.pixelsPerUnit = kind.pixelsPerUnit;
			sprite.color = kind.color;
			sprite.alphaCutoff = kind.alphaCutoff;
			sprite.translucent = kind.translucent;
			gameObjects.push_back(&gameObject);
		}
		CustomEngine::WorldRenderer renderer(device, c_pictureFormat, sampleCount, assets.root, {});
		renderer.SetOutputSize(c_width, c_height, c_width, c_height);
		// The first frame draws all of them, the next ones each alone, and the last one none.
		const std::vector<std::vector<std::byte>> images = DrawFrames(device, renderer, picture, c_kinds.size() + 2, [&](size_t frame)
		{
			for (size_t i = 0; i < gameObjects.size(); i++)
			{
				gameObjects[i]->active = frame == 0 || frame == i + 1;
			}
		});
		const std::span<const std::vector<std::byte>> singles(images.begin() + 1, c_kinds.size());
		const auto pixelsOf = [&](size_t kind)
		{
			return CountDifferentPixels(singles[kind], images.back()).first;
		};
		const size_t shown = std::ranges::count_if(singles, [&](const std::vector<std::byte>& single) { return single != images.back(); });
		size_t overlaps = 0;
		const std::vector<std::byte> composite = Composite(singles, images.back(), c_pictureBytesPerPixel, overlaps);
		Check(shown == c_kinds.size() && overlaps == 0, std::format("with {} samples each of {} sprites shows alone, {} of them, and none "
			"covers a pixel of another: {} pixels", sampleCount, c_kinds.size(), shown, overlaps).c_str());
		Check(pixelsOf(c_lowerCutoff) > pixelsOf(c_higherCutoff), std::format("with {} samples a lower alpha cutoff keeps more of the "
			"frame: {} pixels, {} with the higher one", sampleCount, pixelsOf(c_lowerCutoff), pixelsOf(c_higherCutoff)).c_str());
		Check(images[0] == composite, std::format("with {} samples {} sprites drawn at once show what each shows alone", sampleCount,
			c_kinds.size()).c_str());
	}

	// Translucent sprites draw from the farthest to the nearest whatever their order in the world, in that order at the same
	// distance, the same in each frame, and the same with many others out of view among them.
	void TestTranslucentSpriteOrder(RHI::Device& device)
	{
		constexpr uint32_t c_size = 128;
		constexpr uint32_t c_center = c_size / 2;
		constexpr size_t c_frames = 4;
		constexpr size_t c_hidden = 3000;
		constexpr float c_alpha = 0.6f;
		constexpr Math::Vector4 c_red = { 1.0f, 0.0f, 0.0f, c_alpha };
		constexpr Math::Vector4 c_green = { 0.0f, 1.0f, 0.0f, c_alpha };
		constexpr Math::Vector4 c_blue = { 0.0f, 0.0f, 1.0f, c_alpha };
		constexpr PictureWorld::Rect c_square = { 32.0f, 32.0f, 96.0f, 96.0f };
		constexpr PictureWorld::Rect c_left = { 16.0f, 32.0f, 80.0f, 96.0f };
		constexpr PictureWorld::Rect c_right = { 48.0f, 32.0f, 112.0f, 96.0f };
		// Left of the view, 1,000 pixels away.
		constexpr PictureWorld::Rect c_hiddenRect = { -1000.0f, 32.0f, -936.0f, 96.0f };
		constexpr float c_nearest = 0.5f;
		constexpr float c_farthest = 4.0f;
		constexpr size_t c_hiddenDistances = 64;
		struct Square
		{
			PictureWorld::Rect rect;
			float distance;
			Math::Vector4 color;
		};

		const TemporaryAssets assets;
		CustomEngine::WorldRenderer renderer(device, c_pictureFormat, 1, assets.root, {});
		renderer.SetOutputSize(c_size, c_size, c_size, c_size);
		// The squares in the order of the world, with or without hidden ones before each, at distances among theirs so that they sort
		// between them.
		const auto draw = [&](std::initializer_list<Square> squares, bool hidden, size_t frames)
		{
			PictureWorld picture(assets, c_size, c_size);
			size_t next = 0;
			for (const Square& square : squares)
			{
				for (size_t i = 0; hidden && i < c_hidden / squares.size(); i++)
				{
					const float distance = c_nearest + (c_farthest - c_nearest) * static_cast<float>(next++ % c_hiddenDistances) / c_hiddenDistances;
					picture.AddSprite(c_hiddenRect, { 1.0f, 1.0f, 1.0f, 0.5f }, distance);
				}
				picture.AddSprite(square.rect, square.color, square.distance);
			}
			return DrawFrames(device, renderer, picture, frames, [](size_t) {});
		};
		const auto center = [&](const std::vector<std::byte>& image) { return PictureColor(image, c_size, c_center, c_center); };

		const std::vector<std::byte> sorted = draw({ { c_square, 3.0f, c_blue }, { c_square, 2.0f, c_green }, { c_square, 1.0f, c_red } }, false, 1)[0];
		const std::vector<std::vector<std::byte>> shuffled = draw({ { c_square, 2.0f, c_green }, { c_square, 1.0f, c_red }, { c_square, 3.0f, c_blue } },
			true, c_frames);
		const Color3 color = center(sorted);
		Check(color[0] > color[1] && color[1] > color[2], std::format("translucent sprites draw from the farthest to the nearest: "
			"{:.3f}, {:.3f}, {:.3f} where red is nearest and blue farthest", color[0], color[1], color[2]).c_str());
		const size_t wrong = std::ranges::count_if(shuffled, [&](const std::vector<std::byte>& image) { return image != sorted; });
		Check(wrong == 0, std::format("translucent sprites in another order of the world, with {} out of view among them, draw the same "
			"in each frame: {} of {} frames differ", c_hidden, wrong, c_frames).c_str());

		const Color3 greenLast = center(draw({ { c_left, 2.0f, c_red }, { c_right, 2.0f, c_green } }, false, 1)[0]);
		const Color3 redLast = center(draw({ { c_right, 2.0f, c_green }, { c_left, 2.0f, c_red } }, false, 1)[0]);
		Check(greenLast[1] > greenLast[0] && redLast[0] > redLast[1], std::format("translucent sprites at the same distance draw in the "
			"order of the world: red {:.3f} and green {:.3f} with green last, red {:.3f} and green {:.3f} with red last", greenLast[0],
			greenLast[1], redLast[0], redLast[1]).c_str());
	}

	// The pixels where two pictures differ although the first has nearly its color at the pixels around: no side of anything, which
	// rounding can move by a pixel, is near.
	size_t DifferentInside(const ColorImage& reference, const ColorImage& image)
	{
		constexpr double c_nearly = 0.02;
		size_t different = 0;
		for (int y = 0; y < reference.height; y++)
		{
			for (int x = 0; x < reference.width; x++)
			{
				const Color3& expected = reference.At(x, y);
				bool inside = true;
				for (int row = y - 1; row <= y + 1; row++)
				{
					for (int column = x - 1; column <= x + 1; column++)
					{
						for (size_t channel = 0; channel < expected.size(); channel++)
						{
							inside = inside && std::abs(reference.At(column, row)[channel] - expected[channel]) <= c_nearly;
						}
					}
				}
				different += inside && image.At(x, y) != expected ? 1 : 0;
			}
		}
		return different;
	}

	// The largest difference between the elements of two matrices.
	float MatrixDifference(const Math::Matrix4x4& a, const Math::Matrix4x4& b)
	{
		float largest = 0.0f;
		for (int row = 0; row < 4; row++)
		{
			for (int column = 0; column < 4; column++)
			{
				largest = std::max(largest, std::abs(a.m[row][column] - b.m[row][column]));
			}
		}
		return largest;
	}

	// Billboards whose parent is turned and scaled, under a turned camera, opaque and translucent, draw as sprites that are not
	// billboards with the world matrix that Sprites::Billboard gives them.
	void TestBillboardSprites(RHI::Device& device)
	{
		constexpr uint32_t c_size = 128;
		constexpr float c_matrixTolerance = 1e-5f;
		constexpr Math::Vector3 c_cameraPosition = { 1.0f, 0.5f, 2.0f };
		constexpr float c_distance = 4.0f;
		struct Billboard
		{
			Math::Vector3 position;
			Math::Quaternion rotation;
			Math::Vector3 scale;
			Math::Vector4 color;
		};
		const Math::Quaternion cameraRotation = Math::QuaternionFromAxisAngle({ 1.0f, 0.0f, 0.0f }, -15.0f * c_degree) *
			Math::QuaternionFromAxisAngle({ 0.0f, 1.0f, 0.0f }, 25.0f * c_degree);
		const Math::Quaternion parentRotation = Math::QuaternionFromAxisAngle({ 1.0f, 1.0f, 0.0f }, 40.0f * c_degree);
		constexpr Math::Vector3 c_parentScale = { 1.5f, 0.5f, 2.0f };
		const std::array<Billboard, 2> billboards = { {
			{ { -0.4f, 0.2f, 0.3f }, Math::QuaternionFromAxisAngle({ 0.0f, 0.0f, 1.0f }, 30.0f * c_degree), { 0.5f, 1.5f, 1.0f },
				{ 1.0f, 0.6f, 0.2f, 1.0f } },
			{ { 0.5f, -0.3f, -0.2f }, { 0.0f, 0.0f, 0.0f, 1.0f }, { 1.0f, 1.0f, 1.0f }, { 0.2f, 0.6f, 1.0f, 0.6f } } } };
		const Math::Vector3 forward = Math::TransformDirection({ 0.0f, 0.0f, -1.0f }, Math::ToMatrix(cameraRotation));

		const TemporaryAssets assets;
		CustomEngine::WorldRenderer renderer(device, c_pictureFormat, 1, assets.root, {});
		renderer.SetOutputSize(c_size, c_size, c_size, c_size);
		const auto draw = [&](bool reference, bool billboard)
		{
			PictureWorld picture(assets, c_size, c_size);
			picture.camera->transform.position = c_cameraPosition;
			picture.camera->transform.rotation = cameraRotation;
			Scene::GameObject& parent = *picture.level->CreateGameObject("Parent");
			parent.transform.position = c_cameraPosition + forward * c_distance;
			parent.transform.rotation = parentRotation;
			parent.transform.scale = c_parentScale;
			for (const Billboard& each : billboards)
			{
				Scene::GameObject& gameObject = *picture.level->CreateGameObject("Billboard");
				gameObject.transform.position = each.position;
				gameObject.transform.rotation = each.rotation;
				gameObject.transform.scale = each.scale;
				gameObject.transform.SetParent(&parent.transform);
				if (reference)
				{
					const Math::Matrix4x4 world = gameObject.transform.GetWorldMatrix();
					const auto row = [&](int index) { return Math::Vector3{ world.m[index][0], world.m[index][1], world.m[index][2] }; };
					gameObject.transform.SetParent(nullptr);
					gameObject.transform.position = row(3);
					gameObject.transform.rotation = cameraRotation;
					gameObject.transform.scale = { Math::Length(row(0)), Math::Length(row(1)), Math::Length(row(2)) };
					const float difference = MatrixDifference(gameObject.transform.GetWorldMatrix(), Sprites::Billboard(world,
						Math::ToMatrix(cameraRotation)));
					Check(difference <= c_matrixTolerance, std::format("the sprite to compare with has the world matrix of Sprites::Billboard: "
						"elements differ by {}", difference).c_str());
				}
				Sprites::SpriteRenderer& sprite = *gameObject.AddComponent<Sprites::SpriteRenderer>();
				sprite.sheet = "White.json";
				sprite.frame = "center";
				sprite.pixelsPerUnit = 8.0f;	// 1 x 1 m.
				sprite.color = each.color;
				sprite.translucent = each.color.w < 1.0f;
				sprite.billboard = billboard;
			}
			return DrawPicture(device, renderer, picture);
		};
		const ColorImage drawn = draw(false, true);
		const ColorImage expected = draw(true, false);
		const ColorImage turned = draw(false, false);
		const size_t inside = DifferentInside(expected, drawn);
		Check(inside == 0, std::format("billboards draw where Sprites::Billboard puts them: {} pixels away from the sides differ", inside).c_str());
		Check(DifferentInside(expected, turned) > 0, "the parent turns sprites that are not billboards elsewhere");
	}

	// Billboards above the view of the camera cast their shadows into it turned toward a directional, a spot and a point light as
	// Sprites::ShadowBillboardRotation turns them, and edge on to a light straight above. Sprites cast the shadow of the part of
	// their frame that does not cut out, and translucent ones none.
	void TestSpriteShadows(RHI::Device& device)
	{
		constexpr uint32_t c_size = 128;
		constexpr float c_matrixTolerance = 1e-5f;
		constexpr size_t c_minShadowPixels = 20;
		constexpr Math::Vector3 c_cameraPosition = { 0.0f, 2.0f, 0.0f };
		constexpr Math::Vector3 c_groundPosition = { 0.0f, -1.0f, -12.0f };
		constexpr Math::Vector3 c_groundScale = { 30.0f, 0.2f, 30.0f };
		// The top of the view 10.5 m away is 2 + 10.5 tan 35 degrees = 9.4 m high, below the sprite also when it is turned.
		constexpr Math::Vector3 c_casterPosition = { 0.0f, 12.5f, -12.0f };
		constexpr Math::Vector3 c_casterScale = { 1.5f, 1.0f, 1.0f };	// 3 x 2 m.
		constexpr float c_lightRange = 40.0f;
		constexpr float c_lightIntensity = 300.0f;
		enum class LightKind
		{
			Directional,
			Spot,
			Point,
		};
		struct Light
		{
			const char* name;
			LightKind kind;
			Math::Vector3 position;
		};
		constexpr std::array<Light, 4> c_lights = { { { "a directional light", LightKind::Directional, {} },
			{ "a spot light", LightKind::Spot, { 2.0f, 19.0f, -12.0f } }, { "a point light", LightKind::Point, { 2.0f, 19.0f, -12.0f } },
			{ "a point light straight above", LightKind::Point, { 0.0f, 19.0f, -12.0f } } } };
		// Down, toward the camera and from the side, so that the sprite turns and its shadow falls near the camera.
		const Math::Quaternion sunRotation = Math::QuaternionFromAxisAngle({ 1.0f, 0.0f, 0.0f }, -65.0f * c_degree) *
			Math::QuaternionFromAxisAngle({ 0.0f, 1.0f, 0.0f }, 150.0f * c_degree);
		const Math::Quaternion downRotation = Math::QuaternionFromAxisAngle({ 1.0f, 0.0f, 0.0f }, -90.0f * c_degree);
		constexpr Math::Vector4 c_white = { 1.0f, 1.0f, 1.0f, 1.0f };
		struct Caster
		{
			const char* sheet = nullptr;	// None without.
			const char* frame = "center";
			float pixelsPerUnit = 4.0f;		// 2 x 2 m for White.json, which the scale makes 3 x 2 m.
			Math::Vector4 color = c_white;
			float alphaCutoff = 0.5f;
			bool billboard = true;
			std::optional<Math::Quaternion> rotation;
		};

		const TemporaryAssets assets;
		WriteAlphaSheet(assets);
		CustomEngine::WorldRenderer renderer(device, c_pictureFormat, 1, assets.root, {});
		renderer.SetOutputSize(c_size, c_size, c_size, c_size);
		const auto draw = [&](const Light& light, const Caster& caster)
		{
			PictureWorld picture(assets, c_size, c_size);
			picture.camera->transform.position = c_cameraPosition;
			Scene::GameObject& ground = *picture.level->CreateGameObject("Ground");
			ground.transform.position = c_groundPosition;
			ground.transform.scale = c_groundScale;
			ground.AddComponent<Scene::MeshRenderer>();
			Scene::GameObject& lightObject = *picture.level->CreateGameObject("Light");
			lightObject.transform.position = light.position;
			if (light.kind == LightKind::Directional)
			{
				lightObject.transform.rotation = sunRotation;
				lightObject.AddComponent<Scene::DirectionalLightComponent>()->castShadows = true;
			}
			else if (light.kind == LightKind::Spot)
			{
				lightObject.transform.rotation = downRotation;
				Scene::SpotLightComponent& component = *lightObject.AddComponent<Scene::SpotLightComponent>();
				component.range = c_lightRange;
				component.intensity = c_lightIntensity;
				component.castShadows = true;
			}
			else
			{
				Scene::PointLightComponent& component = *lightObject.AddComponent<Scene::PointLightComponent>();
				component.range = c_lightRange;
				component.intensity = c_lightIntensity;
				component.castShadows = true;
			}
			if (caster.sheet != nullptr)
			{
				Scene::GameObject& gameObject = *picture.level->CreateGameObject("Caster");
				gameObject.transform.position = c_casterPosition;
				gameObject.transform.rotation = caster.rotation.value_or(Math::Quaternion{ 0.0f, 0.0f, 0.0f, 1.0f });
				gameObject.transform.scale = c_casterScale;
				Sprites::SpriteRenderer& sprite = *gameObject.AddComponent<Sprites::SpriteRenderer>();
				sprite.sheet = caster.sheet;
				sprite.frame = caster.frame;
				sprite.pixelsPerUnit = caster.pixelsPerUnit;
				sprite.color = caster.color;
				sprite.alphaCutoff = caster.alphaCutoff;
				sprite.translucent = caster.color.w < 1.0f;
				sprite.billboard = caster.billboard;
			}
			return DrawPicture(device, renderer, picture);
		};
		// The pixels that differ from the picture without the sprite, and how many of them are darker.
		const auto shadow = [](const ColorImage& image, const ColorImage& unshadowed)
		{
			std::pair<size_t, size_t> pixels = {};
			for (size_t i = 0; i < image.colors.size(); i++)
			{
				const Color3& color = image.colors[i];
				const Color3& without = unshadowed.colors[i];
				pixels.first += color != without ? 1 : 0;
				pixels.second += color[0] + color[1] + color[2] < without[0] + without[1] + without[2] ? 1 : 0;
			}
			return pixels;
		};

		for (const Light& light : c_lights)
		{
			// Toward the light with w 0, or its position with w 1, as the shadow views of the renderer have it.
			const Math::Vector3 toward = light.kind == LightKind::Directional ?
				Math::TransformDirection({ 0.0f, 0.0f, -1.0f }, Math::ToMatrix(sunRotation)) * -1.0f : light.position;
			const Math::Vector4 lightVector = { toward.x, toward.y, toward.z, light.kind == LightKind::Directional ? 0.0f : 1.0f };
			const float angle = std::atan2(lightVector.x - lightVector.w * c_casterPosition.x, lightVector.z - lightVector.w * c_casterPosition.z);
			const Math::Quaternion turn = Math::QuaternionFromAxisAngle({ 0.0f, 1.0f, 0.0f }, angle);
			const float difference = MatrixDifference(Math::ToMatrix(turn), Sprites::ShadowBillboardRotation(c_casterPosition, lightVector));
			Check(difference <= c_matrixTolerance, std::format("with {} the sprite to compare with has the rotation of "
				"Sprites::ShadowBillboardRotation: elements differ by {}", light.name, difference).c_str());

			const ColorImage unshadowed = draw(light, {});
			const ColorImage billboard = draw(light, { .sheet = "White.json" });
			const ColorImage expected = draw(light, { .sheet = "White.json", .billboard = false, .rotation = turn });
			const ColorImage unturned = draw(light, { .sheet = "White.json", .billboard = false });
			const auto [different, darker] = shadow(billboard, unshadowed);
			const size_t inside = DifferentInside(expected, billboard);
			if (light.position.x == c_casterPosition.x && light.position.z == c_casterPosition.z && light.kind != LightKind::Directional)
			{
				Check(different == 0 && shadow(expected, unshadowed).first == 0, std::format("with {} a billboard is edge on and casts no "
					"shadow: {} pixels differ", light.name, different).c_str());
				continue;
			}
			Check(different >= c_minShadowPixels && darker == different, std::format("with {} a billboard above the view casts its shadow "
				"into it: {} pixels differ, {} darker", light.name, different, darker).c_str());
			Check(inside == 0, std::format("with {} a billboard casts the shadow of the sprite that Sprites::ShadowBillboardRotation turns: {} "
				"pixels away from the sides differ", light.name, inside).c_str());
			Check(DifferentInside(expected, unturned) > 0, std::format("with {} the shadow of the sprite that is not turned differs", light.name).c_str());
		}

		// The spot light casts shadows larger than the sprites.
		const Light& spot = c_lights[1];
		const ColorImage unshadowed = draw(spot, {});
		// Frames of 2 x 2 m, which the scale makes 3 x 2 m.
		const size_t threeColumns = shadow(draw(spot, { .sheet = "Alpha.json", .frame = "ramp", .pixelsPerUnit = 2.0f, .alphaCutoff = 0.25f }),
			unshadowed).second;
		const size_t oneColumn = shadow(draw(spot, { .sheet = "Alpha.json", .frame = "ramp", .pixelsPerUnit = 2.0f, .alphaCutoff = 0.75f }),
			unshadowed).second;
		Check(oneColumn > 0 && oneColumn < threeColumns, std::format("a sprite casts the shadow of the part of its frame that does not "
			"cut out: {} darker pixels for 1 column of 4, {} for 3", oneColumn, threeColumns).c_str());
		const size_t translucent = shadow(draw(spot, { .sheet = "White.json", .color = { 1.0f, 1.0f, 1.0f, 0.6f } }), unshadowed).first;
		Check(translucent == 0, std::format("a translucent sprite casts no shadow: {} pixels differ", translucent).c_str());
	}

	// As many spot lights in rows as can cast shadows, up to 24, each over a cube of its own: with all their shadows the picture shows
	// for each pixel what it shows with only the shadow that reaches it, so no light gets the map of another.
	void TestSpotShadows(RHI::Device& device, const Scene::LightLimits& limits)
	{
		constexpr uint32_t c_size = 256;
		constexpr size_t c_minShadowPixels = 20;
		constexpr float c_spacing = 2.0f;	// Meters.
		constexpr uint32_t c_columns = 8;
		const uint32_t count = limits.shadowSpot;
		const uint32_t rows = (count + c_columns - 1) / c_columns;
		const uint32_t allCast = (1u << count) - 1;
		const Math::Quaternion down = Math::QuaternionFromAxisAngle({ 1.0f, 0.0f, 0.0f }, -90.0f * c_degree);

		const TemporaryAssets assets;
		CustomEngine::WorldRenderer renderer(device, c_pictureFormat, 1, assets.root, {});
		renderer.SetOutputSize(c_size, c_size, c_size, c_size);
		renderer.SetLightLimits(limits);
		// The lights whose bits are set cast shadows.
		const auto draw = [&](uint32_t casting)
		{
			PictureWorld picture(assets, c_size, c_size);
			picture.camera->transform.position = { 0.0f, 13.0f, 0.0f };
			picture.camera->transform.rotation = down;
			Scene::GameObject& ground = *picture.level->CreateGameObject("Ground");
			ground.transform.position = { 0.0f, -1.0f, 0.0f };
			ground.transform.scale = { 30.0f, 0.2f, 30.0f };
			ground.AddComponent<Scene::MeshRenderer>();
			for (uint32_t i = 0; i < count; i++)
			{
				const float x = (static_cast<float>(i % c_columns) - 0.5f * static_cast<float>(c_columns - 1)) * c_spacing;
				const float z = (static_cast<float>(i / c_columns) - 0.5f * static_cast<float>(rows - 1)) * c_spacing;
				Scene::GameObject& cube = *picture.level->CreateGameObject("Cube");
				cube.transform.position = { x, 1.0f, z };
				cube.transform.scale = { 0.3f, 0.3f, 0.3f };
				cube.AddComponent<Scene::MeshRenderer>();
				Scene::GameObject& lightObject = *picture.level->CreateGameObject("Light");
				lightObject.transform.position = { x, 4.0f, z };
				lightObject.transform.rotation = down;
				Scene::SpotLightComponent& light = *lightObject.AddComponent<Scene::SpotLightComponent>();
				light.intensity = 30.0f;
				light.outerConeAngle = 0.25f;
				light.castShadows = (casting >> i & 1) != 0;
			}
			return DrawPicture(device, renderer, picture);
		};
		const ColorImage unshadowed = draw(0);
		ColorImage expected = unshadowed;
		for (uint32_t i = 0; i < count; i++)
		{
			const ColorImage one = draw(1u << i);
			size_t shadowed = 0;
			size_t shared = 0;
			for (size_t pixel = 0; pixel < one.colors.size(); pixel++)
			{
				if (one.colors[pixel] != unshadowed.colors[pixel])
				{
					shadowed++;
					shared += expected.colors[pixel] != unshadowed.colors[pixel] ? 1 : 0;
					expected.colors[pixel] = one.colors[pixel];
				}
			}
			Check(shadowed >= c_minShadowPixels && shared == 0, std::format("spot light {} casts a shadow of its own: {} pixels, {} of them in the "
				"shadow of another", i, shadowed, shared).c_str());
		}
		const ColorImage all = draw(allCast);
		size_t different = 0;
		for (size_t pixel = 0; pixel < all.colors.size(); pixel++)
		{
			different += all.colors[pixel] != expected.colors[pixel] ? 1 : 0;
		}
		Check(different == 0, std::format("{} spot lights cast their shadows at once: {} pixels differ from those of one at a time",
			count, different).c_str());
	}

	// Light limits that change while frames record, with the GPU idle and with frames before still in flight: the shadows of the point
	// light, whose faces come after the slices of the spot lights, and of a spot light stay as they were.
	void TestLightLimitChanges(RHI::Device& device)
	{
		constexpr uint32_t c_size = 256;
		constexpr size_t c_minShadowPixels = 100;
		const Math::Quaternion down = Math::QuaternionFromAxisAngle({ 1.0f, 0.0f, 0.0f }, -90.0f * c_degree);

		const TemporaryAssets assets;
		CustomEngine::WorldRenderer renderer(device, c_pictureFormat, 1, assets.root, {});
		renderer.SetOutputSize(c_size, c_size, c_size, c_size);
		// A ground from above with a point light and a cube to each of its sides, whose shadows the faces along x and z show, one below it,
		// and, if the world has a spot light, a cube below that.
		const auto fill = [&](PictureWorld& picture, bool pointShadow, bool spot, bool spotShadow)
		{
			picture.camera->transform.position = { 0.0f, 13.0f, 0.0f };
			picture.camera->transform.rotation = down;
			const auto addCube = [&](const Math::Vector3& position, const Math::Vector3& scale)
			{
				Scene::GameObject& cube = *picture.level->CreateGameObject("Cube");
				cube.transform.position = position;
				cube.transform.scale = scale;
				cube.AddComponent<Scene::MeshRenderer>();
			};
			addCube({ 0.0f, -1.0f, 0.0f }, { 30.0f, 0.2f, 30.0f });
			for (const Math::Vector3& position : { Math::Vector3{ 2.5f, 1.0f, 0.0f }, Math::Vector3{ -2.5f, 1.0f, 0.0f }, Math::Vector3{ 0.0f, 1.0f, 2.5f },
				Math::Vector3{ 0.0f, 1.0f, -2.5f }, Math::Vector3{ 0.3f, 0.5f, 0.3f }, Math::Vector3{ 5.0f, 1.0f, 5.0f } })
			{
				addCube(position, { 0.3f, 0.3f, 0.3f });
			}
			Scene::GameObject& pointObject = *picture.level->CreateGameObject("Point light");
			pointObject.transform.position = { 0.0f, 2.0f, 0.0f };
			Scene::PointLightComponent& pointLight = *pointObject.AddComponent<Scene::PointLightComponent>();
			pointLight.intensity = 30.0f;
			pointLight.range = 30.0f;
			pointLight.castShadows = pointShadow;
			if (spot)
			{
				Scene::GameObject& spotObject = *picture.level->CreateGameObject("Spot light");
				spotObject.transform.position = { 5.0f, 4.0f, 5.0f };
				spotObject.transform.rotation = down;
				Scene::SpotLightComponent& spotLight = *spotObject.AddComponent<Scene::SpotLightComponent>();
				spotLight.intensity = 30.0f;
				spotLight.outerConeAngle = 0.25f;
				spotLight.castShadows = spotShadow;
			}
		};
		const auto draw = [&](bool pointShadow, bool spot, bool spotShadow, const Scene::LightLimits& limits)
		{
			PictureWorld picture(assets, c_size, c_size);
			fill(picture, pointShadow, spot, spotShadow);
			return DrawPicture(device, renderer, picture, limits);
		};
		const auto different = [](const ColorImage& a, const ColorImage& b)
		{
			size_t pixels = 0;
			for (size_t pixel = 0; pixel < a.colors.size(); pixel++)
			{
				pixels += a.colors[pixel] != b.colors[pixel] ? 1 : 0;
			}
			return pixels;
		};
		constexpr Scene::LightLimits c_defaults;
		const ColorImage expected = draw(true, true, true, c_defaults);
		const ColorImage pointOnly = draw(true, false, false, c_defaults);
		const size_t pointShadowed = different(expected, draw(false, true, true, c_defaults));
		const size_t spotShadowed = different(expected, draw(true, true, false, c_defaults));
		Check(pointShadowed >= c_minShadowPixels && spotShadowed > 0, std::format("the point light and the spot light cast shadows: {} and {} pixels",
			pointShadowed, spotShadowed).c_str());

		constexpr std::array<Scene::LightLimits, 5> c_changes = { { { .shadowSpot = 1 }, { .directional = 0, .point = 1, .spot = 1, .shadowSpot = 20 },
			{ .directional = 9, .point = 300, .spot = 300, .shadowSpot = 3 }, { .spot = 1, .shadowSpot = 2 }, c_defaults } };
		for (const Scene::LightLimits& limits : c_changes)
		{
			const size_t pixels = different(expected, draw(true, true, true, limits));
			Check(pixels == 0, std::format("a picture with {} shadow maps for spot lights is as with the defaults: {} pixels differ", limits.shadowSpot,
				pixels).c_str());
			const size_t withoutSpot = different(pointOnly, draw(true, false, false, { .directional = 0, .point = 1, .spot = 0, .shadowSpot = 0 }));
			Check(withoutSpot == 0, std::format("a picture of a point light without any spot light allowed is as with the defaults: {} pixels differ",
				withoutSpot).c_str());
		}

		// No frame waits for the GPU, except in BeginFrame for the oldest, so that the maps and buffers before are still in use.
		PictureWorld picture(assets, c_size, c_size);
		fill(picture, true, true, true);
		picture.world.Update(c_frameSeconds);
		const TestRenderTarget target = CreateRenderTarget(static_cast<RHI::D3D12Device&>(device), c_size, c_size, {}, c_pictureFormat);
		for (uint32_t frame = 0; frame < 4 * RHI::c_frameCount; frame++)
		{
			RHI::CommandList& commandList = device.BeginFrame();
			renderer.SetLightLimits(c_changes[(frame + 1) % c_changes.size()]);	// Replaced before any frame uses it.
			renderer.SetLightLimits(c_changes[frame % c_changes.size()]);
			renderer.Render(commandList, *target.Texture, picture.world);
			device.SubmitFrame();
		}
		const std::vector<std::byte> last = ReadTexture(static_cast<RHI::D3D12Device&>(device), *target.Resource.Get());
		renderer.SetLightLimits(c_defaults);	// Between two frames.
		RHI::CommandList& commandList = device.BeginFrame();
		renderer.Render(commandList, *target.Texture, picture.world);
		device.SubmitFrame();
		Check(ReadTexture(static_cast<RHI::D3D12Device&>(device), *target.Resource.Get()) == last,
			"the picture after limits that changed in every frame is as with the defaults");
	}

	// Frames with no world sprites, only opaque ones, only translucent ones, and more and fewer from frame to frame: each shows
	// what another frame with the same sprites shows, also the first one of a renderer. Screen sprites draw over them, larger orders
	// over smaller ones and equal orders in the order of the world.
	void TestSpriteCounts(RHI::Device& device)
	{
		constexpr uint32_t c_size = 128;
		constexpr uint32_t c_cell = 8;			// Pixels, for sprites of 6 x 6.
		constexpr uint32_t c_columns = c_size / c_cell;
		constexpr uint32_t c_each = 64;			// Opaque and translucent sprites, the ones after the others in the order of the world.
		constexpr float c_distance = 0.5f;
		constexpr float c_distanceStep = 0.125f;
		constexpr uint32_t c_distanceSteps = 7;
		struct Counts
		{
			uint32_t opaque;
			uint32_t translucent;
		};
		constexpr std::array<Counts, 7> c_counts = { { { 0, 0 }, { c_each, 0 }, { 0, c_each }, { 3, 2 }, { c_each, c_each }, { 1, 0 }, { 0, 1 } } };
		constexpr size_t c_all = 4;		// The index of the counts with all sprites.
		// 32 x 32 pixels each: the second one over the first, the third one under both.
		struct Screen
		{
			Math::Vector2 position;
			Math::Vector4 color;
			int32_t order;
		};
		constexpr std::array<Screen, 3> c_screen = { { { { 40.0f, 8.0f }, { 1.0f, 0.0f, 0.0f, 1.0f }, 1 },
			{ { 56.0f, 24.0f }, { 0.0f, 1.0f, 0.0f, 1.0f }, 1 }, { { 48.0f, 16.0f }, { 0.0f, 0.0f, 1.0f, 1.0f }, 0 } } };
		constexpr float c_screenScale = 4.0f;	// Of the frame of 8 x 8 pixels.
		struct Probe
		{
			uint32_t x;
			uint32_t y;
			size_t channel;
		};
		// Where all three are, the first and the third, the second and the third, and only the third, with the channel of the color on top.
		constexpr std::array<Probe, 4> c_probes = { { { 60, 28, 1 }, { 50, 20, 0 }, { 76, 44, 1 }, { 76, 20, 2 } } };

		const TemporaryAssets assets;
		PictureWorld picture(assets, c_size, c_size);
		std::array<std::vector<Scene::GameObject*>, 2> sprites;		// Opaque, translucent.
		for (uint32_t i = 0; i < 2 * c_each; i++)
		{
			const float left = static_cast<float>(i % c_columns * c_cell + 1);
			const float top = static_cast<float>(i / c_columns * c_cell + 1);
			const bool translucent = i >= c_each;
			const Math::Vector4 color = { static_cast<float>(i % 3 == 0), static_cast<float>(i % 3 == 1), static_cast<float>(i % 3 == 2),
				translucent ? 0.5f : 1.0f };
			sprites[translucent].push_back(&picture.AddSprite({ left, top, left + c_cell - 2.0f, top + c_cell - 2.0f }, color,
				c_distance + c_distanceStep * static_cast<float>(i % c_distanceSteps)));
		}
		for (const Screen& each : c_screen)
		{
			Sprites::ScreenSprite& sprite = *picture.level->CreateGameObject("Screen sprite")->AddComponent<Sprites::ScreenSprite>();
			sprite.sheet = "White.json";
			sprite.frame = "corner";
			sprite.position = each.position;
			sprite.scale = c_screenScale;
			sprite.color = each.color;
			sprite.order = each.order;
		}
		const auto activate = [&](const Counts& counts)
		{
			for (uint32_t i = 0; i < c_each; i++)
			{
				sprites[0][i]->active = i < counts.opaque;
				sprites[1][i]->active = i < counts.translucent;
			}
		};

		// The counts and then the same backward.
		CustomEngine::WorldRenderer renderer(device, c_pictureFormat, 1, assets.root, {});
		renderer.SetOutputSize(c_size, c_size, c_size, c_size);
		const size_t frames = 2 * c_counts.size();
		const std::vector<std::vector<std::byte>> images = DrawFrames(device, renderer, picture, frames, [&](size_t frame)
		{
			activate(c_counts[std::min(frame, frames - 1 - frame)]);
		});
		CustomEngine::WorldRenderer first(device, c_pictureFormat, 1, assets.root, {});
		first.SetOutputSize(c_size, c_size, c_size, c_size);
		const std::vector<std::byte> all = DrawFrames(device, first, picture, 1, [&](size_t) { activate(c_counts[c_all]); })[0];

		size_t wrong = 0;
		for (size_t i = 0; i < c_counts.size(); i++)
		{
			wrong += images[i] == images[frames - 1 - i] ? 0 : 1;
		}
		Check(wrong == 0 && images[c_all] == all, std::format("frames with as many sprites show the same, also the first frame of a renderer: "
			"{} of {} differ", wrong, c_counts.size()).c_str());
		Check(images[1] != images[0] && images[2] != images[0] && images[2] != images[1] && images[c_all] != images[1] &&
			images[c_all] != images[2], "the frames show their opaque and translucent sprites");
		size_t covered = 0;
		for (const Probe& probe : c_probes)
		{
			const Color3 color = PictureColor(images[c_all], c_size, probe.x, probe.y);
			covered += color[probe.channel] > color[(probe.channel + 1) % 3] && color[probe.channel] > color[(probe.channel + 2) % 3] ? 0 : 1;
		}
		Check(covered == 0, std::format("screen sprites draw over world sprites by their orders and then in the order of the world: {} of "
			"{} pixels show another one", covered, c_probes.size()).c_str());
	}

	// Sheets whose frames are not the slices of their texture, loaded outside of a frame.
	void TestSheetErrors(RHI::Device& device)
	{
		const TemporaryAssets assets;
		WriteSheet(assets);
		const auto writeSheet = [&](std::string_view name, std::string_view image, uint32_t frames, uint32_t width)
		{
			std::string json = std::format(R"({{ "format": "CustomEngine.SpriteSheet", "version": 1, "image": "{}", "filter": "linear", "frames": [)", image);
			for (uint32_t i = 0; i < frames; i++)
			{
				json += std::format(R"({}{{ "name": "{}", "x": 0, "y": 0, "width": {}, "height": 16, "pivot": [0, 0] }})", i == 0 ? "" : ", ", i, width);
			}
			json += "] }";
			assets.WriteText(name, json);
		};
		CustomEngine::SpritePass pass(device, c_testTargetFormat, c_testTargetFormat, RHI::Format::D32Float, 1, RHI::Format::D32Float, {}, assets.root);
		writeSheet("Fewer.json", "Sheet.texture", 3, 10);
		CheckThrowsWithAll([&] { pass.GetSheet("Fewer.json"); }, { "The sprite sheet Fewer.json has 3 frames", "the texture Sheet.texture has 4 slices" },
			"a sheet with fewer frames than the slices of its texture is rejected");
		writeSheet("Wider.json", "Sheet.texture", 4, 13);
		CheckThrowsWithAll([&] { pass.GetSheet("Wider.json"); }, { "The sprite sheet Wider.json", "16 x 16 texels", "the texture Sheet.texture", "12 x 16" },
			"a sheet with wider frames than the slices of its texture is rejected");
		writeSheet("Same.json", "Sheet.texture", 4, 9);
		Check(pass.GetSheet("Same.json").image == pass.GetSheet("Sheet.json").image, "two sheets of the same frame sizes share a texture");

		const Sprites::Image image = { 4, 16, std::vector<std::byte>(4 * 16 * c_bytesPerPixel) };
		assets.Write("Data.texture", Textures::SaveTexture(Textures::BuildTexture(std::span(&image, 1), Textures::TextureUse::Data)));
		writeSheet("Data.json", "Data.texture", 1, 4);
		CheckThrowsWithAll([&] { pass.GetSheet("Data.json"); }, { "The texture Data.texture", "does not hold colors" }, "a sheet of linear data is rejected");
	}

	// The renderer of a world with the particle pass, as the graphics module of the app runs it in Render, each frame into a target
	// of its own.
	class ParticleGraphics final : public CustomEngine::GraphicsModule
	{
	public:
		static constexpr uint32_t c_size = 64;

		ParticleGraphics(RHI::Device& device, const std::filesystem::path& assetRoot, uint32_t sampleCount) :
			m_device(device),
			m_renderer(device, c_testTargetFormat, sampleCount, assetRoot, c_passes),
			m_target(CreateRenderTarget(static_cast<RHI::D3D12Device&>(device), c_size, c_size, c_worldBackgroundColor))
		{
			m_renderer.SetOutputSize(c_size, c_size, c_size, c_size);
		}

		// Unlike the resources of the engine, m_target is released at once, so the GPU must be done with it.
		~ParticleGraphics() override { m_device.WaitForGpu(); }

		void Render(const Scene::World& world) override
		{
			RHI::CommandList& commandList = m_device.BeginFrame();
			m_renderer.Render(commandList, *m_target.Texture, world);
			m_device.SubmitFrame();
		}

		CustomEngine::DrawStats GetDrawStats() const override { return m_renderer.GetDrawStats(); }
		std::span<const std::unique_ptr<CustomEngine::WorldPass>> GetWorldPasses() const override { return m_renderer.GetPasses(); }
		void AddTexture(const std::string& name, Sprites::Image image) override { m_renderer.AddTexture(name, image); }
		void RemoveTexture(const std::string& name) override { m_renderer.RemoveTexture(name); }

		std::vector<std::byte> ReadPixels() const { return ReadTexture(static_cast<RHI::D3D12Device&>(m_device), *m_target.Resource.Get()); }

	private:
		static constexpr CustomEngine::CreateWorldPassFunction c_passes[] = { &CustomEngine::CreateParticlePass };

		RHI::Device& m_device;
		CustomEngine::WorldRenderer m_renderer;
		TestRenderTarget m_target;
	};

	// A translucent effect, so that its particles are sorted too, whose white texture the test writes.
	constexpr char c_saveEffect[] = R"({
  "format": "CustomEngine.ParticleEffect", "version": 1, "maxParticles": 50,
  "emitter": { "shape": "sphere", "radius": 0.2 }, "rate": 30, "bursts": [{ "time": 0, "count": 20 }], "duration": 2, "loop": true,
  "lifetime": [0.5, 1.5], "speed": [0.5, 2], "gravity": -0.5,
  "colorOverLife": { "interpolation": "linear", "times": [0, 1], "values": [[1, 1, 1, 1], [1, 1, 1, 0]] },
  "sizeOverLife": { "interpolation": "linear", "times": [0, 1], "values": [0.1, 0.05] },
  "blend": "translucent", "texture": "Particles/White.png", "sheet": { "columns": 1, "rows": 1, "animation": "off" },
  "collision": { "enabled": false }, "depthFade": { "enabled": false }, "castShadows": false
})";

	// A world as the app makes it, with a camera that sees a particle system.
	struct ParticleWorld
	{
		Scene::World world;
		ParticleGraphics* graphics;
		Scene::Level* level;

		ParticleWorld(RHI::Device& device, const std::filesystem::path& assetRoot, uint32_t sampleCount = 1)
		{
			auto created = std::make_unique<ParticleGraphics>(device, assetRoot, sampleCount);
			graphics = created.get();
			world.AddModule(std::move(created));
			world.AddModule(Particles::CreateParticleModule(assetRoot));
			world.AddModule(Spatial::CreateSpatialModule(world, assetRoot));
			level = &world.AddLevel();
			Scene::GameObject& camera = *level->CreateGameObject("Camera");
			camera.transform.position = { 0.0f, 0.0f, 3.0f };
			camera.AddComponent<Scene::CameraComponent>();
			level->CreateGameObject("Particles")->AddComponent<Particles::ParticleSystem>()->effect = "Particles/Save.json";
		}

		void Run(int frames)
		{
			for (int i = 0; i < frames; i++)
			{
				world.Update(c_frameSeconds);
			}
		}

		Particles::GpuParticleBytes Read() const
		{
			return dynamic_cast<const Particles::GpuParticles&>(*graphics->GetWorldPasses()[0]).ReadParticles();
		}
	};

	// A particle effect with a texture file draws the whole slice of the cell of its sheet, and rejects a file with another number of
	// slices than the sheet has cells.
	void TestParticleSheetTexture(RHI::Device& device)
	{
		// One particle of 2 x 2 m that stays where it is, about 30 pixels wide in the image.
		constexpr std::string_view c_effect = R"({{
  "format": "CustomEngine.ParticleEffect", "version": 1, "maxParticles": 1,
  "emitter": {{ "shape": "point" }}, "rate": 0, "bursts": [{{ "time": 0, "count": 1 }}], "duration": 2, "loop": false,
  "lifetime": [1, 1], "speed": [0, 0], "gravity": 0,
  "colorOverLife": {{ "interpolation": "linear", "times": [0], "values": [[1, 1, 1, 1]] }},
  "sizeOverLife": {{ "interpolation": "linear", "times": [0], "values": [2] }},
  "blend": "translucent", "texture": "Particles/Frames.texture", "sheet": {{ "columns": {}, "rows": 1, "animation": "overLifetime" }},
  "collision": {{ "enabled": false }}, "depthFade": {{ "enabled": false }}, "castShadows": false
}})";
		constexpr int c_framesToSecondCell = 45;	// 0.75 s of its life.
		const TemporaryAssets assets;
		std::filesystem::create_directories(assets.root / "Particles");
		// The first cell is red, the second green on its left half and blue on its right.
		Sprites::Image image = { 8, 4, {} };
		for (uint32_t i = 0; i < image.width * image.height; i++)
		{
			const std::array<uint8_t, 3>& color = i % image.width < 4 ? c_red : i % image.width < 6 ? c_green : c_blue;
			image.pixels.insert(image.pixels.end(), { std::byte{ color[0] }, std::byte{ color[1] }, std::byte{ color[2] }, std::byte{ 255 } });
		}
		assets.Write("Particles/Frames.png", Sprites::EncodeOpaquePng(image));
		assets.Write("Particles/Frames.texture", Textures::SaveTexture(TextureConverter::ConvertImage(assets.root, "Particles/Frames.png", "2x1", {})));

		assets.WriteText("Particles/Save.json", std::format(c_effect, 2));
		{
			ParticleWorld scene(device, assets.root);
			scene.Run(c_framesToSecondCell);
			const std::vector<std::byte> pixels = scene.graphics->ReadPixels();
			const auto isColor = [&](int x, const std::array<uint8_t, 3>& color)	// At x pixels right of the center.
			{
				constexpr int c_center = ParticleGraphics::c_size / 2;
				const size_t pixel = c_center * ParticleGraphics::c_size + c_center + x;
				return IsColor(std::span(pixels).subspan(pixel * c_bytesPerPixel), color);
			};
			Check(isColor(-12, c_green) && isColor(-6, c_green) && isColor(6, c_blue) && isColor(12, c_blue),
				"a particle draws the whole slice of the second cell of its sheet");
		}

		assets.WriteText("Particles/Save.json", std::format(c_effect, 3));
		Scene::World world;
		world.AddModule(Particles::CreateParticleModule(assets.root));
		world.AddLevel().CreateGameObject("Particles")->AddComponent<Particles::ParticleSystem>()->effect = "Particles/Save.json";
		world.Update(c_frameSeconds);
		const std::unique_ptr<CustomEngine::WorldPass> pass =
			CustomEngine::CreateParticlePass(device, c_testTargetFormat, RHI::Format::D32Float, 1, RHI::Format::D32Float, {}, assets.root);
		const Scene::Camera camera = { {}, { 0.0f, 0.0f, 0.0f, 1.0f } };
		RHI::CommandList& commandList = device.BeginFrame();
		CheckThrowsWithAll([&] { pass->Update(commandList, world, camera); }, { "The particle effect Particles/Save.json has a sheet of 3 x 1 frames",
			"the texture Particles/Frames.texture has 2 slices" }, "a particle effect whose sheet has another number of frames than its texture is rejected");
		commandList.EndEvent();		// That the update left open.
		device.SubmitFrame();
	}

	// The first frame of a level loads what its components draw with, also of those that do not draw yet: once shown they draw
	// although the files are gone. So for the first level, whose first frame has no camera, and for levels added later, also after
	// the level before was removed.
	void TestPreloadLevels(RHI::Device& device)
	{
		constexpr uint32_t c_columns = 4;
		constexpr uint32_t c_cell = ParticleGraphics::c_size / c_columns;	// In pixels: each thing is in the middle of a cell.
		constexpr int c_bright = 150;	// The things are white, and the red of the background is 100.
		// One particle of 0.3 x 0.3 m that stays where it is.
		constexpr std::string_view c_effect = R"({{
  "format": "CustomEngine.ParticleEffect", "version": 1, "maxParticles": 1,
  "emitter": {{ "shape": "point" }}, "rate": 0, "bursts": [{{ "time": 0, "count": 1 }}], "duration": 2, "loop": false,
  "lifetime": [1, 1], "speed": [0, 0], "gravity": 0,
  "colorOverLife": {{ "interpolation": "linear", "times": [0], "values": [[1, 1, 1, 1]] }},
  "sizeOverLife": {{ "interpolation": "linear", "times": [0], "values": [0.3] }},
  "blend": "translucent", "texture": "{}", "sheet": {{ "columns": 1, "rows": 1, "animation": "off" }},
  "collision": {{ "enabled": false }}, "depthFade": {{ "enabled": false }}, "castShadows": false
}})";
		constexpr std::string_view c_sheet = R"({{ "format": "CustomEngine.SpriteSheet", "version": 1, "image": "{}", "filter": "point",
  "frames": [{{ "name": "all", "x": 0, "y": 0, "width": 8, "height": 8, "pivot": [0.5, 0.5] }}] }})";
		const float viewHalf = std::tan(35.0f * std::numbers::pi_v<float> / 180.0f);	// Of the view 1 m before the camera.
		const Sprites::Image white = { 8, 8, std::vector<std::byte>(8 * 8 * c_bytesPerPixel, std::byte{ 255 }) };

		// The spatial module reads files on its own: the meshes in the first frame of a level too, but a sheet only when its sprite
		// first has bounds, so it has a folder of its own, in which the sheets stay.
		const TemporaryAssets assets;
		const std::filesystem::path drawnRoot = assets.root / "Drawn";
		const std::filesystem::path boundsRoot = assets.root / "Bounds";
		Scene::World world;
		auto created = std::make_unique<ParticleGraphics>(device, drawnRoot, 1);
		const ParticleGraphics& graphics = *created;
		world.AddModule(std::move(created));
		world.AddModule(Particles::CreateParticleModule(drawnRoot));
		world.AddModule(Spatial::CreateSpatialModule(world, boundsRoot));
		Scene::GameObject& camera = *world.AddLevel().CreateGameObject("Camera");
		camera.AddComponent<Scene::CameraComponent>();

		for (const std::string prefix : { "First", "Added", "AddedAgain" })
		{
			std::filesystem::create_directories(drawnRoot);
			const auto writeMesh = [&](const std::string& name, bool skinned)
			{
				const std::string texture = name + ".texture";
				assets.Write("Drawn/" + texture, Textures::SaveTexture(Textures::BuildTexture(std::span(&white, 1), Textures::TextureUse::Color)));
				Meshes::MeshData mesh = ViewQuad({ .baseColor = { 0.0f, 0.0f, 0.0f, 1.0f }, .roughness = 1.0f, .emissive = { 1.0f, 1.0f, 1.0f },
					.emissiveTexture = texture }, 1.0f);
				if (skinned)
				{
					const Meshes::JointPose bind = { .rotation = { 0.0f, 0.0f, 0.0f, 1.0f }, .scale = { 1.0f, 1.0f, 1.0f } };
					mesh.skeleton.joints = { { "Joint", Meshes::c_noParent, bind, Math::Translation({ 0.0f, 0.0f, 0.0f }) } };
					mesh.skin.assign(mesh.vertices.size(), { Meshes::PackJoints(0, 0, 0, 0), { 1.0f, 0.0f, 0.0f, 0.0f } });
				}
				assets.Write("Drawn/" + name + ".mesh", Meshes::SaveMesh(mesh));
				return name + ".mesh";
			};
			const auto writeSheet = [&](const std::string& name)
			{
				assets.Write("Drawn/" + name + ".png", Sprites::EncodeOpaquePng(white));
				assets.WriteText("Drawn/" + name + ".json", std::format(c_sheet, name + ".png"));
				return name + ".json";
			};

			Scene::Level& level = world.AddLevel();
			struct Hidden
			{
				const char* name;
				std::function<void()> show;
			};
			std::vector<Hidden> hidden;
			// A game object for the next of the hidden things, 1 m before the camera, or for a mesh of ViewQuad at the camera.
			const auto add = [&](float z, float scale) -> Scene::GameObject&
			{
				const auto place = [&](size_t cell) { return (2.0f * static_cast<float>(cell) + 1.0f) / c_columns - 1.0f; };
				Scene::GameObject& gameObject = *level.CreateGameObject("Hidden");
				gameObject.transform.position = { place(hidden.size() % c_columns) * viewHalf, -place(hidden.size() / c_columns) * viewHalf, z };
				gameObject.transform.scale = { scale, scale, 1.0f };
				return gameObject;
			};
			constexpr float c_meshScale = 1.0f / c_columns;

			Scene::GameObject& inactive = add(0.0f, c_meshScale);
			inactive.AddComponent<Scene::MeshRenderer>()->mesh = writeMesh(prefix + "Inactive", false);
			inactive.active = false;
			hidden.push_back({ "a mesh of an inactive game object", [&] { inactive.active = true; } });

			Scene::GameObject& parent = *level.CreateGameObject("Parent");
			Scene::GameObject& child = add(0.0f, c_meshScale);
			child.transform.SetParent(&parent.transform);
			child.AddComponent<Scene::MeshRenderer>()->mesh = writeMesh(prefix + "Child", false);
			parent.active = false;
			hidden.push_back({ "a mesh below an inactive parent", [&] { parent.active = true; } });

			Scene::MeshRenderer& disabled = *add(0.0f, c_meshScale).AddComponent<Scene::MeshRenderer>();
			disabled.mesh = writeMesh(prefix + "Disabled", false);
			disabled.enabled = false;
			hidden.push_back({ "a MeshRenderer that is not enabled", [&] { disabled.enabled = true; } });

			Scene::GameObject& objects = add(0.0f, c_meshScale);
			objects.AddComponent<Scene::MeshRenderer>()->mesh = writeMesh(prefix + "Objects", false);
			Scene::MeshInstances& instances = *objects.AddComponent<Scene::MeshInstances>();
			hidden.push_back({ "a MeshInstances without objects", [&]
			{
				instances.positions = { { 0.0f, 0.0f, 0.0f } };
				instances.rotations = { { 0.0f, 0.0f, 0.0f, 1.0f } };
				instances.scales = { { 1.0f, 1.0f, 1.0f } };
			} });

			Scene::SkinnedMeshRenderer& skinned = *add(0.0f, c_meshScale).AddComponent<Scene::SkinnedMeshRenderer>();
			skinned.mesh = writeMesh(prefix + "Skinned", true);
			skinned.enabled = false;
			hidden.push_back({ "a SkinnedMeshRenderer that is not enabled", [&] { skinned.enabled = true; } });

			Sprites::SpriteRenderer& sprite = *add(-1.0f, viewHalf / c_columns).AddComponent<Sprites::SpriteRenderer>();
			sprite.sheet = writeSheet(prefix + "Sprite");
			sprite.frame = "all";
			sprite.pixelsPerUnit = 8.0f;
			sprite.enabled = false;
			hidden.push_back({ "a world sprite that is not enabled", [&] { sprite.enabled = true; } });

			Sprites::ScreenSprite& screen = *level.CreateGameObject("Hidden")->AddComponent<Sprites::ScreenSprite>();
			screen.sheet = writeSheet(prefix + "Screen");
			screen.frame = "all";
			screen.position = { (hidden.size() % c_columns + 0.5f) * c_cell, (hidden.size() / c_columns + 0.5f) * c_cell };
			screen.enabled = false;
			hidden.push_back({ "a screen sprite that is not enabled", [&] { screen.enabled = true; } });

			Particles::ParticleSystem& system = *add(-1.0f, 1.0f).AddComponent<Particles::ParticleSystem>();
			assets.Write("Drawn/" + prefix + "Particle.png", Sprites::EncodeOpaquePng(white));
			assets.WriteText("Drawn/" + prefix + "Effect.json", std::format(c_effect, prefix + "Particle.png"));
			system.effect = prefix + "Effect.json";
			system.enabled = false;
			hidden.push_back({ "a particle system that is not enabled", [&] { system.enabled = true; } });

			std::filesystem::copy(drawnRoot, boundsRoot, std::filesystem::copy_options::recursive | std::filesystem::copy_options::overwrite_existing);
			const auto shows = [&](std::span<const std::byte> pixels, size_t thing)
			{
				const size_t x = thing % c_columns * c_cell + c_cell / 2;
				const size_t y = thing / c_columns * c_cell + c_cell / 2;
				return static_cast<int>(pixels[(y * ParticleGraphics::c_size + x) * c_bytesPerPixel]) >= c_bright;
			};

			camera.active = prefix != "First";
			world.Update(c_frameSeconds);
			camera.active = true;
			std::filesystem::remove_all(drawnRoot);
			for (const std::filesystem::directory_entry& file : std::filesystem::directory_iterator(boundsRoot))
			{
				if (file.path().extension() == ".mesh")
				{
					std::filesystem::remove(file.path());
				}
			}
			world.Update(c_frameSeconds);
			const std::vector<std::byte> before = graphics.ReadPixels();
			for (const Hidden& each : hidden)
			{
				each.show();
			}
			world.Update(c_frameSeconds);
			world.Update(c_frameSeconds);
			const std::vector<std::byte> after = graphics.ReadPixels();
			for (size_t i = 0; i < hidden.size(); i++)
			{
				Check(!shows(before, i) && shows(after, i), std::format("{}: {} draws once shown, without its files", prefix, hidden[i].name).c_str());
			}

			// The level is gone before the next one comes, which can then have its address.
			world.RemoveLevel(level);
			world.Update(c_frameSeconds);
		}
	}

	// A sprite that does not draw yet may name a texture that the game adds later, but a mesh that does not draw yet needs its file in
	// the first frame.
	void TestPreloadMissing(RHI::Device& device)
	{
		const TemporaryAssets assets;
		CustomEngine::WorldRenderer renderer(device, c_testTargetFormat, 1, assets.root, {});
		renderer.SetOutputSize(c_worldImageSize, c_worldImageSize, c_worldImageSize, c_worldImageSize);
		RendererWorld scene({ 0.0f, 0.0f, 0.0f });
		Sprites::ScreenSprite& sprite = *scene.level.CreateGameObject("Picture")->AddComponent<Sprites::ScreenSprite>();
		sprite.sheet = "texture:later";
		sprite.frame = CustomEngine::c_textureFrame;
		sprite.enabled = false;
		const std::vector<std::byte> without = RenderWorld(device, renderer, scene.world).pixels;
		renderer.AddTexture("texture:later", { 1, 1, std::vector<std::byte>(c_bytesPerPixel, std::byte{ 255 }) });
		sprite.enabled = true;
		Check(CountDifferentPixels(RenderWorld(device, renderer, scene.world).pixels, without).first == 1,
			"a sprite draws a texture added after the first frame of its level");

		Scene::GameObject& gameObject = *scene.world.AddLevel().CreateGameObject("Mesh");
		gameObject.AddComponent<Scene::MeshRenderer>()->mesh = "Missing.mesh";
		gameObject.active = false;
		// The world cannot update again after this exception.
		CheckThrowsWithAll([&] { scene.world.Update(c_frameSeconds); }, { "Missing.mesh: cannot read it" },
			"the spatial module rejects a missing mesh of an inactive game object in the first update of its level");

		const TestRenderTarget target = CreateRenderTarget(static_cast<RHI::D3D12Device&>(device), c_worldImageSize, c_worldImageSize,
			c_worldBackgroundColor);
		RHI::CommandList& commandList = device.BeginFrame();
		CheckThrowsWithAll([&] { renderer.Render(commandList, *target.Texture, scene.world); }, { "Missing.mesh: cannot read it" },
			"the renderer rejects a missing mesh of an inactive game object in the first frame of its level");
		device.SubmitFrame();	// The frame that the exception left open, before the renderer began an event.
	}

	// A particle that fades near what is behind it, drawn with 1 sample and with several: the same away from the sides of objects,
	// and without a faint band along the side of an object before it.
	void TestMultisampledParticleFade(RHI::Device& device)
	{
		// A particle of 2 x 2 m that stays 3 m before the camera and that a wall 0.6 m behind it fades to 0.6.
		constexpr std::string_view c_effect = R"({
  "format": "CustomEngine.ParticleEffect", "version": 1, "maxParticles": 1,
  "emitter": { "shape": "point" }, "rate": 0, "bursts": [{ "time": 0, "count": 1 }], "duration": 2, "loop": false,
  "lifetime": [1, 1], "speed": [0, 0], "gravity": 0,
  "colorOverLife": { "interpolation": "linear", "times": [0], "values": [[1, 1, 1, 1]] },
  "sizeOverLife": { "interpolation": "linear", "times": [0], "values": [2] },
  "blend": "translucent", "texture": "Particles/White.png", "sheet": { "columns": 1, "rows": 1, "animation": "off" },
  "collision": { "enabled": false }, "depthFade": { "enabled": true, "distance": 1 }, "castShadows": false
})";
		constexpr float c_turn = 0.3f;
		constexpr size_t c_minSidePixels = 80;	// The sides here have about 250 pixels.
		const TemporaryAssets assets;
		std::filesystem::create_directories(assets.root / "Particles");
		assets.WriteText("Particles/Save.json", c_effect);
		assets.Write("Particles/White.png", Sprites::EncodeOpaquePng({ 2, 2, std::vector<std::byte>(16, std::byte{ 255 }) }));
		const auto writeQuad = [&](std::string_view name, const Math::Vector3& color)
		{
			assets.Write(name, Meshes::SaveMesh(ViewQuad({ .baseColor = { 0.0f, 0.0f, 0.0f, 1.0f }, .roughness = 1.0f, .emissive = color }, 1.0f)));
		};
		writeQuad("Green.mesh", { 0.0f, 1.0f, 0.0f });
		writeQuad("Blue.mesh", { 0.0f, 0.0f, 1.0f });
		const auto draw = [&](uint32_t sampleCount)
		{
			ParticleWorld scene(device, assets.root, sampleCount);
			// The quads of the files are 1.4 m wide and high, 1 m before their origin.
			const auto addQuad = [&](const char* mesh, const Math::Vector3& position, const Math::Vector3& scale)
			{
				Scene::GameObject& quad = *scene.level->CreateGameObject(mesh);
				quad.transform.position = position;
				quad.transform.rotation = Math::QuaternionFromAxisAngle({ 0.0f, 0.0f, 1.0f }, c_turn);
				quad.transform.scale = scale;
				quad.AddComponent<Scene::MeshRenderer>()->mesh = mesh;
			};
			addQuad("Blue.mesh", { -1.0f, 0.0f, 0.4f }, { 1.4f, 2.0f, 1.0f });	// The wall, behind the left half of the particle.
			addQuad("Green.mesh", { 0.35f, 0.0f, 2.0f }, { 0.2f, 1.5f, 1.0f });	// A bar 1 m before the particle.
			scene.Run(2);
			return scene.graphics->ReadPixels();
		};
		const std::vector<std::byte> once = draw(1);
		const std::vector<std::byte> sampled = draw(RHI::c_multisampleCount);
		const SampledImage image = CompareSampledImage(once, sampled, ParticleGraphics::c_size);
		Check(image.between >= c_minSidePixels && image.inside > 0 && image.changed == 0, std::format("several samples draw a fading particle as one "
			"does away from the sides of objects: {} pixels between two colors; {} of {} others changed", image.between, image.changed,
			image.inside).c_str());

		// The red of the pixels around the bar where it hides the white particle: that of the bar, of the particle or of an average of
		// their samples. Samples of a faint band would have less, toward the background.
		constexpr uint32_t c_top = 20;
		constexpr uint32_t c_bottom = 44;
		constexpr uint32_t c_left = 35;
		constexpr uint32_t c_right = 45;
		constexpr int c_bar = 13;	// What the green bar reflects of the surroundings.
		constexpr int c_tolerance = 2;
		std::array<size_t, RHI::c_multisampleCount + 1> averages = {};
		size_t others = 0;
		for (uint32_t y = c_top; y < c_bottom; y++)
		{
			for (uint32_t x = c_left; x < c_right; x++)
			{
				const int red = static_cast<int>(sampled[(size_t{ y } * ParticleGraphics::c_size + x) * c_bytesPerPixel]);
				const int uncovered = ((red - c_bar) * static_cast<int>(RHI::c_multisampleCount) + (255 - c_bar) / 2) / (255 - c_bar);
				const int average = c_bar + (255 - c_bar) * uncovered / static_cast<int>(RHI::c_multisampleCount);
				(std::abs(red - average) <= c_tolerance ? averages[uncovered] : others)++;
			}
		}
		Check(others == 0 && averages.front() > 0 && averages[1] > 0 && averages[3] > 0 && averages.back() > 0, std::format("a fading particle has "
			"no faint band beside an object before it: {} pixels of other colors, {}, {}, {}, {} and {} with 0 to 4 samples of the particle", others,
			averages[0], averages[1], averages[2], averages[3], averages[4]).c_str());
	}

	// Each kind of component that draws is gone from the picture while it is not enabled, as while its game object is inactive, and
	// back once enabled again.
	void TestEnabledPicture(RHI::Device& device)
	{
		constexpr uint32_t c_size = 64;
		const TemporaryAssets assets;
		CustomEngine::WorldRenderer renderer(device, c_pictureFormat, 1, assets.root, {});
		renderer.SetOutputSize(c_size, c_size, c_size, c_size);
		PictureWorld picture(assets, c_size, c_size);
		AddWhiteEnvironment(picture);
		picture.settings->exposure = 0.5f;

		std::vector<std::pair<const char*, Scene::Component*>> parts;
		parts.emplace_back("a mesh", picture.AddLight({ 0.0f, 0.0f, 16.0f, 16.0f }, { 0.3f, 0.6f, 0.1f }).GetComponent<Scene::MeshRenderer>());
		parts.emplace_back("a world sprite", picture.AddSprite({ 20.0f, 0.0f, 36.0f, 16.0f }, { 1.0f, 0.0f, 0.0f, 1.0f }).GetComponent<Sprites::SpriteRenderer>());
		parts.emplace_back("a translucent sprite", picture.AddSprite({ 40.0f, 0.0f, 56.0f, 16.0f }, { 1.0f, 0.0f, 0.0f, 0.5f }).GetComponent<Sprites::SpriteRenderer>());

		Scene::GameObject& cube = *picture.level->CreateGameObject("Cube");
		cube.transform.position = { -0.8f, 0.0f, -3.0f };
		parts.emplace_back("a cube", cube.AddComponent<Scene::MeshRenderer>());

		const std::array face = { Math::Vector2{ -0.5f, 0.0f }, Math::Vector2{ 0.5f, 0.0f } };
		Meshes::MeshData mesh = Fold(c_grayMaterial, face, 0.5f);
		const Meshes::JointPose bind = { .rotation = { 0.0f, 0.0f, 0.0f, 1.0f }, .scale = { 1.0f, 1.0f, 1.0f } };
		mesh.skeleton.joints = { { "Joint", Meshes::c_noParent, bind, Math::Translation({ 0.0f, 0.0f, 0.0f }) } };
		mesh.skin.assign(mesh.vertices.size(), { Meshes::PackJoints(0, 0, 0, 0), { 1.0f, 0.0f, 0.0f, 0.0f } });
		assets.Write("Skinned.mesh", Meshes::SaveMesh(mesh));
		Scene::GameObject& skinnedObject = *picture.level->CreateGameObject("Skinned");
		skinnedObject.transform.position = { 0.8f, 0.0f, -3.0f };
		Scene::SkinnedMeshRenderer& skinned = *skinnedObject.AddComponent<Scene::SkinnedMeshRenderer>();
		skinned.mesh = skinned.poseMesh = "Skinned.mesh";
		skinned.poses = { bind };
		parts.emplace_back("a skinned mesh", &skinned);

		Sprites::ScreenSprite& screen = *picture.level->CreateGameObject("Screen sprite")->AddComponent<Sprites::ScreenSprite>();
		screen.sheet = "White.json";
		screen.frame = "corner";
		screen.position = { 0.0f, 48.0f };
		parts.emplace_back("a screen sprite", &screen);
		Scene::GameObject& buttonObject = *picture.level->CreateGameObject("Button");
		UI::ScreenRect& rect = *buttonObject.AddComponent<UI::ScreenRect>();
		rect.position = { 20.0f, 48.0f };
		rect.size = { 30.0f, 14.0f };
		UI::Button& button = *buttonObject.AddComponent<UI::Button>();

		// Every character takes the one glyph, a filled square.
		assets.Write("Test.font", Fonts::SaveFont({ .emPixels = 16, .ascent = 14.0f, .descent = -2.0f, .lineHeight = 18.0f, .edgeValue = 0.5f,
			.valuePerTexel = 0.0625f, .atlasWidth = 16, .atlasHeight = 16, .glyphs = { { Fonts::c_notdefCodepoint, 12.0f, 0, -14, 0, 0, 16, 16 } },
			.atlas = std::vector<uint8_t>(16 * 16, 255) }));
		UI::Text& text = *buttonObject.AddComponent<UI::Text>();
		text.font = "Test.font";
		text.text = "a";
		text.color = { 1.0f, 0.0f, 0.0f, 1.0f };
		parts.emplace_back("the camera", picture.camera->GetComponent<Scene::CameraComponent>());

		const ColorImage all = DrawPicture(device, renderer, picture);
		for (const auto& [name, component] : parts)
		{
			component->enabled = false;
			const ColorImage disabled = DrawPicture(device, renderer, picture);
			component->enabled = true;
			component->GetGameObject().active = false;
			const ColorImage inactive = DrawPicture(device, renderer, picture);
			component->GetGameObject().active = true;
			Check(disabled.colors != all.colors, std::format("{} that is not enabled is gone from the picture", name).c_str());
			Check(disabled.colors == inactive.colors, std::format("{} that is not enabled leaves the picture of an inactive game object", name).c_str());
			Check(DrawPicture(device, renderer, picture).colors == all.colors, std::format("{} is back once enabled again", name).c_str());
		}

		// The button and the text share a game object: each goes without the other.
		text.enabled = false;
		const ColorImage buttonAlone = DrawPicture(device, renderer, picture);
		text.enabled = true;
		button.enabled = false;
		const ColorImage textAlone = DrawPicture(device, renderer, picture);
		text.enabled = false;
		const ColorImage neither = DrawPicture(device, renderer, picture);
		text.enabled = button.enabled = true;
		buttonObject.active = false;
		Check(neither.colors == DrawPicture(device, renderer, picture).colors, "a button and a text that are not enabled are gone");
		buttonObject.active = true;
		Check(buttonAlone.colors != all.colors && textAlone.colors != all.colors && buttonAlone.colors != neither.colors &&
			textAlone.colors != neither.colors, "a button and a text of a game object are gone each by itself");
		Check(DrawPicture(device, renderer, picture).colors == all.colors, "and both are back once enabled again");

		picture.settings->enabled = false;
		const ColorImage plain = DrawPicture(device, renderer, picture);
		picture.settings->enabled = true;
		picture.settings->exposure = Scene::PostProcessComponent().exposure;
		Check(plain.colors != all.colors && plain.colors == DrawPicture(device, renderer, picture).colors,
			"post-processing that is not enabled draws the picture of its defaults");
	}

	// A particle system that is not enabled neither draws nor moves its particles on the GPU, and goes on from them.
	void TestEnabledParticles(RHI::Device& device)
	{
		constexpr int c_frames = 20;
		const TemporaryAssets assets;
		std::filesystem::create_directories(assets.root / "Particles");
		assets.WriteText("Particles/Save.json", c_saveEffect);
		assets.Write("Particles/White.png", Sprites::EncodeOpaquePng({ 2, 2, std::vector<std::byte>(16, std::byte{ 255 }) }));
		const auto systemOf = [](ParticleWorld& scene) { return scene.level->GetGameObjects()[1]->GetComponent<Particles::ParticleSystem>(); };
		ParticleWorld scene(device, assets.root);
		ParticleWorld steady(device, assets.root);
		Particles::ParticleSystem& system = *systemOf(scene);
		system.enabled = false;
		scene.Run(1);
		const std::vector<std::byte> empty = scene.graphics->ReadPixels();
		Check(scene.Read().empty(), "a system that was never enabled has no particles on the GPU");
		system.enabled = true;
		scene.Run(c_frames);
		steady.Run(c_frames);
		const std::vector<std::byte> drawn = scene.graphics->ReadPixels();
		const Particles::GpuParticleBytes particles = scene.Read();
		Check(drawn != empty && drawn == steady.graphics->ReadPixels(), "an enabled system draws its particles");

		system.enabled = false;
		scene.Run(1);
		Check(scene.graphics->ReadPixels() == empty, "a system that is not enabled is gone from the picture in the next frame");
		scene.Run(c_frames);
		Check(scene.Read() == particles, "and its particles do not move");
		system.enabled = true;
		scene.Run(c_frames);
		steady.Run(c_frames);
		Check(scene.graphics->ReadPixels() == steady.graphics->ReadPixels() && scene.Read().begin()->second == steady.Read().begin()->second,
			"enabled again it goes on as if it had never stopped, bit for bit");
	}

	// The particles of a frame spawn along the way of their game object since the frame before, but all where it is in its first frame,
	// after it moved while the system was not enabled and after a jump.
	void TestParticleEmitterPath(RHI::Device& device)
	{
		// Several particles in each frame, which stay where they spawn.
		constexpr std::string_view c_effect = R"({
  "format": "CustomEngine.ParticleEffect", "version": 1, "maxParticles": 50,
  "emitter": { "shape": "point" }, "rate": 270, "bursts": [], "duration": 2, "loop": true,
  "lifetime": [1, 1], "speed": [0, 0], "gravity": 0,
  "colorOverLife": { "interpolation": "linear", "times": [0], "values": [[1, 1, 1, 1]] },
  "sizeOverLife": { "interpolation": "linear", "times": [0], "values": [0.1] },
  "blend": "translucent", "texture": "Particles/White.png", "sheet": { "columns": 1, "rows": 1, "animation": "off" },
  "collision": { "enabled": false }, "depthFade": { "enabled": false }, "castShadows": false
})";
		const TemporaryAssets assets;
		std::filesystem::create_directories(assets.root / "Particles");
		assets.WriteText("Particles/Save.json", c_effect);
		assets.Write("Particles/White.png", Sprites::EncodeOpaquePng({ 2, 2, std::vector<std::byte>(16, std::byte{ 255 }) }));
		ParticleWorld scene(device, assets.root);
		Scene::GameObject& gameObject = *scene.level->GetGameObjects()[1];
		Particles::ParticleSystem& system = *gameObject.GetComponent<Particles::ParticleSystem>();

		// Runs a frame with the game object at the position, and whether its particles spawned along the move to there.
		const auto spawnsAlong = [&](const Math::Vector3& position, const Math::Vector3& move)
		{
			gameObject.transform.position = position;
			scene.Run(1);
			const std::vector<std::byte> bytes = scene.Read().at(system.GetInstance());
			std::vector<GpuParticle> particles(bytes.size() / sizeof(GpuParticle));
			std::memcpy(particles.data(), bytes.data(), particles.size() * sizeof(GpuParticle));
			const Particles::SpawnStep& spawn = system.GetSpawn();
			bool along = spawn.count > 1;
			for (uint32_t i = 0; along && i < spawn.count; i++)
			{
				along = Near(particles.at((spawn.first + i) % particles.size()).position, AlongPath(position, move, i, spawn.count));
			}
			return along;
		};
		constexpr Math::Vector3 c_none = { 0.0f, 0.0f, 0.0f };
		constexpr Math::Vector3 c_move = { 0.5f, 0.25f, -0.5f };	// In a frame, below Particles::c_maxEmitterSpeed.
		constexpr Math::Vector3 c_jump = { 10.0f, 0.0f, 0.0f };		// Above it.
		Math::Vector3 position = { 0.5f, 0.0f, 0.0f };
		Check(spawnsAlong(position, c_none), "the particles of the first frame spawn where the game object is");
		position = position + c_move;
		Check(spawnsAlong(position, c_move), "the particles of a frame spawn along the way of the game object");
		Check(spawnsAlong(position, c_none), "the particles of a game object that stays spawn where it is");

		system.enabled = false;
		scene.Run(1);
		position = position + c_move;
		system.enabled = true;
		Check(spawnsAlong(position, c_none), "the particles do not spawn along the way that the game object took while the system was not enabled");

		position = position + c_jump;
		Check(spawnsAlong(position, c_none), "the particles do not spawn along a jump of the game object");
		position = position + c_move;
		Check(spawnsAlong(position, c_move), "after a jump the particles spawn along the way again");
	}

	// Saving and loading a world gives back the particles of its systems on the GPU, which then move as they would have moved,
	// bit for bit, in the world that saved and in another one.
	void TestParticleSaveLoad(RHI::Device& device)
	{
		const std::filesystem::path assetRoot = std::filesystem::temp_directory_path() / std::format("RHID3D12Tests-{}", GetCurrentProcessId());
		std::filesystem::create_directories(assetRoot / "Particles");
		std::ofstream(assetRoot / "Particles" / "Save.json", std::ios::binary) << c_saveEffect;
		const std::vector<std::byte> png = Sprites::EncodeOpaquePng({ 2, 2, std::vector<std::byte>(16, std::byte{ 255 }) });
		std::ofstream(assetRoot / "Particles" / "White.png", std::ios::binary).write(reinterpret_cast<const char*>(png.data()),
			static_cast<std::streamsize>(png.size()));

		constexpr int c_framesBefore = 30;
		constexpr int c_framesAfter = 20;
		constexpr size_t c_poolBytes = 50 * Particles::c_gpuParticleBytes;
		{
			ParticleWorld saved(device, assetRoot);
			saved.Run(c_framesBefore);
			const Json::Value snapshot = Scene::WorldSnapshot::SaveValue(saved.world);
			const Particles::GpuParticleBytes atSave = saved.Read();
			Check(atSave.size() == 1 && atSave.begin()->second.size() == c_poolBytes &&
				std::ranges::any_of(atSave.begin()->second, [](std::byte b) { return b != std::byte{ 0 }; }), "the pool of the system is read back with particles");
			const Json::Value* const particles = snapshot.Find("modules")->Find("particles")->Find("gpuParticles");
			Check(particles != nullptr && particles->AsArray()->size() == 1, "the snapshot holds the particles of the system");

			saved.Run(c_framesAfter);
			const Particles::GpuParticleBytes expected = saved.Read();
			Check(expected != atSave, "the particles moved after the save");

			Scene::WorldSnapshot::LoadValue(saved.world, snapshot, "Particle snapshot");
			Check(saved.Read() == atSave, "a load gives the particles of the snapshot before a frame moves them");
			saved.Run(c_framesAfter);
			Check(saved.Read() == expected, "after a load into the same world the particles move as after the save, bit for bit");

			ParticleWorld other(device, assetRoot);
			other.Run(1);
			Scene::WorldSnapshot::LoadValue(other.world, snapshot, "Particle snapshot");
			other.Run(c_framesAfter);
			Check(other.Read() == expected, "after a load into another world the particles move as after the save, bit for bit");
		}

		const std::shared_ptr<const Particles::ParticleEffect> effect = Particles::ParticleEffect::Load(c_saveEffect, "Test effect");
		CheckThrows<std::invalid_argument>([&] { CustomEngine::ParticleInstance(device, effect, "Test", std::vector<std::byte>(c_poolBytes - 1)); },
			"particles of another size than the pool are rejected");
		std::filesystem::remove_all(assetRoot);
	}
}

int main()
{
	if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE)))
	{
		std::printf("FAILED: COM cannot be initialized for WIC.\n");
		return 1;
	}
	try
	{
		TestIndexAllocator();
#if defined(_DEBUG)
		TestValidationMessageFunction();
#endif
		TestGpuFrameTime();
		TestPresent();

		const std::unique_ptr<RHI::Device> device = RHI::CreateD3D12Device(nullptr);
		TestAdapterName(*device);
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
		TestTextureArrayArguments(*device);
		TestTextureArrayContents(*device);
		TestTextureArraySampling(*device);
		TestCompressedTextures(*device);
		TestWrapSamplers(*device);
		TestAnisotropy(*device);
		TestComputeArguments(*device);
		TestComputeWrite(*device);
		TestDispatchBarriers(*device);
		TestComputeToMesh(*device);
		TestDispatchMeshIndirect(*device);
		TestTaskShader(*device);
		TestReadbackBuffer(*device);
		TestDepthRead(*device);
		TestMultisampleArguments(*device);
		TestRenderTexture(*device, 1);
		TestRenderTexture(*device, RHI::c_multisampleCount);
		TestComputeReadsRenderTexture(*device, 1);
		TestComputeReadsRenderTexture(*device, RHI::c_multisampleCount);
		TestShaderReadArguments(*device);
		TestMultisampledEdges(*device, 1);
		TestMultisampledEdges(*device, RHI::c_multisampleCount);
		TestMultisampledDepthRead(*device);
		TestRenderingScope(*device);
		TestReadBack(*device);
		TestPipelines(*device);
		{
			const CustomEngine::ParticlePipelines particlePipelines = CreateParticlePipelines(*device);
			TestParticleSimulation(*device, particlePipelines);
			TestParticleSpawnPath(*device, particlePipelines);
			TestParticleRandomRanges(*device, particlePipelines);
			TestParticleSort(*device, particlePipelines);
			TestParticleDraw(*device, particlePipelines, false);
			TestParticleDraw(*device, particlePipelines, true);
			TestParticleCollision(*device, particlePipelines);
			TestParticleMeshCollision(*device, particlePipelines);
			TestParticleDepthFade(*device, particlePipelines);
			TestParticleShadow(*device, particlePipelines, false);
			TestParticleShadow(*device, particlePipelines, true);
		}
		{
			CustomEngine::WorldRenderer renderer(*device, c_testTargetFormat, 1, {}, {});
			renderer.SetOutputSize(c_worldImageSize, c_worldImageSize, c_worldImageSize, c_worldImageSize);
			TestRendererCulling(*device, renderer);
			TestRendererShadowCulling(*device, renderer);
			TestAddedTexture(*device, renderer);
		}
		TestInstanceCulling(*device);
		TestInstancedMeshes(*device, 1);
		TestInstancedMeshes(*device, RHI::c_multisampleCount);
		TestInstancedCubes(*device);
		TestInstancedCubeOrder(*device);
		TestInstancedMeshlets(*device);
		TestMeshletCulling(*device, 1);
		TestMeshletCulling(*device, RHI::c_multisampleCount);
		TestMeshletShadowCulling(*device, 1);
		TestMeshletShadowCulling(*device, RHI::c_multisampleCount);
		TestManyMeshlets(*device);
		TestMeshInstancesPicture(*device, 1);
		TestMeshInstancesPicture(*device, RHI::c_multisampleCount);
		TestMeshInstancesErrors(*device);
		TestSkinnedMeshCastShadows(*device, 1);
		TestSkinnedMeshCastShadows(*device, RHI::c_multisampleCount);
		TestEmissiveProperty(*device, 1);
		TestEmissiveProperty(*device, RHI::c_multisampleCount);
		TestWorldSpriteValues(*device, 1);
		TestWorldSpriteValues(*device, RHI::c_multisampleCount);
		TestTranslucentSpriteOrder(*device);
		TestBillboardSprites(*device);
		TestSpriteShadows(*device);
		TestSpotShadows(*device, {});
		TestSpotShadows(*device, { .spot = 20, .shadowSpot = 20 });
		TestSpotShadows(*device, { .spot = 3, .shadowSpot = 3 });
		TestLightLimitChanges(*device);
		TestSpriteCounts(*device);
		TestMeshTextures(*device);
		TestSheetSlices(*device);
		TestSheetSprites(*device);
		TestSheetSpriteShadow(*device);
		TestMultisampledWorld(*device);
		TestPostProcess(*device, 1);
		TestPostProcess(*device, RHI::c_multisampleCount);
		TestAmbientOcclusion(*device, 1);
		TestAmbientOcclusion(*device, RHI::c_multisampleCount);
		TestDepthOfField(*device, 1);
		TestDepthOfField(*device, RHI::c_multisampleCount);
		TestBloom(*device, 1);
		TestBloom(*device, RHI::c_multisampleCount);
		TestAutoExposure(*device, 1);
		TestAutoExposure(*device, RHI::c_multisampleCount);
		TestSheetErrors(*device);
		TestParticleSheetTexture(*device);
		TestPreloadLevels(*device);
		TestPreloadMissing(*device);
		TestMultisampledParticleFade(*device);
		TestParticleSaveLoad(*device);
		TestEnabledPicture(*device);
		TestEnabledParticles(*device);
		TestParticleEmitterPath(*device);

		Check(!device->IsLost(), "the device is not lost");
#if defined(_DEBUG)
		device->WaitForGpu();
		for (const std::string& message : device->GetValidationMessages())
		{
			Check(false, message.c_str());
		}
#endif
		TestReadbackAfterRemoval(*device);
	}
	catch (const std::exception& exception)
	{
		std::printf("FAILED with an exception: %s\n", exception.what());
		return 1;
	}

	std::printf("%d checks, %d failed\n", g_checks, g_failures);
	return g_failures == 0 ? 0 : 1;
}
