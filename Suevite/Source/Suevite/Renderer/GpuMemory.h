#pragma once

#include "Suevite/Core/Base.h"
#include "Suevite/Core/RangeAllocator.h"

#include <nlohmann/json_fwd.hpp>
#include <nvrhi/nvrhi.h>

#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace Suevite {

	// What the driver reports for the GPU's own memory: this process's use of it, everything included, and how much it can
	// use before it slows down or fails, which moves with what other programs do.
	struct GpuMemoryBudget
	{
		uint64_t UsageBytes = 0;
		uint64_t BudgetBytes = 0;
	};

	// The questions about memory that nvrhi does not answer; GraphicsDevice asks Vulkan.
	class GpuMemorySource
	{
	public:
		virtual ~GpuMemorySource() = default;
		// Whether a resource without memory may be placed in an nvrhi device-local heap: its memory type is allowed for it, and
		// the driver does not want it in an allocation of its own.
		virtual bool CanShareHeap(nvrhi::ITexture* texture) const = 0;
		virtual bool CanShareHeap(nvrhi::IBuffer* buffer) const = 0;
		// nullopt when the driver does not say.
		virtual std::optional<GpuMemoryBudget> QueryBudget() const = 0;
	};

	struct GpuMemoryStatistics
	{
		// Meshes and textures made through GpuMemory and not yet destroyed, and the bytes they take, by where they live.
		uint32_t SharedResources = 0;
		uint64_t SharedBytes = 0;
		uint32_t DedicatedResources = 0;
		uint64_t DedicatedBytes = 0;
		// The heaps that shared resources live in, and their whole size.
		uint32_t Heaps = 0;
		uint64_t HeapBytes = 0;
		// What the resources may take together (GraphicsSettings::GpuMemoryBudget); 0 follows the driver's budget.
		uint64_t LimitBytes = 0;
		uint64_t EvictedResources = 0; // Since the device started.
		std::optional<GpuMemoryBudget> Driver;
	};
	nlohmann::json ToJson(const GpuMemoryStatistics& statistics);

	// Which resources to give up to free `bytes`: those unused for more than `idleFrames`, least recently used first and, among
	// equals, the largest. Fewer than asked for when too little is idle: what a view uses is never chosen.
	struct EvictionCandidate
	{
		uint64_t LastUsed = 0;
		uint64_t Bytes = 0;
	};
	std::vector<uint32_t> SelectEvictions(std::span<const EvictionCandidate> candidates, uint64_t frame, uint64_t idleFrames, uint64_t bytes);

	// Memory for the resources a game has many of, its meshes and textures: they share large heaps rather than taking one
	// driver allocation each, which is slow and which drivers limit in number (4,096 on many). It also knows how much is in
	// use and allowed, so their owner can evict.
	//
	// Handles are ordinary nvrhi handles: releasing one is all an owner does. GpuMemory keeps a reference of its own, and once
	// that is the last (nvrhi holds one for every command list the GPU has not finished), Collect reuses the range. Main
	// thread only; one per device, which it must not outlive.
	class GpuMemory
	{
	public:
		GpuMemory(nvrhi::IDevice* device, Scope<GpuMemorySource> source);
		~GpuMemory();

		GpuMemory(const GpuMemory&) = delete;
		GpuMemory& operator=(const GpuMemory&) = delete;

		// Like the device's own functions, null on failure. Resources that are large, that the driver wants on their own, or that
		// no heap could be made for get an allocation of their own.
		nvrhi::TextureHandle CreateTexture(const nvrhi::TextureDesc& desc);
		nvrhi::BufferHandle CreateBuffer(const nvrhi::BufferDesc& desc);

		// Reclaims what nobody uses anymore, and gives empty heaps back to the driver, all but one of each kind. GraphicsDevice
		// calls it every frame, after nvrhi let go of what the GPU finished.
		void Collect();

		// 0 follows the driver.
		void SetLimit(uint64_t bytes) { m_LimitBytes = bytes; }
		// How many bytes must go to be back within the limit, or within DriverShare of the driver's budget without one. 0 when
		// all is well, or nobody knows.
		uint64_t GetExcess() const;
		void CountEvictions(uint32_t count) { m_Evicted += count; }

		GpuMemoryStatistics GetStatistics() const;

		static constexpr uint64_t SmallestHeap = 16ull << 20;
		static constexpr uint64_t LargestHeap = 128ull << 20;
		// From here on a resource gets its own allocation: a few of them would leave most of a heap unusable.
		static constexpr uint64_t DedicatedSize = 16ull << 20;
		// Render targets, swapchain images and other programs need some of the budget between two looks at it.
		static constexpr double DriverShare = 0.9;

	private:
		struct Heap
		{
			nvrhi::HeapHandle Handle;
			RangeAllocator Ranges;
		};
		// Textures and buffers never share a heap: Vulkan wants a gap between them (bufferImageGranularity).
		struct Pool
		{
			const char* Name;
			std::vector<Scope<Heap>> Heaps;
			bool Failed = false; // Creating a heap failed; no more are tried until something is freed.
		};
		struct Record
		{
			nvrhi::ResourceHandle Resource;
			Heap* Owner = nullptr; // Null for a resource with its own allocation.
			uint64_t Offset = 0;
			uint64_t Size = 0;
		};
		struct Placement
		{
			Heap* Owner = nullptr;
			uint64_t Offset = 0;
		};
		std::optional<Placement> Place(Pool& pool, const nvrhi::MemoryRequirements& requirements);
		void Track(nvrhi::IResource* resource, Heap* owner, uint64_t offset, uint64_t size);

	private:
		nvrhi::IDevice* m_Device = nullptr;
		Scope<GpuMemorySource> m_Source;
		Pool m_Textures{ "Textures", {}, false };
		Pool m_Buffers{ "Buffers", {}, false };
		std::vector<Record> m_Records;
		uint64_t m_LimitBytes = 0;
		uint64_t m_Evicted = 0;
	};

}
