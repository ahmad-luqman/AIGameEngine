// Animation graph assets are editable JSON and must reject invalid references and types without throwing.
#include "FuzzCommon.h"

#include <Suevite/Animation/AnimationGraph.h>
#include <Suevite/Core/JsonUtils.h>

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size)
{
	SueviteFuzz::Init();
	std::string error;
	const auto parsed = Suevite::ParseJson(SueviteFuzz::AsText(data, size), error);
	if (!parsed.is_discarded())
		Suevite::AnimationGraph::FromJson(parsed, error);
	return 0;
}
