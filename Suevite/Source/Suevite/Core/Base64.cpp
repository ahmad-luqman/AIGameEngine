#include "Suevite/Core/Base64.h"

#include <algorithm>
#include <cstddef>
#include <string_view>

namespace Suevite {

	std::string EncodeBase64(std::span<const uint8_t> bytes)
	{
		constexpr std::string_view Alphabet = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
		std::string text;
		text.reserve((bytes.size() + 2) / 3 * 4);
		for (size_t i = 0; i < bytes.size(); i += 3)
		{
			const size_t count = std::min<size_t>(3, bytes.size() - i);
			uint32_t group = static_cast<uint32_t>(bytes[i]) << 16;
			if (count > 1)
				group |= static_cast<uint32_t>(bytes[i + 1]) << 8;
			if (count > 2)
				group |= bytes[i + 2];
			text += Alphabet[group >> 18];
			text += Alphabet[(group >> 12) & 63];
			text += count > 1 ? Alphabet[(group >> 6) & 63] : '=';
			text += count > 2 ? Alphabet[group & 63] : '=';
		}
		return text;
	}

}
