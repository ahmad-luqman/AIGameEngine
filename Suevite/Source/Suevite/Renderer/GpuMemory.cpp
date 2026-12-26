#include "Suevite/Renderer/GpuMemory.h"

#include "Suevite/Core/Assert.h"
#include "Suevite/Core/Log.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <tuple>
#include <utility>

namespace Suevite {

	nlohmann::json ToJson(const GpuMemoryStatistics& statistics)
	{
		nlohmann::json driver;
		if (statistics.Driver)
			driver = { { "usageBytes", statistics.Driver->UsageBytes }, { "budgetBytes", statistics.Driver->BudgetBytes } };
		return {
			{ "sharedResources", statistics.SharedResources },
			{ "sharedBytes", statistics.SharedBytes },
			{ "dedicatedResources", statistics.DedicatedResources },
			{ "dedicatedBytes", statistics.DedicatedBytes },
			{ "heaps", statistics.Heaps },
			{ "heapBytes", statistics.HeapBytes },
			{ "limitBytes", statistics.LimitBytes },
			{ "evictedResources", statistics.EvictedResources },
			{ "driver", std::move(driver) },
		};
	}

	std::vector<uint32_t> SelectEvictions(std::span<const EvictionCandidate> candidates, uint64_t frame, uint64_t idleFrames, uint64_t bytes)
	{
		std::vector<uint32_t> idle;
		for (uint32_t i = 0; i < candidates.size(); i++)
			if (candidates[i].LastUsed + idleFrames < frame)
				idle.push_back(i);
		std::ranges::sort(idle, {}, [&](uint32_t index) {
			return std::make_tuple(candidates[index].LastUsed, ~candidates[index].Bytes, index);
		});
		size_t count = 0;
		for (uint64_t freed = 0; count < idle.size() && freed < bytes; count++)
			freed += candidates[idle[count]].Bytes;
		idle.resize(count);
		return idle;
	}

	GpuMemory::GpuMemory(nvrhi::IDevice* device, Scope<GpuMemorySource> source)
		: m_Device(device)
		, m_Source(std::move(source))
	{
		SV_CORE_ASSERT(m_Device && m_Source, "GpuMemory needs a device and its memory source");
	}

	GpuMemory::~GpuMemory() = default;

	std::optional<GpuMemory::Placement> GpuMemory::Place(Pool& pool, const nvrhi::MemoryRequirements& requirements)
	{
		for (const auto& heap : pool.Heaps)
			if (const auto offset = heap->Ranges.Allocate(requirements.size, requirements.alignment))
				return Placement{ heap.get(), *offset };
		if (pool.Failed)
			return std::nullopt;

		// Small games stay small; a large one soon gets few, large heaps.
		uint64_t capacity = SmallestHeap;
		for (size_t i = 0; i < pool.Heaps.size() && capacity < LargestHeap; i++)
			capacity *= 2;
		nvrhi::HeapDesc desc;
		desc.capacity = capacity;
		desc.type = nvrhi::HeapType::DeviceLocal;
		desc.debugName = pool.Name;
		nvrhi::HeapHandle handle = m_Device->createHeap(desc);
		if (!handle)
		{
			SV_CORE_WARN("GpuMemory: no memory for another {} MiB heap; new resources get their own allocations", capacity >> 20);
			pool.Failed = true;
			return std::nullopt;
		}
		pool.Heaps.push_back(CreateScope<Heap>(Heap{ std::move(handle), RangeAllocator(capacity) }));
		Heap* heap = pool.Heaps.back().get();
		const auto offset = heap->Ranges.Allocate(requirements.size, requirements.alignment);
		return offset ? std::optional(Placement{ heap, *offset }) : std::nullopt;
	}

	void GpuMemory::Track(nvrhi::IResource* resource, Heap* owner, uint64_t offset, uint64_t size)
	{
		m_Records.push_back({ resource, owner, offset, size });
	}

	nvrhi::TextureHandle GpuMemory::CreateTexture(const nvrhi::TextureDesc& desc)
	{
		// Vulkan only says what a texture needs once it exists, so it is made without memory first.
		nvrhi::TextureDesc sharedDesc = desc;
		sharedDesc.isVirtual = true;
		if (const nvrhi::TextureHandle texture = m_Device->createTexture(sharedDesc))
		{
			const nvrhi::MemoryRequirements requirements = m_Device->getTextureMemoryRequirements(texture);
			if (requirements.size < DedicatedSize && m_Source->CanShareHeap(texture.Get()))
			{
				if (const auto placement = Place(m_Textures, requirements))
				{
					if (m_Device->bindTextureMemory(texture, placement->Owner->Handle, placement->Offset))
					{
						Track(texture, placement->Owner, placement->Offset, requirements.size);
						return texture;
					}
					placement->Owner->Ranges.Free(placement->Offset);
				}
			}
		}
		nvrhi::TextureHandle texture = m_Device->createTexture(desc);
		if (texture)
			Track(texture, nullptr, 0, m_Device->getTextureMemoryRequirements(texture).size);
		return texture;
	}

	nvrhi::BufferHandle GpuMemory::CreateBuffer(const nvrhi::BufferDesc& desc)
	{
		SV_CORE_ASSERT(desc.cpuAccess == nvrhi::CpuAccessMode::None && !desc.isVolatile, "GpuMemory holds device-local buffers");
		nvrhi::BufferDesc sharedDesc = desc;
		sharedDesc.isVirtual = true;
		if (const nvrhi::BufferHandle buffer = m_Device->createBuffer(sharedDesc))
		{
			const nvrhi::MemoryRequirements requirements = m_Device->getBufferMemoryRequirements(buffer);
			if (requirements.size < DedicatedSize && m_Source->CanShareHeap(buffer.Get()))
			{
				if (const auto placement = Place(m_Buffers, requirements))
				{
					if (m_Device->bindBufferMemory(buffer, placement->Owner->Handle, placement->Offset))
					{
						Track(buffer, placement->Owner, placement->Offset, requirements.size);
						return buffer;
					}
					placement->Owner->Ranges.Free(placement->Offset);
				}
			}
		}
		nvrhi::BufferHandle buffer = m_Device->createBuffer(desc);
		if (buffer)
			Track(buffer, nullptr, 0, m_Device->getBufferMemoryRequirements(buffer).size);
		return buffer;
	}

	void GpuMemory::Collect()
	{
		bool freed = false;
		for (size_t i = 0; i < m_Records.size();)
		{
			Record& record = m_Records[i];
			if (record.Resource->GetRefCount() > 1)
			{
				i++;
				continue;
			}
			// Destroyed before its range is free for something else.
			record.Resource = nullptr;
			if (record.Owner)
				record.Owner->Ranges.Free(record.Offset);
			if (i + 1 < m_Records.size())
				record = std::move(m_Records.back());
			m_Records.pop_back();
			freed = true;
		}
		if (!freed)
			return;
		for (Pool* pool : { &m_Textures, &m_Buffers })
		{
			pool->Failed = false;
			// One small heap stays, so a lone resource that comes and goes does not take a driver allocation each time.
			bool keptSpare = false;
			std::erase_if(pool->Heaps, [&](const Scope<Heap>& heap) {
				if (!heap->Ranges.IsEmpty())
					return false;
				return heap->Ranges.GetCapacity() > SmallestHeap || std::exchange(keptSpare, true);
			});
		}
	}

	uint64_t GpuMemory::GetExcess() const
	{
		const GpuMemoryStatistics statistics = GetStatistics();
		const uint64_t held = statistics.SharedBytes + statistics.DedicatedBytes;
		if (m_LimitBytes > 0)
			return held > m_LimitBytes ? held - m_LimitBytes : 0;
		if (!statistics.Driver || statistics.Driver->BudgetBytes == 0)
			return 0;
		// The driver counts whole heaps, but what is free in them needs no more memory: without this, evicting from a heap that
		// stays in use would seem to achieve nothing.
		const uint64_t reusable = std::min(statistics.HeapBytes - statistics.SharedBytes, statistics.Driver->UsageBytes);
		const uint64_t usage = statistics.Driver->UsageBytes - reusable;
		const auto allowed = static_cast<uint64_t>(static_cast<double>(statistics.Driver->BudgetBytes) * DriverShare);
		return usage > allowed ? std::min(usage - allowed, held) : 0;
	}

	GpuMemoryStatistics GpuMemory::GetStatistics() const
	{
		GpuMemoryStatistics statistics;
		for (const Record& record : m_Records)
		{
			(record.Owner ? statistics.SharedResources : statistics.DedicatedResources)++;
			(record.Owner ? statistics.SharedBytes : statistics.DedicatedBytes) += record.Size;
		}
		for (const Pool* pool : { &m_Textures, &m_Buffers })
			for (const auto& heap : pool->Heaps)
			{
				statistics.Heaps++;
				statistics.HeapBytes += heap->Ranges.GetCapacity();
			}
		statistics.LimitBytes = m_LimitBytes;
		statistics.EvictedResources = m_Evicted;
		statistics.Driver = m_Source->QueryBudget();
		return statistics;
	}

}
