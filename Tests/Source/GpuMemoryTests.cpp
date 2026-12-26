#include <doctest/doctest.h>

#include <Suevite/Renderer/GpuMemory.h>

#include <vector>

using namespace Suevite;

TEST_SUITE("GpuMemory")
{
	TEST_CASE("Idle resources are evicted least recently used first, and no more than needed")
	{
		const std::vector<EvictionCandidate> candidates{ { 5, 100 }, { 1, 10 }, { 3, 50 }, { 99, 1000 } };
		CHECK(SelectEvictions(candidates, 100, 60, 1) == std::vector<uint32_t>{ 1 });
		CHECK(SelectEvictions(candidates, 100, 60, 10) == std::vector<uint32_t>{ 1 });
		CHECK(SelectEvictions(candidates, 100, 60, 11) == std::vector<uint32_t>{ 1, 2 });
		// The one in use stays, whatever is asked for.
		CHECK(SelectEvictions(candidates, 100, 60, 1'000'000) == std::vector<uint32_t>{ 1, 2, 0 });
		CHECK(SelectEvictions(candidates, 100, 60, 0).empty());
		CHECK(SelectEvictions({}, 100, 60, 10).empty());
	}

	TEST_CASE("A resource becomes idle only after more frames than the limit")
	{
		const std::vector<EvictionCandidate> candidates{ { 40, 10 } };
		CHECK(SelectEvictions(candidates, 100, 60, 10).empty());
		CHECK(SelectEvictions(candidates, 101, 60, 10).size() == 1);
		// The first frames after start.
		CHECK(SelectEvictions(std::vector<EvictionCandidate>{ { 0, 10 } }, 1, 60, 10).empty());
	}

	TEST_CASE("Among equally old resources the largest goes first")
	{
		const std::vector<EvictionCandidate> candidates{ { 1, 10 }, { 1, 300 }, { 1, 20 } };
		CHECK(SelectEvictions(candidates, 100, 60, 300) == std::vector<uint32_t>{ 1 });
		CHECK(SelectEvictions(candidates, 100, 60, 310) == std::vector<uint32_t>{ 1, 2 });
	}
}
