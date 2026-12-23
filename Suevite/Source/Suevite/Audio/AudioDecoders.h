#pragma once

#include <miniaudio.h>

#include <cstdint>
#include <span>

namespace Suevite {

	// Ogg Vorbis and Opus for miniaudio, which decodes neither itself, among the custom backends every decoder and resource
	// manager of the engine is configured with. Formats are told apart by the file's bytes, and files of others are left to
	// miniaudio's own decoders (FLAC inside Ogg included).
	//
	// WAV files with 64-bit lengths go through here too, as miniaudio trusts a length that a file cannot hold.
	//
	// The Ogg decoder is used in place of the wrappers in miniaudio's extras, which trust the channel count of a file's first stream while an Ogg
	// file can chain streams of different formats: past such a change they read and write out of bounds. A clip ends there
	// instead (logged).
	//
	// Engine-internal: it includes miniaudio. The span refers to static storage.
	std::span<ma_decoding_backend_vtable*> GetDecoderBackends();

	// The decoder configuration the engine plays with: 32-bit float, all formats above.
	ma_decoder_config MakeDecoderConfig(uint32_t channels, uint32_t sampleRate);

}
