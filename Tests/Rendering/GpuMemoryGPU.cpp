#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "FailingDevice.h"
#include "GPUFixture.h"

#include <Suevite/Asset/AssetManager.h>
#include <Suevite/Asset/ImageUtils.h>
#include <Suevite/Project/Project.h>
#include <Suevite/Renderer/GpuMemory.h>
#include <Suevite/Renderer/SceneRenderer.h>
#include <Suevite/Scene/Entity.h>
#include <Suevite/Scene/Scene.h>

#include "../Source/TestUtils.h"

#include <glm/gtc/matrix_transform.hpp>

#include <cstring>
#include <optional>
#include <string>
#include <vector>

using namespace Suevite;

namespace {

	constexpr uint32_t TextureSize = 64;

	nvrhi::TextureDesc TextureDescription(uint32_t size = TextureSize)
	{
		nvrhi::TextureDesc desc;
		desc.width = size;
		desc.height = size;
		desc.format = nvrhi::Format::RGBA8_UNORM;
		desc.debugName = "GpuMemoryTest";
		desc.initialState = nvrhi::ResourceStates::ShaderResource;
		desc.keepInitialState = true;
		return desc;
	}

	nvrhi::BufferDesc BufferDescription(uint64_t size)
	{
		nvrhi::BufferDesc desc;
		desc.byteSize = size;
		desc.isVertexBuffer = true;
		desc.debugName = "GpuMemoryTest";
		desc.initialState = nvrhi::ResourceStates::VertexBuffer;
		desc.keepInitialState = true;
		return desc;
	}

	struct Filled
	{
		nvrhi::TextureHandle Texture;
		nvrhi::BufferHandle Buffer;
		uint32_t Value = 0;
	};

	Filled Fill(GpuMemory& memory, nvrhi::ICommandList* commands, uint32_t value)
	{
		const Filled filled{ memory.CreateTexture(TextureDescription()), memory.CreateBuffer(BufferDescription(4096 + value % 7 * 1000)), value };
		REQUIRE(filled.Texture);
		REQUIRE(filled.Buffer);
		const std::vector<uint32_t> texels(size_t{ TextureSize } * TextureSize, value);
		commands->writeTexture(filled.Texture, 0, 0, texels.data(), TextureSize * sizeof(uint32_t));
		const std::vector<uint32_t> words(static_cast<size_t>(filled.Buffer->getDesc().byteSize) / sizeof(uint32_t), ~value);
		commands->writeBuffer(filled.Buffer, words.data(), words.size() * sizeof(uint32_t));
		return filled;
	}

	// Every texel and word still holds what was written: no two resources share memory.
	bool HoldsItsValue(nvrhi::IDevice* device, const Filled& filled)
	{
		nvrhi::TextureDesc stagingDesc = TextureDescription();
		stagingDesc.initialState = nvrhi::ResourceStates::CopyDest;
		const auto texture = device->createStagingTexture(stagingDesc, nvrhi::CpuAccessMode::Read);
		nvrhi::BufferDesc bufferDesc;
		bufferDesc.byteSize = filled.Buffer->getDesc().byteSize;
		bufferDesc.cpuAccess = nvrhi::CpuAccessMode::Read;
		const auto buffer = device->createBuffer(bufferDesc);
		REQUIRE(texture);
		REQUIRE(buffer);
		const auto commands = device->createCommandList();
		commands->open();
		commands->copyTexture(texture, nvrhi::TextureSlice(), filled.Texture, nvrhi::TextureSlice());
		commands->copyBuffer(buffer, 0, filled.Buffer, 0, bufferDesc.byteSize);
		commands->close();
		device->executeCommandList(commands);
		device->waitForIdle();

		bool holds = true;
		size_t rowPitch = 0;
		const auto* rows = static_cast<const uint8_t*>(device->mapStagingTexture(texture, nvrhi::TextureSlice(), nvrhi::CpuAccessMode::Read, &rowPitch));
		REQUIRE(rows);
		for (uint32_t y = 0; y < TextureSize; y++)
			for (uint32_t x = 0; x < TextureSize; x++)
			{
				uint32_t texel = 0;
				std::memcpy(&texel, rows + y * rowPitch + x * sizeof(texel), sizeof(texel));
				holds &= texel == filled.Value;
			}
		device->unmapStagingTexture(texture);
		const auto* words = static_cast<const uint32_t*>(device->mapBuffer(buffer, nvrhi::CpuAccessMode::Read));
		REQUIRE(words);
		for (size_t i = 0; i < bufferDesc.byteSize / sizeof(uint32_t); i++)
			holds &= words[i] == ~filled.Value;
		device->unmapBuffer(buffer);
		return holds;
	}

	void Submit(GraphicsDevice& graphics, nvrhi::ICommandList* commands)
	{
		commands->close();
		graphics.GetDevice()->executeCommandList(commands);
		graphics.WaitIdle();
		graphics.GetDevice()->runGarbageCollection();
	}

	// A budget the test decides, for rules a real driver cannot be made to show.
	class FakeSource final : public GpuMemorySource
	{
	public:
		bool CanShareHeap(nvrhi::ITexture*) const override { return Shares; }
		bool CanShareHeap(nvrhi::IBuffer*) const override { return Shares; }
		std::optional<GpuMemoryBudget> QueryBudget() const override { return Budget; }

		bool Shares = false;
		std::optional<GpuMemoryBudget> Budget;
	};

}

TEST_CASE("Small resources share heaps, keep their contents and give their memory back")
{
	auto graphics = CreateTestGraphics();
	GpuMemory& memory = graphics->GetMemory();
	const auto commands = graphics->GetDevice()->createCommandList();
	std::vector<Filled> resources;
	resources.reserve(200);
	commands->open();
	for (uint32_t i = 0; i < 200; i++)
		resources.push_back(Fill(memory, commands, 0x01010101u * i));
	Submit(*graphics, commands);
	memory.Collect();
	auto statistics = memory.GetStatistics();
	CHECK(statistics.SharedResources + statistics.DedicatedResources == 400);
	// A driver may want some of them on their own, but none this small in practice.
	CHECK(statistics.SharedResources == 400);
	CHECK(statistics.Heaps == 2);
	CHECK(statistics.SharedBytes >= uint64_t{ 200 } * (TextureSize * TextureSize * 4 + 4096));
	CHECK(statistics.HeapBytes >= statistics.SharedBytes);

	// Fill the holes that every other one leaves with something new.
	for (size_t i = 0; i < resources.size(); i += 2)
		resources[i] = {};
	memory.Collect();
	CHECK(memory.GetStatistics().SharedResources == 200);
	commands->open();
	for (size_t i = 0; i < resources.size(); i += 2)
		resources[i] = Fill(memory, commands, 0x80000000u + static_cast<uint32_t>(i));
	Submit(*graphics, commands);
	CHECK(memory.GetStatistics().Heaps == 2);
	for (const Filled& filled : resources)
		REQUIRE(HoldsItsValue(graphics->GetDevice(), filled));

	resources.clear();
	graphics->WaitIdle();
	graphics->GetDevice()->runGarbageCollection();
	memory.Collect();
	statistics = memory.GetStatistics();
	CHECK(statistics.SharedResources == 0);
	CHECK(statistics.SharedBytes == 0);
	CHECK(statistics.Heaps == 2); // One spare of each kind.
	CHECK(statistics.HeapBytes == 2 * GpuMemory::SmallestHeap);
	CHECK(graphics->GetValidationErrorCount() == 0);
}

TEST_CASE("Memory the GPU may still read is not reused")
{
	auto graphics = CreateTestGraphics();
	GpuMemory& memory = graphics->GetMemory();
	const auto commands = graphics->GetDevice()->createCommandList();
	commands->open();
	{
		const Filled filled = Fill(memory, commands, 7);
	}
	// Recorded, not even submitted: the owner is gone, and the command list still needs both.
	memory.Collect();
	CHECK(memory.GetStatistics().SharedResources == 2);
	Submit(*graphics, commands);
	memory.Collect();
	CHECK(memory.GetStatistics().SharedResources == 0);
	CHECK(graphics->GetValidationErrorCount() == 0);
}

TEST_CASE("Heaps grow, and all but a small spare go back to the driver")
{
	auto graphics = CreateTestGraphics();
	GpuMemory& memory = graphics->GetMemory();
	std::vector<nvrhi::BufferHandle> buffers;
	buffers.reserve(40);
	for (uint32_t i = 0; i < 40; i++)
		buffers.push_back(memory.CreateBuffer(BufferDescription(4ull << 20)));
	auto statistics = memory.GetStatistics();
	CHECK(statistics.SharedResources == 40);
	CHECK(statistics.Heaps == 4); // 16 + 32 + 64 + 128 MiB.
	CHECK(statistics.HeapBytes == 240ull << 20);
	buffers.clear();
	memory.Collect();
	statistics = memory.GetStatistics();
	CHECK(statistics.Heaps == 1);
	CHECK(statistics.HeapBytes == GpuMemory::SmallestHeap);
	CHECK(graphics->GetValidationErrorCount() == 0);
}

TEST_CASE("Large resources, and ones that cannot share, get their own allocation")
{
	auto graphics = CreateTestGraphics();
	GpuMemory& memory = graphics->GetMemory();
	auto large = memory.CreateTexture(TextureDescription(2048));
	auto largeBuffer = memory.CreateBuffer(BufferDescription(GpuMemory::DedicatedSize));
	REQUIRE(large);
	REQUIRE(largeBuffer);
	CHECK_FALSE(large->getDesc().isVirtual);
	auto statistics = memory.GetStatistics();
	CHECK(statistics.DedicatedResources == 2);
	CHECK(statistics.DedicatedBytes >= 2 * GpuMemory::DedicatedSize);
	CHECK(statistics.Heaps == 0);
	large = nullptr;
	largeBuffer = nullptr;
	memory.Collect();
	CHECK(memory.GetStatistics().DedicatedBytes == 0);

	auto source = CreateScope<FakeSource>();
	FakeSource& fake = *source;
	nvrhi::RefCountPtr<Tests::FailingDevice> device = nvrhi::RefCountPtr<Tests::FailingDevice>::Create(new Tests::FailingDevice(graphics->GetDevice()));
	GpuMemory other(device, std::move(source));
	const auto unshared = other.CreateTexture(TextureDescription());
	REQUIRE(unshared);
	CHECK(other.GetStatistics().DedicatedResources == 1);
	CHECK(other.GetStatistics().Heaps == 0);

	// Without memory for a heap each resource still gets its own, and heaps are not asked for again and again.
	fake.Shares = true;
	device->FailHeaps(true);
	auto first = other.CreateTexture(TextureDescription());
	const auto second = other.CreateTexture(TextureDescription());
	REQUIRE(first);
	REQUIRE(second);
	CHECK(device->GetFailureCount() == 1);
	CHECK(other.GetStatistics().DedicatedResources == 3);
	// Until something is freed.
	device->FailHeaps(false);
	first = nullptr;
	other.Collect();
	const auto third = other.CreateTexture(TextureDescription());
	REQUIRE(third);
	CHECK(other.GetStatistics().SharedResources == 1);
	CHECK(graphics->GetValidationErrorCount() == 0);
}

TEST_CASE("The excess follows the limit, or else the driver's budget")
{
	auto graphics = CreateTestGraphics();
	auto source = CreateScope<FakeSource>();
	FakeSource& fake = *source;
	fake.Shares = true;
	GpuMemory memory(graphics->GetDevice(), std::move(source));
	const auto buffer = memory.CreateBuffer(BufferDescription(1 << 20));
	REQUIRE(buffer);
	const uint64_t held = memory.GetStatistics().SharedBytes;
	CHECK(memory.GetExcess() == 0); // The driver says nothing, and there is no limit.
	memory.SetLimit(held);
	CHECK(memory.GetExcess() == 0);
	memory.SetLimit(held - 1000);
	CHECK(memory.GetExcess() == 1000);

	memory.SetLimit(0);
	const uint64_t heapFree = GpuMemory::SmallestHeap - held;
	fake.Budget = GpuMemoryBudget{ 900 + heapFree, 1000 };
	CHECK(memory.GetExcess() == 0); // What is free inside the heaps is no excess.
	fake.Budget = GpuMemoryBudget{ 950 + heapFree, 1000 };
	CHECK(memory.GetExcess() == 50);
	fake.Budget = GpuMemoryBudget{ 1ull << 40, 1000 };
	CHECK(memory.GetExcess() == held); // No more than there is to evict.
	fake.Budget = GpuMemoryBudget{ 1ull << 40, 0 };
	CHECK(memory.GetExcess() == 0);
}

TEST_CASE("The renderer evicts idle textures past the budget and uploads them again when needed")
{
	SueviteTest::TempProject temp("GpuMemoryEviction");
	const auto writeTexture = [&](const std::string& name, uint8_t red) {
		constexpr uint32_t Size = 512;
		std::vector<uint8_t> pixels(size_t{ Size } * Size * 4, 255);
		for (size_t i = 0; i < pixels.size(); i += 4)
		{
			pixels[i] = red;
			pixels[i + 1] = static_cast<uint8_t>(i / 4 % 255);
		}
		std::string error;
		REQUIRE_MESSAGE(WritePng(temp.GetDirectory() / "Assets" / name, pixels, Size, Size, error), error);
	};
	writeTexture("A.png", 255);
	writeTexture("B.png", 40);

	auto graphics = CreateTestGraphics();
	GpuMemory& memory = graphics->GetMemory();
	{
		SceneRenderer renderer(graphics->GetDevice(), SceneRendererSpecification{ .Memory = &memory });
		REQUIRE(renderer.Initialize());
		renderer.SetViewportSize(64, 64);
		Scene scene;
		scene.GetRendererSettings().AmbientColor = glm::vec3(1);
		Entity cube = scene.CreateEntity("Cube");
		cube.GetTransform().Translation = { 0, 0, -2 };
		cube.AddComponent<MeshComponent>().Mesh = "builtin://Cube";
		auto& material = cube.AddComponent<MaterialComponent>();
		RenderCamera camera;
		camera.Near = 0.1f;
		camera.Far = 10.0f;
		camera.Projection = glm::perspective(glm::radians(60.0f), 1.0f, camera.Near, camera.Far);
		const auto frames = [&](uint64_t count) {
			for (uint64_t i = 0; i < count; i++)
			{
				REQUIRE(graphics->BeginFrame());
				renderer.Render(scene, camera, 0.0f);
				REQUIRE_FALSE(renderer.GetStatistics().Failed);
				graphics->Present();
			}
		};
		const auto picture = [&] {
			std::vector<uint8_t> pixels;
			uint32_t width = 0;
			uint32_t height = 0;
			REQUIRE(renderer.ReadOutputPixels(pixels, width, height));
			return pixels;
		};
		constexpr uint64_t LongEnough = RenderResources::IdleFrames + 20;

		material.AlbedoMap = "Assets/A.png";
		frames(2);
		const auto withA = picture();
		material.AlbedoMap = "Assets/B.png";
		frames(LongEnough);
		const auto withB = picture();
		CHECK((withA != withB));
		// Both fit, so the idle one stays.
		CHECK(memory.GetStatistics().EvictedResources == 0);
		const uint64_t both = memory.GetStatistics().SharedBytes;
		REQUIRE(both > 2ull * 512 * 512 * 4);

		const uint64_t before = Log::GetHistory().GetTotalCount();
		// Room for one of the two (1.3 MiB each with mips).
		Project::GetActive()->GetConfig().Graphics.GpuMemoryBudget = 2;
		frames(20);
		CHECK(memory.GetStatistics().LimitBytes == 2ull << 20);
		CHECK(memory.GetStatistics().EvictedResources == 1);
		CHECK(memory.GetStatistics().SharedBytes < both - 512ull * 512 * 4);
		CHECK((picture() == withB));
		material.AlbedoMap = "Assets/A.png";
		frames(2);
		CHECK((picture() == withA));
		// A frame of B now and then keeps it, although the budget is exceeded.
		for (int i = 0; i < 6; i++)
		{
			material.AlbedoMap = i % 2 == 0 ? "Assets/B.png" : "Assets/A.png";
			frames(RenderResources::IdleFrames / 2);
		}
		CHECK(memory.GetStatistics().EvictedResources == 1);

		// Nothing in use is ever given up, however small the budget. All of it one episode, reported once.
		Project::GetActive()->GetConfig().Graphics.GpuMemoryBudget = 1;
		frames(4 * LongEnough);
		CHECK((picture() == withA));
		size_t reports = 0;
		uint64_t next = 0;
		for (const auto& message : Log::GetHistory().GetMessagesSince(before, next))
			reports += message.Text.find("over its budget") != std::string::npos;
		CHECK(reports == 1);
	}
	graphics->WaitIdle();
	CHECK(graphics->GetValidationErrorCount() == 0);
	AssetManager::Clear();
	Project::SetActive(nullptr);
}
