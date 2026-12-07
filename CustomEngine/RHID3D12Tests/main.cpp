// Tests the Direct3D 12 backend without a window. Needs a GPU that the backend supports.
// Prints every failed check and returns 1 if there is one.

#include "..\RHID3D12\BindlessIndexAllocator.h"
#include "..\RHID3D12\CreateD3D12Device.h"

#include <algorithm>
#include <array>
#include <cstdio>
#include <exception>
#include <set>
#include <source_location>
#include <stdexcept>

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
		CheckThrows<std::invalid_argument>([&] { device.CreatePerFrameBuffer(RHI::c_maxBufferStride + 4, "Test"); },
			"a per-frame buffer above the limit throws");
		Check(device.CreateBuffer(bytes.first(RHI::c_maxBufferStride), RHI::c_maxBufferStride, "Test") != nullptr, "the largest stride works");

		const std::unique_ptr<RHI::PerFrameBuffer> perFrame = device.CreatePerFrameBuffer(16, "Test per-frame buffer");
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
		const std::unique_ptr<RHI::PerFrameBuffer> buffer = device.CreatePerFrameBuffer(16, "Test per-frame buffer");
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
		TestDeferredRelease(*device);
		TestIndicesDoNotGrow(*device);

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
