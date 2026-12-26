#include <doctest/doctest.h>

#include <Suevite/Core/RangeAllocator.h>

#include <array>
#include <iterator>
#include <limits>
#include <map>
#include <optional>
#include <random>

using namespace Suevite;

TEST_SUITE("RangeAllocator")
{
	TEST_CASE("Ranges are aligned, do not overlap and stop at the capacity")
	{
		RangeAllocator ranges(100);
		CHECK(ranges.Allocate(10, 1) == 0);
		CHECK(ranges.Allocate(10, 16) == 16);
		CHECK(ranges.GetUsed() == 20);
		// The six bytes alignment skipped are still there for something that fits.
		CHECK(ranges.Allocate(6, 1) == 10);
		CHECK(ranges.Allocate(74, 1) == 26);
		CHECK(ranges.GetUsed() == 100);
		CHECK_FALSE(ranges.Allocate(1, 1));
	}

	TEST_CASE("Freed neighbors join, in every order")
	{
		for (const auto& order : { std::array{ 0, 30, 60 }, std::array{ 60, 30, 0 }, std::array{ 0, 60, 30 }, std::array{ 30, 0, 60 } })
		{
			RangeAllocator ranges(90);
			for (int i = 0; i < 3; i++)
				REQUIRE(ranges.Allocate(30, 1) == static_cast<uint64_t>(i) * 30);
			for (const int offset : order)
				CHECK(ranges.Free(static_cast<uint64_t>(offset)));
			CHECK(ranges.IsEmpty());
			CHECK(ranges.Allocate(90, 1) == 0);
		}
	}

	TEST_CASE("The smallest gap that fits is used")
	{
		RangeAllocator ranges(100);
		REQUIRE(ranges.Allocate(40, 1) == 0);
		REQUIRE(ranges.Allocate(5, 1) == 40);
		REQUIRE(ranges.Allocate(10, 1) == 45);
		REQUIRE(ranges.Allocate(45, 1) == 55);
		REQUIRE(ranges.Free(0));
		REQUIRE(ranges.Free(45));
		CHECK(ranges.Allocate(10, 1) == 45);
		CHECK(ranges.Allocate(40, 1) == 0);
	}

	TEST_CASE("What cannot be given or taken back is refused")
	{
		RangeAllocator ranges(100);
		CHECK_FALSE(ranges.Allocate(0, 1));
		CHECK_FALSE(ranges.Allocate(1, 0));
		CHECK_FALSE(ranges.Allocate(101, 1));
		CHECK_FALSE(ranges.Allocate(std::numeric_limits<uint64_t>::max(), 64));
		REQUIRE(ranges.Allocate(10, 1) == 0);
		CHECK_FALSE(ranges.Free(5));
		CHECK(ranges.Free(0));
		CHECK_FALSE(ranges.Free(0));
		CHECK(ranges.GetUsed() == 0);
		CHECK_FALSE(RangeAllocator(0).Allocate(1, 1));
	}

	TEST_CASE("Random use never overlaps and leaves nothing behind")
	{
		std::mt19937 random(35);
		RangeAllocator ranges(4096);
		std::map<uint64_t, uint64_t> live;
		for (int step = 0; step < 5000; step++)
		{
			if (live.empty() || random() % 3 != 0)
			{
				const uint64_t size = 1 + random() % 200;
				const uint64_t alignment = uint64_t{ 1 } << random() % 7;
				if (const auto offset = ranges.Allocate(size, alignment))
				{
					REQUIRE(*offset % alignment == 0);
					REQUIRE(*offset + size <= 4096);
					const auto next = live.lower_bound(*offset);
					REQUIRE((next == live.end() || *offset + size <= next->first));
					REQUIRE((next == live.begin() || std::prev(next)->first + std::prev(next)->second <= *offset));
					live.emplace(*offset, size);
				}
			}
			else
			{
				const auto victim = std::next(live.begin(), static_cast<std::ptrdiff_t>(random() % live.size()));
				REQUIRE(ranges.Free(victim->first));
				live.erase(victim);
			}
		}
		for (const auto& [offset, size] : live)
			REQUIRE(ranges.Free(offset));
		CHECK(ranges.IsEmpty());
		CHECK(ranges.Allocate(4096, 1) == 0);
	}
}
