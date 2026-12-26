#include "Suevite/Core/RangeAllocator.h"

#include <iterator>

namespace Suevite {

	RangeAllocator::RangeAllocator(uint64_t capacity)
		: m_Capacity(capacity)
	{
		if (capacity > 0)
			m_Free.emplace(0, capacity);
	}

	std::optional<uint64_t> RangeAllocator::Allocate(uint64_t size, uint64_t alignment)
	{
		if (size == 0 || alignment == 0)
			return std::nullopt;
		auto best = m_Free.end();
		uint64_t bestPadding = 0;
		for (auto it = m_Free.begin(); it != m_Free.end(); ++it)
		{
			const uint64_t padding = (alignment - it->first % alignment) % alignment;
			// Compared without adding, which could overflow for a huge size.
			if (it->second < padding || it->second - padding < size)
				continue;
			if (best == m_Free.end() || it->second < best->second)
			{
				best = it;
				bestPadding = padding;
			}
		}
		if (best == m_Free.end())
			return std::nullopt;

		const auto [start, length] = *best;
		const uint64_t offset = start + bestPadding;
		const uint64_t rest = length - bestPadding - size;
		m_Free.erase(best);
		// What alignment skips stays free for something smaller.
		if (bestPadding > 0)
			m_Free.emplace(start, bestPadding);
		if (rest > 0)
			m_Free.emplace(offset + size, rest);
		m_Allocated.emplace(offset, size);
		m_Used += size;
		return offset;
	}

	bool RangeAllocator::Free(uint64_t offset)
	{
		const auto allocated = m_Allocated.find(offset);
		if (allocated == m_Allocated.end())
			return false;
		uint64_t size = allocated->second;
		m_Allocated.erase(allocated);
		m_Used -= size;

		const auto next = m_Free.lower_bound(offset);
		if (next != m_Free.begin())
		{
			const auto previous = std::prev(next);
			if (previous->first + previous->second == offset)
			{
				offset = previous->first;
				size += previous->second;
				m_Free.erase(previous);
			}
		}
		if (next != m_Free.end() && offset + size == next->first)
		{
			size += next->second;
			m_Free.erase(next);
		}
		m_Free.emplace(offset, size);
		return true;
	}

}
