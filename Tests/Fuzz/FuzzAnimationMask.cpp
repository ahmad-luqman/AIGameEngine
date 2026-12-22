// Animation mask assets are editable JSON and must reject invalid joints and weights without throwing.
#include "FuzzCommon.h"

#include <Suevite/Animation/AnimationMask.h>

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size)
{
	SueviteFuzz::Init();
	std::string error;
	Suevite::AnimationMask::FromText(SueviteFuzz::AsText(data, size), error);
	return 0;
}
