// Material files are editable JSON (authored by hand, by agents and by the editor) and must reject invalid values
// without throwing. Whatever parses must also write and read back: the editor saves every material it loads.
#include "FuzzCommon.h"

#include <Suevite/Asset/MaterialAsset.h>
#include <Suevite/Core/JsonUtils.h>

#include <cstdlib>

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size)
{
	SueviteFuzz::Init();
	std::string error;
	const auto parsed = Suevite::ParseJson(SueviteFuzz::AsText(data, size), error);
	if (parsed.is_discarded())
		return 0;
	const auto material = Suevite::MaterialAsset::FromJson(parsed, error);
	if (!material)
		return 0;
	// Writing is idempotent: what was written reads back as the same material, so it writes the same file again.
	const auto written = Suevite::MaterialAsset::ToJson(*material, false, error);
	const auto reread = written ? Suevite::MaterialAsset::FromJson(*written, error) : std::nullopt;
	const auto rewritten = reread ? Suevite::MaterialAsset::ToJson(*reread, false, error) : std::nullopt;
	if (!written || !rewritten || *rewritten != *written)
		std::abort();
	return 0;
}
