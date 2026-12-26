#pragma once

#include <cstdint>
#include <map>
#include <optional>

namespace Suevite {

	// Divides [0, capacity) into ranges, best fit first, and joins what is freed with its free neighbors. Bookkeeping only: it
	// never touches the memory the ranges stand for.
	class RangeAllocator
	{
	public:
		explicit RangeAllocator(uint64_t capacity);

		// The offset of a free range, a multiple of `alignment` (any positive number); nullopt when no gap is large enough.
		std::optional<uint64_t> Allocate(uint64_t size, uint64_t alignment);
		// Returns a range to the free ones. `offset` must come from Allocate; anything else is refused and returns false.
		bool Free(uint64_t offset);

		uint64_t GetCapacity() const { return m_Capacity; }
		uint64_t GetUsed() const { return m_Used; }
		bool IsEmpty() const { return m_Allocated.empty(); }

	private:
		uint64_t m_Capacity = 0;
		uint64_t m_Used = 0;
		// Offset to size, both without overlaps; neighboring free ranges are always joined.
		std::map<uint64_t, uint64_t> m_Free;
		std::map<uint64_t, uint64_t> m_Allocated;
	};

}
