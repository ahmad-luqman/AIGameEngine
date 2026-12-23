#include "Suevite/Audio/AudioDecoders.h"

#include "Suevite/Core/Log.h"

#include <opusfile.h>
// vorbisfile.h defines unused static callback sets without this.
#define OV_EXCLUDE_STATIC_CALLBACKS
#include <vorbis/vorbisfile.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <iterator>
#include <limits>
#include <new>
#include <type_traits>

namespace Suevite {

	namespace {

		// Frames asked of a library at a time; both hand out less than this per packet read anyway.
		constexpr ma_uint64 ChunkFrames = 1024;
		constexpr ma_uint32 OpusSampleRate = 48000;

		// One open file. miniaudio uses it as an ma_data_source, so Base comes first; it reads the file through miniaudio's
		// callbacks, so it works on a VFS (and an archive) as on memory.
		struct OggDecoder
		{
			ma_data_source_base Base;
			ma_read_proc Read;
			ma_seek_proc Seek;
			ma_tell_proc Tell;
			void* UserData;
			// Null for a Vorbis file, which Vorbis then holds.
			OggOpusFile* Opus;
			OggVorbis_File Vorbis;
			ma_uint32 Channels;
			ma_uint32 SampleRate;
			// Frames up to the end, or to a chained stream in another format; 0 when the file does not say, or not credibly.
			ma_uint64 Length;
			// Reading came to a stream in another format. What follows it is not part of the clip either, until a seek.
			bool Ended;
		};
		static_assert(std::is_standard_layout_v<OggDecoder> && offsetof(OggDecoder, Base) == 0);

		size_t ReadBytes(const OggDecoder& decoder, void* destination, size_t size, bool& outFailed)
		{
			size_t read = 0;
			const ma_result result = decoder.Read(decoder.UserData, destination, size, &read);
			outFailed = result != MA_SUCCESS && result != MA_AT_END;
			return outFailed ? 0 : read;
		}

		int SeekBytes(void* userData, int64_t offset, int whence)
		{
			const auto& decoder = *static_cast<const OggDecoder*>(userData);
			const ma_seek_origin origin = whence == SEEK_SET ? ma_seek_origin_start : whence == SEEK_CUR ? ma_seek_origin_current
																										 : ma_seek_origin_end;
			return decoder.Seek(decoder.UserData, offset, origin) == MA_SUCCESS ? 0 : -1;
		}

		int64_t TellBytes(void* userData)
		{
			const auto& decoder = *static_cast<const OggDecoder*>(userData);
			ma_int64 position = 0;
			return decoder.Tell(decoder.UserData, &position) == MA_SUCCESS ? position : -1;
		}

		int ReadOpusBytes(void* userData, unsigned char* destination, int size)
		{
			bool failed = false;
			const size_t read = ReadBytes(*static_cast<const OggDecoder*>(userData), destination, static_cast<size_t>(size), failed);
			return failed ? -1 : static_cast<int>(read);
		}

		int SeekOpusBytes(void* userData, opus_int64 offset, int whence)
		{
			return SeekBytes(userData, offset, whence);
		}

		opus_int64 TellOpusBytes(void* userData)
		{
			return TellBytes(userData);
		}

		// vorbisfile takes a failed read for the end of the file, as fread reports one through errno.
		size_t ReadVorbisBytes(void* destination, size_t size, size_t count, void* userData)
		{
			bool failed = false;
			return size == 0 ? 0 : ReadBytes(*static_cast<const OggDecoder*>(userData), destination, size * count, failed) / size;
		}

		int SeekVorbisBytes(void* userData, ogg_int64_t offset, int whence)
		{
			return SeekBytes(userData, offset, whence);
		}

		// vorbisfile's own type for a position: 32 bits on Windows, where clips past 2 GiB cannot be opened.
		long TellVorbisBytes(void* userData)
		{
			const int64_t position = TellBytes(userData);
			return position > std::numeric_limits<long>::max() ? -1 : static_cast<long>(position);
		}

		struct StreamFormat
		{
			ma_uint32 Channels = 0;
			ma_uint32 SampleRate = 0;

			bool operator==(const StreamFormat&) const = default;
		};

		// stream: a chained stream's index, or -1 for the one being decoded.
		StreamFormat GetStreamFormat(OggDecoder& decoder, int stream)
		{
			if (decoder.Opus)
				return { static_cast<ma_uint32>(op_channel_count(decoder.Opus, stream)), OpusSampleRate };
			const vorbis_info* info = ov_info(&decoder.Vorbis, stream);
			if (!info || info->channels <= 0 || info->rate <= 0)
				return {};
			return { static_cast<ma_uint32>(info->channels), static_cast<ma_uint32>(info->rate) };
		}

		// The most frames the file can hold. A packet has at least a byte (and one more in the page's table) and decodes to at
		// most 4096 frames in Vorbis and 5760 in Opus. Half a day at 48 kHz bounds the rest.
		ma_uint64 GetLengthLimit(OggDecoder& decoder)
		{
			constexpr ma_uint64 MaxFrames = ma_uint64{ 1 } << 31;
			constexpr ma_uint64 FramesPerByte = 4096;
			const int64_t position = TellBytes(&decoder);
			if (position < 0 || SeekBytes(&decoder, 0, SEEK_END) != 0)
				return 0;
			const int64_t size = TellBytes(&decoder);
			if (SeekBytes(&decoder, position, SEEK_SET) != 0 || size < 0)
				return 0;
			return std::min(static_cast<ma_uint64>(size), MaxFrames / FramesPerByte) * FramesPerByte;
		}

		// How much of the file plays: every chained stream up to the first in another format. Taken from positions in the file,
		// which can say anything, and miniaudio allocates this many frames: past what the file can hold it is unknown (0), and
		// miniaudio allocates as it decodes.
		ma_uint64 MeasureLength(OggDecoder& decoder)
		{
			const StreamFormat format = { decoder.Channels, decoder.SampleRate };
			const int streams = decoder.Opus ? op_link_count(decoder.Opus) : static_cast<int>(ov_streams(&decoder.Vorbis));
			const ma_uint64 limit = GetLengthLimit(decoder);
			ma_uint64 length = 0;
			for (int stream = 0; stream < streams; stream++)
			{
				if (GetStreamFormat(decoder, stream) != format)
				{
					SV_CORE_WARN("Audio: an Ogg clip chains streams of different channel counts or sample rates; it ends where the first of them does, after {} frames", length);
					break;
				}
				const int64_t frames = decoder.Opus ? op_pcm_total(decoder.Opus, stream) : ov_pcm_total(&decoder.Vorbis, stream);
				if (frames < 0 || static_cast<ma_uint64>(frames) > limit - length)
					return 0;
				length += static_cast<ma_uint64>(frames);
			}
			return length;
		}

		// Decodes up to frames (at most ChunkFrames) into destination, interleaved. 0 at the end, at a stream in another
		// format, and where the file cannot be decoded any further.
		ma_uint64 DecodeChunk(OggDecoder& decoder, float* destination, ma_uint64 frames)
		{
			const StreamFormat format = { decoder.Channels, decoder.SampleRate };
			while (!decoder.Ended)
			{
				float** planes = nullptr;
				const long decoded = decoder.Opus ? op_read_float(decoder.Opus, destination, static_cast<int>(frames * decoder.Channels), nullptr)
												  : ov_read_float(&decoder.Vorbis, &planes, static_cast<int>(frames), nullptr);
				// A gap in the data (a lost page): decoding goes on behind it.
				static_assert(OP_HOLE == OV_HOLE);
				if (decoded == OV_HOLE)
					continue;
				// Checked after the read, which may just have entered the next stream. Frames in its format are no frames of ours.
				if (decoded <= 0)
					return 0;
				if (GetStreamFormat(decoder, -1) != format)
				{
					decoder.Ended = true;
					return 0;
				}
				if (planes)
					ma_interleave_pcm_frames(ma_format_f32, decoder.Channels, static_cast<ma_uint64>(decoded), const_cast<const void**>(reinterpret_cast<void**>(planes)), destination);
				return static_cast<ma_uint64>(decoded);
			}
			return 0;
		}

		ma_result OnRead(ma_data_source* source, void* output, ma_uint64 frameCount, ma_uint64* outRead)
		{
			auto& decoder = *static_cast<OggDecoder*>(source);
			// miniaudio skips frames by reading them to nowhere.
			float skipped[4096];
			const ma_uint64 chunk = output ? ChunkFrames : std::min<ma_uint64>(ChunkFrames, std::size(skipped) / decoder.Channels);
			ma_uint64 read = 0;
			while (read < frameCount)
			{
				float* destination = output ? static_cast<float*>(output) + read * decoder.Channels : skipped;
				const ma_uint64 decoded = DecodeChunk(decoder, destination, std::min(frameCount - read, chunk));
				if (decoded == 0)
					break;
				read += decoded;
			}
			if (outRead)
				*outRead = read;
			return read == 0 ? MA_AT_END : MA_SUCCESS;
		}

		ma_result OnSeek(ma_data_source* source, ma_uint64 frame)
		{
			auto& decoder = *static_cast<OggDecoder*>(source);
			if (frame > static_cast<ma_uint64>(std::numeric_limits<int64_t>::max()))
				return MA_INVALID_ARGS;
			const auto position = static_cast<int64_t>(frame);
			const int result = decoder.Opus ? op_pcm_seek(decoder.Opus, position) : ov_pcm_seek(&decoder.Vorbis, position);
			if (result != 0)
				return MA_BAD_SEEK;
			decoder.Ended = false;
			return MA_SUCCESS;
		}

		ma_result OnGetDataFormat(ma_data_source* source, ma_format* outFormat, ma_uint32* outChannels, ma_uint32* outSampleRate, ma_channel* outChannelMap, size_t channelMapCapacity)
		{
			const auto& decoder = *static_cast<const OggDecoder*>(source);
			if (outFormat)
				*outFormat = ma_format_f32;
			if (outChannels)
				*outChannels = decoder.Channels;
			if (outSampleRate)
				*outSampleRate = decoder.SampleRate;
			// Opus files take Vorbis's channel order.
			if (outChannelMap)
				ma_channel_map_init_standard(ma_standard_channel_map_vorbis, outChannelMap, channelMapCapacity, decoder.Channels);
			return MA_SUCCESS;
		}

		ma_result OnGetCursor(ma_data_source* source, ma_uint64* outCursor)
		{
			auto& decoder = *static_cast<OggDecoder*>(source);
			const int64_t position = decoder.Opus ? op_pcm_tell(decoder.Opus) : ov_pcm_tell(&decoder.Vorbis);
			*outCursor = position < 0 ? 0 : static_cast<ma_uint64>(position);
			return position < 0 ? MA_INVALID_OPERATION : MA_SUCCESS;
		}

		ma_result OnGetLength(ma_data_source* source, ma_uint64* outLength)
		{
			// 0 is how miniaudio's own decoders say that they do not know. After an error it would not load the clip.
			*outLength = static_cast<const OggDecoder*>(source)->Length;
			return MA_SUCCESS;
		}

		ma_data_source_vtable s_DataSource = { &OnRead, &OnSeek, &OnGetDataFormat, &OnGetCursor, &OnGetLength, nullptr, 0 };

		void Close(OggDecoder* decoder)
		{
			if (decoder->Opus)
				op_free(decoder->Opus);
			else
				ov_clear(&decoder->Vorbis);
			ma_data_source_uninit(&decoder->Base);
			delete decoder;
		}

		// Opens the file as Opus, else as Vorbis. Each library reads on from the start.
		bool Open(OggDecoder& decoder)
		{
			// Every Ogg page starts with this. The libraries would search on through a file of any other kind.
			char capture[4] = {};
			bool failed = false;
			if (ReadBytes(decoder, capture, sizeof(capture), failed) != sizeof(capture) || std::memcmp(capture, "OggS", sizeof(capture)) != 0)
				return false;

			if (SeekBytes(&decoder, 0, SEEK_SET) != 0)
				return false;
			constexpr OpusFileCallbacks OpusCallbacks = { &ReadOpusBytes, &SeekOpusBytes, &TellOpusBytes, nullptr };
			decoder.Opus = op_open_callbacks(&decoder, &OpusCallbacks, nullptr, 0, nullptr);
			if (decoder.Opus)
				return true;

			if (SeekBytes(&decoder, 0, SEEK_SET) != 0)
				return false;
			constexpr ov_callbacks VorbisCallbacks = { &ReadVorbisBytes, &SeekVorbisBytes, nullptr, &TellVorbisBytes };
			// Clears the file itself when it fails.
			if (ov_open_callbacks(&decoder, &decoder.Vorbis, nullptr, 0, VorbisCallbacks) != 0)
				return false;
			// It opens a chained file at its second stream when the first one's audio fits a page. A file too damaged to seek in
			// stays where it is.
			(void)ov_pcm_seek(&decoder.Vorbis, 0);
			return true;
		}

		ma_result OnInit(void*, ma_read_proc onRead, ma_seek_proc onSeek, ma_tell_proc onTell, void* userData, const ma_decoding_backend_config*, const ma_allocation_callbacks*, ma_data_source** outBackend)
		{
			// Both formats need to know where the file ends.
			if (!onRead || !onSeek || !onTell)
				return MA_NOT_IMPLEMENTED;
			auto* decoder = new (std::nothrow) OggDecoder{};
			if (!decoder)
				return MA_OUT_OF_MEMORY;
			decoder->Read = onRead;
			decoder->Seek = onSeek;
			decoder->Tell = onTell;
			decoder->UserData = userData;
			if (!Open(*decoder))
			{
				delete decoder;
				return MA_INVALID_FILE;
			}

			ma_data_source_config config = ma_data_source_config_init();
			config.vtable = &s_DataSource;
			ma_result result = ma_data_source_init(&config, &decoder->Base);
			const StreamFormat format = GetStreamFormat(*decoder, 0);
			if (format.Channels == 0 || format.Channels > MA_MAX_CHANNELS || format.SampleRate == 0 || format.SampleRate > ma_standard_sample_rate_max)
				result = MA_FORMAT_NOT_SUPPORTED;
			if (result != MA_SUCCESS)
			{
				Close(decoder);
				return result;
			}
			decoder->Channels = format.Channels;
			decoder->SampleRate = format.SampleRate;
			decoder->Length = MeasureLength(*decoder);
			*outBackend = decoder;
			return MA_SUCCESS;
		}

		void OnUninit(void*, ma_data_source* backend, const ma_allocation_callbacks*)
		{
			Close(static_cast<OggDecoder*>(backend));
		}

		// A WAV file with 64-bit lengths (RF64 or Wave64), which miniaudio's own decoder reads. That decoder believes any
		// length, and the buffer allocated for one can wrap around to a few bytes (see MeasureLength).
		struct LongWavDecoder
		{
			ma_data_source_base Base;
			ma_decoder Decoder;
			ma_read_proc Read;
			ma_seek_proc Seek;
			void* UserData;
			// 0 when the file could not hold what it claims.
			ma_uint64 Length;
		};
		static_assert(std::is_standard_layout_v<LongWavDecoder> && offsetof(LongWavDecoder, Base) == 0);

		ma_decoder* GetWav(ma_data_source* source)
		{
			return &static_cast<LongWavDecoder*>(source)->Decoder;
		}

		ma_result ReadWav(ma_data_source* source, void* output, ma_uint64 frameCount, ma_uint64* outRead)
		{
			return ma_decoder_read_pcm_frames(GetWav(source), output, frameCount, outRead);
		}

		ma_result SeekWav(ma_data_source* source, ma_uint64 frame)
		{
			return ma_decoder_seek_to_pcm_frame(GetWav(source), frame);
		}

		ma_result GetWavFormat(ma_data_source* source, ma_format* outFormat, ma_uint32* outChannels, ma_uint32* outSampleRate, ma_channel* outChannelMap, size_t channelMapCapacity)
		{
			return ma_decoder_get_data_format(GetWav(source), outFormat, outChannels, outSampleRate, outChannelMap, channelMapCapacity);
		}

		ma_result GetWavCursor(ma_data_source* source, ma_uint64* outCursor)
		{
			return ma_decoder_get_cursor_in_pcm_frames(GetWav(source), outCursor);
		}

		ma_result GetWavLength(ma_data_source* source, ma_uint64* outLength)
		{
			*outLength = static_cast<const LongWavDecoder*>(source)->Length;
			return MA_SUCCESS;
		}

		ma_data_source_vtable s_LongWavSource = { &ReadWav, &SeekWav, &GetWavFormat, &GetWavCursor, &GetWavLength, nullptr, 0 };

		void CloseWav(void*, ma_data_source* backend, const ma_allocation_callbacks*)
		{
			auto* wav = static_cast<LongWavDecoder*>(backend);
			ma_decoder_uninit(&wav->Decoder);
			ma_data_source_uninit(&wav->Base);
			delete wav;
		}

		ma_result OpenLongWav(void*, ma_read_proc onRead, ma_seek_proc onSeek, ma_tell_proc onTell, void* userData, const ma_decoding_backend_config*, const ma_allocation_callbacks*, ma_data_source** outBackend)
		{
			char capture[4] = {};
			size_t read = 0;
			if (!onRead || !onSeek || !onTell || onRead(userData, capture, sizeof(capture), &read) != MA_SUCCESS || read != sizeof(capture))
				return MA_INVALID_FILE;
			if (std::memcmp(capture, "RF64", sizeof(capture)) != 0 && std::memcmp(capture, "riff", sizeof(capture)) != 0)
				return MA_INVALID_FILE;
			ma_int64 size = 0;
			if (onSeek(userData, 0, ma_seek_origin_end) != MA_SUCCESS || onTell(userData, &size) != MA_SUCCESS || onSeek(userData, 0, ma_seek_origin_start) != MA_SUCCESS)
				return MA_BAD_SEEK;

			auto* wav = new (std::nothrow) LongWavDecoder{};
			if (!wav)
				return MA_OUT_OF_MEMORY;
			wav->Read = onRead;
			wav->Seek = onSeek;
			wav->UserData = userData;
			ma_data_source_config sourceConfig = ma_data_source_config_init();
			sourceConfig.vtable = &s_LongWavSource;
			ma_result result = ma_data_source_init(&sourceConfig, &wav->Base);
			if (result == MA_SUCCESS)
			{
				ma_decoder_config config = ma_decoder_config_init(ma_format_f32, 0, 0);
				config.encodingFormat = ma_encoding_format_wav;
				result = ma_decoder_init(
					[](ma_decoder* decoder, void* destination, size_t bytes, size_t* outRead) {
						const auto& file = *static_cast<const LongWavDecoder*>(decoder->pUserData);
						return file.Read(file.UserData, destination, bytes, outRead);
					},
					[](ma_decoder* decoder, ma_int64 offset, ma_seek_origin origin) {
						const auto& file = *static_cast<const LongWavDecoder*>(decoder->pUserData);
						return file.Seek(file.UserData, offset, origin);
					},
					wav, &config, &wav->Decoder);
			}
			if (result != MA_SUCCESS)
			{
				ma_data_source_uninit(&wav->Base);
				delete wav;
				return result;
			}
			// A byte holds two frames at most (ADPCM).
			if (ma_decoder_get_length_in_pcm_frames(&wav->Decoder, &wav->Length) != MA_SUCCESS || wav->Length / 2 > static_cast<ma_uint64>(size))
				wav->Length = 0;
			*outBackend = wav;
			return MA_SUCCESS;
		}

		ma_decoding_backend_vtable s_Ogg = { &OnInit, nullptr, nullptr, nullptr, &OnUninit };
		ma_decoding_backend_vtable s_LongWav = { &OpenLongWav, nullptr, nullptr, nullptr, &CloseWav };
		ma_decoding_backend_vtable* s_Backends[] = { &s_Ogg, &s_LongWav };

	}

	std::span<ma_decoding_backend_vtable*> GetDecoderBackends()
	{
		return s_Backends;
	}

	ma_decoder_config MakeDecoderConfig(uint32_t channels, uint32_t sampleRate)
	{
		ma_decoder_config config = ma_decoder_config_init(ma_format_f32, channels, sampleRate);
		config.ppCustomBackendVTables = s_Backends;
		config.customBackendCount = static_cast<ma_uint32>(std::size(s_Backends));
		return config;
	}

}
