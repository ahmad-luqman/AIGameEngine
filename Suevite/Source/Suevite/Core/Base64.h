#pragma once

#include <cstdint>
#include <span>
#include <string>

namespace Suevite {

	// Standard base64 (RFC 4648) with padding and no line breaks, for bytes that travel in JSON.
	std::string EncodeBase64(std::span<const uint8_t> bytes);

}
