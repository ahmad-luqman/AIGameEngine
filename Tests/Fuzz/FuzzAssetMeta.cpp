#include "FuzzCommon.h"

#include <Suevite/Asset/AssetRegistry.h>
#include <Suevite/Core/JsonUtils.h>

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size)
{
	SueviteFuzz::Init();
	std::string error;
	const auto parsed = Suevite::ParseJson(SueviteFuzz::AsText(data, size), error);
	Suevite::AssetRegistry::ParseMeta(parsed, error);
	Suevite::AssetRegistry registry;
	std::string path;
	registry.Decode(parsed, path, error, true);
	nlohmann::json encoded;
	if (registry.Encode(path, encoded, error))
		(void)encoded.dump();
	return 0;
}
