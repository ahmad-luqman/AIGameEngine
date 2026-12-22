// Clip library joint map assets are editable JSON and must reject invalid or repeated joints without throwing.
#include "FuzzCommon.h"

#include <Suevite/Animation/AnimationJointMap.h>

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size)
{
	SueviteFuzz::Init();
	std::string error;
	Suevite::AnimationJointMap::FromText(SueviteFuzz::AsText(data, size), error);
	return 0;
}
